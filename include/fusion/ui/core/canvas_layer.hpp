#ifndef FUSION_UI_CORE_CANVAS_LAYER_HPP
#define FUSION_UI_CORE_CANVAS_LAYER_HPP

// LayerHost —— R31 的运行时实现：每个 Layer 拥有自己的 flip swapchain、
// 自己的 D2D device context 和挂在窗口 root visual 下的 DComp visual。
//
// 只在**渲染线程**使用：App 的帧回调里 Sync() + Render()，关窗时 DestroyAll()。
// GPU 资源从 platform 的 WindowState 取（同一 D3D/D2D/DComp 设备，避免跨设备
// 共享纹理；这也是 D2DERR_WRONG_FACTORY 的唯一安全做法）。
//
// 预算：每层 BeginDraw→EndDraw 用 QueryThreadCycleTime 记 CPU 时间；
// Present 单独记账。sum(drawMs) 由 App/测试读 LayerHost::SumDrawMs()。
//
// 销毁顺序（R31）：visible=false → detach visual（日志 "layer detach"）→
// 释放 swapchain/D2D target（日志 "swapchain release"）→ 层内控件随宿主销毁。
// 最后才拆窗口自己的 Layer 0（由 platform 负责）。

#include "fusion/ui/gfx/canvas.hpp"
#include "platform/ui_window.hpp"

#include <atomic>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ui::detail {

	using Microsoft::WRL::ComPtr;

	inline std::ostream* LayerTraceStream() {
		static std::ofstream stream = [] {
			std::ofstream file;
			if (const char* path = std::getenv("FUSION_LAYER_TRACE")) {
				file.open(path, std::ios::binary | std::ios::trunc);
			}
			else if (const char* fallback = std::getenv("FUSION_CANVAS_TRACE")) {
				// 验收脚本只设 FUSION_CANVAS_TRACE 时，层生命周期日志追加到同一文件。
				file.open(fallback, std::ios::binary | std::ios::app);
			}
			return file;
		}();
		return stream.is_open() ? &stream : nullptr;
	}

	template <typename... Args>
	inline void LayerTrace(const utils::log_format& fmt, Args&&... args) {
		if (std::ostream* stream = LayerTraceStream()) {
			utils::console(*stream, fmt, std::forward<Args>(args)...);
		}
	}

	class LayerHost {
	public:
		struct LayerStats {
			int id = 0;
			bool visible = false;
			int z = 0;
			double drawMs = 0.0;
			double presentMs = 0.0;
		};

		~LayerHost() = default;

		// 分配一个层记录（不创建 GPU 资源；渲染线程第一次画时创建）。
		int Allocate(float width, float height, int z, CanvasComponent* canvas) {
			auto record = std::make_unique<Record>();
			record->id = nextId_++;
			record->width = (std::max)(1.0f, width);
			record->height = (std::max)(1.0f, height);
			record->z = z;
			record->canvas = canvas;
			const int id = record->id;
			const float resolvedWidth = record->width;
			const float resolvedHeight = record->height;
			records_.push_back(std::move(record));
			orderDirty_ = true;
			// 注意：push_back 之后 record 已被移空，日志参数必须用上面保存的值
			// （历史 bug：这里直接写 record->width，运行期层分配时 AV）。
			LayerTrace("layer: id={} allocate mode={} z={} size={}x{}\n", id,
				canvas ? "swapchain" : "controls-only", z, resolvedWidth, resolvedHeight);
			return id;
		}

		void SetZ(int id, int z) {
			if (Record* record = Find(id)) {
				if (record->z != z) {
					record->z = z;
					orderDirty_ = true;
					record->componentDirty = true;
					MarkDirty(id);
				}
			}
		}

		void SetVisible(int id, bool visible) {
			Record* record = Find(id);
			if (!record || record->visible == visible) {
				return;
			}
			record->visible = visible;
			record->componentDirty = true;
			record->dirty = true;
			orderDirty_ = true;
			if (!visible) {
				// 隐藏层的 draw/present 必须归零（R31：不绘制、不 Present）。
				record->drawMs = 0.0;
				record->presentMs = 0.0;
			}
			LayerTrace("layer: id={} visible={}\n", id, visible);
		}

		void AttachComponent(int layerId, fusion::ui::UIComponent* component, D2D1_RECT_F localBounds) {
			Record* record = Find(layerId);
			if (!record || !component) {
				return;
			}
			for (auto& entry : record->entries) {
				if (entry.component == component) {
					entry.local = localBounds;
					record->componentDirty = true;
					MarkDirty(layerId);
					return;
				}
			}
			record->entries.push_back(Entry{ component, localBounds });
			record->componentDirty = true;
			MarkDirty(layerId);
			LayerTrace("layer: id={} attach component bounds=({:.1f},{:.1f},{:.1f},{:.1f})\n",
				layerId, localBounds.left, localBounds.top, localBounds.right, localBounds.bottom);
		}

		void SetComponentLocalBounds(fusion::ui::UIComponent* component, const D2D1_RECT_F& local) {
			for (auto& record : records_) {
				for (auto& entry : record->entries) {
					if (entry.component == component) {
						entry.local = local;
						record->componentDirty = true;
						MarkDirty(record->id);
						return;
					}
				}
			}
		}

		// widget.layer 运行期迁移：从旧层摘除，挂到新层（帧边界执行）。
		void MoveComponent(fusion::ui::UIComponent* component, int layerId) {
			if (!component) {
				return;
			}
			int oldLayer = 0;
			for (auto& record : records_) {
				auto& entries = record->entries;
				for (auto it = entries.begin(); it != entries.end(); ++it) {
					if (it->component == component) {
						oldLayer = record->id;
						entries.erase(it);
						record->componentDirty = true;
						MarkDirty(record->id);
						break;
					}
				}
				if (oldLayer != 0) {
					break;
				}
			}
			if (layerId <= 0) {
				return;
			}
			Record* record = Find(layerId);
			if (!record) {
				return;
			}
			const D2D1_RECT_F local = component->Bounds();
			record->entries.push_back(Entry{ component, local });
			record->componentDirty = true;
			MarkDirty(record->id);
			LayerTrace("layer: id={} move component from={} bounds=({:.1f},{:.1f})\n",
				layerId, oldLayer, local.left, local.top);
		}

		void MarkDirty(int id) {
			if (Record* record = Find(id)) {
				record->dirty = true;
			}
		}

		// 控件当前所在层（0 = 主层）；用于帧首判断 widget.layer 是否变化。
		[[nodiscard]] int ComponentLayer(const fusion::ui::UIComponent* component) const {
			if (!component) {
				return 0;
			}
			for (const auto& record : records_) {
				for (const auto& entry : record->entries) {
					if (entry.component == component) {
						return record->id;
					}
				}
			}
			return 0;
		}

		// 帧首（layout 之前）：按 canvas bounds 把层内控件的层内坐标换算成
		// 窗口坐标（宿主命中测试仍走同一棵场景树），并同步 z 序。
		void Sync() {
			for (auto& record : records_) {
				D2D1_POINT_2F origin = D2D1::Point2F(0.0f, 0.0f);
				if (record->canvas) {
					origin = record->canvas->LayerOrigin();
				}
				else if (record->customOrigin) {
					// R36：运行期层（ScrollBar Lane）的原点由 SetBounds 决定，不归零。
					origin = record->origin;
				}
				const bool originChanged = !record->originInit
					|| std::fabs(record->origin.x - origin.x) > 0.01f
					|| std::fabs(record->origin.y - origin.y) > 0.01f;
				if (originChanged) {
					record->origin = origin;
					record->originInit = true;
					record->componentDirty = true;
					record->dirty = true;
				}
				if (!record->componentDirty) {
					continue;
				}
				record->componentDirty = false;
				int index = 0;
				for (auto& entry : record->entries) {
					if (!entry.component) {
						continue;
					}
					if (!record->visible.load(std::memory_order_acquire)) {
						// 隐藏层：控件同时退出命中（bounds 置空，下一次几何变更会
						// 重建 hit index），恢复可见时按 local+origin 重新算回。
						entry.component->SetOwnerHidden(true);
						entry.component->bounds = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
						++index;
						continue;
					}
					const D2D1_RECT_F windowBounds = D2D1::RectF(
						entry.local.left + origin.x,
						entry.local.top + origin.y,
						entry.local.right + origin.x,
						entry.local.bottom + origin.y);
					entry.component->bounds = windowBounds;
					// 跨层命中按 z 从上到下：层内控件的 z 必须高于主层（含 2000 的弹层）。
					entry.component->zIndex = 10000 + (record->z + 1) * 1000 + index;
					entry.component->SetHostLayer(record->id);
					entry.component->SetOwnerHidden(false);
					++index;
				}
				orderDirty_ = true;
			}
		}

		[[nodiscard]] bool WantsFrame() const {
			for (const auto& record : records_) {
				if (!record->visible) {
					continue;
				}
				if (record->dirty || !record->renderedOnce) {
					return true;
				}
				if (record->canvas && record->canvas->HasCommands()) {
					return true;
				}
				for (const auto& entry : record->entries) {
					if (entry.component && (entry.component->NeedsRedraw() || entry.component->WantsFrameTick())) {
						return true;
					}
				}
			}
			return false;
		}

		// 渲染线程：把所有可见层画到自己的 swapchain 并 Present。
		// 调用点：App 的帧回调（主层 Render 之前）。
		void Render() {
			if (records_.empty()) {
				return;
			}
			RefreshGpu();
			if (!gpu_.dcompDevice || !gpu_.d3dDevice || !gpu_.rootVisual || !gpu_.d2dDevice) {
				return;
			}
			std::vector<Record*> ordered;
			ordered.reserve(records_.size());
			for (auto& record : records_) {
				ordered.push_back(record.get());
			}
			std::stable_sort(ordered.begin(), ordered.end(), [](const Record* lhs, const Record* rhs) {
				return lhs->z < rhs->z;
			});
			for (Record* record : ordered) {
				RenderRecord(*record);
			}
			if (orderDirty_.exchange(false)) {
				ComPtr<IDCompositionVisual> previous;
				if (gpu_.topmostPlatformVisual) {
					previous = gpu_.topmostPlatformVisual;
				}
				for (Record* record : ordered) {
					if (!record->visual) {
						continue;
					}
					if (!record->visible.load(std::memory_order_acquire)) {
						// 隐藏层：从合成树 detach（RemoveVisual），不再参与合成。
						gpu_.rootVisual->RemoveVisual(record->visual.Get());
						continue;
					}
					const HRESULT addHr = gpu_.rootVisual->AddVisual(record->visual.Get(), TRUE, previous.Get());
					LayerTrace("layer: id={} AddVisual hr=0x{:08X} z={} visible={}\n",
						record->id, static_cast<unsigned>(addHr), record->z.load(), record->visible.load());
					previous = record->visual;
					// 第一帧 visual 是在 RenderRecord 之后才挂上树的：挂上后强制再画一次，
					// 让 flip swapchain 的最新内容在 visual 已连接时 Present。
					record->dirty = true;
				}
			}
			if (gpu_.dcompDevice) {
				const HRESULT commitHr = gpu_.dcompDevice->Commit();
				static int commitTraceCount = 0;
				if (commitTraceCount < 6) {
					++commitTraceCount;
					LayerTrace("layer: Commit hr=0x{:08X}\n", static_cast<unsigned>(commitHr));
				}
			}
		}

		void DestroyAll() {
			// R31 §5：从 z 最高的层开始拆，最后才是窗口 Layer 0（platform 负责）。
			std::vector<Record*> ordered;
			for (auto& record : records_) {
				ordered.push_back(record.get());
			}
			std::stable_sort(ordered.begin(), ordered.end(), [](const Record* lhs, const Record* rhs) {
				return lhs->z > rhs->z;
			});
			for (Record* record : ordered) {
				record->visible = false;
				for (auto& entry : record->entries) {
					if (entry.component) {
						entry.component->SetOwnerHidden(true);
					}
				}
				record->entries.clear();
				// 注意：此时窗口可能已经进入 WM_DESTROY（DComp target 失效），
				// 不能再调 AddVisual/Commit——只释放本层的 COM 引用。R31 要求的
				// "detach visual → release swapchain" 顺序由 Reset 顺序体现。
				LayerTrace("layer detach id={}\n", record->id);
				fusion::platform::detail::Trace("layer detach id={}\n", record->id);
				record->visual.Reset();
				record->target.Reset();
				record->context.Reset();
				record->swapchain.Reset();
				LayerTrace("swapchain release id={}\n", record->id);
				fusion::platform::detail::Trace("swapchain release id={}\n", record->id);
			}
			records_.clear();
		}

		[[nodiscard]] size_t Count() const {
			return records_.size();
		}

		[[nodiscard]] double SumDrawMs() const {
			return sumDrawMs_;
		}

		[[nodiscard]] double SumPresentMs() const {
			return sumPresentMs_;
		}

		[[nodiscard]] double LastDrawMs(int id) const {
			if (const Record* record = Find(id)) {
				return record->drawMs;
			}
			return 0.0;
		}

		[[nodiscard]] std::vector<LayerStats> Stats() const {
			std::vector<LayerStats> result;
			for (const auto& record : records_) {
				result.push_back(LayerStats{ record->id, record->visible, record->z, record->drawMs, record->presentMs });
			}
			return result;
		}

		// R36：运行期创建的"只装控件"的层（ScrollBar Lane）。与 Canvas 层共用同一套
		// swapchain/DComp visual/记账，但几何由调用方按宿主 bounds 直接给（不再是
		// canvas 的 0,0 原点），因此记 customOrigin，Sync 不再把它按 (0,0) 归位。
		void SetBounds(int id, D2D1_POINT_2F origin, float width, float height) {
			Record* record = Find(id);
			if (!record) {
				return;
			}
			const float resolvedWidth = (std::max)(1.0f, width);
			const float resolvedHeight = (std::max)(1.0f, height);
			const bool originChanged = !record->customOrigin
				|| std::fabs(record->origin.x - origin.x) > 0.01f
				|| std::fabs(record->origin.y - origin.y) > 0.01f;
			const bool sizeChanged = std::fabs(record->width - resolvedWidth) > 0.01f
				|| std::fabs(record->height - resolvedHeight) > 0.01f;
			if (!originChanged && !sizeChanged) {
				return;   // 每帧调用：没变就什么都不做（不抖几何 epoch / 不抖脏位）
			}
			record->customOrigin = true;
			record->origin = origin;
			record->originInit = true;
			record->width = resolvedWidth;
			record->height = resolvedHeight;
			if (sizeChanged) {
				// flip swapchain 的尺寸不可改：丢掉资源，下一帧按新尺寸重建。
				record->target.Reset();
				record->context.Reset();
				record->swapchain.Reset();
				record->visual.Reset();
				record->renderedOnce = false;
				orderDirty_ = true;
			}
			record->dirty = true;
			LayerTrace("layer: id={} bounds=({:.1f},{:.1f}) {}x{}\n", id, origin.x, origin.y,
				resolvedWidth, resolvedHeight);
		}

		// R36：运行期释放一条层（ScrollBar Lane 销毁）。日志顺序与 DestroyAll 一致：
		// 先 "layer release"，再 "swapchain release"（R9 销毁顺序）。
		void Release(int id) {
			for (auto it = records_.begin(); it != records_.end(); ++it) {
				if ((*it)->id != id) {
					continue;
				}
				(*it)->visible = false;
				for (auto& entry : (*it)->entries) {
					if (entry.component) {
						entry.component->SetOwnerHidden(true);
					}
				}
				(*it)->entries.clear();
				(*it)->customOrigin = false;
				LayerTrace("layer release id={}\n", id);
				fusion::platform::detail::Trace("layer release id={}\n", id);
				(*it)->visual.Reset();
				(*it)->target.Reset();
				(*it)->context.Reset();
				(*it)->swapchain.Reset();
				LayerTrace("swapchain release id={}\n", id);
				fusion::platform::detail::Trace("swapchain release id={}\n", id);
				records_.erase(it);
				orderDirty_ = true;
				return;
			}
		}

	private:
		struct Entry {
			fusion::ui::UIComponent* component = nullptr;
			D2D1_RECT_F local{};
			// 诊断：上一次看到的 Button 文本，变化时打一条（FUSION_WINDOW_TRACE_LOG）。
			std::wstring lastText;
		};

		struct Record {
			int id = 0;
			float width = 320.0f;
			float height = 200.0f;
			std::atomic<int> z{ 1 };
			std::atomic<bool> visible{ true };
			std::atomic<bool> dirty{ true };
			bool renderedOnce = false;
			bool originInit = false;
			// R36：运行期层的原点由 SetBounds 给（ScrollBar Lane 的宿主位置），
			// Sync 不要按 canvas 的 (0,0) 归位。
			bool customOrigin = false;
			bool componentDirty = true;
			D2D1_POINT_2F origin{};
			CanvasComponent* canvas = nullptr;
			std::vector<Entry> entries;
			ComPtr<IDXGISwapChain1> swapchain;
			ComPtr<IDCompositionVisual> visual;
			ComPtr<ID2D1DeviceContext> context;
			ComPtr<ID2D1Bitmap1> target;
			double drawMs = 0.0;
			double presentMs = 0.0;
		};

		struct Gpu {
			ID3D11Device* d3dDevice = nullptr;
			IDCompositionDevice* dcompDevice = nullptr;
			IDCompositionVisual* rootVisual = nullptr;
			// 平台已经挂进 root 的最上层 visual（swapchain visual 或 composition 层）。
			// 层的 visual 以它为参照 AddVisual(TRUE, ...)，保证在平台内容之上。
			IDCompositionVisual* topmostPlatformVisual = nullptr;
			ID2D1Factory1* d2dFactory = nullptr;
			ID2D1Device* d2dDevice = nullptr;
			float dpiScale = 1.0f;
		};

		Record* Find(int id) {
			for (auto& record : records_) {
				if (record->id == id) {
					return record.get();
				}
			}
			return nullptr;
		}

		const Record* Find(int id) const {
			for (const auto& record : records_) {
				if (record->id == id) {
					return record.get();
				}
			}
			return nullptr;
		}

		void RefreshGpu() {
			auto& state = fusion::platform::detail::State();
			gpu_.d3dDevice = state.d3dDevice.Get();
			gpu_.dcompDevice = state.dcompDevice.Get();
			gpu_.rootVisual = state.rootVisual.Get();
			gpu_.d2dFactory = state.d2dFactory.Get();
			gpu_.d2dDevice = state.d2dDevice.Get();
			gpu_.dpiScale = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
			IDCompositionVisual* topmost = state.swapChainVisual.Get();
			for (const auto& layer : state.layers) {
				if (layer.surface && layer.visual) {
					topmost = layer.visual.Get();
				}
			}
			gpu_.topmostPlatformVisual = topmost;
		}

		bool EnsureResources(Record& record) {
			if (!record.swapchain) {
				ComPtr<IDXGIDevice> dxgiDevice;
				if (FAILED(gpu_.d3dDevice->QueryInterface(IID_PPV_ARGS(&dxgiDevice)))) {
					return false;
				}
				ComPtr<IDXGIAdapter> adapter;
				if (FAILED(dxgiDevice->GetAdapter(&adapter))) {
					return false;
				}
				ComPtr<IDXGIFactory2> factory;
				if (FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
					return false;
				}
				DXGI_SWAP_CHAIN_DESC1 desc{};
				desc.Width = static_cast<UINT>(std::lround(record.width * gpu_.dpiScale));
				desc.Height = static_cast<UINT>(std::lround(record.height * gpu_.dpiScale));
				desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
				desc.SampleDesc.Count = 1;
				desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
				desc.BufferCount = 2;
				desc.Scaling = DXGI_SCALING_STRETCH;
				desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
				desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
				desc.Width = (std::max)(desc.Width, 1u);
				desc.Height = (std::max)(desc.Height, 1u);
				if (FAILED(factory->CreateSwapChainForComposition(gpu_.d3dDevice, &desc, nullptr, &record.swapchain))) {
					LayerTrace("layer: id={} CreateSwapChainForComposition FAILED\n", record.id);
					return false;
				}
				if (FAILED(gpu_.dcompDevice->CreateVisual(&record.visual))) {
					return false;
				}
				const HRESULT contentHr = record.visual->SetContent(record.swapchain.Get());
				record.visual->SetOffsetX(record.origin.x); record.visual->SetOffsetY(record.origin.y);
				LayerTrace("layer: id={} swapchain create {}x{} SetContent hr=0x{:08X} offset=({:.1f},{:.1f})\n",
					record.id, desc.Width, desc.Height, static_cast<unsigned>(contentHr), record.origin.x, record.origin.y);
			}
			if (!record.context) {
				if (FAILED(gpu_.d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &record.context))) {
					return false;
				}
				record.context->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
			}
			// visual 的偏移是 DIP：canvas 的 bounds 本来就是 DIP。
			if (record.visual) {
				record.visual->SetOffsetX(record.origin.x); record.visual->SetOffsetY(record.origin.y);
			}
			return record.context != nullptr;
		}

		void RenderRecord(Record& record) {
			if (!record.visible) {
				if (record.visual) {
					
				}
				record.dirty = false;
				return;
			}
			if (!EnsureResources(record)) {
				return;
			}
			bool anyComponentDirty = !record.renderedOnce;
			for (const auto& entry : record.entries) {
				if (entry.component && (entry.component->NeedsRedraw() || entry.component->WantsFrameTick())) {
					anyComponentDirty = true;
					break;
				}
			}
			if (!record.dirty && !anyComponentDirty && record.renderedOnce) {
				return;
			}
			

			ComPtr<IDXGISurface> surface;
			if (FAILED(record.swapchain->GetBuffer(0, IID_PPV_ARGS(&surface)))) {
				return;
			}
			const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
				D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
				D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
			record.target.Reset();
			if (FAILED(record.context->CreateBitmapFromDxgiSurface(surface.Get(), &props, &record.target)) || !record.target) {
				return;
			}
			record.context->SetTarget(record.target.Get());
			record.context->SetDpi(96.0f * gpu_.dpiScale, 96.0f * gpu_.dpiScale);
			record.context->SetTransform(D2D1::Matrix3x2F::Identity());

			const double drawStart = fusion::platform::detail::ThreadCpuMs();
			record.context->BeginDraw();
			record.context->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
			if (record.canvas) {
				record.canvas->RenderLayerContent(record.context.Get());
			}
			// 层内控件：bounds 是窗口坐标，层上下文先平移 -origin 变回层内坐标。
			record.context->SetTransform(D2D1::Matrix3x2F::Translation(-record.origin.x, -record.origin.y));
			std::vector<fusion::ui::UIComponent*> orderedComponents;
			for (const auto& entry : record.entries) {
				if (entry.component && entry.component->Visible()) {
					orderedComponents.push_back(entry.component);
				}
			}
			std::stable_sort(orderedComponents.begin(), orderedComponents.end(), [](const fusion::ui::UIComponent* lhs, const fusion::ui::UIComponent* rhs) {
				return lhs->ZIndex() < rhs->ZIndex();
			});
			for (fusion::ui::UIComponent* component : orderedComponents) {
				component->RenderCached(record.context.Get());
				if (auto* button = dynamic_cast<fusion::ui::detail::Button*>(component)) {
					for (auto& entry : record.entries) {
						if (entry.component != component) {
							continue;
						}
						const std::wstring text = button->text;
						if (text != entry.lastText) {
							entry.lastText = text;
							fusion::platform::detail::Trace(
								"layer: id={} button={} text={} reason={}\n",
								record.id, component->DebugId(),
								std::string(text.begin(), text.end()),
								static_cast<int>(component->LastRebuildReason()));
						}
						break;
					}
				}
			}
			const HRESULT hr = record.context->EndDraw();
			record.drawMs = fusion::platform::detail::ThreadCpuMs() - drawStart;
			static int endDrawTraceCount = 0;
			if (endDrawTraceCount < 6) {
				++endDrawTraceCount;
				LayerTrace("layer: id={} target={} BeginDraw ok EndDraw hr=0x{:08X}\n",
					record.id, record.target ? "bitmap" : "null", static_cast<unsigned>(hr));
			}
			record.context->SetTarget(nullptr);
			record.target.Reset();
			if (hr == D2DERR_RECREATE_TARGET) {
				record.context.Reset();
				record.swapchain.Reset();
				record.visual.Reset();
				record.dirty = true;
				return;
			}

			const double presentStart = fusion::platform::detail::ThreadCpuMs();
			const HRESULT presentResult = record.swapchain->Present(0, 0);
			record.presentMs = fusion::platform::detail::ThreadCpuMs() - presentStart;
			if (FAILED(presentResult)) {
				LayerTrace("layer: id={} Present hr=0x{:08X}\n", record.id, static_cast<unsigned>(presentResult));
			}
			record.dirty = false;
			record.renderedOnce = true;
			sumDrawMs_ = 0.0;
			sumPresentMs_ = 0.0;
			for (const auto& other : records_) {
				sumDrawMs_ += other->drawMs;
				sumPresentMs_ += other->presentMs;
			}
			LayerTrace("layer: id={} mode={} draw={:.3f}ms present={:.3f}ms\n",
				record.id, record.canvas ? "swapchain" : "controls-only", record.drawMs, record.presentMs);
		}

		std::vector<std::unique_ptr<Record>> records_;
		Gpu gpu_{};
		int nextId_ = 1;
		std::atomic<bool> orderDirty_{ true };
		double sumDrawMs_ = 0.0;
		double sumPresentMs_ = 0.0;
	};

} // namespace ui::detail

#endif  // FUSION_UI_CORE_CANVAS_LAYER_HPP
