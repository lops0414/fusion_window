#ifndef FUSION_UI_GFX_CANVAS_HPP
#define FUSION_UI_GFX_CANVAS_HPP

// ui::Canvas —— 与 Web CanvasRenderingContext2D 1:1 对齐的 2D 画布控件（R48）。
//
// 用户视角（docs/CANVAS.md）：
//   auto& canvas = form.Add<ui::Canvas>({ .width = 320, .height = 200 });
//   canvas.ctx.fillStyle = ui::css::hex(0x2D6CDF);
//   canvas.ctx.fillRect(0, 0, 320, 120);
//
// 规则：
//   · ctx 的样式/变换是**属性**或动作（R29）：没有 setFillStyle 这类存取器；
//   · 绘制命令可来自任意线程（R27）：命令进无锁 MPSC 环，渲染线程一次性回放；
//     样式属性用 std::atomic（≤8 字节）或 seqlock 双槽（>8 字节 / 非平凡）。
//   · Composited 模式把命令录进宿主层的静态命令列表；Swapchain 模式是独立 Layer
//     （见 ui/core/canvas_layer.hpp）。
//   · 合成模式（globalCompositeOperation）对每条绘制独立生效：先画进临时表面，
//     再按模式 DrawImage 合成。
//
// 线程契约：
//   | 操作                     | 允许线程 | 同步机制                    | 最坏阻塞 |
//   | ctx 绘制方法             | 任意     | 无锁 MPSC 环（容量满自旋）   | 环满等待 |
//   | 样式/变换属性写          | 任意     | 原子 store / seqlock 发布    | 一次赋值 |
//   | getTransform/save/restore| 调用线程 | 线程本地状态（绘制序列单线程）| 0 |
//   | Canvas::Add（结构变更）  | Run 前   | 单线程场景容器              | 一次 push |

#include "fusion/ui/api/widgets.hpp"
#include "fusion/ui/core/layer.hpp"

#include <d2d1_1.h>
#include <dwrite.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cwctype>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ui {

	enum class CanvasMode {
		Composited,
		Swapchain,
	};

	// CSS 风格颜色。
	namespace css {
		inline D2D1_COLOR_F hex(uint32_t rgb, float alpha = 1.0f) {
			return D2D1::ColorF(
				static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
				static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
				static_cast<float>(rgb & 0xFF) / 255.0f,
				alpha);
		}

		inline D2D1_COLOR_F rgba(int r, int g, int b, float alpha = 1.0f) {
			return D2D1::ColorF(
				static_cast<float>(r) / 255.0f,
				static_cast<float>(g) / 255.0f,
				static_cast<float>(b) / 255.0f,
				alpha);
		}
	} // namespace css

	struct TextMetrics {
		float width = 0.0f;
		float actualBoundingBoxAscent = 0.0f;
		float actualBoundingBoxDescent = 0.0f;
		float fontBoundingBoxAscent = 0.0f;
		float fontBoundingBoxDescent = 0.0f;
	};

	// transform 的返回值（DOMMatrix 的等价物）。
	struct Matrix3x2 {
		float a = 1.0f;
		float b = 0.0f;
		float c = 0.0f;
		float d = 1.0f;
		float e = 0.0f;
		float f = 0.0f;
	};

	// 轻量 RGBA8 图像（drawImage 用）。像素按 BGRA 预乘存储，便于直接建 D2D 位图。
	struct CanvasImage {
		uint32_t width = 0;
		uint32_t height = 0;
		std::vector<uint8_t> pixels;
		// 渲染线程惰性创建的 D2D 位图（同一张图跨帧复用）。
		mutable Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
	};

	// ------------------------------------------------------------------
	// 无锁属性：≤8 字节 POD 用 atomic，其余 seqlock + 双槽（R27）。
	// ------------------------------------------------------------------
	namespace detail {

		template <typename T, bool Small>
		class CanvasSlot;

		template <typename T>
		class CanvasSlot<T, true> {
		public:
			T Read() const {
				return value_.load(std::memory_order_acquire);
			}

			void Write(const T& value) {
				value_.store(value, std::memory_order_release);
			}

		private:
			std::atomic<T> value_{};
		};

		template <typename T>
		class CanvasSlot<T, false> {
		public:
			T Read() const {
				for (;;) {
					const uint64_t s1 = seq_.load(std::memory_order_acquire);
					if ((s1 & 1u) != 0) {
						std::this_thread::yield();
						continue;
					}
					T copy = slots_[(s1 / 2) & 1u];
					const uint64_t s2 = seq_.load(std::memory_order_acquire);
					if (s1 == s2) {
						return copy;
					}
				}
			}

			void Write(const T& value) {
				const uint64_t s = seq_.load(std::memory_order_relaxed);
				seq_.store(s + 1, std::memory_order_relaxed);
				slots_[((s / 2) + 1) & 1u] = value;
				seq_.store(s + 2, std::memory_order_release);
			}

		private:
			T slots_[2]{};
			std::atomic<uint64_t> seq_{ 0 };
		};

	} // namespace detail

	template <typename T>
	class CanvasValue {
	public:
		static constexpr bool kSmall = std::is_trivially_copyable_v<T> && sizeof(T) <= 8;

		explicit CanvasValue(T initial, std::function<void()> onChanged = {})
			: onChanged_(std::move(onChanged)) {
			slot_.Write(initial);
		}

		CanvasValue(std::function<T()> getter, std::function<void(const T&)> setter)
			: getter_(std::move(getter)), setter_(std::move(setter)) {
		}

		CanvasValue(const CanvasValue&) = delete;
		CanvasValue& operator=(const CanvasValue&) = delete;

		operator T() const {
			return Read();
		}

		CanvasValue& operator=(const T& value) {
			Assign(value);
			return *this;
		}

		bool operator==(const T& value) const {
			return Read() == value;
		}

		bool operator!=(const T& value) const {
			return !(*this == value);
		}

		void SetOnChanged(std::function<void()> onChanged) {
			onChanged_ = std::move(onChanged);
		}

		void Touch() {
			Notify();
		}

	private:
		T Read() const {
			return getter_ ? getter_() : slot_.Read();
		}

		void Assign(const T& value) {
			if (setter_) {
				setter_(value);
			}
			else {
				slot_.Write(value);
			}
			Notify();
		}

		void Notify() {
			if (onChanged_) {
				onChanged_();
			}
		}

		detail::CanvasSlot<T, kSmall> slot_{};
		std::function<T()> getter_;
		std::function<void(const T&)> setter_;
		std::function<void()> onChanged_;
	};

	// ------------------------------------------------------------------
	// 绘制命令
	// ------------------------------------------------------------------
	enum class CanvasOp : uint8_t {
		Reset,
		BeginPath,
		MoveTo,
		LineTo,
		BezierTo,
		QuadraticTo,
		Arc,
		ArcTo,
		Rect,
		RoundRect,
		ClosePath,
		Fill,
		Stroke,
		FillRect,
		StrokeRect,
		ClearRect,
		FillText,
		StrokeText,
		DrawImage,
		Save,
		Restore,
		Translate,
		Scale,
		Rotate,
		Transform,
		SetTransform,
		Clip,
	};

	struct CanvasPathVerb {
		enum class Kind : uint8_t { MoveTo, LineTo, Bezier, Quadratic, Arc, ArcTo, Rect, RoundRect, Close };
		Kind kind = Kind::MoveTo;
		float x = 0.0f;
		float y = 0.0f;
		float x2 = 0.0f;
		float y2 = 0.0f;
		float x3 = 0.0f;
		float y3 = 0.0f;
		float radius = 0.0f;
		float radiusY = 0.0f;
		float startAngle = 0.0f;
		float endAngle = 0.0f;
		bool counterClockwise = false;
	};

	struct CanvasStyleSnapshot {
		D2D1_COLOR_F fillStyle{ 0.0f, 0.0f, 0.0f, 1.0f };
		D2D1_COLOR_F strokeStyle{ 0.0f, 0.0f, 0.0f, 1.0f };
		float lineWidth = 1.0f;
		float globalAlpha = 1.0f;
		float miterLimit = 10.0f;
		float lineDashOffset = 0.0f;
		std::wstring font = L"10px Segoe UI";
		std::wstring textAlign = L"start";
		std::wstring textBaseline = L"alphabetic";
		std::wstring lineCap = L"butt";
		std::wstring lineJoin = L"miter";
		std::wstring composite = L"source-over";
	};

	struct CanvasCommand {
		CanvasOp op = CanvasOp::BeginPath;
		float a = 0.0f;
		float b = 0.0f;
		float c = 0.0f;
		float d = 0.0f;
		float e = 0.0f;
		float f = 0.0f;
		float g = 0.0f;
		float h = 0.0f;
		bool flag = false;
		uint8_t rule = 0;
		std::wstring text;
		std::vector<CanvasPathVerb> path;
		std::vector<float> dash;
		CanvasStyleSnapshot style;
		const CanvasImage* image = nullptr;
	};

	namespace detail {

		// 无锁 MPSC 命令环（Vyukov 有界队列）。
		class CanvasCommandRing {
		public:
			static constexpr size_t kCapacity = 8192;
			static constexpr size_t kMask = kCapacity - 1;

			CanvasCommandRing() {
				for (size_t index = 0; index < kCapacity; ++index) {
					slots_[index].seq.store(index, std::memory_order_relaxed);
				}
			}

			void Push(CanvasCommand&& command) {
				const uint64_t pos = enqueue_.fetch_add(1, std::memory_order_relaxed);
				Slot& slot = slots_[pos & kMask];
				while (slot.seq.load(std::memory_order_acquire) != pos) {
					std::this_thread::yield();
				}
				slot.command = std::move(command);
				slot.seq.store(pos + 1, std::memory_order_release);
			}

			bool Drain(std::vector<CanvasCommand>& out) {
				bool any = false;
				uint64_t head = dequeue_.load(std::memory_order_relaxed);
				const uint64_t tail = enqueue_.load(std::memory_order_acquire);
				for (; head < tail; ++head) {
					Slot& slot = slots_[head & kMask];
					if (slot.seq.load(std::memory_order_acquire) != head + 1) {
						break;
					}
					out.push_back(std::move(slot.command));
					slot.command = CanvasCommand{};
					slot.seq.store(head + kCapacity, std::memory_order_release);
					any = true;
				}
				dequeue_.store(head, std::memory_order_relaxed);
				return any;
			}

			[[nodiscard]] bool Empty() const {
				return dequeue_.load(std::memory_order_acquire) == enqueue_.load(std::memory_order_acquire);
			}

		private:
			struct Slot {
				std::atomic<uint64_t> seq{ 0 };
				CanvasCommand command{};
			};

			std::vector<Slot> slots_{ std::vector<Slot>(kCapacity) };
			std::atomic<uint64_t> enqueue_{ 0 };
			std::atomic<uint64_t> dequeue_{ 0 };
		};

	} // namespace detail

	// ------------------------------------------------------------------
	// CanvasRenderingContext2D
	// ------------------------------------------------------------------
	class CanvasRenderingContext2D {
	public:
		CanvasRenderingContext2D();

		fusion::ui::UIComponent* canvas = nullptr;

		// ---- 样式属性（R29：属性，不是 setter）----
		CanvasValue<D2D1_COLOR_F> fillStyle{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f) };
		CanvasValue<D2D1_COLOR_F> strokeStyle{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f) };
		CanvasValue<float> lineWidth{ 1.0f };
		CanvasValue<float> globalAlpha{ 1.0f };
		CanvasValue<std::wstring> font{ std::wstring(L"10px Segoe UI") };
		CanvasValue<std::wstring> textAlign{ std::wstring(L"start") };
		CanvasValue<std::wstring> textBaseline{ std::wstring(L"alphabetic") };
		CanvasValue<std::wstring> lineCap{ std::wstring(L"butt") };
		CanvasValue<std::wstring> lineJoin{ std::wstring(L"miter") };
		CanvasValue<float> miterLimit{ 10.0f };
		CanvasValue<float> lineDashOffset{ 0.0f };
		CanvasValue<std::wstring> globalCompositeOperation{ std::wstring(L"source-over") };
		CanvasValue<std::vector<float>> lineDash{ std::vector<float>{} };

		// ---- 状态/变换 ----
		void save();
		void restore();
		Matrix3x2 getTransform() const;
		void translate(float x, float y);
		void scale(float x, float y);
		void rotate(float radians);
		void transform(float a, float b, float c, float d, float e, float f);
		void setTransform(float a, float b, float c, float d, float e, float f);
		void setTransform(const Matrix3x2& matrix);
		void resetTransform();

		// ---- 路径 ----
		void beginPath();
		void moveTo(float x, float y);
		void lineTo(float x, float y);
		void bezierCurveTo(float cp1x, float cp1y, float cp2x, float cp2y, float x, float y);
		void quadraticCurveTo(float cpx, float cpy, float x, float y);
		void arc(float x, float y, float radius, float startAngle, float endAngle, bool counterClockwise = false);
		void arcTo(float x1, float y1, float x2, float y2, float radius);
		void rect(float x, float y, float width, float height);
		void roundRect(float x, float y, float width, float height, float radius);
		void roundRect(float x, float y, float width, float height, float radiusX, float radiusY);
		void closePath();

		// ---- 绘制 ----
		void fill(const wchar_t* fillRule = L"nonzero");
		void stroke();
		void fillRect(float x, float y, float width, float height);
		void strokeRect(float x, float y, float width, float height);
		void clearRect(float x, float y, float width, float height);
		void fillText(const std::wstring& text, float x, float y);
		void strokeText(const std::wstring& text, float x, float y);
		TextMetrics measureText(const std::wstring& text) const;
		void drawImage(const CanvasImage& image, float dx, float dy);
		void drawImage(const CanvasImage& image, float dx, float dy, float dWidth, float dHeight);
		void drawImage(const CanvasImage& image, float sx, float sy, float sWidth, float sHeight,
			float dx, float dy, float dWidth, float dHeight);

		// ---- 裁剪 / 命中 ----
		void clip(const wchar_t* fillRule = L"nonzero");
		bool isPointInPath(float x, float y, const wchar_t* fillRule = L"nonzero") const;

		// ---- 线型 ----
		void setLineDash(const std::vector<float>& segments);
		std::vector<float> getLineDash() const;

		// 清空状态/路径/命令（保留模式画布的"重新开始"）。
		void reset();

		// 内部。
		void SetContentChangedCallback(std::function<void()> callback);
		bool DrainCommands(std::vector<CanvasCommand>& out);
		[[nodiscard]] bool HasPendingCommands() const {
			return !ring_.Empty();
		}
		void SetDwriteFactory(IDWriteFactory* factory);
		IDWriteFactory* DwriteFactory() const;
		const std::vector<CanvasPathVerb>& CurrentPath() const {
			return path_;
		}

	private:
		struct State {
			CanvasStyleSnapshot style;
			Matrix3x2 matrix;
		};

		void Push(CanvasCommand command);
		CanvasStyleSnapshot Snapshot() const;
		void MarkContentChanged();

		mutable detail::CanvasCommandRing ring_;
		std::function<void()> onContentChanged_;
		IDWriteFactory* dwriteFactory_ = nullptr;

		// 写方线程本地：路径/状态/当前矩阵（绘制序列必须单线程，见文件头契约）。
		std::vector<CanvasPathVerb> path_;
		std::vector<State> stateStack_;
		Matrix3x2 transform_;
	};

	namespace detail {

		class CanvasComponent final : public fusion::ui::UIComponent {
		public:
			CanvasComponent(float width, float height, CanvasMode mode, IDWriteFactory* dwriteFactory);
			~CanvasComponent() override = default;

			void SetOrigin(float x, float y) {
				originX_ = x;
				originY_ = y;
			}

			void Render(ID2D1DeviceContext* context) override;
			bool SupportsCachedRendering() const override {
				// 有非 source-over 合成的画布必须每帧在真目标上直绘：命令列表里
				// 再嵌套命令列表目标在 D2D 中是 WRONG_STATE（实测 0x88990001）。
				return !NeedsOffscreen();
			}

			void RenderLayerContent(ID2D1DeviceContext* context);

			void Invalidate() {
				if (mode == CanvasMode::Swapchain) {
					if (onInvalidated_) {
						onInvalidated_();
					}
					return;
				}
				MarkContentChanged();
				if (onInvalidated_) {
					onInvalidated_();
				}
			}

			void SetInvalidationCallback(std::function<void()> callback) {
				onInvalidated_ = std::move(callback);
			}

			CanvasRenderingContext2D ctx;
			CanvasMode mode = CanvasMode::Composited;

			[[nodiscard]] float Width() const {
				return width_;
			}

			[[nodiscard]] float Height() const {
				return height_;
			}

			// R62 单语义：画布逻辑尺寸 == 布局矩形（不再有独立的"画布像素宽高"属性）。
			// 绘制前同步一次；尺寸真变了才让缓存失效——静止帧尺寸不变，R48 零重绘不受影响。
			void SyncSizeToBounds() {
				const D2D1_RECT_F rect = Bounds();
				const float width = rect.right - rect.left;
				const float height = rect.bottom - rect.top;
				// 布局还没接管 bounds（全 0）：保持构造时的初始尺寸。
				if (width <= 0.0f || height <= 0.0f) {
					return;
				}
				if (std::fabs(width - width_) <= 0.01f && std::fabs(height - height_) <= 0.01f) {
					return;
				}
				width_ = width;
				height_ = height;
				MarkContentChanged();
			}

			// 层内内容在窗口坐标里的原点（bounds + Canvas::Options 的 origin）。
			[[nodiscard]] D2D1_POINT_2F LayerOrigin() const {
				return D2D1::Point2F(Bounds().left + originX_, Bounds().top + originY_);
			}

			[[nodiscard]] bool HasCommands() const {
				return !commands_.empty() || ctx.HasPendingCommands();
			}

			bool DrainPendingCommands() {
				std::vector<CanvasCommand> pending;
				const bool any = ctx.DrainCommands(pending);
				for (auto& command : pending) {
					if (command.op == CanvasOp::Reset) {
						commands_.clear();
						continue;
					}
					commands_.push_back(std::move(command));
				}
				return any;
			}

		private:
			Microsoft::WRL::ComPtr<IDWriteTextFormat> TextFormatFor(const std::wstring& font);
			Microsoft::WRL::ComPtr<ID2D1PathGeometry> BuildPathGeometry(ID2D1Factory1* factory, const std::vector<CanvasPathVerb>& verbs, bool evenOdd);
			Microsoft::WRL::ComPtr<ID2D1StrokeStyle> StrokeStyleFor(ID2D1Factory1* factory, const CanvasStyleSnapshot& style, const std::vector<float>& dash);
			void RenderCommands(ID2D1DeviceContext* context, D2D1_POINT_2F origin);
			bool EnsureScratch(ID2D1DeviceContext* context);
			bool EnsureOffscreen(ID2D1DeviceContext* context);
			[[nodiscard]] bool NeedsOffscreen() const;
			void DrawImageCommand(ID2D1DeviceContext* context, const CanvasCommand& command);

			float width_ = 320.0f;
			float height_ = 200.0f;
			float originX_ = 0.0f;
			float originY_ = 0.0f;
			std::function<void()> onInvalidated_;
			std::vector<CanvasCommand> commands_;
			std::unordered_map<std::wstring, Microsoft::WRL::ComPtr<IDWriteTextFormat>> textFormats_;
			Microsoft::WRL::ComPtr<ID2D1Bitmap1> scratch_;
			Microsoft::WRL::ComPtr<ID2D1CommandList> compositeList_;
			Microsoft::WRL::ComPtr<ID2D1Bitmap1> compositeBitmap_;
			Microsoft::WRL::ComPtr<ID2D1DeviceContext> offscreenContext_;
			Microsoft::WRL::ComPtr<ID2D1Bitmap1> offscreenTarget_;
			D2D1_SIZE_U offscreenSize_{};
		};

	} // namespace detail

	inline Layer& RequireCanvasLayer(Layer* layer) {
		aver::verify(layer != nullptr,
			"Canvas 构造失败：WidgetContext 没有提供 LayerHost（App 必须在 CreateWidgetFactories 前初始化 Layer 基础设施）");
		return *layer;
	}

	// ------------------------------------------------------------------
	// Canvas facade
	// ------------------------------------------------------------------
	class Canvas final : public WidgetFacade {
	private:
		std::unique_ptr<detail::CanvasComponent> widget_;
		// 不再有自己的 component_（那会遮蔽基类同名成员，导致 WidgetFacade::Component() 永远
		// 返回 nullptr，布局/渲染都拿不到这个控件）。只留一个：基类的那份。
		[[nodiscard]] detail::CanvasComponent* CanvasRaw() const {
			return component_ != nullptr ? static_cast<detail::CanvasComponent*>(component_) : nullptr;
		}
		detail::WidgetContext context_;
		// App 没有提供 Layer 基础设施时的兜底 Layer 0 句柄（Composited 模式只用
		// z/visible 两个属性；Canvas::Add 会在断言里拒绝）。
		Layer fallbackLayer_;
		Layer* layerPtr_ = nullptr;
		std::function<void()> requestRedraw_;

		// 初始逻辑尺寸：显式数字用它；Unset / Auto / Inherit 的 value 都是 0，
		// 一律退回默认值——避免首帧前把缓冲建成 1×1（R62 缺口）。
		// 布局一跑，CanvasComponent 会按 Bounds 把逻辑尺寸改过来。
		static float InitialExtent(const Size& spec, float fallback) {
			return spec.IsFixed() ? (std::max)(1.0f, spec.value) : fallback;
		}

	public:
		struct Options {
			Size width = 320.0f;
			Size height = 200.0f;
			CanvasMode mode = CanvasMode::Composited;
			// 画布内容在宿主/层坐标里的额外偏移（布局不接管 bounds 时用）。
			float originX = 0.0f;
			float originY = 0.0f;
		};

		Canvas(const detail::WidgetContext& context, Options options);

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			component_ = widget_.get();
			return std::move(widget_);
		}

		void MarkContentChanged();
		void MarkDirty();

		// R31：Swapchain 模式的 Canvas 本身是一层，层上可以继续 Add 控件。
		template <typename T>
		T& Add(typename T::Options options = {}) {
			static_assert(std::is_base_of_v<WidgetFacade, T>,
				"Canvas::Add<T> 的 T 必须是 ui::WidgetFacade 的派生类（ui::Button/TextBlock/...）");
			aver::verify(CanvasRaw() != nullptr && CanvasRaw()->mode == CanvasMode::Swapchain,
				"Canvas::Add 失败：只有 Swapchain 模式的 Canvas 才是独立 Layer；Composited 画布与宿主同层，"
				"请直接用父容器的 Add<T>");
			return layer.Add<T>(std::move(options));
		}

		CanvasRenderingContext2D& ctx;
		CanvasValue<CanvasMode> mode;
		Layer& layer;

		// 画布像素尺寸**不单独设属性**（R62 单语义）：它就是布局矩形。
		// `width` / `height` 只有基类 WidgetFacade 的 Property<Size> 一份——
		// 写 `.width = 300` 或 `= ui::Size::Auto` 改的是布局，缓冲下一帧跟着变。
		// 这里只提供只读口，给验收与 DPI 换算用（逻辑像素，非物理像素）。
		[[nodiscard]] float PixelWidth() const {
			return CanvasRaw() ? CanvasRaw()->Width() : 0.0f;
		}

		[[nodiscard]] float PixelHeight() const {
			return CanvasRaw() ? CanvasRaw()->Height() : 0.0f;
		}

		void OnHostDestroyed() override {
			component_ = nullptr;
		}

	private:
		void RequestCanvasRedraw();
	};

	// ------------------------------------------------------------------
	// 实现
	// ------------------------------------------------------------------
	inline CanvasRenderingContext2D::CanvasRenderingContext2D() {
		fillStyle.SetOnChanged([this] { MarkContentChanged(); });
		strokeStyle.SetOnChanged([this] { MarkContentChanged(); });
		lineWidth.SetOnChanged([this] { MarkContentChanged(); });
		globalAlpha.SetOnChanged([this] { MarkContentChanged(); });
		font.SetOnChanged([this] { MarkContentChanged(); });
		textAlign.SetOnChanged([this] { MarkContentChanged(); });
		textBaseline.SetOnChanged([this] { MarkContentChanged(); });
		lineCap.SetOnChanged([this] { MarkContentChanged(); });
		lineJoin.SetOnChanged([this] { MarkContentChanged(); });
		miterLimit.SetOnChanged([this] { MarkContentChanged(); });
		lineDashOffset.SetOnChanged([this] { MarkContentChanged(); });
		globalCompositeOperation.SetOnChanged([this] { MarkContentChanged(); });
		lineDash.SetOnChanged([this] { MarkContentChanged(); });
	}

	inline void CanvasRenderingContext2D::SetContentChangedCallback(std::function<void()> callback) {
		onContentChanged_ = std::move(callback);
	}

	inline void CanvasRenderingContext2D::SetDwriteFactory(IDWriteFactory* factory) {
		dwriteFactory_ = factory;
	}

	inline IDWriteFactory* CanvasRenderingContext2D::DwriteFactory() const {
		return dwriteFactory_;
	}

	inline void CanvasRenderingContext2D::MarkContentChanged() {
		if (onContentChanged_) {
			onContentChanged_();
		}
	}

	inline bool CanvasRenderingContext2D::DrainCommands(std::vector<CanvasCommand>& out) {
		return ring_.Drain(out);
	}

	inline CanvasStyleSnapshot CanvasRenderingContext2D::Snapshot() const {
		CanvasStyleSnapshot snapshot;
		snapshot.fillStyle = fillStyle;
		snapshot.strokeStyle = strokeStyle;
		snapshot.lineWidth = lineWidth;
		snapshot.globalAlpha = globalAlpha;
		snapshot.miterLimit = miterLimit;
		snapshot.lineDashOffset = lineDashOffset;
		snapshot.font = font;
		snapshot.textAlign = textAlign;
		snapshot.textBaseline = textBaseline;
		snapshot.lineCap = lineCap;
		snapshot.lineJoin = lineJoin;
		snapshot.composite = globalCompositeOperation;
		return snapshot;
	}

	inline void CanvasRenderingContext2D::Push(CanvasCommand command) {
		ring_.Push(std::move(command));
		MarkContentChanged();
	}

	inline Matrix3x2 CanvasRenderingContext2D::getTransform() const {
		return transform_;
	}

	inline void CanvasRenderingContext2D::save() {
		stateStack_.push_back(State{ Snapshot(), transform_ });
		CanvasCommand command;
		command.op = CanvasOp::Save;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::restore() {
		if (!stateStack_.empty()) {
			const State state = stateStack_.back();
			stateStack_.pop_back();
			fillStyle = state.style.fillStyle;
			strokeStyle = state.style.strokeStyle;
			lineWidth = state.style.lineWidth;
			globalAlpha = state.style.globalAlpha;
			miterLimit = state.style.miterLimit;
			lineDashOffset = state.style.lineDashOffset;
			font = state.style.font;
			textAlign = state.style.textAlign;
			textBaseline = state.style.textBaseline;
			lineCap = state.style.lineCap;
			lineJoin = state.style.lineJoin;
			globalCompositeOperation = state.style.composite;
			transform_ = state.matrix;
		}
		CanvasCommand command;
		command.op = CanvasOp::Restore;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::translate(float x, float y) {
		transform_ = Matrix3x2{
			transform_.a, transform_.b, transform_.c, transform_.d,
			transform_.e + transform_.a * x + transform_.c * y,
			transform_.f + transform_.b * x + transform_.d * y };
		CanvasCommand command;
		command.op = CanvasOp::Translate;
		command.a = x;
		command.b = y;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::scale(float x, float y) {
		transform_.a *= x;
		transform_.b *= x;
		transform_.c *= y;
		transform_.d *= y;
		CanvasCommand command;
		command.op = CanvasOp::Scale;
		command.a = x;
		command.b = y;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::rotate(float radians) {
		const float cs = std::cos(radians);
		const float sn = std::sin(radians);
		const Matrix3x2 m = transform_;
		transform_.a = m.a * cs + m.c * sn;
		transform_.b = m.b * cs + m.d * sn;
		transform_.c = m.c * cs - m.a * sn;
		transform_.d = m.d * cs - m.b * sn;
		CanvasCommand command;
		command.op = CanvasOp::Rotate;
		command.a = radians;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::transform(float a, float b, float c, float d, float e, float f) {
		const Matrix3x2 m = transform_;
		transform_ = Matrix3x2{
			m.a * a + m.c * b,
			m.b * a + m.d * b,
			m.a * c + m.c * d,
			m.b * c + m.d * d,
			m.a * e + m.c * f + m.e,
			m.b * e + m.d * f + m.f };
		CanvasCommand command;
		command.op = CanvasOp::Transform;
		command.a = a;
		command.b = b;
		command.c = c;
		command.d = d;
		command.e = e;
		command.f = f;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::setTransform(float a, float b, float c, float d, float e, float f) {
		transform_ = Matrix3x2{ a, b, c, d, e, f };
		CanvasCommand command;
		command.op = CanvasOp::SetTransform;
		command.a = a;
		command.b = b;
		command.c = c;
		command.d = d;
		command.e = e;
		command.f = f;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::setTransform(const Matrix3x2& matrix) {
		setTransform(matrix.a, matrix.b, matrix.c, matrix.d, matrix.e, matrix.f);
	}

	inline void CanvasRenderingContext2D::resetTransform() {
		setTransform(1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
	}

	inline void CanvasRenderingContext2D::beginPath() {
		path_.clear();
		CanvasCommand command;
		command.op = CanvasOp::BeginPath;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::moveTo(float x, float y) {
		path_.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::MoveTo, .x = x, .y = y });
		CanvasCommand command;
		command.op = CanvasOp::MoveTo;
		command.a = x;
		command.b = y;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::lineTo(float x, float y) {
		path_.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::LineTo, .x = x, .y = y });
		CanvasCommand command;
		command.op = CanvasOp::LineTo;
		command.a = x;
		command.b = y;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::bezierCurveTo(float cp1x, float cp1y, float cp2x, float cp2y, float x, float y) {
		path_.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::Bezier, .x = cp1x, .y = cp1y,
			.x2 = cp2x, .y2 = cp2y, .x3 = x, .y3 = y });
		CanvasCommand command;
		command.op = CanvasOp::BezierTo;
		command.a = cp1x;
		command.b = cp1y;
		command.c = cp2x;
		command.d = cp2y;
		command.e = x;
		command.f = y;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::quadraticCurveTo(float cpx, float cpy, float x, float y) {
		path_.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::Quadratic, .x = cpx, .y = cpy, .x3 = x, .y3 = y });
		CanvasCommand command;
		command.op = CanvasOp::QuadraticTo;
		command.a = cpx;
		command.b = cpy;
		command.e = x;
		command.f = y;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::arc(float x, float y, float radius, float startAngle, float endAngle, bool counterClockwise) {
		path_.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::Arc, .x = x, .y = y, .radius = radius,
			.startAngle = startAngle, .endAngle = endAngle, .counterClockwise = counterClockwise });
		CanvasCommand command;
		command.op = CanvasOp::Arc;
		command.a = x;
		command.b = y;
		command.c = radius;
		command.d = startAngle;
		command.e = endAngle;
		command.flag = counterClockwise;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::arcTo(float x1, float y1, float x2, float y2, float radius) {
		path_.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::ArcTo, .x = x1, .y = y1, .x2 = x2, .y2 = y2, .radius = radius });
		CanvasCommand command;
		command.op = CanvasOp::ArcTo;
		command.a = x1;
		command.b = y1;
		command.c = x2;
		command.d = y2;
		command.e = radius;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::rect(float x, float y, float width, float height) {
		path_.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::Rect, .x = x, .y = y, .radius = width, .radiusY = height });
		CanvasCommand command;
		command.op = CanvasOp::Rect;
		command.a = x;
		command.b = y;
		command.c = width;
		command.d = height;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::roundRect(float x, float y, float width, float height, float radius) {
		roundRect(x, y, width, height, radius, radius);
	}

	inline void CanvasRenderingContext2D::roundRect(float x, float y, float width, float height, float radiusX, float radiusY) {
		path_.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::RoundRect, .x = x, .y = y,
			.x2 = (std::max)(0.0f, radiusX), .y2 = (std::max)(0.0f, radiusY), .radius = width, .radiusY = height });
		CanvasCommand command;
		command.op = CanvasOp::RoundRect;
		command.a = x;
		command.b = y;
		command.c = width;
		command.d = height;
		command.e = (std::max)(0.0f, radiusX);
		command.f = (std::max)(0.0f, radiusY);
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::closePath() {
		path_.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::Close });
		CanvasCommand command;
		command.op = CanvasOp::ClosePath;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::fill(const wchar_t* fillRule) {
		CanvasCommand command;
		command.op = CanvasOp::Fill;
		command.rule = (fillRule != nullptr && std::wstring_view(fillRule) == L"evenodd") ? 1 : 0;
		command.path = path_;
		command.style = Snapshot();
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::stroke() {
		CanvasCommand command;
		command.op = CanvasOp::Stroke;
		command.path = path_;
		command.dash = lineDash;
		command.style = Snapshot();
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::fillRect(float x, float y, float width, float height) {
		CanvasCommand command;
		command.op = CanvasOp::FillRect;
		command.a = x;
		command.b = y;
		command.c = width;
		command.d = height;
		command.style = Snapshot();
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::strokeRect(float x, float y, float width, float height) {
		CanvasCommand command;
		command.op = CanvasOp::StrokeRect;
		command.a = x;
		command.b = y;
		command.c = width;
		command.d = height;
		command.dash = lineDash;
		command.style = Snapshot();
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::clearRect(float x, float y, float width, float height) {
		CanvasCommand command;
		command.op = CanvasOp::ClearRect;
		command.a = x;
		command.b = y;
		command.c = width;
		command.d = height;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::fillText(const std::wstring& text, float x, float y) {
		CanvasCommand command;
		command.op = CanvasOp::FillText;
		command.a = x;
		command.b = y;
		command.text = text;
		command.style = Snapshot();
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::strokeText(const std::wstring& text, float x, float y) {
		CanvasCommand command;
		command.op = CanvasOp::StrokeText;
		command.a = x;
		command.b = y;
		command.text = text;
		command.style = Snapshot();
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::drawImage(const CanvasImage& image, float dx, float dy) {
		drawImage(image, 0.0f, 0.0f, static_cast<float>(image.width), static_cast<float>(image.height), dx, dy,
			static_cast<float>(image.width), static_cast<float>(image.height));
	}

	inline void CanvasRenderingContext2D::drawImage(const CanvasImage& image, float dx, float dy, float dWidth, float dHeight) {
		drawImage(image, 0.0f, 0.0f, static_cast<float>(image.width), static_cast<float>(image.height),
			dx, dy, dWidth, dHeight);
	}

	inline void CanvasRenderingContext2D::drawImage(const CanvasImage& image, float sx, float sy, float sWidth, float sHeight,
		float dx, float dy, float dWidth, float dHeight) {
		CanvasCommand command;
		command.op = CanvasOp::DrawImage;
		command.a = sx;
		command.b = sy;
		command.c = sWidth;
		command.d = sHeight;
		command.e = dx;
		command.f = dy;
		command.g = dWidth;
		command.h = dHeight;
		command.image = &image;
		command.style = Snapshot();
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::clip(const wchar_t* fillRule) {
		CanvasCommand command;
		command.op = CanvasOp::Clip;
		command.rule = (fillRule != nullptr && std::wstring_view(fillRule) == L"evenodd") ? 1 : 0;
		command.path = path_;
		Push(std::move(command));
	}

	inline void CanvasRenderingContext2D::setLineDash(const std::vector<float>& segments) {
		lineDash = segments;
	}

	inline std::vector<float> CanvasRenderingContext2D::getLineDash() const {
		return lineDash;
	}

	inline bool CanvasRenderingContext2D::isPointInPath(float x, float y, const wchar_t* fillRule) const {
		(void)fillRule;
		std::vector<D2D1_POINT_2F> points;
		for (const auto& verb : path_) {
			if (verb.kind == CanvasPathVerb::Kind::MoveTo || verb.kind == CanvasPathVerb::Kind::LineTo) {
				points.push_back(D2D1::Point2F(verb.x, verb.y));
			}
			else if (verb.kind == CanvasPathVerb::Kind::Rect || verb.kind == CanvasPathVerb::Kind::RoundRect) {
				const float w = verb.radius;
				const float h = verb.radiusY;
				points.push_back(D2D1::Point2F(verb.x, verb.y));
				points.push_back(D2D1::Point2F(verb.x + w, verb.y));
				points.push_back(D2D1::Point2F(verb.x + w, verb.y + h));
				points.push_back(D2D1::Point2F(verb.x, verb.y + h));
			}
		}
		if (points.size() < 3) {
			return false;
		}
		bool inside = false;
		for (size_t i = 0, j = points.size() - 1; i < points.size(); j = i++) {
			const D2D1_POINT_2F& pi = points[i];
			const D2D1_POINT_2F& pj = points[j];
			if (((pi.y > y) != (pj.y > y))
				&& (x < (pj.x - pi.x) * (y - pi.y) / (pj.y - pi.y) + pi.x)) {
				inside = !inside;
			}
		}
		return inside;
	}

	inline void CanvasRenderingContext2D::reset() {
		path_.clear();
		stateStack_.clear();
		transform_ = Matrix3x2{};
		fillStyle = D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f);
		strokeStyle = D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f);
		lineWidth = 1.0f;
		globalAlpha = 1.0f;
		font = std::wstring(L"10px Segoe UI");
		textAlign = std::wstring(L"start");
		textBaseline = std::wstring(L"alphabetic");
		lineCap = std::wstring(L"butt");
		lineJoin = std::wstring(L"miter");
		miterLimit = 10.0f;
		lineDashOffset = 0.0f;
		globalCompositeOperation = std::wstring(L"source-over");
		lineDash = std::vector<float>{};
		CanvasCommand command;
		command.op = CanvasOp::Reset;
		Push(std::move(command));
	}

	// ------------------------------------------------------------------
	// CanvasComponent 实现
	// ------------------------------------------------------------------
	namespace detail {
		inline std::ostream* CanvasRenderTrace() {
			static std::ofstream stream = [] {
				std::ofstream file;
				if (const char* path = std::getenv("FUSION_CANVAS_RENDER_TRACE")) {
					file.open(path, std::ios::binary | std::ios::trunc);
				}
				return file;
			}();
			return stream.is_open() ? &stream : nullptr;
		}

		struct ParsedCanvasFont {
			float size = 10.0f;
			std::wstring family = L"Segoe UI";
			DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;
			DWRITE_FONT_STYLE style = DWRITE_FONT_STYLE_NORMAL;
		};

		inline ParsedCanvasFont ParseCanvasFont(const std::wstring& font) {
			ParsedCanvasFont parsed;
			std::wstring_view view(font);
			const size_t px = view.find(L"px");
			if (px != std::wstring_view::npos) {
				size_t begin = px;
				while (begin > 0 && (std::iswdigit(view[begin - 1]) || view[begin - 1] == L'.')) {
					--begin;
				}
				try {
					parsed.size = std::stof(std::wstring(view.substr(begin, px - begin)));
				}
				catch (...) {
					parsed.size = 10.0f;
				}
				if (parsed.size <= 0.0f) {
					parsed.size = 10.0f;
				}
				size_t familyStart = px + 2;
				while (familyStart < view.size() && view[familyStart] == L' ') {
					++familyStart;
				}
				parsed.family = familyStart < view.size() ? std::wstring(view.substr(familyStart)) : L"Segoe UI";
				if (view.substr(0, px).find(L"bold") != std::wstring_view::npos) {
					parsed.weight = DWRITE_FONT_WEIGHT_BOLD;
				}
				if (view.substr(0, px).find(L"italic") != std::wstring_view::npos) {
					parsed.style = DWRITE_FONT_STYLE_ITALIC;
				}
			}
			return parsed;
		}

		inline D2D1_COLOR_F AlphaColor(D2D1_COLOR_F color, float globalAlpha) {
			color.a = (std::clamp)(color.a * globalAlpha, 0.0f, 1.0f);
			return color;
		}

		enum class CompositeKind {
			SourceOver = 0, SourceIn, SourceOut, SourceAtop, DestinationOver, DestinationIn,
			DestinationOut, DestinationAtop, Lighter, Copy, Xor,
		};

		inline CompositeKind ParseComposite(const std::wstring& value) {
			if (value == L"source-in") return CompositeKind::SourceIn;
			if (value == L"source-out") return CompositeKind::SourceOut;
			if (value == L"source-atop") return CompositeKind::SourceAtop;
			if (value == L"destination-over") return CompositeKind::DestinationOver;
			if (value == L"destination-in") return CompositeKind::DestinationIn;
			if (value == L"destination-out") return CompositeKind::DestinationOut;
			if (value == L"destination-atop") return CompositeKind::DestinationAtop;
			if (value == L"lighter") return CompositeKind::Lighter;
			if (value == L"copy") return CompositeKind::Copy;
			if (value == L"xor") return CompositeKind::Xor;
			return CompositeKind::SourceOver;
		}

		inline D2D1_COMPOSITE_MODE ToD2DComposite(CompositeKind kind) {
			switch (kind) {
			case CompositeKind::SourceIn: return D2D1_COMPOSITE_MODE_SOURCE_IN;
			case CompositeKind::SourceOut: return D2D1_COMPOSITE_MODE_SOURCE_OUT;
			case CompositeKind::SourceAtop: return D2D1_COMPOSITE_MODE_SOURCE_ATOP;
			case CompositeKind::DestinationOver: return D2D1_COMPOSITE_MODE_DESTINATION_OVER;
			case CompositeKind::DestinationIn: return D2D1_COMPOSITE_MODE_DESTINATION_IN;
			case CompositeKind::DestinationOut: return D2D1_COMPOSITE_MODE_DESTINATION_OUT;
			case CompositeKind::DestinationAtop: return D2D1_COMPOSITE_MODE_DESTINATION_ATOP;
			case CompositeKind::Lighter: return D2D1_COMPOSITE_MODE_PLUS;
			case CompositeKind::Copy: return D2D1_COMPOSITE_MODE_SOURCE_COPY;
			case CompositeKind::Xor: return D2D1_COMPOSITE_MODE_XOR;
			default: return D2D1_COMPOSITE_MODE_SOURCE_OVER;
			}
		}

		inline CanvasComponent::CanvasComponent(float width, float height, CanvasMode initialMode, IDWriteFactory* dwriteFactory)
			: mode(initialMode) {
			width_ = (std::max)(1.0f, width);
			height_ = (std::max)(1.0f, height);
			ctx.SetDwriteFactory(dwriteFactory);
			ctx.canvas = this;
			bounds = D2D1::RectF(0.0f, 0.0f, width_, height_);
		}

		inline Microsoft::WRL::ComPtr<IDWriteTextFormat> CanvasComponent::TextFormatFor(const std::wstring& font) {
			auto found = textFormats_.find(font);
			if (found != textFormats_.end()) {
				return found->second;
			}
			const ParsedCanvasFont parsed = ParseCanvasFont(font);
			Microsoft::WRL::ComPtr<IDWriteTextFormat> format;
			IDWriteFactory* factory = ctx.DwriteFactory();
			if (!factory) {
				return format;
			}
			if (SUCCEEDED(factory->CreateTextFormat(parsed.family.c_str(), nullptr, parsed.weight, parsed.style,
				DWRITE_FONT_STRETCH_NORMAL, parsed.size, L"zh-cn", &format)) && format) {
				format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
				textFormats_.emplace(font, format);
				return format;
			}
			return {};
		}

		inline Microsoft::WRL::ComPtr<ID2D1StrokeStyle> CanvasComponent::StrokeStyleFor(
			ID2D1Factory1* factory, const CanvasStyleSnapshot& style, const std::vector<float>& dash) {
			if (!factory) {
				return {};
			}
			D2D1_CAP_STYLE cap = D2D1_CAP_STYLE_FLAT;
			if (style.lineCap == L"round") cap = D2D1_CAP_STYLE_ROUND;
			else if (style.lineCap == L"square") cap = D2D1_CAP_STYLE_SQUARE;
			D2D1_LINE_JOIN join = D2D1_LINE_JOIN_MITER;
			if (style.lineJoin == L"round") join = D2D1_LINE_JOIN_ROUND;
			else if (style.lineJoin == L"bevel") join = D2D1_LINE_JOIN_BEVEL;
			D2D1_STROKE_STYLE_PROPERTIES properties = D2D1::StrokeStyleProperties(cap, cap, cap, join,
				style.miterLimit > 0.0f ? style.miterLimit : 10.0f, D2D1_DASH_STYLE_SOLID, style.lineDashOffset);
			if (!dash.empty()) {
				properties.dashStyle = D2D1_DASH_STYLE_CUSTOM;
			}
			Microsoft::WRL::ComPtr<ID2D1StrokeStyle> result;
			if (SUCCEEDED(factory->CreateStrokeStyle(properties, dash.empty() ? nullptr : dash.data(),
				static_cast<UINT32>(dash.size()), &result))) {
				return result;
			}
			return {};
		}

		inline Microsoft::WRL::ComPtr<ID2D1PathGeometry> CanvasComponent::BuildPathGeometry(
			ID2D1Factory1* factory, const std::vector<CanvasPathVerb>& verbs, bool evenOdd) {
			Microsoft::WRL::ComPtr<ID2D1PathGeometry> geometry;
			if (!factory || FAILED(factory->CreatePathGeometry(&geometry)) || !geometry) {
				return {};
			}
			Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
			if (FAILED(geometry->Open(&sink)) || !sink) {
				return {};
			}
			sink->SetFillMode(evenOdd ? D2D1_FILL_MODE_ALTERNATE : D2D1_FILL_MODE_WINDING);
			D2D1_POINT_2F current{ 0.0f, 0.0f };
			bool figureOpen = false;
			auto beginFigure = [&](D2D1_POINT_2F point) {
				sink->BeginFigure(point, D2D1_FIGURE_BEGIN_FILLED);
				figureOpen = true;
				current = point;
			};
			for (const auto& verb : verbs) {
				switch (verb.kind) {
				case CanvasPathVerb::Kind::MoveTo:
					if (figureOpen) {
						sink->EndFigure(D2D1_FIGURE_END_OPEN);
						figureOpen = false;
					}
					beginFigure(D2D1::Point2F(verb.x, verb.y));
					break;
				case CanvasPathVerb::Kind::LineTo:
					if (!figureOpen) beginFigure(current);
					sink->AddLine(D2D1::Point2F(verb.x, verb.y));
					current = D2D1::Point2F(verb.x, verb.y);
					break;
				case CanvasPathVerb::Kind::Bezier:
					if (!figureOpen) beginFigure(current);
					sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(verb.x, verb.y),
						D2D1::Point2F(verb.x2, verb.y2), D2D1::Point2F(verb.x3, verb.y3)));
					current = D2D1::Point2F(verb.x3, verb.y3);
					break;
				case CanvasPathVerb::Kind::Quadratic:
					if (!figureOpen) beginFigure(current);
					sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(verb.x, verb.y),
						D2D1::Point2F(verb.x3, verb.y3)));
					current = D2D1::Point2F(verb.x3, verb.y3);
					break;
				case CanvasPathVerb::Kind::Rect:
				case CanvasPathVerb::Kind::RoundRect: {
					if (figureOpen) {
						sink->EndFigure(D2D1_FIGURE_END_OPEN);
						figureOpen = false;
					}
					const float w = verb.radius;
					const float h = verb.radiusY;
					if (verb.kind == CanvasPathVerb::Kind::Rect) {
						sink->BeginFigure(D2D1::Point2F(verb.x, verb.y), D2D1_FIGURE_BEGIN_FILLED);
						sink->AddLine(D2D1::Point2F(verb.x + w, verb.y));
						sink->AddLine(D2D1::Point2F(verb.x + w, verb.y + h));
						sink->AddLine(D2D1::Point2F(verb.x, verb.y + h));
						sink->EndFigure(D2D1_FIGURE_END_CLOSED);
					}
					else {
						const float rx = (std::min)(verb.x2, (std::min)(std::fabs(w) * 0.5f, std::fabs(h) * 0.5f));
						const float ry = (std::min)(verb.y2, (std::min)(std::fabs(w) * 0.5f, std::fabs(h) * 0.5f));
						const float left = verb.x;
						const float top = verb.y;
						const float right = verb.x + w;
						const float bottom = verb.y + h;
						sink->BeginFigure(D2D1::Point2F(left + rx, top), D2D1_FIGURE_BEGIN_FILLED);
						sink->AddLine(D2D1::Point2F(right - rx, top));
						sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(right, top + ry), D2D1::SizeF(rx, ry), 0.0f,
							D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
						sink->AddLine(D2D1::Point2F(right, bottom - ry));
						sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(right - rx, bottom), D2D1::SizeF(rx, ry), 0.0f,
							D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
						sink->AddLine(D2D1::Point2F(left + rx, bottom));
						sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(left, bottom - ry), D2D1::SizeF(rx, ry), 0.0f,
							D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
						sink->AddLine(D2D1::Point2F(left, top + ry));
						sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(left + rx, top), D2D1::SizeF(rx, ry), 0.0f,
							D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
						sink->EndFigure(D2D1_FIGURE_END_CLOSED);
					}
					figureOpen = false;
					break;
				}
				case CanvasPathVerb::Kind::Arc:
				case CanvasPathVerb::Kind::ArcTo: {
					const float radius = (std::max)(0.01f, verb.radius);
					const float cx = verb.kind == CanvasPathVerb::Kind::Arc ? verb.x : verb.x;
					const float cy = verb.kind == CanvasPathVerb::Kind::Arc ? verb.y : verb.y;
					const float startAngle = verb.kind == CanvasPathVerb::Kind::Arc ? verb.startAngle : std::atan2(current.y - cy, current.x - cx);
					const float endAngle = verb.kind == CanvasPathVerb::Kind::Arc
						? verb.endAngle
						: std::atan2(verb.y2 - cy, verb.x2 - cx);
					const D2D1_POINT_2F start = D2D1::Point2F(cx + radius * std::cos(startAngle), cy + radius * std::sin(startAngle));
					if (!figureOpen) {
						beginFigure(start);
					}
					else {
						sink->AddLine(start);
					}
					const D2D1_POINT_2F end = D2D1::Point2F(cx + radius * std::cos(endAngle), cy + radius * std::sin(endAngle));
					float sweep = endAngle - startAngle;
					if (verb.counterClockwise) {
						while (sweep > 0.0f) sweep -= 6.28318530718f;
					}
					else {
						while (sweep < 0.0f) sweep += 6.28318530718f;
					}
					sink->AddArc(D2D1::ArcSegment(end, D2D1::SizeF(radius, radius), 0.0f,
						verb.counterClockwise ? D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE : D2D1_SWEEP_DIRECTION_CLOCKWISE,
						std::fabs(sweep) > 3.14159265359f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
					current = end;
					break;
				}
				case CanvasPathVerb::Kind::Close:
					if (figureOpen) {
						sink->EndFigure(D2D1_FIGURE_END_CLOSED);
						figureOpen = false;
					}
					break;
				}
			}
			if (figureOpen) {
				sink->EndFigure(D2D1_FIGURE_END_CLOSED);
			}
			if (FAILED(sink->Close())) {
				return {};
			}
			return geometry;
		}

		inline inline bool CanvasComponent::EnsureScratch(ID2D1DeviceContext* context) {
			compositeList_.Reset();
			return SUCCEEDED(context->CreateCommandList(&compositeList_)) && compositeList_ != nullptr;
		}

		inline bool CanvasComponent::NeedsOffscreen() const {
			for (const auto& command : commands_) {
				if (!command.style.composite.empty() && command.style.composite != L"source-over") {
					switch (command.op) {
					case CanvasOp::Fill:
					case CanvasOp::Stroke:
					case CanvasOp::FillRect:
					case CanvasOp::StrokeRect:
					case CanvasOp::FillText:
					case CanvasOp::StrokeText:
					case CanvasOp::DrawImage:
						return true;
					default:
						break;
					}
				}
			}
			return false;
		}

		// 合成模式需要"每条绘制独立合成"：直接用命令列表当临时表面（仅真目标上
		// 可用；嵌套在宿主命令列表里会 WRONG_STATE，因此这类画布不缓存）。
		inline bool CanvasComponent::EnsureOffscreen(ID2D1DeviceContext* context) {
			if (!context || context == offscreenContext_.Get()) {
				return false;
			}
			FLOAT dpiX = 96.0f;
			FLOAT dpiY = 96.0f;
			context->GetDpi(&dpiX, &dpiY);
			const D2D1_SIZE_U pixels = D2D1::SizeU(
				static_cast<UINT32>((std::max)(1.0f, std::ceil(width_ * dpiX / 96.0f))),
				static_cast<UINT32>((std::max)(1.0f, std::ceil(height_ * dpiY / 96.0f))));
			if (!offscreenContext_) {
				Microsoft::WRL::ComPtr<ID2D1Device> device;
				context->GetDevice(&device);
				if (!device) {
					return false;
				}
				if (FAILED(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &offscreenContext_))) {
					return false;
				}
			}
			if (!offscreenTarget_ || offscreenSize_.width != pixels.width || offscreenSize_.height != pixels.height) {
				offscreenTarget_.Reset();
				const D2D1_BITMAP_PROPERTIES1 properties = D2D1::BitmapProperties1(
					D2D1_BITMAP_OPTIONS_TARGET,
					D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
					dpiX, dpiY);
				if (FAILED(offscreenContext_->CreateBitmap(pixels, nullptr, 0, &properties, &offscreenTarget_)) || !offscreenTarget_) {
					return false;
				}
				offscreenSize_ = pixels;
			}
			offscreenContext_->SetDpi(dpiX, dpiY);
			return true;
		}

		inline inline void CanvasComponent::DrawImageCommand(ID2D1DeviceContext* context, const CanvasCommand& command) {
			if (!command.image || command.image->width == 0 || command.image->height == 0 || command.image->pixels.empty()) {
				return;
			}
			CanvasImage& image = const_cast<CanvasImage&>(*command.image);
			const D2D1_BITMAP_PROPERTIES1 properties = D2D1::BitmapProperties1(
				D2D1_BITMAP_OPTIONS_NONE,
				D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
			if (!image.bitmap) {
				if (FAILED(context->CreateBitmap(D2D1::SizeU(image.width, image.height),
					image.pixels.data(), image.width * 4, &properties, &image.bitmap)) || !image.bitmap) {
					return;
				}
			}
			const D2D1_RECT_F destination = D2D1::RectF(command.e, command.f, command.e + command.g, command.f + command.h);
			const D2D1_RECT_F source = D2D1::RectF(command.a, command.b, command.a + command.c, command.b + command.d);
			context->DrawBitmap(image.bitmap.Get(), &destination, command.style.globalAlpha,
				D2D1_INTERPOLATION_MODE_LINEAR, &source);
		}

		inline inline void CanvasComponent::RenderCommands(ID2D1DeviceContext* context, D2D1_POINT_2F origin) {
			if (!context) {
				return;
			}
			D2D1_MATRIX_3X2_F outerBase{};
			context->GetTransform(&outerBase);
			if (false && context != offscreenContext_.Get() && NeedsOffscreen() && EnsureOffscreen(context)) {
				offscreenContext_->SetTransform(D2D1::Matrix3x2F::Identity());
				offscreenContext_->BeginDraw();
				offscreenContext_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
				RenderCommands(offscreenContext_.Get(), D2D1::Point2F(0.0f, 0.0f));
				const HRESULT offscreenHr = offscreenContext_->EndDraw();
				static int offscreenTraceCount = 0;
				if (offscreenTraceCount < 12) {
					++offscreenTraceCount;
					if (std::ostream* stream = CanvasRenderTrace()) {
						utils::console(*stream, "offscreen: hr=0x{:08X} origin=({:.1f},{:.1f}) size={}x{}\n",
							static_cast<unsigned>(offscreenHr), origin.x, origin.y, offscreenSize_.width, offscreenSize_.height);
					}
				}
				if (SUCCEEDED(offscreenHr)) {
					context->SetTransform(D2D1::Matrix3x2F::Translation(origin.x, origin.y) * outerBase);
					context->DrawImage(offscreenTarget_.Get(), D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR,
						D2D1_COMPOSITE_MODE_SOURCE_OVER);
				}
				context->SetTransform(outerBase);
				return;
			}
			D2D1_MATRIX_3X2_F base{};
			context->GetTransform(&base);
			D2D1_MATRIX_3X2_F transform = D2D1::Matrix3x2F::Translation(origin.x, origin.y) * base;
			context->SetTransform(transform);
			const D2D1_TEXT_ANTIALIAS_MODE previousTextMode = context->GetTextAntialiasMode();
			context->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

			Microsoft::WRL::ComPtr<ID2D1Factory> baseFactory;
			context->GetFactory(&baseFactory);
			Microsoft::WRL::ComPtr<ID2D1Factory1> factory;
			if (baseFactory) {
				baseFactory.As(&factory);
			}

			struct RenderState {
				D2D1_MATRIX_3X2_F transform{};
				size_t layerCount = 0;
			};
			std::vector<RenderState> stack;
			std::vector<Microsoft::WRL::ComPtr<ID2D1Layer>> layers;
			std::vector<CanvasPathVerb> pendingPath;

			// 每条绘制独立套用合成模式：非 source-over 时先在预分配表面画，
			// 再按 D2D1_COMPOSITE_MODE 合成回目标。
			Microsoft::WRL::ComPtr<ID2D1Image> scratchTarget;
			bool inScratch = false;
			auto withComposite = [&](const CanvasStyleSnapshot& style, auto&& draw) {
				const CompositeKind kind = ParseComposite(style.composite);
				if (kind != CompositeKind::SourceOver) {
					static int traceCount = 0;
					if (traceCount < 12) {
						++traceCount;
						if (std::ostream* stream = CanvasRenderTrace()) {
							utils::console(*stream, "composite: kind={} layers={} factory={} name={}\n",
								static_cast<int>(kind), layers.size(), factory ? 1 : 0,
								std::string(style.composite.begin(), style.composite.end()));
						}
					}
				}
				if (kind == CompositeKind::SourceOver || !layers.empty() || !factory) {
					draw();
					return;
				}
				if (!EnsureScratch(context)) {
					if (std::ostream* stream = CanvasRenderTrace()) {
						utils::console(*stream, "composite: EnsureScratch FAILED\n");
					}
					draw();
					return;
				}
				scratchTarget.Reset();
				context->GetTarget(&scratchTarget);
				context->SetTarget(compositeList_.Get());
				context->SetTransform(transform);
				draw();
				context->SetTarget(scratchTarget.Get());
				compositeList_->Close();
				context->SetTransform(D2D1::Matrix3x2F::Identity());
				context->DrawImage(compositeList_.Get(), D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR, ToD2DComposite(kind));
				context->SetTransform(transform);
			};

			for (const auto& command : commands_) {
				switch (command.op) {
				case CanvasOp::Reset:
					break;
				case CanvasOp::BeginPath:
					pendingPath.clear();
					break;
				case CanvasOp::MoveTo:
					pendingPath.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::MoveTo, .x = command.a, .y = command.b });
					break;
				case CanvasOp::LineTo:
					pendingPath.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::LineTo, .x = command.a, .y = command.b });
					break;
				case CanvasOp::BezierTo:
					pendingPath.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::Bezier, .x = command.a, .y = command.b,
						.x2 = command.c, .y2 = command.d, .x3 = command.e, .y3 = command.f });
					break;
				case CanvasOp::QuadraticTo:
					pendingPath.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::Quadratic, .x = command.a, .y = command.b,
						.x3 = command.e, .y3 = command.f });
					break;
				case CanvasOp::Arc:
					pendingPath.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::Arc, .x = command.a, .y = command.b,
						.radius = command.c, .startAngle = command.d, .endAngle = command.e, .counterClockwise = command.flag });
					break;
				case CanvasOp::ArcTo:
					pendingPath.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::ArcTo, .x = command.a, .y = command.b,
						.x2 = command.c, .y2 = command.d, .radius = command.e });
					break;
				case CanvasOp::Rect:
					pendingPath.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::Rect, .x = command.a, .y = command.b,
						.radius = command.c, .radiusY = command.d });
					break;
				case CanvasOp::RoundRect:
					pendingPath.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::RoundRect, .x = command.a, .y = command.b,
						.x2 = command.e, .y2 = command.f, .radius = command.c, .radiusY = command.d });
					break;
				case CanvasOp::ClosePath:
					pendingPath.push_back(CanvasPathVerb{ .kind = CanvasPathVerb::Kind::Close });
					break;
				case CanvasOp::Save:
					stack.push_back(RenderState{ transform, layers.size() });
					break;
				case CanvasOp::Restore:
					if (!stack.empty()) {
						const RenderState state = stack.back();
						stack.pop_back();
						while (layers.size() > state.layerCount) {
							context->PopLayer();
							layers.pop_back();
						}
						transform = state.transform;
						context->SetTransform(transform);
					}
					break;
				case CanvasOp::Translate:
					transform = transform * D2D1::Matrix3x2F::Translation(command.a, command.b);
					context->SetTransform(transform);
					break;
				case CanvasOp::Scale:
					transform = transform * D2D1::Matrix3x2F::Scale(command.a, command.b);
					context->SetTransform(transform);
					break;
				case CanvasOp::Rotate:
					transform = transform * D2D1::Matrix3x2F::Rotation(command.a * 57.29577951308f);
					context->SetTransform(transform);
					break;
				case CanvasOp::Transform:
					transform = transform * D2D1::Matrix3x2F(command.a, command.b, command.c, command.d, command.e, command.f);
					context->SetTransform(transform);
					break;
				case CanvasOp::SetTransform:
					transform = D2D1::Matrix3x2F(command.a, command.b, command.c, command.d, command.e, command.f);
					context->SetTransform(transform);
					break;
				case CanvasOp::Fill:
				case CanvasOp::Stroke: {
					if (pendingPath.empty() || !factory) {
						break;
					}
					Microsoft::WRL::ComPtr<ID2D1PathGeometry> geometry = BuildPathGeometry(factory.Get(), pendingPath, command.rule != 0);
					if (!geometry) {
						break;
					}
					const bool stroke = command.op == CanvasOp::Stroke;
					const D2D1_COLOR_F color = AlphaColor(stroke ? command.style.strokeStyle : command.style.fillStyle, command.style.globalAlpha);
					withComposite(command.style, [&] {
						Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
						if (FAILED(context->CreateSolidColorBrush(color, &brush)) || !brush) {
							return;
						}
						if (stroke) {
							Microsoft::WRL::ComPtr<ID2D1StrokeStyle> strokeStyle = StrokeStyleFor(factory.Get(), command.style, command.dash);
							context->DrawGeometry(geometry.Get(), brush.Get(), (std::max)(0.01f, command.style.lineWidth), strokeStyle.Get());
						}
						else {
							context->FillGeometry(geometry.Get(), brush.Get());
						}
					});
					break;
				}
				case CanvasOp::FillRect:
				case CanvasOp::StrokeRect: {
					const bool stroke = command.op == CanvasOp::StrokeRect;
					const D2D1_COLOR_F color = AlphaColor(stroke ? command.style.strokeStyle : command.style.fillStyle, command.style.globalAlpha);
					const D2D1_RECT_F rect = D2D1::RectF(command.a, command.b, command.a + command.c, command.b + command.d);
					withComposite(command.style, [&] {
						Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
						if (FAILED(context->CreateSolidColorBrush(color, &brush)) || !brush) {
							return;
						}
						if (stroke) {
							Microsoft::WRL::ComPtr<ID2D1StrokeStyle> strokeStyle = StrokeStyleFor(factory.Get(), command.style, command.dash);
							context->DrawRectangle(rect, brush.Get(), (std::max)(0.01f, command.style.lineWidth), strokeStyle.Get());
						}
						else {
							context->FillRectangle(rect, brush.Get());
						}
					});
					break;
				}
				case CanvasOp::ClearRect: {
					const D2D1_RECT_F rect = D2D1::RectF(command.a, command.b, command.a + command.c, command.b + command.d);
					Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
					if (FAILED(context->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f), &brush)) || !brush) {
						break;
					}
					context->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
					context->FillRectangle(rect, brush.Get());
					context->PopAxisAlignedClip();
					break;
				}
				case CanvasOp::FillText:
				case CanvasOp::StrokeText: {
					Microsoft::WRL::ComPtr<IDWriteTextFormat> format = TextFormatFor(command.style.font);
					IDWriteFactory* dwrite = ctx.DwriteFactory();
					if (!format || !dwrite || command.text.empty()) {
						break;
					}
					Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
					if (FAILED(dwrite->CreateTextLayout(command.text.c_str(), static_cast<UINT32>(command.text.size()),
						format.Get(), 100000.0f, 100000.0f, &layout)) || !layout) {
						break;
					}
					DWRITE_TEXT_METRICS metrics{};
					layout->GetMetrics(&metrics);
					float x = command.a;
					float y = command.b;
					if (command.style.textAlign == L"center") {
						x -= metrics.width * 0.5f;
					}
					else if (command.style.textAlign == L"right" || command.style.textAlign == L"end") {
						x -= metrics.width;
					}
					const float ascent = ParseCanvasFont(command.style.font).size * 0.8f;
					if (command.style.textBaseline == L"middle") {
						y -= metrics.height * 0.5f;
					}
					else if (command.style.textBaseline == L"bottom") {
						y -= metrics.height;
					}
					else if (command.style.textBaseline != L"top") {
						y -= ascent;
					}
					const D2D1_COLOR_F color = AlphaColor(command.op == CanvasOp::StrokeText
						? command.style.strokeStyle : command.style.fillStyle, command.style.globalAlpha);
					withComposite(command.style, [&] {
						Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
						if (FAILED(context->CreateSolidColorBrush(color, &brush)) || !brush) {
							return;
						}
						context->DrawTextLayout(D2D1::Point2F(x, y), layout.Get(), brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
					});
					break;
				}
				case CanvasOp::DrawImage: {
					withComposite(command.style, [&] { DrawImageCommand(context, command); });
					break;
				}
				case CanvasOp::Clip: {
					if (pendingPath.empty() || !factory) {
						break;
					}
					Microsoft::WRL::ComPtr<ID2D1PathGeometry> geometry = BuildPathGeometry(factory.Get(), pendingPath, command.rule != 0);
					if (!geometry) {
						break;
					}
					Microsoft::WRL::ComPtr<ID2D1Layer> layer;
					if (FAILED(context->CreateLayer(nullptr, &layer)) || !layer) {
						break;
					}
					const D2D1_LAYER_PARAMETERS1 parameters = D2D1::LayerParameters1(
						D2D1::InfiniteRect(), geometry.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
						D2D1::IdentityMatrix(), 1.0f, nullptr, D2D1_LAYER_OPTIONS1_NONE);
					context->PushLayer(parameters, layer.Get());
					layers.push_back(layer);
					break;
				}
				}
			}
			while (!layers.empty()) {
				context->PopLayer();
				layers.pop_back();
			}
			context->SetTextAntialiasMode(previousTextMode);
			context->SetTransform(base);
		}

		inline inline void CanvasComponent::Render(ID2D1DeviceContext* context) {
			// Swapchain 模式的内容由层自己的 context 画；主层这里**不能**取走命令
			// （否则 warmup 阶段主层先把命令排空，层就只剩控件了）。
			if (mode == CanvasMode::Swapchain) {
				return;
			}
			SyncSizeToBounds();
			DrainPendingCommands();
			static int renderTraceCount = 0;
			if (renderTraceCount < 40) {
				++renderTraceCount;
				if (std::ostream* stream = CanvasRenderTrace()) {
					utils::console(*stream, "canvas render: mode={} bounds=({:.1f},{:.1f},{:.1f},{:.1f}) commands={} size={:.0f}x{:.0f} origin=({:.1f},{:.1f})\n",
						static_cast<int>(mode), Bounds().left, Bounds().top, Bounds().right, Bounds().bottom,
						commands_.size(), width_, height_, originX_, originY_);
				}
			}
			RenderCommands(context, D2D1::Point2F(Bounds().left + originX_, Bounds().top + originY_));
		}

		inline inline void CanvasComponent::RenderLayerContent(ID2D1DeviceContext* context) {
			SyncSizeToBounds();
			const size_t before = commands_.size();
			const bool drained = DrainPendingCommands();
			static int layerTraceCount = 0;
			if (layerTraceCount < 4) {
				++layerTraceCount;
				if (std::ostream* stream = CanvasRenderTrace()) {
					utils::console(*stream, "layer canvas: before={} after={} drained={} mode={}\n",
						before, commands_.size(), drained ? 1 : 0, static_cast<int>(mode));
				}
			}
			RenderCommands(context, D2D1::Point2F(0.0f, 0.0f));
		}

	} // namespace detail

	// ------------------------------------------------------------------
	// Canvas facade 实现
	// ------------------------------------------------------------------
	inline Canvas::Canvas(const detail::WidgetContext& context, Options options)
		: widget_(std::make_unique<detail::CanvasComponent>(InitialExtent(options.width, 320.0f),
			  InitialExtent(options.height, 200.0f), options.mode, context.dwriteFactory.Get())),
		  context_(context),
		  fallbackLayer_(nullptr, &context_, 0, false),
		  layerPtr_(context.createCanvasLayer
			  ? context.createCanvasLayer(widget_.get(), InitialExtent(options.width, 320.0f),
				  InitialExtent(options.height, 200.0f), options.mode)
			  : &fallbackLayer_),
		  requestRedraw_(context.requestRedraw),
		  ctx(widget_->ctx),
		  // 这里读 widget_ 而不是 component_：基类那份要等函数体才能写，初始化期间是空。
		  mode(
			  [this] { return widget_ ? widget_->mode : CanvasMode::Composited; },
			  [this](CanvasMode value) {
				  aver::verify(widget_ != nullptr && widget_->mode == value,
					  "CanvasMode 运行期切换（Composited ⇄ Swapchain）本步未实现：请在 Canvas::Options 里指定 mode");
			  }),
		  layer(RequireCanvasLayer(layerPtr_)) {
		// 基类 component_ 只能在这里写（它属于 WidgetFacade，不在初始化列表范围内）；
		// 必须早于下面任何 CanvasRaw() 调用。
		component_ = widget_.get();
		CanvasRaw()->ctx.SetContentChangedCallback([this] {
			if (CanvasRaw() != nullptr) {
				CanvasRaw()->Invalidate();
			}
			RequestCanvasRedraw();
		});
		CanvasRaw()->SetOrigin(options.originX, options.originY);
		CanvasRaw()->SetInvalidationCallback([this] {
			if (layerPtr_) {
				layerPtr_->MarkDirty();
			}
		});
		// 首帧布局接管前用的建议尺寸：显式数字；Unset/Auto/Inherit 退回默认 320×200。
		InitPreferredHeight(context, InitialExtent(options.height, 200.0f));
		preferredWidth = InitialExtent(options.width, 320.0f);
	}

	inline void Canvas::RequestCanvasRedraw() {
		if (requestRedraw_) {
			requestRedraw_();
		}
	}

	inline void Canvas::MarkContentChanged() {
		if (component_) {
			CanvasRaw()->Invalidate();
		}
		RequestCanvasRedraw();
	}

	inline void Canvas::MarkDirty() {
		MarkContentChanged();
	}

	inline TextMetrics CanvasRenderingContext2D::measureText(const std::wstring& text) const {
		TextMetrics result;
		if (!dwriteFactory_ || text.empty()) {
			return result;
		}
		const std::wstring fontSpec = font;
		const detail::ParsedCanvasFont parsed = detail::ParseCanvasFont(fontSpec);
		Microsoft::WRL::ComPtr<IDWriteTextFormat> format;
		if (FAILED(dwriteFactory_->CreateTextFormat(parsed.family.c_str(), nullptr, parsed.weight, parsed.style,
			DWRITE_FONT_STRETCH_NORMAL, parsed.size, L"zh-cn", &format)) || !format) {
			return result;
		}
		format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
		Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
		if (FAILED(dwriteFactory_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
			format.Get(), 100000.0f, 100000.0f, &layout)) || !layout) {
			return result;
		}
		DWRITE_TEXT_METRICS metrics{};
		layout->GetMetrics(&metrics);
		result.width = metrics.width;
		result.actualBoundingBoxAscent = parsed.size * 0.8f;
		result.actualBoundingBoxDescent = parsed.size * 0.2f;
		result.fontBoundingBoxAscent = parsed.size * 0.8f;
		result.fontBoundingBoxDescent = parsed.size * 0.2f;
		return result;
	}

} // namespace ui

#endif  // FUSION_UI_GFX_CANVAS_HPP
