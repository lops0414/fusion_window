#pragma once

// ScrollArea：裁剪 + 滚动 + 滚轮。

#include "ui/components/scroll_bar.hpp"
#include "ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class ScrollArea final : public UIComponent {
		public:
			ScrollArea(const D2D1_COLOR_F& fillColor, const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& scrollThumbColor, const D2D1_COLOR_F& scrollTrackColor)
				: fillColor_(MakeColorProperty(fillColor, [this]() { MarkContentChanged(); })),
				outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				scrollThumbColor_(MakeColorProperty(scrollThumbColor, [this]() { MarkContentChanged(); })),
				scrollTrackColor_(MakeColorProperty(scrollTrackColor, [this]() { MarkContentChanged(); })),
				contentHeight_(0.0f, [this]() { MarkCacheDirty(); }),
				scrollOffset_(0.0f, [this]() { MarkCacheDirty(); }),
				embeddedBar_(ScrollOrientation::Vertical, fillColor, scrollThumbColor, scrollTrackColor, 0.0f, 0.5f, nullptr),
				contentHeight(contentHeight_),
				scrollOffset(scrollOffset_) {
				embeddedBar_.SetSuppressOutline(true);
				// 表面：旧硬编码是 `RoundedRect(bounds_, 14, 14)` 填充 + 1px 描边。
				// 内容裁剪矩形仍是 2px 的布局/命中契约（见 BaseContentClipBounds），
				// 这里只把外表绘制交给 SurfaceStyle（ScrollArea 被画廊当卡片壳用，保守处理）。
				surface_ = SurfaceStyle::Uniform(1.0f, outlineColor, kCardRadius,
					EdgeInsets{ 2.0f, 2.0f, 2.0f, 2.0f });
			}

			bool IsDynamic() const override {
				return scrollBar_.dragging || ScrollBarOpacity() > 0.01f || ScrollRevealActive();
			}

			bool IsAnimating() const override {
				return UIComponent::IsAnimating() || embeddedBar_.IsAnimating();
			}

			bool WantsFrameTick() const override {
				return IsAnimating() || ScrollRevealActive() || ScrollBarOpacity() > 0.01f || scrollBar_.hovered || scrollBar_.dragging;
			}

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"scrollbarVisibility", 0.0f);
				embeddedBar_.AttachAnimationSystem(animator_);
			}

			void RefreshContentMetrics(float contentHeight) {
				const float previousContentHeight = contentHeight_;
				const bool hadOverflow = ActualNeedsVerticalScrollBar(previousContentHeight);
				contentHeight_ = (std::max)(contentHeight, 0.0f);
				const bool hasOverflow = ActualNeedsVerticalScrollBar(contentHeight_.Get());
				if (hadOverflow != hasOverflow) {
					hintedContentHeight_ = hasOverflow ? contentHeight_.Get() : previousContentHeight;
					TouchScrollReveal();
					UpdateScrollBarAnimation(ShouldRevealScrollBar());
				}
				UpdateScrollBarViewport();
				ApplyScrollOffset(scrollOffset_);
				MarkCacheDirty();
			}

			float ScrollOffset() const {
				return scrollOffset_;
			}

			void ApplyScrollOffset(float offset) {
				UpdateScrollBarViewport();
				scrollOffset_ = (std::clamp)(offset, 0.0f, MaxScrollOffset());
				scrollBar_.offset = scrollOffset_;
				MarkCacheDirty();
			}

			float MaxScrollOffset() const {
				UpdateScrollBarViewport();
				return (std::max)(0.0f, contentHeight_ - ContentViewportHeight());
			}

			bool NeedsVerticalScrollBar() const {
				return ActualNeedsVerticalScrollBar(contentHeight_);
			}

			D2D1_RECT_F ContentClipBounds() const {
				return LayoutBounds(ShouldReserveVerticalScrollBar());
			}

			bool ShouldReserveVerticalScrollBar() const {
				UpdateScrollBarViewport();
				return scrollBar_.Visible() || ScrollBarOpacity() > 0.01f;
			}

			D2D1_RECT_F LayoutBounds(bool reserveScrollbar) const {
				auto clip = BaseContentClipBounds();
				if (reserveScrollbar) {
					clip.right = (std::max)(clip.left + 1.0f, clip.right - kScrollbarGutter);
				}
				return clip;
			}

			bool HitScrollBar(D2D1_POINT_2F point) const {
				UpdateScrollBarViewport();
				return scrollBar_.HitTrack(point);
			}

			bool ContainsContent(D2D1_POINT_2F point) const {
				return PointInRect(ContentClipBounds(), point);
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!visible_) {
					return;
				}
				UpdateScrollBarAnimation(ShouldRevealScrollBar());
				// 表面：填充 + 边框由 SurfaceStyle 驱动；内容裁剪与滚动条仍走固定契约。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, bounds_, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, fillColor_));
				DrawSurfaceBorder(context, bounds_, frame,
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));

				if (scrollBar_.Visible() || ScrollBarOpacity() > 0.01f) {
					UpdateScrollBarViewport();
					const auto clip = BaseContentClipBounds();
					const float contentExtent = scrollBar_.contentExtent > 0.01f ? scrollBar_.contentExtent : 1.0f;
					const float viewH = clip.bottom - clip.top;
					const float pageSize = (std::clamp)(viewH / contentExtent, 0.05f, 1.0f);
					const float maxOff = (std::max)(contentExtent - viewH, 0.01f);
					const float normVal = (std::clamp)(scrollOffset_ / maxOff, 0.0f, 1.0f);
					embeddedBar_.bounds = D2D1::RectF(clip.right - kScrollbarGutter, clip.top, clip.right, clip.bottom);
					embeddedBar_.SetPageSize(pageSize);
					embeddedBar_.SetVisibilityOpacity(ScrollBarOpacity());
					embeddedBar_.SetExternalState(scrollBar_.hovered, scrollBar_.dragging);
					embeddedBar_.ApplyExternalValue(normVal);
					embeddedBar_.Render(context);
				}
			}

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				AssignAndDirty(scrollBar_.hovered, scrollBar_.Visible() && HitScrollBar(point));
				if (scrollBar_.hovered) {
					TouchScrollReveal();
				}
				const_cast<ScrollArea*>(this)->UpdateScrollBarAnimation(ShouldRevealScrollBar());
				return HitScrollBar(point) ? CursorKind::Arrow : CursorKind::Arrow;
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered && !scrollBar_.dragging) {
					AssignAndDirty(scrollBar_.hovered, false);
					UpdateScrollBarAnimation(ShouldRevealScrollBar());
				}
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				if (!HitScrollBar(point)) {
					return;
				}
				UIComponent::OnPointerDown(point);
				scrollBar_.dragging = true;
				AssignAndDirty(scrollBar_.hovered, true);
				TouchScrollReveal();
				UpdateScrollBarAnimation(true);
				dragStartY_ = point.y;
				startScrollOffset_ = scrollOffset_;
				if (!scrollBar_.HitThumb(point)) {
					ApplyScrollOffset(ScrollbarOffsetForPointer(scrollBar_, point.y));
					startScrollOffset_ = scrollOffset_;
					dragStartY_ = point.y;
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				AssignAndDirty(scrollBar_.hovered, scrollBar_.HitTrack(point));
				if (scrollBar_.hovered) {
					TouchScrollReveal();
				}
				UpdateScrollBarAnimation(ShouldRevealScrollBar());
				if (!scrollBar_.dragging) {
					return;
				}
				TouchScrollReveal();
				const auto track = scrollBar_.TrackBounds();
				const auto thumb = scrollBar_.ThumbBounds();
				const float travel = (std::max)(1.0f, (track.bottom - track.top) - (thumb.bottom - thumb.top));
				const float maxOffset = MaxScrollOffset();
				if (maxOffset <= 0.0f) {
					return;
				}
				const float ratio = (point.y - dragStartY_) / travel;
				ApplyScrollOffset(startScrollOffset_ + ratio * maxOffset);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				if (scrollBar_.dragging) {
					OnPointerMove(point);
				}
				scrollBar_.dragging = false;
				AssignAndDirty(scrollBar_.hovered, scrollBar_.HitTrack(point));
				if (scrollBar_.hovered) {
					TouchScrollReveal();
				}
				UpdateScrollBarAnimation(ShouldRevealScrollBar());
				UIComponent::OnPointerUp(point);
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!NeedsVerticalScrollBar() || (!ContainsContent(point) && !HitScrollBar(point))) {
					return false;
				}
				const float previousOffset = scrollOffset_;
				ApplyScrollOffset(scrollOffset_ + (delta > 0 ? -36.0f : 36.0f));
				const bool changed = !NearlyEqual(previousOffset, scrollOffset_, 0.05f);
				if (changed) {
					TouchScrollReveal();
					UpdateScrollBarAnimation(true);
				}
				return changed;
			}

			Property<float>& contentHeight;
			Property<float>& scrollOffset;

		protected:
			HRESULT CreateHitGeometry(ID2D1Factory1* factory, ID2D1Geometry** geometry) const override {
				if (!factory || !geometry) {
					return E_INVALIDARG;
				}
				// 命中几何跟随表面圆角（默认 kCardRadius，与旧硬编码一致）；
				// 四角不一致时 FillSurface 会退化成矩形，这里同样用 0 半径保持一致。
				const float radius = surface_.radius.Uniform() ? surface_.radius.topLeft : 0.0f;
				return factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(bounds_, radius, radius), reinterpret_cast<ID2D1RoundedRectangleGeometry**>(geometry));
			}

		private:
			float ScrollBarOpacity() const {
				return AnimationSlotValue(L"scrollbarVisibility", 0.0f);
			}

			bool ScrollRevealActive() const {
				return scrollRevealUntil_ > std::chrono::steady_clock::now();
			}

			bool OverflowHintActive() const {
				return hintedContentHeight_ > 0.0f && ScrollRevealActive();
			}

			bool ActualNeedsVerticalScrollBar(float contentHeight) const {
				return contentHeight > ContentViewportHeight() + 0.5f;
			}

			bool ShouldRevealScrollBar() const {
				UpdateScrollBarViewport();
				return scrollBar_.Visible() && (scrollBar_.dragging || scrollBar_.hovered || ScrollRevealActive());
			}

			void TouchScrollReveal() const {
				scrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(650);
			}

			void UpdateScrollBarAnimation(bool visible) {
				if (visible == scrollBarVisibleTarget_) {
					return;
				}
				scrollBarVisibleTarget_ = visible;
				AnimateSlotLinear(L"scrollbarVisibility", visible ? 1.0f : 0.0f, 0.16);
			}

			void UpdateScrollBarViewport() const {
				scrollBar_.viewport = BaseContentClipBounds();
				scrollBar_.contentExtent = OverflowHintActive() ? (std::max)(contentHeight_.Get(), hintedContentHeight_) : contentHeight_.Get();
				scrollBar_.offset = scrollOffset_;
			}

			float ContentViewportHeight() const {
				UpdateScrollBarViewport();
				const auto clip = BaseContentClipBounds();
				return (std::max)(1.0f, clip.bottom - clip.top);
			}

			// 内容裁剪仍是固定 2px 内缩：画廊等外部按 ContentClipBounds 摆放内容，
			// 滚动条视口与命中测试也共用它，所以不随 SurfaceStyle 变化（只迁移了绘制）。
			D2D1_RECT_F BaseContentClipBounds() const {
				return D2D1::RectF(bounds_.left + contentClipInset_, bounds_.top + contentClipInset_,
					bounds_.right - contentClipInset_, bounds_.bottom - contentClipInset_);
			}

			ColorProperty fillColor_;
			ColorProperty outlineColor_;
			ColorProperty scrollThumbColor_;
			ColorProperty scrollTrackColor_;
			// 表面样式（外框/圆角/内边距）。内容裁剪是固定 2px 布局契约，见 BaseContentClipBounds。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), kCardRadius,
				EdgeInsets{ 2.0f, 2.0f, 2.0f, 2.0f });
			Property<float> contentHeight_;
			Property<float> scrollOffset_;
			float dragStartY_ = 0.0f;
			float startScrollOffset_ = 0.0f;
			bool scrollBarVisibleTarget_ = false;
			float hintedContentHeight_ = 0.0f;
			mutable std::chrono::steady_clock::time_point scrollRevealUntil_{};
			mutable ScrollbarState scrollBar_{ ScrollOrientation::Vertical };
			ScrollBar embeddedBar_;
			static constexpr float kScrollbarGutter = 18.0f;
			// 卡片壳（App 的 ShadowHost）把内容直接画在自己的卡片表面上时，
			// 不再需要 2px 的“壳内缩”，否则卡边会被裁掉。
			float contentClipInset_ = 2.0f;

		public:
			void SetContentClipInset(float inset) {
				contentClipInset_ = (std::max)(0.0f, inset);
				MarkContentChanged();
			}
			// 逐边/逐角定制入口：只影响外框绘制与命中几何；内容裁剪仍按固定 2px 契约。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};


	} // namespace detail
} // namespace fusion::ui