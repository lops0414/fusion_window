#pragma once

// R24：统一滚动条 `ui::ScrollBar` 的实现（唯一 thumb/track/拖动/翻页/淡入淡出实现）。
//
// 所有可滚动控件（TreeView / ListBox / Table / VirtualScrollView / ScrollView）都实现
// `ScrollableContent`（ContentHeight/ViewportHeight/ScrollY/SetScrollY），把自己的内容
// 交给 `detail::UnifiedScrollBar::Bind(content)`；控件**不再自绘/自算 thumb**。
//
// 外观：竖宽 10 DIP（hover 12）、thumb 最小 24、圆角 full、
//       track=muted 30%、thumb=muted-foreground 45%/hover 65%（取 ThemeTokens，不写死）。
// 显示：内容溢出才显示（淡入 150ms），不溢出淡出 200ms（R23）；滚动后额外保持可见 800ms。
// 交互：thumb 拖动 1:1 跟手（R34：指针绝对位置 − 抓取偏移）、点 track 翻一页（=viewport 高）、
//       Shift+点跳转、命中外扩 2px（R15）。
// overlay：`overlay=true`（默认）时条浮在内容上、内容宽度不扣；此时**轨道区点击穿透到内容**
//       （只有 thumb 可拖），控件据此把行点击交给内容；`overlay=false` 时控件把内容宽度扣
//       10 DIP，轨道区由滚动条独占（点轨道翻页）。路由由控件完成（见 ListBox/Table/VirtualListView）。
//
// 线程契约：只在渲染/输入线程使用（与所有控件一致）；无锁、无跨线程投递。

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

	// 可滚动内容契约（R24）：控件实现它，滚动条只负责"显示 + 改 ScrollY"。
	class ScrollableContent {
	public:
		virtual ~ScrollableContent() = default;
		[[nodiscard]] virtual float ContentHeight() const = 0;
		[[nodiscard]] virtual float ViewportHeight() const = 0;
		[[nodiscard]] virtual float ScrollY() const = 0;
		virtual void SetScrollY(float value) = 0;
		// 点轨道翻页：direction = +1（向下）/ -1（向上）。翻页步长 = 一整个视口
		// （R24 验收：点轨道后位置差 = viewport 高度 ±1px）。
		virtual void OnScrollbarPage(int direction) {
			SetScrollY(ScrollY() + static_cast<float>(direction) * (std::max)(1.0f, ViewportHeight()));
		}
		// 内容自己滚了（滚轮/键盘）：滚动条据此延长"保持可见 800ms"。
		virtual void OnScrollbarReveal() {}
	};

	namespace detail {

		class UnifiedScrollBar final : public UIComponent {
		public:
			struct Options {
				bool vertical = true;
				bool overlay = true;
				float thickness = 10.0f;
				float minThumb = 24.0f;
			};

			explicit UnifiedScrollBar(Options options = {})
				: options_(options) {
				options_.thickness = (std::clamp)(options_.thickness, 6.0f, 20.0f);
				options_.minThumb = (std::clamp)(options_.minThumb, 16.0f, 96.0f);
				RegisterAnimationSlot(L"scrollbarReveal", 0.0f);
				RegisterAnimationSlot(L"scrollbarHover", 0.0f);
			}

			// ---- 绑定 ----
			void Bind(ScrollableContent* content) {
				content_ = content;
				TouchReveal();
			}
			[[nodiscard]] ScrollableContent* Content() const { return content_; }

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
				return options_.thickness + 2.0f * HoverProgress();
			}
			// R35：内容必须预留的条宽（固定 10 DIP；hover 12 只影响绘制，不影响布局）。
			[[nodiscard]] float ReserveExtent() const { return options_.thickness; }
			[[nodiscard]] D2D1_RECT_F TrackRect() const {
				const float width = EffectiveWidth();
				const float right = bounds_.right - 1.0f;
				return D2D1::RectF(right - width, bounds_.top + 2.0f, right, bounds_.bottom - 2.0f);
			}
			[[nodiscard]] float TrackLength() const {
				const D2D1_RECT_F track = TrackRect();
				return (std::max)(1.0f, track.bottom - track.top);
			}
			[[nodiscard]] float ThumbLength() const {
				if (content_ == nullptr) {
					return (std::min)(options_.minThumb, TrackLength());
				}
				const float content = (std::max)(1.0f, content_->ContentHeight());
				const float viewport = (std::max)(1.0f, content_->ViewportHeight());
				const float track = TrackLength();
				// 轨道可能比 minThumb 还短（嵌入式小列表）：先夹上界，避免 clamp(lo>hi) 未定义。
				const float minimum = (std::min)(options_.minThumb, track);
				return (std::clamp)(track * (viewport / content), minimum, track);
			}
			[[nodiscard]] D2D1_RECT_F ThumbRect() const {
				const D2D1_RECT_F track = TrackRect();
				const float length = ThumbLength();
				const float travel = (std::max)(0.0f, (track.bottom - track.top) - length);
				const float top = track.top + Normalized() * travel;
				return D2D1::RectF(track.left, top, track.right, top + length);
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
				return local.x >= track.left - 2.0f && local.x <= track.right + 2.0f
					&& local.y >= track.top && local.y <= track.bottom;
			}
			[[nodiscard]] bool HitThumb(D2D1_POINT_2F local) const {
				if (!HitBar(local)) {
					return false;
				}
				const D2D1_RECT_F thumb = ThumbRect();
				return local.y >= thumb.top - 2.0f && local.y <= thumb.bottom + 2.0f;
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
				MarkContentChanged();
			}
			[[nodiscard]] ::ui::Connection OnScroll(std::function<void(float)> callback) {
				return onScroll_.Connect(std::move(callback));
			}

			// ---- 组件接口 ----
			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return false; }
			bool SupportsCachedRendering() const override { return false; }
			bool WantsFrameTick() const override { return IsAnimating() || RevealActive() || dragging_; }
			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				return HitBar(point) ? CursorKind::Arrow : CursorKind::Arrow;
			}

			void Render(ID2D1DeviceContext* context) override {
				if (context == nullptr || content_ == nullptr) {
					return;
				}
				// R24：内容溢出即显示（淡入 150ms）；不溢出淡出 200ms。滚动后额外保持 800ms。
				const bool overflow = Overflow();
				const bool revealWanted = overflow || dragging_ || RevealActive();
				UpdateRevealAnimation(revealWanted);
				const float opacity = RevealOpacity();
				if (opacity <= 0.01f) {
					return;
				}
				const D2D1_RECT_F track = TrackRect();
				::ui::ThemeTokens tokens = ResolveTokens();
				// track：muted 30% × 淡入淡出
				context->FillRoundedRectangle(
					D2D1::RoundedRect(track, track.right - track.left, track.right - track.left),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens.muted, 0.30f * opacity));
				// thumb：muted-foreground 45% / hover 65%
				const D2D1_RECT_F thumb = ThumbRect();
				const float thumbAlpha = (0.45f + 0.20f * HoverProgress()) * opacity;
				context->FillRoundedRectangle(
					D2D1::RoundedRect(thumb, (thumb.right - thumb.left) * 0.5f, (thumb.right - thumb.left) * 0.5f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens.mutedForeground, thumbAlpha));
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				hovered_ = hovered;
				UpdateHoverAnimation(hovered ? 1.0f : 0.0f);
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
				if (local.y >= thumb.top - 2.0f && local.y <= thumb.bottom + 2.0f) {
					// R34：记抓取偏移，拖动时用"指针绝对位置 − 抓取偏移"定位 thumb。
					dragging_ = true;
					dragOffset_ = local.y - thumb.top;
					hovered_ = true;
					return;
				}
				// 点轨道：Shift+点跳转，否则翻一页（步长 = viewport 高度）。
				const D2D1_RECT_F track = TrackRect();
				if (shiftHeld_) {
					const float ratio = (local.y - track.top) / TrackLength();
					ScrollTo(ratio);
				}
				else {
					content_->OnScrollbarPage(local.y < thumb.top ? -1 : 1);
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
						const float desiredTop = local.y - dragOffset_;
						const float ratio = (std::clamp)((desiredTop - track.top) / travel, 0.0f, 1.0f);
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
			[[nodiscard]] float ThumbOpacityForTest() const { return 0.45f + 0.20f * HoverProgress(); }

		private:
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
			float dragOffset_ = 0.0f;
			std::chrono::steady_clock::time_point revealUntil_{};
			::ui::Signal<float> onScroll_;
		};

	} // namespace detail
} // namespace fusion::ui