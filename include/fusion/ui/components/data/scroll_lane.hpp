#ifndef FUSION_UI_COMPONENTS_DATA_SCROLL_LANE_HPP
#define FUSION_UI_COMPONENTS_DATA_SCROLL_LANE_HPP

// R36 —— ScrollBar Lane：每窗口/每宿主一条只放滚动条的独立 Layer。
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
// 双轴（A）：同一条 Lane 现在可以同时挂竖条 + 横条（两个 Slot，按 ScrollBar::Vertical()
// 分轴，各自一条 Layer）。旧的单条 Attach(bar) 调用语义不变：只挂竖条时行为与以前一致。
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
//   lane.Attach(listBox.scrollbarForTest());       // 单条（竖）
//   lane.Attach(container.HorizontalBar());        // 可再挂一条横条
//   if (lane.HitTest(point)) { lane.OnPointerDown(point); }
//   else { /* 内容行命中 */ }
//   lane.Detach();

#include "ui/core/canvas_layer.hpp"
#include "ui/components/data/scroll_bar.hpp"
#include "utils/aver.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <utility>

namespace fusion::ui {

	class ScrollBarLane {
	public:
		struct Options {
			// 内容层是 0；条层固定 +1（Popup/诊断在它之上，由各自的 z 保证）。
			int z = 1;
			// 单条 Attach(bar) 的默认轴（条自己的 Vertical() 优先；此项只影响
			// ReserveRect/BandRect 这类"主条"读数）。
			bool vertical = true;
		};

		// host 必须是 App 的 LayerHost（`app.LayerHostForLane()`，同窗口共用 GPU 设备）。
		explicit ScrollBarLane(::ui::detail::LayerHost* host, Options options = {})
			: host_(host), options_(options) {
			aver::verify(host_ != nullptr,
				"ScrollBarLane 构造失败：需要 App 的 LayerHost（用 app.LayerHostForLane()）");
			slots_[0].view = std::make_unique<LaneView>(this, 0);
			slots_[1].view = std::make_unique<LaneView>(this, 1);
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
		// 轴由条自己的 Vertical() 决定（竖=Slot0 / 横=Slot1）。
		bool Attach(detail::ScrollBar& bar) {
			Slot& slot = slots_[static_cast<std::size_t>(AxisOf(bar))];
			aver::verify(slot.bar == nullptr || slot.bar == &bar,
				"ScrollBarLane::Attach 失败：同一轴的 Lane 只能挂一个滚动条（先 DetachBar）");
			if (slot.bar == &bar) {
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
			if (slot.layerId <= 0) {
				const D2D1_RECT_F laneRect = LaneRect(AxisOf(bar));
				slot.layerId = host_->Allocate(laneRect.right - laneRect.left, laneRect.bottom - laneRect.top,
					options_.z, nullptr);
				host_->SetBounds(slot.layerId, D2D1::Point2F(laneRect.left, laneRect.top),
					laneRect.right - laneRect.left, laneRect.bottom - laneRect.top);
				host_->AttachComponent(slot.layerId, slot.view.get(), D2D1::RectF(0.0f, 0.0f,
					laneRect.right - laneRect.left, laneRect.bottom - laneRect.top));
				host_->SetVisible(slot.layerId, hostVisible_);
				::ui::detail::LayerTrace(
					"scrollbar lane attach layer={} z=content+1({}) vertical={} reserve={:.1f} lane=({:.1f},{:.1f})-({:.1f},{:.1f})\n",
					slot.layerId, options_.z, AxisOf(bar) == 0 ? 1 : 0, kScrollbarReserveExtent,
					laneRect.left, laneRect.top, laneRect.right, laneRect.bottom);
				fusion::platform::detail::Trace(
					"scrollbar lane attach layer={} z={}\n", slot.layerId, options_.z);
			}
			slot.bar = &bar;
			bar.BindLane(this);
			bar.bounds = hostBounds_;
			host_->SetVisible(slot.layerId, hostVisible_);
			return true;
		}

		bool Attached() const { return slots_[0].bar != nullptr || slots_[1].bar != nullptr; }
		[[nodiscard]] bool Attached(bool vertical) const {
			return slots_[vertical ? 0 : 1].bar != nullptr;
		}

		// 摘掉某一轴的条（另一轴保留）。
		void DetachBar(bool vertical) {
			Slot& slot = slots_[vertical ? 0 : 1];
			if (slot.bar != nullptr) {
				slot.bar->UnbindLane();
				slot.bar = nullptr;
			}
			if (slot.layerId > 0) {
				::ui::detail::LayerTrace("scrollbar lane detach layer={} z={}\n", slot.layerId, options_.z);
				fusion::platform::detail::Trace("scrollbar lane detach layer={}\n", slot.layerId);
				host_->Release(slot.layerId);
				slot.layerId = 0;
			}
		}

		void Detach() {
			DetachBar(true);
			DetachBar(false);
		}

		// 是否真的建了 Lane（不溢出/未 Attach 时为 false）。
		[[nodiscard]] bool Created() const {
			return slots_[0].layerId > 0 || slots_[1].layerId > 0;
		}
		[[nodiscard]] bool Created(bool vertical) const {
			return slots_[vertical ? 0 : 1].layerId > 0;
		}
		// 兼容旧单条读数：优先竖条，其次横条。
		[[nodiscard]] int LayerId() const {
			if (slots_[0].layerId > 0) {
				return slots_[0].layerId;
			}
			return slots_[1].layerId;
		}
		[[nodiscard]] int LayerId(bool vertical) const {
			return slots_[vertical ? 0 : 1].layerId;
		}
		[[nodiscard]] int Z() const { return options_.z; }
		[[nodiscard]] bool Vertical() const { return options_.vertical; }
		[[nodiscard]] bool HostVisible() const { return hostVisible_; }

		// 宿主 bounds（条几何仍由 ScrollBar::TrackRect 从这个 bounds 算，R41/R43）。
		void SetHostBounds(D2D1_RECT_F hostBounds) {
			if (!hostBoundsValid_ || !NearlySameRect(hostBounds_, hostBounds)) {
				hostBounds_ = hostBounds;
				hostBoundsValid_ = true;
				for (Slot& slot : slots_) {
					if (slot.bar != nullptr && !NearlySameRect(slot.bar->Bounds(), hostBounds_)) {
						slot.bar->bounds = hostBounds_;
					}
				}
			}
			for (std::size_t axis = 0; axis < slots_.size(); ++axis) {
				Slot& slot = slots_[axis];
				if (slot.layerId <= 0) {
					continue;
				}
				const D2D1_RECT_F laneRect = LaneRect(static_cast<int>(axis));
				host_->SetBounds(slot.layerId, D2D1::Point2F(laneRect.left, laneRect.top),
					laneRect.right - laneRect.left, laneRect.bottom - laneRect.top);
				// 条不溢出时 Lane 不画也不 Present（图层统计 draw/present 归零）。
				const bool hasBar = slot.bar != nullptr && slot.bar->Overflow();
				host_->SetVisible(slot.layerId, hostVisible_ && hasBar);
			}
		}

		// 宿主不可见（最小化/隐藏页）⇒ Lane 不绘制、不 Present。
		void SetHostVisible(bool visible) {
			hostVisible_ = visible;
			for (Slot& slot : slots_) {
				if (slot.layerId > 0) {
					host_->SetVisible(slot.layerId, visible && slot.bar != nullptr && slot.bar->Overflow());
				}
			}
		}

		// ---- 命中（R36 §3）----
		// 预留带：宿主最后 8 DIP（R35/R43）；主条方向由 Options::vertical 决定（旧读数）。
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
			return BandRect(options_.vertical ? 0 : 1);
		}
		[[nodiscard]] D2D1_RECT_F BandRect(bool vertical) const {
			return BandRect(vertical ? 0 : 1);
		}

		// Lane 的绘制范围与命中带相同（12 DIP），保证 hover/拖动视觉不被裁。
		// 轴：0 = 竖条（Slot0）、1 = 横条（Slot1）。默认竖条，兼容旧的单条调用 LaneRect()。
			[[nodiscard]] D2D1_RECT_F LaneRect(int axis = 0) const {
			return BandRect(axis);
		}

		[[nodiscard]] bool HitBand(D2D1_POINT_2F point) const {
			return HitBand(0, point) || HitBand(1, point);
		}

		// 预留带内优先命中 Lane。条不可见/不溢出/宿主不可见时不算命中（R38）。
		// 右下角同时落在两条带上时优先竖条（"右下角只扣一次"由容器内容区保证）。
		[[nodiscard]] bool HitTest(D2D1_POINT_2F point) const {
			return HitTest(0, point) || HitTest(1, point);
		}

		[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F point) const {
			if (HitTest(0, point)) {
				return CursorKind::SizeWE;
			}
			if (HitTest(1, point)) {
				return CursorKind::SizeNS;
			}
			return CursorKind::Arrow;
		}

		// ---- 指针转发（带内）----
		bool OnPointerDown(D2D1_POINT_2F point) {
			const int axis = HitAxis(point);
			if (axis < 0) {
				return false;
			}
			Slot& slot = slots_[static_cast<std::size_t>(axis)];
			slot.bar->bounds = hostBounds_;
			slot.bar->OnPointerDown(point);
			return true;
		}

		bool OnPointerMove(D2D1_POINT_2F point) {
			if (!hostVisible_) {
				return false;
			}
			for (std::size_t axis = 0; axis < slots_.size(); ++axis) {
				Slot& slot = slots_[axis];
				if (slot.bar == nullptr) {
					continue;
				}
				if (!slot.bar->DraggingForTest() && !HitTest(static_cast<int>(axis), point)) {
					continue;
				}
				slot.bar->bounds = hostBounds_;
				slot.bar->OnPointerMove(point);
				return true;
			}
			return false;
		}

		bool OnPointerUp(D2D1_POINT_2F point) {
			bool handled = false;
			for (Slot& slot : slots_) {
				if (slot.bar == nullptr) {
					continue;
				}
				slot.bar->bounds = hostBounds_;
				slot.bar->OnPointerUp(point);
				handled = true;
			}
			return handled;
		}

		// 带内滚轮归 Lane（条已可见时）；带外/不可见返回 false 让内容处理。
		bool OnMouseWheel(int delta, D2D1_POINT_2F point) {
			const int axis = HitAxis(point);
			if (axis < 0) {
				return false;
			}
			Slot& slot = slots_[static_cast<std::size_t>(axis)];
			slot.bar->bounds = hostBounds_;
			slot.bar->ScrollByPixels(delta > 0 ? -36.0f : 36.0f);
			return true;
		}

		// ---- 取证 ----
		[[nodiscard]] detail::ScrollBar* Bar() const {
			return slots_[0].bar != nullptr ? slots_[0].bar : slots_[1].bar;
		}
		[[nodiscard]] detail::ScrollBar* Bar(bool vertical) const {
			return slots_[vertical ? 0 : 1].bar;
		}
		[[nodiscard]] D2D1_RECT_F HostBounds() const { return hostBounds_; }
		[[nodiscard]] int ViewDrawsForTest() const {
			return slots_[0].viewDraws + slots_[1].viewDraws;
		}
		[[nodiscard]] D2D1_RECT_F ViewBoundsForTest() const {
			return slots_[options_.vertical ? 0 : 1].view->Bounds();
		}
		[[nodiscard]] bool LaneRenderedForTest() const { return ViewDrawsForTest() > 0; }

	private:
		// Lane 里每轴一个"控件"：把绘制/帧需求转给对应的条。条自己不是场景组件
		// （它是宿主的子对象），LayerHost 只认 UIComponent，所以用这个薄适配器。
		class LaneView final : public UIComponent {
		public:
			explicit LaneView(ScrollBarLane* lane, int axis) : lane_(lane), axis_(axis) {}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return false; }
			// 条自己画（没有命令列表缓存），必须走"动态直绘"分支。
			bool SupportsCachedRendering() const override { return false; }
			bool WantsFrameTick() const override { return lane_->FrameTickWanted(axis_); }
			void Render(ID2D1DeviceContext* context) override { lane_->DrawLaneContent(axis_, context); }

		private:
			ScrollBarLane* lane_ = nullptr;
			int axis_ = 0;
		};

		struct Slot {
			detail::ScrollBar* bar = nullptr;
			int layerId = 0;
			int viewDraws = 0;
			std::unique_ptr<LaneView> view;
		};

		static int AxisOf(const detail::ScrollBar& bar) {
			return bar.Vertical() ? 0 : 1;
		}

		[[nodiscard]] bool FrameTickWanted(int axis) const {
			const Slot& slot = slots_[static_cast<std::size_t>(axis)];
			return slot.bar != nullptr && hostVisible_ && slot.bar->WantsFrameTick();
		}

		// 由 LaneView 在 Lane 的 device context 里调用。context 已平移到 Lane 原点，
		// 条的 bounds 是窗口坐标，所以画出来正好落在宿主的预留带上。
		void DrawLaneContent(int axis, ID2D1DeviceContext* context) {
			Slot& slot = slots_[static_cast<std::size_t>(axis)];
			if (slot.bar == nullptr || !hostVisible_) {
				return;
			}
			if (!NearlySameRect(slot.bar->Bounds(), hostBounds_)) {
				slot.bar->bounds = hostBounds_;
			}
			++slot.viewDraws;
			slot.bar->RenderInLane(context);
		}

		[[nodiscard]] D2D1_RECT_F BandRect(int axis) const {
			if (!hostBoundsValid_) {
				return D2D1::RectF();
			}
			const float extent = kScrollbarThickness + kScrollbarEdgePadding + 2.0f;
			if (axis == 0) {
				return D2D1::RectF(hostBounds_.right - extent, hostBounds_.top,
					hostBounds_.right, hostBounds_.bottom);
			}
			return D2D1::RectF(hostBounds_.left, hostBounds_.bottom - extent,
				hostBounds_.right, hostBounds_.bottom);
		}

		[[nodiscard]] bool HitBand(int axis, D2D1_POINT_2F point) const {
			if (!hostBoundsValid_) {
				return false;
			}
			const D2D1_RECT_F band = BandRect(axis);
			return point.x >= band.left && point.x <= band.right
				&& point.y >= band.top && point.y <= band.bottom;
		}

		[[nodiscard]] bool HitTest(int axis, D2D1_POINT_2F point) const {
			const Slot& slot = slots_[static_cast<std::size_t>(axis)];
			if (slot.bar == nullptr || !hostVisible_ || !HitBand(axis, point)) {
				return false;
			}
			return slot.bar->Overflow() && slot.bar->VisibleForTest();
		}

		// 命中轴：竖优先（右下角归竖条）。
		[[nodiscard]] int HitAxis(D2D1_POINT_2F point) const {
			if (HitTest(0, point)) {
				return 0;
			}
			if (HitTest(1, point)) {
				return 1;
			}
			return -1;
		}

		[[nodiscard]] static bool NearlySameRect(const D2D1_RECT_F& lhs, const D2D1_RECT_F& rhs) {
			return std::fabs(lhs.left - rhs.left) <= 0.01f
				&& std::fabs(lhs.top - rhs.top) <= 0.01f
				&& std::fabs(lhs.right - rhs.right) <= 0.01f
				&& std::fabs(lhs.bottom - rhs.bottom) <= 0.01f;
		}

		::ui::detail::LayerHost* host_ = nullptr;
		Options options_{};
		detail::ScrollBar* bar_ = nullptr;   // 旧单条读数的兼容别名（= 首个挂载的条）
		D2D1_RECT_F hostBounds_{};
		bool hostBoundsValid_ = false;
		bool hostVisible_ = true;
		std::array<Slot, 2> slots_{};
	};

} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_SCROLL_LANE_HPP
