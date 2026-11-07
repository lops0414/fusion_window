#pragma once

// ChipStrip：横向胶囊标签串。

#include "ui/components/list_box.hpp"
#include "ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class ChipStrip final : public UIComponent {
		public:
			ChipStrip(std::wstring label,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				ComPtr<IDWriteTextFormat> captionFormat,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				std::vector<std::wstring> items)
				: label_(std::move(label)), dwriteFactory_(std::move(dwriteFactory)), format_(std::move(format)), captionFormat_(std::move(captionFormat)), surfaceColor_(surfaceColor), accentColor_(accentColor), outlineColor_(outlineColor), textColor_(textColor), labelStyle_(MakeTextStyleProperty(CaptureTextStyle(captionFormat_.Get(), textColor_), [this]() { labelStyleOverride_ = true; MarkContentChanged(); })), itemStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor_), [this]() { itemStyleOverride_ = true; MarkContentChanged(); })), items_(std::move(items)) {
				// 表面：旧硬编码是 `RoundedRect(viewport, 12, 12)` + 1px 描边，内容四边内缩 8。
				// 现在统一成一份 SurfaceStyle；胶囊内部高亮与滚动条仍是硬编码（见 Render）。
				surface_ = SurfaceStyle::Uniform(1.0f, outlineColor, 12.0f,
					EdgeInsets{ 8.0f, 8.0f, 8.0f, 8.0f });
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || embeddedBar_.IsAnimating(); }
			bool WantsFrameTick() const override {
				return IsAnimating() || ScrollRevealActive() || ScrollBarOpacity() > 0.01f || scrollBarHovered_ || draggingScroll_;
			}

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"scrollbarVisibility", 0.0f);
				// 每个胶囊一个 0..1 的选中权重：切换时旧的淡出、新的淡入，
				// 只改底色 alpha，不动布局/尺寸，因此不会触发静态段重录。
				for (size_t index = 0; index < items_.size(); ++index) {
					RegisterAnimationSlot(SelectionKey(index), index == selectedIndex_ ? 1.0f : 0.0f);
				}
				embeddedBar_.AttachAnimationSystem(animator_);
			}

			static std::wstring SelectionKey(size_t index) {
				return L"chipSelection" + std::to_wstring(index);
			}

			void Render(ID2D1DeviceContext* context) override {
				DrawStyledText(context, dwriteFactory_.Get(), captionFormat_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, labelStyleOverride_ ? labelStyle_->color : textColor_), label_, D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + 18.0f), labelStyleOverride_ ? &labelStyle_.Get() : nullptr);
				UpdateScrollBarAnimation(ShouldRevealScrollBar());
				const bool showScroll = NeedsScrollBar();
				const bool renderScroll = showScroll || ScrollBarOpacity() > 0.01f;
				const D2D1_RECT_F surfaceBounds = D2D1::RectF(bounds_.left, bounds_.top + 22.0f, bounds_.right, bounds_.bottom);
				// 表面：填充 + 边框由 SurfaceStyle 驱动；焦点时描边 1→2、alpha 0.45→0.9。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, surfaceBounds, frame,
					PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				DrawSurfaceBorder(context, surfaceBounds,
					frame.Scaled(1.0f + FocusProgress(), 0.45f + 0.45f * FocusProgress()),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));
				// 胶囊轨道是 HitChip 的命中契约，继续用旧常量（SurfaceStyle 只驱动外表）；
				// 内容裁剪视区则由 SurfaceViewport 推导。
				D2D1_RECT_F contentViewport = SurfaceViewport(surfaceBounds, frame);
				if (renderScroll) {
					contentViewport.bottom -= kScrollGutter;
				}
				context->PushAxisAlignedClip(contentViewport, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				float x = surfaceBounds.left + 12.0f - scrollOffset_;
				const float laneHeight = (std::max)(1.0f, (surfaceBounds.bottom - surfaceBounds.top) - (renderScroll ? kScrollGutter : 0.0f));
				for (size_t index = 0; index < items_.size(); ++index) {
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), items_[index], itemStyleOverride_ ? &itemStyle_.Get() : nullptr);
					const float pillWidth = PillWidthFor(metrics.widthIncludingTrailingWhitespace);
					const float pillHeight = PillHeightFor(laneHeight, metrics.height);
					const float pillTop = surfaceBounds.top + (std::max)(8.0f, std::floor((laneHeight - pillHeight) * 0.5f));
					const D2D1_RECT_F pill = D2D1::RectF(x, pillTop, x + pillWidth, pillTop + pillHeight);
					const float textHeight = (std::max)(metrics.height, detail::kLineHeight);
					// 文字再高也不能被胶囊底部切掉：居中偏移夹在 [0, 胶囊高 - 一行] 里。
					const float textTop = pill.top + (std::clamp)(std::floor(((pill.bottom - pill.top) - textHeight) * 0.5f), 0.0f, (std::max)(0.0f, (pill.bottom - pill.top) - textHeight));
					const D2D1_RECT_F textRect = D2D1::RectF(pill.left + 14.0f, textTop, pill.right - 14.0f, textTop + textHeight + 1.0f);
					const float selection = (std::clamp)(AnimationSlotValue(SelectionKey(index), index == selectedIndex_ ? 1.0f : 0.0f), 0.0f, 1.0f);
					context->FillRoundedRectangle(D2D1::RoundedRect(pill, 999.0f, 999.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.08f + 0.10f * selection));
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, itemStyleOverride_ ? itemStyle_->color : textColor_), items_[index], textRect, itemStyleOverride_ ? &itemStyle_.Get() : nullptr);
					x += pillWidth + 12.0f;
				}
				context->PopAxisAlignedClip();
				if (renderScroll) {
					const auto state = MakeScrollState();
					const float ext = state.contentExtent > 0.01f ? state.contentExtent : 1.0f;
					const float vp = state.viewport.right - state.viewport.left;
					embeddedBar_.bounds = state.viewport;
					embeddedBar_.SetPageSize((std::clamp)(vp / ext, 0.05f, 1.0f));
					embeddedBar_.SetInset(state.inset);
					embeddedBar_.SetEdgePadding(state.edgePadding);
					embeddedBar_.SetVisibilityOpacity(ScrollBarOpacity());
					embeddedBar_.SetExternalState(state.hovered, state.dragging);
					embeddedBar_.ApplyExternalValue(state.MaxOffset() > 0.01f ? state.offset / state.MaxOffset() : 0.0f);
					embeddedBar_.Render(context);
				}
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				if (NeedsScrollBar() && MakeScrollState().HitThumb(point)) {
					draggingScroll_ = true;
					AssignAndDirty(scrollBarHovered_, true);
					TouchScrollReveal();
					dragOriginX_ = point.x;
					originScrollOffset_ = scrollOffset_;
					return;
				}
				const auto hit = HitChip(point);
				if (hit) {
					if (selectedIndex_ != *hit) {
						selectedIndex_ = *hit;
						for (size_t index = 0; index < items_.size(); ++index) {
							AnimateSlot(SelectionKey(index), index == selectedIndex_ ? 1.0f : 0.0f, 0.16, 0.3, 0.3);
						}
					}
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				if (draggingScroll_ && NeedsScrollBar()) {
					TouchScrollReveal();
					const auto state = MakeScrollState();
					const auto track = state.TrackBounds();
					const auto thumb = state.ThumbBounds();
					const float travel = (std::max)(1.0f, (track.right - track.left) - (thumb.right - thumb.left));
					const float nextOffset = (std::clamp)(originScrollOffset_ + (point.x - dragOriginX_) * (MaxScrollOffset() / travel), 0.0f, MaxScrollOffset());
					if (!NearlyEqual(nextOffset, scrollOffset_, 0.05f)) {
						scrollOffset_ = nextOffset;
						MarkCacheDirty();
					}
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				draggingScroll_ = false;
				AssignAndDirty(scrollBarHovered_, NeedsScrollBar() && MakeScrollState().HitTrack(point));
				if (scrollBarHovered_) {
					TouchScrollReveal();
				}
				UIComponent::OnPointerUp(point);
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered && !draggingScroll_) {
					AssignAndDirty(scrollBarHovered_, false);
				}
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!PointInRect(bounds_, point) || !NeedsScrollBar()) {
					return false;
				}
				const float previous = scrollOffset_;
				scrollOffset_ = (std::clamp)(scrollOffset_ + (delta > 0 ? -26.0f : 26.0f), 0.0f, MaxScrollOffset());
				const bool changed = !NearlyEqual(previous, scrollOffset_, 0.05f);
				if (changed) {
					MarkCacheDirty();
					TouchScrollReveal();
				}
				return changed;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				const float previous = scrollOffset_;
				if (key == VK_LEFT) scrollOffset_ = (std::max)(0.0f, scrollOffset_ - 24.0f);
				if (key == VK_RIGHT) scrollOffset_ = (std::min)(MaxScrollOffset(), scrollOffset_ + 24.0f);
				if (!NearlyEqual(previous, scrollOffset_, 0.05f)) {
					MarkCacheDirty();
				}
			}

		private:
			float ScrollBarOpacity() const {
				return AnimationSlotValue(L"scrollbarVisibility", 0.0f);
			}

			bool ScrollRevealActive() const {
				return scrollRevealUntil_ > std::chrono::steady_clock::now();
			}

			void TouchScrollReveal() const {
				scrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(900);
			}

			bool ShouldRevealScrollBar() const {
				return NeedsScrollBar() && (draggingScroll_ || scrollBarHovered_ || ScrollRevealActive());
			}

			void UpdateScrollBarAnimation(bool visible) {
				if (visible == scrollBarVisibleTarget_) {
					return;
				}
				scrollBarVisibleTarget_ = visible;
				AnimateSlotLinear(L"scrollbarVisibility", visible ? 1.0f : 0.0f, 0.16);
			}

			bool NeedsScrollBar() const {
				return MaxScrollOffset() > 1.0f;
			}

			// 胶囊尺寸的唯一来源。Render / ContentWidth / HitChip 必须都走这里，
			// 否则"画出来的"和"点得到的"会分叉。
			//
			// 宽度：文字左右各留 14px。这里用 +30 而不是 +28，多给 2px 余量——
			// 正好相等时最后半个字形会因为像素取整被裁掉（窄窗口下尤其明显）。
			static float PillWidthFor(float textWidth) {
				return (std::max)(68.0f, textWidth + 30.0f);
			}

			// 高度：想要 textLine + 10 的内边距，但上限是 laneHeight - 16——
			// 内容视口上下各内缩 8px 做裁切，超出去的胶囊会被切掉一半。
			// 早先写的是 min(laneHeight - 18, ...)，车道一矮（窄窗口出现滚动条后
			// gutter 会再吃掉 18px）就能算出接近 0 的高度，整行文字消失。
			static float PillHeightFor(float laneHeight, float textHeight) {
				const float textLine = (std::max)(textHeight, detail::kLineHeight);
				const float ideal = (std::max)(24.0f, textLine + 10.0f);
				const float limit = (std::max)(1.0f, laneHeight - 16.0f);
				const float minimum = (std::min)(textLine + 2.0f, limit);
				return (std::max)(minimum, (std::min)(ideal, limit));
			}

			float ContentWidth() const {
				float total = 12.0f;
				for (const auto& item : items_) {
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), item, itemStyleOverride_ ? &itemStyle_.Get() : nullptr);
					total += PillWidthFor(metrics.widthIncludingTrailingWhitespace) + 12.0f;
				}
				return total;
			}

			float MaxScrollOffset() const {
				const float viewportWidth = (std::max)(1.0f, bounds_.right - bounds_.left - 16.0f);
				return (std::max)(0.0f, ContentWidth() - viewportWidth);
			}

			ScrollbarState MakeScrollState() const {
				ScrollbarState state{ ScrollOrientation::Horizontal };
				state.viewport = D2D1::RectF(bounds_.left, bounds_.top + 22.0f, bounds_.right, bounds_.bottom);
				state.contentExtent = (std::max)(1.0f, ContentWidth());
				state.offset = scrollOffset_;
				state.inset = 10.0f;
				state.edgePadding = 2.0f;
				state.hovered = draggingScroll_ || scrollBarHovered_;
				state.dragging = draggingScroll_;
				return state;
			}

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				AssignAndDirty(scrollBarHovered_, NeedsScrollBar() && MakeScrollState().HitTrack(point));
				if (scrollBarHovered_) {
					TouchScrollReveal();
				}
				const_cast<ChipStrip*>(this)->UpdateScrollBarAnimation(ShouldRevealScrollBar());
				if (scrollBarHovered_) {
					return CursorKind::Arrow;
				}
				return CursorKind::Hand;
			}

			std::optional<size_t> HitChip(D2D1_POINT_2F point) const {
				const D2D1_RECT_F viewport = D2D1::RectF(bounds_.left, bounds_.top + 22.0f, bounds_.right, bounds_.bottom - (NeedsScrollBar() ? kScrollGutter : 0.0f));
				const float laneHeight = (std::max)(1.0f, viewport.bottom - viewport.top);
				float x = viewport.left + 12.0f - scrollOffset_;
				for (size_t index = 0; index < items_.size(); ++index) {
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), items_[index], itemStyleOverride_ ? &itemStyle_.Get() : nullptr);
					const float pillWidth = PillWidthFor(metrics.widthIncludingTrailingWhitespace);
					const float pillHeight = PillHeightFor(laneHeight, metrics.height);
					const float pillTop = viewport.top + (std::max)(8.0f, std::floor((laneHeight - pillHeight) * 0.5f));
					const D2D1_RECT_F pill = D2D1::RectF(x, pillTop, x + pillWidth, pillTop + pillHeight);
					if (PointInRect(pill, point)) {
						return index;
					}
					x += pillWidth + 12.0f;
				}
				return std::nullopt;
			}

			std::wstring label_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ComPtr<IDWriteTextFormat> captionFormat_;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F accentColor_{};
			D2D1_COLOR_F outlineColor_{};
			D2D1_COLOR_F textColor_{};
			// 表面样式（外框/圆角/内边距）。胶囊内部高亮与滚动条不属于表面，仍硬编码。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 12.0f,
				EdgeInsets{ 8.0f, 8.0f, 8.0f, 8.0f });
			TextStyleProperty labelStyle_;
			TextStyleProperty itemStyle_;
			bool labelStyleOverride_ = false;
			bool itemStyleOverride_ = false;
			std::vector<std::wstring> items_;
			float scrollOffset_ = 0.0f;
			bool draggingScroll_ = false;
			mutable bool scrollBarHovered_ = false;
			bool scrollBarVisibleTarget_ = false;
			float dragOriginX_ = 0.0f;
			float originScrollOffset_ = 0.0f;
			size_t selectedIndex_ = 0;
			mutable std::chrono::steady_clock::time_point scrollRevealUntil_{};
			ScrollBar embeddedBar_{ ScrollOrientation::Horizontal, surfaceColor_, accentColor_, outlineColor_, 0.0f, 0.5f, nullptr };
			static constexpr float kScrollGutter = 18.0f;

		public:
			// 逐边/逐角定制入口：外框边框不再硬编码（胶囊轨道布局不受影响）。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};


	} // namespace detail
} // namespace fusion::ui