#pragma once

// R39/R40：全库**唯一**滚动条实现 `ui::ScrollBar`。
//
// 所有可滚动控件（TreeView / ListBox / Table / VirtualScrollView / ComboBox / ScrollArea /
// ChipStrip / ImageFrame）都实现 `ScrollableContent`（ContentHeight/ViewportHeight/ScrollY/SetScrollY），
// 调 `ScrollBar::Bind(content)`；控件**不再自绘/自算 thumb**。
//
// 外观：竖/横宽 10 DIP（hover 视觉 12，不改布局）、thumb 最小 24、圆角 full、
//       track=muted 30%、thumb=muted-foreground 45%/hover 65%（取 ThemeTokens，不写死）。
// 显示（R38）：**自动隐藏**——内容溢出时默认 opacity=0；指针进入宿主（含预留带）、滚轮、
//       拖动 thumb、焦点进入、键盘 PageUp/Down/Home/End 才淡入 150ms；最后一次活动后
//       保持可见 800ms，再 200ms 淡出到 0。`alwaysVisible=true`（显式）才常驻。
//       opacity 同时作用于 track/thumb/hover 加粗（R7 同 alpha）；不可见时零命中。
// 交互：thumb 拖动 1:1 跟手（R34：指针绝对位置 − 抓取偏移）、点 track 翻一页（=viewport 高）、
//       Shift+点跳转、命中外扩 2px（R15）。
// overlay：`overlay=true`（默认）时条浮在内容上、内容宽度不扣；此时**轨道区点击穿透到内容**
//       （只有 thumb 可拖），控件据此把行点击交给内容；`overlay=false` 时控件把内容宽度扣
//       10 DIP，轨道区由滚动条独占（点轨道翻页）。路由由控件完成（见 ListBox/Table/VirtualListView）。
//
// 线程契约：只在渲染/输入线程使用（与所有控件一致）；无锁、无跨线程投递。

#include "ui/components/common.hpp"
#include "ui/components/text_layout_cache.hpp"
#include "ui/core/ui_component.hpp"
#include "ui/theme.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

#include <d2d1_1.h>

namespace fusion::ui {

	// R41：滚动条外观以原 ui_gallery 截图为基准（细、浅灰、full 圆角、track ≈ 不可见）。
	// 数值来自 gallery 裁剪图量取：thumb 6 DIP、居中在 10 DIP 预留带内、无描边、无 track 底。
	inline constexpr float kThumbWidthDip = 6.0f;
	inline constexpr float kThumbRadius = 999.0f;          // full（取短边一半）
	inline constexpr float kTrackAlpha = 0.0f;             // gallery 的 track 不可见
	inline constexpr float kThumbAlpha = 1.0f;
	inline constexpr std::uint32_t kThumbColor = 0xC8C8CC;       // light
	inline constexpr std::uint32_t kThumbHoverColor = 0xB4B4BA;  // light hover（只变深，不改宽）
	inline constexpr std::uint32_t kThumbColorDark = 0xA1A1AA;   // dark
	inline constexpr std::uint32_t kThumbHoverColorDark = 0xC4C4C8;

	// 可滚动内容契约（R24）：控件实现它，滚动条只负责"显示 + 改 ScrollY"。
	class ScrollableContent {
	public:
		virtual ~ScrollableContent() = default;
		[[nodiscard]] virtual float ContentHeight() const = 0;
		[[nodiscard]] virtual float ViewportHeight() const = 0;
		[[nodiscard]] virtual float ScrollY() const = 0;
		virtual void SetScrollY(float value) = 0;
		// 点轨道翻页：direction = +1（向下/向右）/ -1（向上/向左）。翻页步长 = 一整个视口。
		virtual void OnScrollbarPage(int direction) {
			SetScrollY(ScrollY() + static_cast<float>(direction) * (std::max)(1.0f, ViewportHeight()));
		}
		// 内容自己滚了（滚轮/键盘）：滚动条据此延长"保持可见 800ms"。
		virtual void OnScrollbarReveal() {}
	};

	namespace detail {

		class ScrollBar final : public UIComponent {
		public:
			struct Options {
				bool vertical = true;
				bool overlay = true;
				float thickness = 10.0f;
				float minThumb = 24.0f;
				// R38：默认自动隐藏；只有显式 true 才常驻可见。
				bool alwaysVisible = false;
			};

			explicit ScrollBar(Options options = {})
				: options_(options) {
				options_.thickness = (std::clamp)(options_.thickness, 6.0f, 20.0f);
				options_.minThumb = (std::clamp)(options_.minThumb, 16.0f, 96.0f);
				alwaysVisible_ = options_.alwaysVisible;
				RegisterAnimationSlot(L"scrollbarReveal", 0.0f);
				RegisterAnimationSlot(L"scrollbarHover", 0.0f);
			}

			// ---- 绑定 ----
			void Bind(ScrollableContent* content) {
				content_ = content;
				// R38：绑定不等于"用户活动"——默认 opacity=0，等 hover/滚轮/拖动/焦点再淡入。
				UpdateRevealAnimation(VisibleTarget());
			}
			[[nodiscard]] ScrollableContent* Content() const { return content_; }
			[[nodiscard]] bool Vertical() const { return options_.vertical; }

			// ---- 状态（对外可观测）----
			[[nodiscard]] bool Overflow() const {
				if (content_ == nullptr) {
					return false;
				}
				return content_->ContentHeight() > content_->ViewportHeight() + 0.5f;
			}
			[[nodiscard]] float Normalized() const {
				if (content_ == nullptr) {
					return 0.0f;
				}
				const float maxScroll = MaxScroll();
				return maxScroll > 0.01f ? (std::clamp)(content_->ScrollY() / maxScroll, 0.0f, 1.0f) : 0.0f;
			}
			[[nodiscard]] float RevealOpacity() const {
				return AnimationSlotValue(L"scrollbarReveal", 0.0f);
			}
			[[nodiscard]] float HoverProgress() const {
				return AnimationSlotValue(L"scrollbarHover", 0.0f);
			}
			[[nodiscard]] float EffectiveWidth() const {
				// R41/R42：hover 不改宽，只改 thumb/track 透明度（10 DIP 恒定）。
				return options_.thickness;
			}
			// R35：内容必须预留的条宽（固定 10 DIP；hover 12 只影响绘制，不影响布局）。
			[[nodiscard]] float ReserveExtent() const { return options_.thickness; }
			[[nodiscard]] D2D1_RECT_F TrackRect() const {
				// 与 text_layout_cache.hpp 的 DrawRadixScrollbar 几何一致：
				// edgePadding=2、inset=2、thickness=10。
				const float width = EffectiveWidth();
				if (options_.vertical) {
					const float right = bounds_.right - 2.0f;
					return D2D1::RectF(right - width, bounds_.top + 2.0f, right, bounds_.bottom - 2.0f);
				}
				const float bottom = bounds_.bottom - 2.0f;
				return D2D1::RectF(bounds_.left + 2.0f, bottom - width, bounds_.right - 2.0f, bottom);
			}
			[[nodiscard]] float TrackLength() const {
				const D2D1_RECT_F track = TrackRect();
				return (std::max)(1.0f, options_.vertical ? (track.bottom - track.top) : (track.right - track.left));
			}
			[[nodiscard]] float ThumbLength() const {
				if (content_ == nullptr) {
					return (std::min)(options_.minThumb, TrackLength());
				}
				const float content = (std::max)(1.0f, content_->ContentHeight());
				const float viewport = (std::max)(1.0f, content_->ViewportHeight());
				const float track = TrackLength();
				const float minimum = (std::min)(options_.minThumb, track);
				return (std::clamp)(track * (viewport / content), minimum, track);
			}
			[[nodiscard]] D2D1_RECT_F ThumbRect() const {
				const D2D1_RECT_F track = TrackRect();
				const float length = ThumbLength();
				const float extent = options_.vertical ? (track.bottom - track.top) : (track.right - track.left);
				const float travel = (std::max)(0.0f, extent - length);
				const float start = (options_.vertical ? track.top : track.left) + Normalized() * travel;
				if (options_.vertical) {
					return D2D1::RectF(track.left, start, track.right, start + length);
				}
				return D2D1::RectF(start, track.top, start + length, track.bottom);
			}
			[[nodiscard]] float ThumbTravel() const {
				return (std::max)(0.0f, TrackLength() - ThumbLength());
			}
			// 命中：thumb / track / 外扩 2 DIP（R15：用 LocalPoint 后的本地坐标）。
			[[nodiscard]] bool HitBar(D2D1_POINT_2F local) const {
				if (content_ == nullptr || !Overflow() || RevealOpacity() <= 0.02f) {
					return false;
				}
				const D2D1_RECT_F track = TrackRect();
				if (options_.vertical) {
					return local.x >= track.left - 2.0f && local.x <= track.right + 2.0f
						&& local.y >= track.top && local.y <= track.bottom;
				}
				return local.y >= track.top - 2.0f && local.y <= track.bottom + 2.0f
					&& local.x >= track.left && local.x <= track.right;
			}
			[[nodiscard]] bool HitThumb(D2D1_POINT_2F local) const {
				if (!HitBar(local)) {
					return false;
				}
				const D2D1_RECT_F thumb = ThumbRect();
				if (options_.vertical) {
					return local.y >= thumb.top - 2.0f && local.y <= thumb.bottom + 2.0f;
				}
				return local.x >= thumb.left - 2.0f && local.x <= thumb.right + 2.0f;
			}

			// ---- 动作 ----
			void ScrollTo(float normalized) {
				if (content_ == nullptr) {
					return;
				}
				content_->SetScrollY((std::clamp)(normalized, 0.0f, 1.0f) * MaxScroll());
				TouchReveal();
				MarkContentChanged();
			}
			void ScrollByPixels(float dy) {
				if (content_ == nullptr) {
					return;
				}
				content_->SetScrollY(content_->ScrollY() + dy);
				TouchReveal();
				MarkContentChanged();
			}
			void TouchReveal() {
				revealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(800);
				UpdateRevealAnimation(VisibleTarget());
				MarkContentChanged();
			}
			// R38：指针进入/离开宿主（整个控件，不只是条带）。进入即淡入；离开后
			// 保留 TouchReveal 的 800ms，再由 Render 里的 200ms 淡出。
			void SetHostHovered(bool hovered) {
				if (hostHovered_ == hovered) {
					return;
				}
				hostHovered_ = hovered;
				if (hovered) {
					TouchReveal();
				}
				UpdateRevealAnimation(VisibleTarget());
				MarkContentChanged();
			}
			[[nodiscard]] bool HostHovered() const { return hostHovered_; }
			// R38：焦点进入宿主也淡入（键盘 PageUp/Down 前先拿到焦点）。
			void SetFocused(bool focused) {
				if (focused_ == focused) {
					return;
				}
				focused_ = focused;
				if (focused) {
					TouchReveal();
				}
				UpdateRevealAnimation(VisibleTarget());
				MarkContentChanged();
			}
			// R38 例外：显式常驻。默认 false（自动隐藏）。
			void SetAlwaysVisible(bool visible) {
				if (alwaysVisible_ == visible) {
					return;
				}
				alwaysVisible_ = visible;
				if (visible) {
					TouchReveal();
				}
				UpdateRevealAnimation(VisibleTarget());
				MarkContentChanged();
			}
			[[nodiscard]] bool AlwaysVisible() const { return alwaysVisible_; }
			// 当前是否应当可见（R38：溢出 && 有活动）。Render/命中都以它为准。
			[[nodiscard]] bool VisibleTarget() const {
				if (!Overflow()) {
					return false;
				}
				return alwaysVisible_ || hostHovered_ || focused_ || dragging_ || RevealActive();
			}
			[[nodiscard]] ::ui::Connection OnScroll(std::function<void(float)> callback) {
				return onScroll_.Connect(std::move(callback));
			}

			// ---- 组件接口 ----
			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return false; }
			bool SupportsCachedRendering() const override { return false; }
			bool WantsFrameTick() const override {
				// 淡出最后一帧：RevealOpacity>0.01 时也要继续 tick，否则 800ms 保持到期后
				// 没人再触发 200ms 淡出（条会卡在 1）。
				return IsAnimating() || RevealActive() || dragging_ || RevealOpacity() > 0.01f;
			}
			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				return HitBar(point) ? CursorKind::Arrow : CursorKind::Arrow;
			}

			void Render(ID2D1DeviceContext* context) override {
				if (context == nullptr || content_ == nullptr) {
					return;
				}
				// R38：自动隐藏——溢出但闲置时 opacity=0；只有活动（hover/滚轮/拖动/焦点）才淡入。
				const bool revealWanted = VisibleTarget();
				UpdateRevealAnimation(revealWanted);
				const float opacity = RevealOpacity();
				if (opacity <= 0.01f) {
					return;
				}
				::ui::ThemeTokens tokens = ResolveTokens();
				// R41/R42：绘制只走 gallery 的原始实现 RenderStandardScrollbar/DrawRadixScrollbar
				// （thumb 0.62/0.74/0.84、track 0.14/0.18/0.22、full 圆角、10 DIP）。
				ScrollbarState state{ options_.vertical ? ScrollOrientation::Vertical : ScrollOrientation::Horizontal };
				state.viewport = bounds_;
				state.contentExtent = content_->ContentHeight();
				state.offset = content_->ScrollY();
				state.inset = 2.0f;
				state.edgePadding = 2.0f;
				state.baseThickness = options_.thickness;
				state.hoverThickness = options_.thickness;   // R41：hover 不改宽
				state.minThumbExtent = options_.minThumb;
				state.hovered = hovered_ || hostHovered_;
				state.dragging = dragging_;
				RenderStandardScrollbar(context, state, tokens.mutedForeground, tokens.muted, opacity);
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				hovered_ = hovered;
				if (hovered) {
					TouchReveal();
				}
				UpdateHoverAnimation(hovered ? 1.0f : 0.0f);
				UpdateRevealAnimation(VisibleTarget());
				MarkContentChanged();
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				if (content_ == nullptr || !Overflow()) {
					return;
				}
				const D2D1_POINT_2F local = LocalPoint(point);
				if (!HitBar(local)) {
					return;
				}
				UIComponent::OnPointerDown(point);
				TouchReveal();
				const D2D1_RECT_F thumb = ThumbRect();
				const float axis = Axis(local);
				const float thumbStart = options_.vertical ? thumb.top : thumb.left;
				if (axis >= thumbStart - 2.0f && axis <= (options_.vertical ? thumb.bottom : thumb.right) + 2.0f) {
					// R34：记抓取偏移，拖动时用"指针绝对位置 − 抓取偏移"定位 thumb。
					dragging_ = true;
					dragOffset_ = axis - thumbStart;
					hovered_ = true;
					return;
				}
				// 点轨道：Shift+点跳转，否则翻一页（步长 = viewport 高度/宽度）。
				const D2D1_RECT_F track = TrackRect();
				if (shiftHeld_) {
					const float start = options_.vertical ? track.top : track.left;
					const float ratio = (axis - start) / TrackLength();
					ScrollTo(ratio);
				}
				else {
					content_->OnScrollbarPage(axis < thumbStart ? -1 : 1);
					TouchReveal();
					onScroll_.Emit(Normalized());
					MarkContentChanged();
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				const D2D1_POINT_2F local = LocalPoint(point);
				if (dragging_ && content_ != nullptr) {
					TouchReveal();
					const float travel = ThumbTravel();
					if (travel > 1.0f) {
						const D2D1_RECT_F track = TrackRect();
						const float start = options_.vertical ? track.top : track.left;
						const float desired = Axis(local) - dragOffset_;
						const float ratio = (std::clamp)((desired - start) / travel, 0.0f, 1.0f);
						content_->SetScrollY(ratio * MaxScroll());
						onScroll_.Emit(Normalized());
					}
					MarkContentChanged();
					return;
				}
				const bool inside = HitBar(local);
				if (inside != hovered_) {
					hovered_ = inside;
					UpdateHoverAnimation(inside ? 1.0f : 0.0f);
					MarkContentChanged();
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				dragging_ = false;
				UIComponent::OnPointerUp(point);
			}

			// 内容滚轮/键盘滚了以后，滚动条延长显示并同步（R24 双向同步）。
			void ContentScrolled() {
				TouchReveal();
				MarkContentChanged();
			}

			void SetShiftHeld(bool held) { shiftHeld_ = held; }

			void OnAttachAnimations() override {
				// 槽在构造期已注册；这里只需要保证被宿主收养后仍然可用。
			}

			// ---- 观测（scrollbar_<control>.txt）----
			[[nodiscard]] bool VisibleForTest() const { return Overflow() && RevealOpacity() > 0.02f; }
			[[nodiscard]] float ThumbLengthForTest() const { return ThumbLength(); }
			[[nodiscard]] float TrackLengthForTest() const { return TrackLength(); }
			[[nodiscard]] float OpacityForTest() const { return RevealOpacity(); }
			[[nodiscard]] bool DraggingForTest() const { return dragging_; }
			[[nodiscard]] bool HoveredForTest() const { return hovered_; }
			[[nodiscard]] float WidthForTest() const { return EffectiveWidth(); }
			[[nodiscard]] float MaxScrollForTest() const { return MaxScroll(); }
			[[nodiscard]] float NormalizedForTest() const { return Normalized(); }
			[[nodiscard]] float ThumbOpacityForTest() const {
				// R41：0.62 / hover 0.74 / drag 0.84（与 DrawRadixScrollbar 对齐）。
				if (dragging_) {
					return 0.84f;
				}
				return 0.62f + 0.12f * HoverProgress();
			}
			// R38 取证：保持窗口是否仍打开（800ms）、当前是否应可见。
			[[nodiscard]] bool RevealHoldActiveForTest() const { return RevealActive(); }
			[[nodiscard]] bool HostHoveredForTest() const { return hostHovered_; }
			[[nodiscard]] float ThicknessForTest() const { return options_.thickness; }
			// 验收夹具：把条强制拉回闲置（真实鼠标停在控件上时的外部干扰），只用于自检。
			void ForceIdleForTest() {
				hostHovered_ = false;
				focused_ = false;
				dragging_ = false;
				hovered_ = false;
				revealUntil_ = {};
				AnimateSlot(L"scrollbarReveal", 0.0f, 0.001);
				MarkContentChanged();
			}

		private:
			[[nodiscard]] float Axis(D2D1_POINT_2F local) const {
				return options_.vertical ? local.y : local.x;
			}
			[[nodiscard]] float MaxScroll() const {
				if (content_ == nullptr) {
					return 0.0f;
				}
				return (std::max)(0.0f, content_->ContentHeight() - content_->ViewportHeight());
			}
			[[nodiscard]] bool RevealActive() const {
				return revealUntil_ > std::chrono::steady_clock::now();
			}
			[[nodiscard]] ::ui::ThemeTokens ResolveTokens() const {
				return ::ui::detail::GlobalThemeTokens();
			}
			void UpdateRevealAnimation(bool visible) {
				const float target = visible ? 1.0f : 0.0f;
				if (std::fabs(AnimationSlotValue(L"scrollbarReveal", 0.0f) - target) < 0.001f) {
					return;
				}
				// R23：淡入 150ms / 淡出 200ms。
				AnimateSlot(L"scrollbarReveal", target, visible ? 0.15 : 0.20);
			}
			void UpdateHoverAnimation(float target) {
				if (std::fabs(HoverProgress() - target) < 0.001f) {
					return;
				}
				AnimateSlot(L"scrollbarHover", target, 0.09);
			}

			Options options_;
			ScrollableContent* content_ = nullptr;
			bool hovered_ = false;
			bool dragging_ = false;
			bool shiftHeld_ = false;
			// R38：宿主指针/焦点/显式常驻（默认全部 false = 自动隐藏）。
			bool hostHovered_ = false;
			bool focused_ = false;
			bool alwaysVisible_ = false;
			float dragOffset_ = 0.0f;
			std::chrono::steady_clock::time_point revealUntil_{};
			::ui::Signal<float> onScroll_;
		};

		// 旧名兼容（R39 迁移期）：实现只有 ScrollBar 这一个类。
		using UnifiedScrollBar = ScrollBar;

	} // namespace detail
} // namespace fusion::ui