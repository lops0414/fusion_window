#pragma once

// R36 —— ScrollBar Lane：每窗口一条只放滚动条的独立 Layer。
//
// 分层（见 docs/SCROLLBAR_LAYER.md）：
//
//   z 高  Popup lane / 诊断浮层
//         ScrollBar Lane   z = 内容层(0) + 1   ← 本文件
//   内容层 Layer 0        行/文本/卡片
//
// 为什么必须独立：
//   · 条 hover/press/thumb 动画只重绘 Lane，内容层 `rebuilds`/静态段保持 0（滚动本身除外）；
//   · 内容层不再为条算裁剪、不再把条录进静态命令列表，也不会因为条的动画而重录整段。
//
// 生命周期（R9 销毁顺序）：
//
//   visible=false → scrollbar lane detach → layer release → swapchain release → 条/内容控件
//
//   · 无条（宿主不溢出）不建 Lane：Attach 直接返回 false，LayerHost 不分配记录；
//   · 宿主不可见时 Lane 不绘制/Present（LayerStats 里 draw/present = 0）；
//   · Detach() 会先摘条、再释放层；析构自动 Detach。
//
// 命中（R36 §3）：
//   · 宿主预留带（内容右/下 8 DIP，R35/R43）连同条的外扩命中（track 8 + edgePadding 2
//     + 外扩 2 = 12 DIP）内 → 先命中 Lane：光标 SizeWE/SizeNS，
//     拖 thumb / 点轨道翻页 / 滚轮都转发给 ui::ScrollBar；
//   · 带外（含带外 1px）→ 返回 false，由宿主的场景命中交给内容行（R15）。
//   · 条不可见（opacity≈0，R38）时 Lane 不参与命中，滚轮与点击都归内容。
//
// 线程契约（R4/R27）：
//   | 操作                       | 允许线程        | 同步机制              | 最坏阻塞 |
//   | Attach/Detach/SetHostBounds| 渲染线程(帧首)  | 无锁，单线程拥有       | 一次查找 |
//   | 命中/指针转发              | 输入线程(=渲染) | 无锁，写条的 Property  | 一次赋值 |
//   | LayerStats 读              | 任意            | 无（调用方只在帧后读） | 0        |
//
// 用法（宿主/测试在帧首调用，必须在 LayerHost::Sync 之前）：
//
//   ui::ScrollBarLane lane(app.LayerHostForLane());
//   lane.SetHostBounds(listBox.Bounds());
//   lane.Attach(listBox.scrollbarForTest());       // 只允许一个条
//   if (lane.HitTest(point)) { lane.OnPointerDown(point); }
//   else { /* 内容行命中 */ }
//   lane.Detach();

#include "ui/core/canvas_layer.hpp"
#include "ui/components/data/scroll_bar.hpp"
#include "utils/aver.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace fusion::ui {

	class ScrollBarLane {
	public:
		struct Options {
			// 内容层是 0；条层固定 +1（Popup/诊断在它之上，由各自的 z 保证）。
			int z = 1;
			bool vertical = true;
		};

		// host 必须是 App 的 LayerHost（`app.LayerHostForLane()`，同窗口共用 GPU 设备）。
		explicit ScrollBarLane(::ui::detail::LayerHost* host, Options options = {})
			: host_(host), options_(options) {
			aver::verify(host_ != nullptr,
				"ScrollBarLane 构造失败：需要 App 的 LayerHost（用 app.LayerHostForLane()）");
		}

		~ScrollBarLane() {
			Detach();
		}

		ScrollBarLane(const ScrollBarLane&) = delete;
		ScrollBarLane& operator=(const ScrollBarLane&) = delete;
		ScrollBarLane(ScrollBarLane&&) = delete;
		ScrollBarLane& operator=(ScrollBarLane&&) = delete;

		// ---- 绑定 ----
		// 无条不建 Lane：宿主不溢出（没有条）时返回 false，不分配任何 Layer 记录。
		bool Attach(detail::ScrollBar& bar) {
			aver::verify(bar_ == nullptr || bar_ == &bar,
				"ScrollBarLane::Attach 失败：一条 Lane 只能挂一个滚动条（先 Detach）");
			if (bar_ == &bar) {
				return true;
			}
			if (!hostBoundsValid_) {
				return false;   // 几何未定：帧首先 SetHostBounds
			}
			if (!bar.Overflow()) {
				// R36 §1：内容不溢出、没有任何滚动条时不创建空 Lane。
				::ui::detail::LayerTrace("scrollbar lane skip reason=no-overflow\n");
				return false;
			}
			if (layerId_ <= 0) {
				const D2D1_RECT_F laneRect = LaneRect();
				layerId_ = host_->Allocate(laneRect.right - laneRect.left, laneRect.bottom - laneRect.top,
					options_.z, nullptr);
				host_->SetBounds(layerId_, D2D1::Point2F(laneRect.left, laneRect.top),
					laneRect.right - laneRect.left, laneRect.bottom - laneRect.top);
				host_->AttachComponent(layerId_, &view_, D2D1::RectF(0.0f, 0.0f,
					laneRect.right - laneRect.left, laneRect.bottom - laneRect.top));
				host_->SetVisible(layerId_, hostVisible_);
				::ui::detail::LayerTrace(
					"scrollbar lane attach layer={} z=content+1({}) vertical={} reserve={:.1f} lane=({:.1f},{:.1f})-({:.1f},{:.1f})\n",
					layerId_, options_.z, options_.vertical ? 1 : 0, kScrollbarReserveExtent,
					laneRect.left, laneRect.top, laneRect.right, laneRect.bottom);
				fusion::platform::detail::Trace(
					"scrollbar lane attach layer={} z={}\n", layerId_, options_.z);
			}
			bar_ = &bar;
			bar.BindLane(this);
			bar.bounds = hostBounds_;
			host_->SetVisible(layerId_, hostVisible_);
			return true;
		}

		void Detach() {
			if (bar_ != nullptr) {
				bar_->UnbindLane();
				bar_ = nullptr;
			}
			if (layerId_ > 0) {
				// 顺序不能反：先 detach 条（不再往 Lane 里画），再释放层（visual/swapchain）。
				::ui::detail::LayerTrace("scrollbar lane detach layer={} z={}\n", layerId_, options_.z);
				fusion::platform::detail::Trace("scrollbar lane detach layer={}\n", layerId_);
				host_->Release(layerId_);
				layerId_ = 0;
			}
		}

		[[nodiscard]] bool Attached() const { return bar_ != nullptr; }
		// 是否真的建了 Lane（不溢出/未 Attach 时为 false）。
		[[nodiscard]] bool Created() const { return layerId_ > 0; }
		[[nodiscard]] int LayerId() const { return layerId_; }
		[[nodiscard]] int Z() const { return options_.z; }
		[[nodiscard]] bool Vertical() const { return options_.vertical; }
		[[nodiscard]] bool HostVisible() const { return hostVisible_; }

		// 宿主 bounds（条几何仍由 ScrollBar::TrackRect 从这个 bounds 算，R41/R43）。
		void SetHostBounds(D2D1_RECT_F hostBounds) {
			if (!hostBoundsValid_ || !NearlySameRect(hostBounds_, hostBounds)) {
				hostBounds_ = hostBounds;
				hostBoundsValid_ = true;
				if (bar_ != nullptr && !NearlySameRect(bar_->Bounds(), hostBounds_)) {
					bar_->bounds = hostBounds_;
				}
			}
			if (layerId_ <= 0) {
				return;
			}
			const D2D1_RECT_F laneRect = LaneRect();
			host_->SetBounds(layerId_, D2D1::Point2F(laneRect.left, laneRect.top),
				laneRect.right - laneRect.left, laneRect.bottom - laneRect.top);
			// 条不溢出时 Lane 不画也不 Present（图层统计 draw/present 归零）。
			const bool hasBar = bar_ != nullptr && bar_->Overflow();
			host_->SetVisible(layerId_, hostVisible_ && hasBar);
		}

		// 宿主不可见（最小化/隐藏页）⇒ Lane 不绘制、不 Present。
		void SetHostVisible(bool visible) {
			hostVisible_ = visible;
			if (layerId_ > 0) {
				host_->SetVisible(layerId_, visible && bar_ != nullptr && bar_->Overflow());
			}
		}

		// ---- 命中（R36 §3）----
		// 预留带：宿主最后 8 DIP（R35/R43），单独给出来做"预留 8DIP"取证。
		[[nodiscard]] D2D1_RECT_F ReserveRect() const {
			if (!hostBoundsValid_) {
				return D2D1::RectF();
			}
			const float extent = kScrollbarReserveExtent;
			if (options_.vertical) {
				return D2D1::RectF(hostBounds_.right - extent, hostBounds_.top,
					hostBounds_.right, hostBounds_.bottom);
			}
			return D2D1::RectF(hostBounds_.left, hostBounds_.bottom - extent,
				hostBounds_.right, hostBounds_.bottom);
		}

		// Lane 的命中带 = 条的实际可命中范围：track(8) + edgePadding(2) + 外扩(2) = 12 DIP，
		// 与 `ScrollBar::HitBar` 完全一致（R15/R33：命中区 ≥8DIP、外扩 2px）。
		[[nodiscard]] D2D1_RECT_F BandRect() const {
			if (!hostBoundsValid_) {
				return D2D1::RectF();
			}
			const float extent = kScrollbarThickness + kScrollbarEdgePadding + 2.0f;
			if (options_.vertical) {
				return D2D1::RectF(hostBounds_.right - extent, hostBounds_.top,
					hostBounds_.right, hostBounds_.bottom);
			}
			return D2D1::RectF(hostBounds_.left, hostBounds_.bottom - extent,
				hostBounds_.right, hostBounds_.bottom);
		}

		// Lane 的绘制范围与命中带相同（12 DIP），保证 hover/拖动视觉不被裁。
		[[nodiscard]] D2D1_RECT_F LaneRect() const {
			return BandRect();
		}

		[[nodiscard]] bool HitBand(D2D1_POINT_2F point) const {
			if (!hostBoundsValid_) {
				return false;
			}
			const D2D1_RECT_F band = BandRect();
			return point.x >= band.left && point.x <= band.right
				&& point.y >= band.top && point.y <= band.bottom;
		}

		// 预留带内优先命中 Lane。条不可见/不溢出/宿主不可见时不算命中（R38）。
		[[nodiscard]] bool HitTest(D2D1_POINT_2F point) const {
			if (bar_ == nullptr || !hostVisible_ || !HitBand(point)) {
				return false;
			}
			return bar_->Overflow() && bar_->VisibleForTest();
		}

		[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F point) const {
			if (!HitTest(point)) {
				return CursorKind::Arrow;
			}
			// R33：可拖拽的条给尺寸光标（竖条 SizeWE / 横条 SizeNS）。
			return options_.vertical ? CursorKind::SizeWE : CursorKind::SizeNS;
		}

		// ---- 指针转发（带内）----
		bool OnPointerDown(D2D1_POINT_2F point) {
			if (!BeginBarGesture(point)) {
				return false;
			}
			bar_->OnPointerDown(point);
			return true;
		}

		bool OnPointerMove(D2D1_POINT_2F point) {
			if (bar_ == nullptr || !hostVisible_) {
				return false;
			}
			if (!bar_->DraggingForTest() && !HitTest(point)) {
				return false;
			}
			bar_->bounds = hostBounds_;
			bar_->OnPointerMove(point);
			return true;
		}

		bool OnPointerUp(D2D1_POINT_2F point) {
			if (bar_ == nullptr) {
				return false;
			}
			bar_->bounds = hostBounds_;
			bar_->OnPointerUp(point);
			return true;
		}

		// 带内滚轮归 Lane（条已可见时）；带外/不可见返回 false 让内容处理。
		bool OnMouseWheel(int delta, D2D1_POINT_2F point) {
			if (!HitTest(point)) {
				return false;
			}
			bar_->bounds = hostBounds_;
			bar_->ScrollByPixels(delta > 0 ? -36.0f : 36.0f);
			return true;
		}

		// ---- 取证 ----
		[[nodiscard]] detail::ScrollBar* Bar() const { return bar_; }
		[[nodiscard]] D2D1_RECT_F HostBounds() const { return hostBounds_; }
		[[nodiscard]] int ViewDrawsForTest() const { return viewDraws_; }
		[[nodiscard]] D2D1_RECT_F ViewBoundsForTest() const { return view_.Bounds(); }
		[[nodiscard]] bool LaneRenderedForTest() const { return viewDraws_ > 0; }

	private:
		// Lane 里唯一的"控件"：把绘制/帧需求转给条。条自己不是场景组件（它是宿主的
		// 子对象），LayerHost 只认 UIComponent，所以用这个薄适配器。
		class LaneView final : public UIComponent {
		public:
			explicit LaneView(ScrollBarLane& lane) : lane_(lane) {}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return false; }
			// 条自己画（没有命令列表缓存），必须走"动态直绘"分支。
			bool SupportsCachedRendering() const override { return false; }
			bool WantsFrameTick() const override { return lane_.FrameTickWanted(); }
			void Render(ID2D1DeviceContext* context) override { lane_.DrawLaneContent(context); }

		private:
			ScrollBarLane& lane_;
		};

		[[nodiscard]] bool FrameTickWanted() const {
			return bar_ != nullptr && hostVisible_ && bar_->WantsFrameTick();
		}

		// 由 LaneView 在 Lane 的 device context 里调用。context 已平移到 Lane 原点，
		// 条的 bounds 是窗口坐标，所以画出来正好落在宿主的预留带上。
		void DrawLaneContent(ID2D1DeviceContext* context) {
			if (bar_ == nullptr || !hostVisible_) {
				return;
			}
			if (!NearlySameRect(bar_->Bounds(), hostBounds_)) {
				bar_->bounds = hostBounds_;
			}
			++viewDraws_;
			bar_->RenderInLane(context);
		}

		bool BeginBarGesture(D2D1_POINT_2F point) {
			if (!HitTest(point)) {
				return false;
			}
			bar_->bounds = hostBounds_;
			return true;
		}

		[[nodiscard]] static bool NearlySameRect(const D2D1_RECT_F& lhs, const D2D1_RECT_F& rhs) {
			return std::fabs(lhs.left - rhs.left) <= 0.01f
				&& std::fabs(lhs.top - rhs.top) <= 0.01f
				&& std::fabs(lhs.right - rhs.right) <= 0.01f
				&& std::fabs(lhs.bottom - rhs.bottom) <= 0.01f;
		}

		::ui::detail::LayerHost* host_ = nullptr;
		Options options_{};
		int layerId_ = 0;
		detail::ScrollBar* bar_ = nullptr;
		D2D1_RECT_F hostBounds_{};
		bool hostBoundsValid_ = false;
		bool hostVisible_ = true;
		int viewDraws_ = 0;
		LaneView view_{ *this };
	};

} // namespace fusion::ui