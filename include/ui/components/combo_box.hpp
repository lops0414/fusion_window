#pragma once

// ComboBox：下拉选择 + 动画。

#include "ui/components/chip_strip.hpp"
#include "ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class ComboBox final : public UIComponent {
		public:
			ComboBox(std::vector<std::wstring> items,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				std::function<void(std::wstring_view)> onChanged)
				: items_(std::move(items)), dwriteFactory_(std::move(dwriteFactory)), format_(std::move(format)), surfaceColor_(surfaceColor), accentColor_(accentColor), outlineColor_(outlineColor), textColor_(textColor), onChanged_(std::move(onChanged)), textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor_), [this]() { textStyleOverride_ = true; MarkContentChanged(); })) {
				// 闭合框的表面：旧硬编码是 RoundedRect(bounds_, 12, 12) + 1px 描边，
				// 文字左内缩 14、右内缩 30（让出箭头），现在统一成一份 SurfaceStyle。
				// 内边距表达的是"内容视区"：左右留白进 padding，上下为 0（文字纵向居中
				// 仍按 bounds_ 高度算，与旧几何一致）。
				surface_ = SurfaceStyle::Uniform(1.0f, outlineColor, kCornerRadius,
					EdgeInsets{ 0.0f, 30.0f, 0.0f, 14.0f });
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || openAnimation_.IsAnimating() || popupScrollBar_.IsAnimating(); }
			bool WantsFrameTick() const override {
				return IsAnimating() || HasOpenPopup() || PopupScrollRevealActive() || PopupScrollBarOpacity() > 0.01f || popupScrollBarHovered_ || popupDraggingScroll_;
			}

			bool HasOpenPopup() const override {
				return open_ || openAnimation_.Value() > 0.01f;
			}

			// 弹层展开进度 0..1（透明度与纵向位移共用这条曲线）。
			// 逐帧动画探针用它取证；运行期没有别的消费者。
			float OpenAmount() const {
				return openAnimation_.Value();
			}

			static constexpr float kCornerRadius = 12.0f;

			// 箭头几何的唯一来源：Render 与几何探针共用。
			//
			// 等距规则：箭头路径包围盒（12×8）在垂直方向居中，右侧内边距等于
			// 上下内边距（42 高时 = (42-8)/2 = 17），再各自扣掉一半描边后
			// 三个方向的视觉间距完全相等（16.1 / 16.1 / 16.1）。
			// 右侧内边距同时不得小于圆角半径 + 半描边（12.9），保证箭头
			// 完全落在 bounds 内缩 radius 之后的矩形里，压不到圆角弧线。
			struct IndicatorChevronGeometry {
				D2D1_POINT_2F center{};
				float halfWidth = 6.0f;
				float halfHeight = 4.0f;
				float upperY = 0.0f;
				float lowerY = 0.0f;
				float strokeWidth = 1.8f;
				D2D1_RECT_F pathBounds{};
				D2D1_RECT_F paintedBounds{};
			};

			IndicatorChevronGeometry ChevronGeometry() const {
				IndicatorChevronGeometry geometry{};
				const float height = bounds_.bottom - bounds_.top;
				const float halfStroke = geometry.strokeWidth * 0.5f;
				const float verticalGap = (std::max)(0.0f, (height - geometry.halfHeight * 2.0f) * 0.5f);
				const float rightInset = (std::max)(verticalGap, kCornerRadius + halfStroke);
				const float centerY = (bounds_.top + bounds_.bottom) * 0.5f;
				geometry.center = D2D1::Point2F(bounds_.right - rightInset - geometry.halfWidth, centerY);
				geometry.upperY = centerY - geometry.halfHeight;
				geometry.lowerY = centerY + geometry.halfHeight;
				geometry.pathBounds = D2D1::RectF(
					geometry.center.x - geometry.halfWidth, geometry.upperY,
					geometry.center.x + geometry.halfWidth, geometry.lowerY);
				geometry.paintedBounds = D2D1::RectF(
					geometry.pathBounds.left - halfStroke, geometry.pathBounds.top - halfStroke,
					geometry.pathBounds.right + halfStroke, geometry.pathBounds.bottom + halfStroke);
				return geometry;
			}

			D2D1_RECT_F IndicatorChevronBounds() const {
				return ChevronGeometry().paintedBounds;
			}

			bool CapturePointerOutsidePopup() const override {
				return true;
			}

			bool PopupHitTest(D2D1_POINT_2F point) const override {
				return PointInRect(bounds_, point) || (HasOpenPopup() && PointInRect(PopupBounds(openAnimation_.Value()), point));
			}

			bool HitTest(ID2D1Factory1*, D2D1_POINT_2F point) const override {
				return PointInRect(bounds_, point) || (HasOpenPopup() && PointInRect(PopupBounds(openAnimation_.Value()), point));
			}

			void Render(ID2D1DeviceContext* context) override {
				const float openAmount = openAnimation_.Value();
				UpdatePopupScrollBarAnimation(ShouldRevealPopupScrollBar());
				// 闭合框：填充 + 边框走 SurfaceStyle。焦点/展开调制保持原乘数
				// （宽度 1 + progress、描边 alpha 0.5 + 0.5 * progress），
				// alpha 烘进边框色，画刷不透明度固定 1.0。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, bounds_, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				const float revealProgress = (std::max)(FocusProgress(), openAmount);
				DrawSurfaceBorder(context, bounds_, frame.Scaled(1.0f + revealProgress, 0.5f + 0.5f * revealProgress),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));
				if (!items_.empty()) {
					// 闭合框内容视区 = bounds_ - 边框 - SurfaceStyle 内边距（左侧 14 / 右侧 30）。
					const D2D1_RECT_F textViewport = SurfaceViewport(bounds_, frame);
					const std::wstring& selected = items_[selectedIndex_];
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), selected, textStyleOverride_ ? &textStyle_.Get() : nullptr);
					const float textTop = bounds_.top + (std::max)(0.0f, std::floor(((bounds_.bottom - bounds_.top) - (std::max)(metrics.height, detail::kLineHeight)) * 0.5f));
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, textStyleOverride_ ? textStyle_->color : textColor_), selected, D2D1::RectF(textViewport.left, textTop, textViewport.right, textTop + (std::max)(metrics.height, detail::kLineHeight) + 1.0f), textStyleOverride_ ? &textStyle_.Get() : nullptr);
				}
				DrawIndicatorChevron(context, openAmount);
				if (openAmount <= 0.01f) {
					return;
				}
				D2D1_RECT_F popup = PopupBounds(openAmount);
				// 弹层透明度与位移共用一条 0.16s 曲线：只改 alpha，不改尺寸/布局，
				// 不会触发静态段重录，也不会出现"框没动、内容先跳出来"。
				const float popupAlpha = (std::clamp)(openAmount, 0.0f, 1.0f);
				// 弹层是临时覆盖层，几何（12 圆角 / 1.5px 描边 / 6px 内容内缩）保持原样，
				// 不跟随 surface_：展开、命中、滚动条状态都以这组固定常量为准。
				context->FillRoundedRectangle(D2D1::RoundedRect(popup, 12.0f, 12.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_, popupAlpha));
				context->DrawRoundedRectangle(D2D1::RoundedRect(popup, 12.0f, 12.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, popupAlpha), 1.5f);
				const bool renderScrollBar = NeedsPopupScrollBar() || PopupScrollBarOpacity() > 0.01f;
				const D2D1_RECT_F popupContent = PopupContentBounds(popup, renderScrollBar);
				if (popupContent.right > popupContent.left && popupContent.bottom > popupContent.top) {
					context->PushAxisAlignedClip(popupContent, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
					for (size_t index = 0; index < items_.size(); ++index) {
						D2D1_RECT_F rowRect = PopupRowRect(popupContent, index);
						if (rowRect.bottom < popupContent.top || rowRect.top > popupContent.bottom) {
							continue;
						}
						const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), items_[index], textStyleOverride_ ? &textStyle_.Get() : nullptr);
						const float textTop = rowRect.top + (std::max)(0.0f, std::floor(((rowRect.bottom - rowRect.top) - (std::max)(metrics.height, detail::kLineHeight)) * 0.5f));
						const D2D1_RECT_F textRect = D2D1::RectF(rowRect.left + 12.0f, textTop, rowRect.right - 12.0f, textTop + (std::max)(metrics.height, detail::kLineHeight) + 1.0f);
						if (index == selectedIndex_) {
							context->FillRoundedRectangle(D2D1::RoundedRect(rowRect, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, (0.14f + 0.1f * openAmount) * popupAlpha));
						}
						if (hoveredIndex_ && *hoveredIndex_ == index) {
							context->FillRoundedRectangle(D2D1::RoundedRect(rowRect, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, (index == selectedIndex_ ? 0.26f : 0.18f) * popupAlpha));
						}
						D2D1_COLOR_F rowText = textStyleOverride_ ? textStyle_->color : textColor_;
						rowText.a *= popupAlpha;
						DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, rowText), items_[index], textRect, textStyleOverride_ ? &textStyle_.Get() : nullptr);
					}
					context->PopAxisAlignedClip();
				}
				if (renderScrollBar) {
					const auto state = MakePopupScrollState(popup);
					const float ext = state.contentExtent > 0.01f ? state.contentExtent : 1.0f;
					const float vp = state.viewport.bottom - state.viewport.top;
					popupScrollBar_.bounds = state.viewport;
					popupScrollBar_.SetPageSize((std::clamp)(vp / ext, 0.05f, 1.0f));
					popupScrollBar_.SetInset(state.inset);
					popupScrollBar_.SetEdgePadding(state.edgePadding);
					popupScrollBar_.SetVisibilityOpacity(PopupScrollBarOpacity());
					popupScrollBar_.SetExternalState(state.hovered, state.dragging);
					popupScrollBar_.ApplyExternalValue(state.MaxOffset() > 0.01f ? state.offset / state.MaxOffset() : 0.0f);
					popupScrollBar_.Render(context);
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				if (!HasOpenPopup()) {
					return;
				}
				const D2D1_RECT_F popup = PopupBounds(openAnimation_.Value());
				if (popupDraggingScroll_ && pressed_ && NeedsPopupScrollBar()) {
					TouchPopupScrollReveal();
					const auto state = MakePopupScrollState(popup);
					const auto track = state.TrackBounds();
					const auto thumb = state.ThumbBounds();
					const float travel = (std::max)(1.0f, (track.bottom - track.top) - (thumb.bottom - thumb.top));
					const float nextScrollOffset = (std::clamp)(popupScrollOrigin_ + ((point.y - popupDragOriginY_) / travel) * PopupMaxScrollOffset(), 0.0f, PopupMaxScrollOffset());
					if (!NearlyEqual(nextScrollOffset, popupScrollOffset_, 0.05f)) {
						popupScrollOffset_ = nextScrollOffset;
						MarkCacheDirty();
					}
					return;
				}
				AssignAndDirty(popupScrollBarHovered_, NeedsPopupScrollBar() && MakePopupScrollState(popup).HitTrack(point));
				if (popupScrollBarHovered_) {
					TouchPopupScrollReveal();
				}
				AssignAndDirty(hoveredIndex_, PopupRowFromPoint(point));
			}

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"popupScrollbarVisibility", 0.0f);
				if (animator_) {
					animator_->Attach(openAnimation_, open_ ? 1.0f : 0.0f);
				}
				popupScrollBar_.AttachAnimationSystem(animator_);
				popupScrollBar_.SetSuppressOutline(true);
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				if (!HasOpenPopup() || !NeedsPopupScrollBar()) {
					return;
				}
				const D2D1_RECT_F popup = PopupBounds(openAnimation_.Value());
				auto state = MakePopupScrollState(popup);
				if (!state.HitTrack(point)) {
					return;
				}
				popupDraggingScroll_ = true;
				AssignAndDirty(popupScrollBarHovered_, true);
				TouchPopupScrollReveal();
				popupDragOriginY_ = point.y;
				popupScrollOrigin_ = popupScrollOffset_;
				if (!state.HitThumb(point)) {
					const float nextScrollOffset = (std::clamp)(ScrollbarOffsetForPointer(state, point.y), 0.0f, PopupMaxScrollOffset());
					if (!NearlyEqual(nextScrollOffset, popupScrollOffset_, 0.05f)) {
						popupScrollOffset_ = nextScrollOffset;
						MarkCacheDirty();
					}
					popupScrollOrigin_ = popupScrollOffset_;
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				if (!pressed_) {
					return;
				}
				const bool wasDraggingScroll = popupDraggingScroll_;
				UIComponent::OnPointerUp(point);
				if (wasDraggingScroll) {
					popupDraggingScroll_ = false;
					AssignAndDirty(popupScrollBarHovered_, HasOpenPopup() && NeedsPopupScrollBar() && MakePopupScrollState(PopupBounds(openAnimation_.Value())).HitTrack(point));
					if (popupScrollBarHovered_) {
						TouchPopupScrollReveal();
					}
					return;
				}
				if (PointInRect(bounds_, point)) {
					TogglePopup();
					return;
				}
				if (HasOpenPopup()) {
					auto row = PopupRowFromPoint(point);
					if (row && *row < items_.size()) {
						SelectIndex(*row);
					}
					ClosePopup();
				}
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered && !popupDraggingScroll_) {
					AssignAndDirty(popupScrollBarHovered_, false);
					if (!HasOpenPopup()) {
						AssignAndDirty(hoveredIndex_, std::optional<size_t>{});
					}
				}
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!HasOpenPopup() || !PointInRect(PopupBounds(openAnimation_.Value()), point) || !NeedsPopupScrollBar()) {
					return false;
				}
				const float previous = popupScrollOffset_;
				popupScrollOffset_ = (std::clamp)(popupScrollOffset_ + (delta > 0 ? -PopupRowHeight() : PopupRowHeight()), 0.0f, PopupMaxScrollOffset());
				const bool changed = !NearlyEqual(previous, popupScrollOffset_, 0.05f);
				if (changed) {
					MarkCacheDirty();
					TouchPopupScrollReveal();
				}
				AssignAndDirty(hoveredIndex_, PopupRowFromPoint(point));
				return changed;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (items_.empty()) {
					return;
				}
				if (key == VK_SPACE || key == VK_RETURN) {
					TogglePopup();
					return;
				}
				if (key == VK_ESCAPE) {
					ClosePopup();
					return;
				}
				if (key == VK_UP && selectedIndex_ > 0) {
					SelectIndex(selectedIndex_ - 1);
					return;
				}
				if (key == VK_DOWN && selectedIndex_ + 1 < items_.size()) {
					SelectIndex(selectedIndex_ + 1);
				}
			}

		private:
			D2D1_RECT_F PopupBounds(float openAmount = 1.0f) const {
				if (!cachedPopupBoundsValid_
					|| !detail::NearlyEqual(cachedPopupHostBounds_.left, bounds_.left, 0.01f)
					|| !detail::NearlyEqual(cachedPopupHostBounds_.top, bounds_.top, 0.01f)
					|| !detail::NearlyEqual(cachedPopupHostBounds_.right, bounds_.right, 0.01f)
					|| !detail::NearlyEqual(cachedPopupHostBounds_.bottom, bounds_.bottom, 0.01f)
					|| !detail::NearlyEqual(cachedPopupOpenAmount_, openAmount, 0.001f)) {
					const float fullHeight = PopupExpandedHeight();
					cachedPopupHostBounds_ = bounds_;
					cachedPopupOpenAmount_ = openAmount;
					cachedPopupBounds_ = D2D1::RectF(bounds_.left, bounds_.bottom + 6.0f, bounds_.right, bounds_.bottom + 6.0f + fullHeight * openAmount);
					cachedPopupBoundsValid_ = true;
				}
				return cachedPopupBounds_;
			}

			float PopupRowHeight() const {
				return 28.0f;
			}

			float PopupExpandedHeight() const {
				return static_cast<float>(PopupVisibleRows()) * PopupRowHeight() + 12.0f;
			}

			size_t PopupVisibleRows() const {
				return (std::min)(items_.size(), kPopupMaxVisibleRows);
			}

			float PopupContentHeight() const {
				return static_cast<float>(items_.size()) * PopupRowHeight() + 12.0f;
			}

			float PopupMaxScrollOffset() const {
				return (std::max)(0.0f, PopupContentHeight() - PopupExpandedHeight());
			}

			bool NeedsPopupScrollBar() const {
				return PopupMaxScrollOffset() > 0.5f;
			}

			D2D1_RECT_F PopupContentBounds(const D2D1_RECT_F& popup, bool reserveScrollbar) const {
				D2D1_RECT_F content = D2D1::RectF(popup.left + 6.0f, popup.top + 6.0f, popup.right - 6.0f, popup.bottom - 6.0f);
				if (reserveScrollbar) {
					content.right = (std::max)(content.left + 1.0f, content.right - kPopupScrollGutter);
				}
				content.bottom = (std::max)(content.top + 1.0f, content.bottom);
				return content;
			}

			D2D1_RECT_F PopupRowRect(const D2D1_RECT_F& popupContent, size_t index) const {
				const float rowTop = popupContent.top + static_cast<float>(index) * PopupRowHeight() - popupScrollOffset_;
				return D2D1::RectF(popupContent.left + 1.0f, rowTop + 1.0f, popupContent.right - 1.0f, rowTop + PopupRowHeight() - 3.0f);
			}

			ScrollbarState MakePopupScrollState(const D2D1_RECT_F& popup) const {
				ScrollbarState state{ ScrollOrientation::Vertical };
				state.viewport = popup;
				state.contentExtent = PopupContentHeight();
				state.offset = popupScrollOffset_;
				state.inset = 6.0f;
				state.edgePadding = 2.0f;
				state.hovered = popupScrollBarHovered_ || popupDraggingScroll_;
				state.dragging = popupDraggingScroll_;
				return state;
			}

			float PopupScrollBarOpacity() const {
				return AnimationSlotValue(L"popupScrollbarVisibility", 0.0f);
			}

			bool PopupScrollRevealActive() const {
				return popupScrollRevealUntil_ > std::chrono::steady_clock::now();
			}

			void TouchPopupScrollReveal() const {
				popupScrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(900);
			}

			bool ShouldRevealPopupScrollBar() const {
				return NeedsPopupScrollBar() && HasOpenPopup() && (popupScrollBarHovered_ || popupDraggingScroll_ || PopupScrollRevealActive());
			}

			void UpdatePopupScrollBarAnimation(bool visible) {
				if (visible == popupScrollBarVisibleTarget_) {
					return;
				}
				popupScrollBarVisibleTarget_ = visible;
				AnimateSlotLinear(L"popupScrollbarVisibility", visible ? 1.0f : 0.0f, 0.16);
			}

			void EnsureSelectedVisible() {
				if (items_.empty()) {
					if (!NearlyEqual(popupScrollOffset_, 0.0f, 0.05f)) {
						popupScrollOffset_ = 0.0f;
						MarkCacheDirty();
					}
					return;
				}
				const float previous = popupScrollOffset_;
				const float rowTop = static_cast<float>(selectedIndex_) * PopupRowHeight();
				const float rowBottom = rowTop + PopupRowHeight();
				if (rowTop < popupScrollOffset_) {
					popupScrollOffset_ = rowTop;
				}
				else if (rowBottom > popupScrollOffset_ + PopupExpandedHeight() - 12.0f) {
					popupScrollOffset_ = rowBottom - (PopupExpandedHeight() - 12.0f);
				}
				popupScrollOffset_ = (std::clamp)(popupScrollOffset_, 0.0f, PopupMaxScrollOffset());
				if (!NearlyEqual(previous, popupScrollOffset_, 0.05f)) {
					MarkCacheDirty();
				}
			}

			void SelectIndex(size_t index) {
				if (items_.empty()) {
					return;
				}
				selectedIndex_ = (std::min)(index, items_.size() - 1);
				EnsureSelectedVisible();
				AssignAndDirty(hoveredIndex_, std::optional<size_t>(selectedIndex_));
				if (onChanged_) {
					onChanged_(items_[selectedIndex_]);
				}
			}

			void TogglePopup() {
				if (open_) {
					ClosePopup();
				}
				else {
					OpenPopup();
				}
			}

			void OpenPopup() {
				open_ = true;
				popupDraggingScroll_ = false;
				AssignAndDirty(popupScrollBarHovered_, false);
				AssignAndDirty(hoveredIndex_, items_.empty() ? std::optional<size_t>{} : std::optional<size_t>(selectedIndex_));
				EnsureSelectedVisible();
				MarkCacheDirty();
				Animate(openAnimation_, 1.0f, 0.16, 0.3, 0.3);
				if (NeedsPopupScrollBar()) {
					TouchPopupScrollReveal();
				}
			}

			void ClosePopup() {
				open_ = false;
				popupDraggingScroll_ = false;
				AssignAndDirty(popupScrollBarHovered_, false);
				AssignAndDirty(hoveredIndex_, std::optional<size_t>{});
				MarkCacheDirty();
				UpdatePopupScrollBarAnimation(false);
				Animate(openAnimation_, 0.0f, 0.16, 0.3, 0.3);
			}

			void DrawIndicatorChevron(ID2D1DeviceContext* context, float openAmount) {
				auto* outlineBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.72f + 0.28f * openAmount);
				const IndicatorChevronGeometry geometry = ChevronGeometry();
				const float centerX = geometry.center.x;
				const float leftX = centerX - geometry.halfWidth;
				const float rightX = centerX + geometry.halfWidth;
				const float upperY = geometry.upperY;
				const float lowerY = geometry.lowerY;
				const float sideY = upperY + (lowerY - upperY) * openAmount;
				const float tipY = lowerY - (lowerY - upperY) * openAmount;
				context->DrawLine(D2D1::Point2F(leftX, sideY), D2D1::Point2F(centerX, tipY), outlineBrush, geometry.strokeWidth);
				context->DrawLine(D2D1::Point2F(centerX, tipY), D2D1::Point2F(rightX, sideY), outlineBrush, geometry.strokeWidth);
			}

			std::optional<size_t> PopupRowFromPoint(D2D1_POINT_2F point) const {
				D2D1_RECT_F popup = PopupBounds(openAnimation_.Value());
				if (!PointInRect(popup, point)) {
					return std::nullopt;
				}
				const bool renderScrollBar = NeedsPopupScrollBar() || PopupScrollBarOpacity() > 0.01f;
				const D2D1_RECT_F popupContent = PopupContentBounds(popup, renderScrollBar);
				if (!PointInRect(popupContent, point)) {
					return std::nullopt;
				}
				const float relativeY = point.y - popupContent.top + popupScrollOffset_;
				if (relativeY < 0.0f) {
					return std::nullopt;
				}
				size_t row = static_cast<size_t>(relativeY / PopupRowHeight());
				return row < items_.size() ? std::optional<size_t>(row) : std::nullopt;
			}

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				if (HasOpenPopup() && NeedsPopupScrollBar() && MakePopupScrollState(PopupBounds(openAnimation_.Value())).HitTrack(point)) {
					AssignAndDirty(popupScrollBarHovered_, true);
					TouchPopupScrollReveal();
					const_cast<ComboBox*>(this)->UpdatePopupScrollBarAnimation(ShouldRevealPopupScrollBar());
					return CursorKind::Arrow;
				}
				AssignAndDirty(popupScrollBarHovered_, false);
				const_cast<ComboBox*>(this)->UpdatePopupScrollBarAnimation(ShouldRevealPopupScrollBar());
				return CursorKind::Arrow;
			}

			std::vector<std::wstring> items_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F accentColor_{};
			D2D1_COLOR_F outlineColor_{};
			D2D1_COLOR_F textColor_{};
			TextStyleProperty textStyle_;
			bool textStyleOverride_ = false;
			size_t selectedIndex_ = 0;
			bool open_ = false;
			UIAnimation openAnimation_{};
			float popupScrollOffset_ = 0.0f;
			bool popupDraggingScroll_ = false;
			mutable bool popupScrollBarHovered_ = false;
			bool popupScrollBarVisibleTarget_ = false;
			float popupDragOriginY_ = 0.0f;
			float popupScrollOrigin_ = 0.0f;
			mutable std::chrono::steady_clock::time_point popupScrollRevealUntil_{};
			std::optional<size_t> hoveredIndex_;
			std::function<void(std::wstring_view)> onChanged_;
			mutable bool cachedPopupBoundsValid_ = false;
			mutable D2D1_RECT_F cachedPopupHostBounds_{ D2D1::RectF() };
			mutable D2D1_RECT_F cachedPopupBounds_{ D2D1::RectF() };
			mutable float cachedPopupOpenAmount_ = -1.0f;
			// 闭合框的表面样式（旧硬编码：r=12、1px 边框、左 14 / 右 30 文字内缩）。
			// 弹层不在此列，见 Render 里的固定几何。公开入口见 SetSurfaceStyle。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), kCornerRadius,
				EdgeInsets{ 0.0f, 30.0f, 0.0f, 14.0f });
			ScrollBar popupScrollBar_{ ScrollOrientation::Vertical, surfaceColor_, accentColor_, outlineColor_, 0.0f, 0.5f, nullptr };
			static constexpr size_t kPopupMaxVisibleRows = 5;
			static constexpr float kPopupScrollGutter = 18.0f;

		public:
			// 逐边/逐角定制入口：闭合框的边框不再硬编码。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
			// 闭合框内容视区 = 外框 - 四边边框 - 内边距；文字绘制用它。
			// 箭头仍按 ChevronGeometry()（与 kCornerRadius 绑定），不改几何探针契约。
			[[nodiscard]] D2D1_RECT_F ContentViewport() const { return SurfaceViewport(bounds_, surface_); }
		};


	} // namespace detail
} // namespace fusion::ui