#pragma once

// ComboBox：下拉选择 + 动画。

#include "ui/components/chip_strip.hpp"
#include "ui/components/scroll_bar.hpp"
#include "ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		// R24：下拉候选也走统一 ScrollBar（弹层内的 ScrollableContent 由本控件实现）。
		class ComboBox final : public UIComponent, public ScrollableContent {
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
				popupBar_.Bind(this);
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || openAnimation_.IsAnimating() || popupBar_.WantsFrameTick(); }
			bool WantsFrameTick() const override { return IsAnimating() || HasOpenPopup(); }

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
				return ContainsPoint(point) || (HasOpenPopup() && PointInRect(PopupBounds(openAnimation_.Value()), point));
			}

			bool HitTest(ID2D1Factory1*, D2D1_POINT_2F point) const override {
				return ContainsPoint(point) || (HasOpenPopup() && PointInRect(PopupBounds(openAnimation_.Value()), point));
			}

			void Render(ID2D1DeviceContext* context) override {
				const float openAmount = openAnimation_.Value();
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
				const D2D1_RECT_F popupContent = PopupContentBounds(popup, PopupReservesScrollbar());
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
				if (HasOpenPopup()) {
					popupBar_.bounds = PopupBarBounds(popup);
					popupBar_.Render(context);
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				if (!HasOpenPopup()) {
					return;
				}
				const D2D1_RECT_F popup = PopupBounds(openAnimation_.Value());
				popupBar_.bounds = PopupBarBounds(popup);
				popupBar_.SetHostHovered(PointInRect(popup, point));
				if (popupBar_.DraggingForTest()) {
					popupBar_.OnPointerMove(point);
					MarkCacheDirty();
					return;
				}
				const D2D1_POINT_2F local = LocalPoint(point);
				const bool overBar = popupBar_.VisibleForTest() && popupBar_.HitBar(local);
				popupBar_.OnHover(overBar);
				if (overBar) {
					popupBar_.OnPointerMove(point);
					AssignAndDirty(hoveredIndex_, std::optional<size_t>{});
					return;
				}
				AssignAndDirty(hoveredIndex_, PopupRowFromPoint(point));
			}

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(openAnimation_, open_ ? 1.0f : 0.0f);
				}
				// R24/R38：弹层内的标准滚动条接同一个动画系统（150/800/200ms 时序）。
				popupBar_.AttachAnimationSystem(animator_);
			}

			void OnFocus(bool focused) override {
				UIComponent::OnFocus(focused);
				popupBar_.SetFocused(focused);
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				if (!HasOpenPopup()) {
					return;
				}
				const D2D1_RECT_F popup = PopupBounds(openAnimation_.Value());
				popupBar_.bounds = PopupBarBounds(popup);
				const D2D1_POINT_2F local = LocalPoint(point);
				// R24/R35：弹层给条预留 10 DIP 独立带，带内点击归条（thumb 拖动/轨道翻页）；
				// overlay=true 时只有 thumb 归条，轨道区穿透到候选行。
				const bool overBar = popupBar_.VisibleForTest() && popupBar_.HitBar(local);
				if (overBar && (popupBar_.HitThumb(local) || !popupOverlay_)) {
					popupBar_.SetHostHovered(true);
					popupBar_.OnPointerDown(point);
					popupBarPress_ = true;
					CapturePointer(ActivePointerId());
					MarkCacheDirty();
					return;
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				if (!pressed_) {
					return;
				}
				const bool wasBarPress = popupBarPress_;
				popupBarPress_ = false;
				UIComponent::OnPointerUp(point);
				if (wasBarPress) {
					popupBar_.bounds = PopupBarBounds(PopupBounds(openAnimation_.Value()));
					popupBar_.OnPointerUp(point);
					ReleasePointer(ActivePointerId());
					MarkCacheDirty();
					return;
				}
				if (ContainsPoint(point)) {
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
				popupBar_.SetHostHovered(hovered && HasOpenPopup());
				if (!hovered && !popupBar_.DraggingForTest()) {
					popupBar_.OnHover(false);
					if (!HasOpenPopup()) {
						AssignAndDirty(hoveredIndex_, std::optional<size_t>{});
					}
				}
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!HasOpenPopup() || !PointInRect(PopupBounds(openAnimation_.Value()), point)) {
					return false;
				}
				popupBar_.SetHostHovered(true);
				if (!NeedsPopupScrollBar()) {
					return false;
				}
				const float previous = popupScrollOffset_;
				SetScrollY(popupScrollOffset_ + (delta > 0 ? -PopupRowHeight() : PopupRowHeight()));
				const bool changed = !NearlyEqual(previous, popupScrollOffset_, 0.05f);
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
				if (HasOpenPopup() && NeedsPopupScrollBar()) {
					const float page = PopupViewportHeight();
					const float previous = popupScrollOffset_;
					switch (key) {
					case VK_PRIOR:
						SetScrollY(popupScrollOffset_ - page);
						break;
					case VK_NEXT:
						SetScrollY(popupScrollOffset_ + page);
						break;
					case VK_HOME:
						SetScrollY(0.0f);
						break;
					case VK_END:
						SetScrollY(PopupMaxScrollOffset());
						break;
					default:
						break;
					}
					if (!NearlyEqual(previous, popupScrollOffset_, 0.05f)) {
						return;
					}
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
				// 只有候选行算内容高度；12px 是弹层内边距，不属于可滚动内容
				// （否则 3 行的下拉也会凭空溢出 12px、永远挂一条滚动条）。
				return static_cast<float>(items_.size()) * PopupRowHeight();
			}

			float PopupMaxScrollOffset() const {
				return (std::max)(0.0f, PopupContentHeight() - PopupViewportHeight());
			}

			bool NeedsPopupScrollBar() const {
				return PopupMaxScrollOffset() > 0.5f;
			}

			// R35：默认给滚动条预留 10 DIP；只有显式 overlay 才浮层覆盖（命中穿透到行）。
			bool PopupReservesScrollbar() const {
				return NeedsPopupScrollBar() && !popupOverlay_;
			}

			D2D1_RECT_F PopupContentBounds(const D2D1_RECT_F& popup, bool reserveScrollbar) const {
				D2D1_RECT_F content = D2D1::RectF(popup.left + 6.0f, popup.top + 6.0f, popup.right - 6.0f, popup.bottom - 6.0f);
				if (reserveScrollbar) {
					// R35：预留宽度取自 ScrollBar::ReserveExtent()（10 DIP），不写死。
					content.right = (std::max)(content.left + 1.0f, content.right - popupBar_.ReserveExtent());
				}
				content.bottom = (std::max)(content.top + 1.0f, content.bottom);
				return content;
			}

			// R24/R35：弹层滚动条固定落在预留带内（右 10 DIP）；hover 变宽只改绘制。
			D2D1_RECT_F PopupBarBounds(const D2D1_RECT_F& popup) const {
				return D2D1::RectF(popup.right - 13.0f, popup.top + 6.0f, popup.right - 3.0f, popup.bottom - 6.0f);
			}

			float PopupViewportHeight() const {
				return (std::max)(1.0f, PopupExpandedHeight() - 12.0f);
			}

			D2D1_RECT_F PopupContentRect() const {
				return PopupContentBounds(PopupBounds(openAnimation_.Value()), PopupReservesScrollbar());
			}

			// ---- R24 ScrollableContent：下拉候选列表的滚动量 ----
			[[nodiscard]] float ContentHeight() const override { return PopupContentHeight(); }
			[[nodiscard]] float ViewportHeight() const override { return PopupViewportHeight(); }
			[[nodiscard]] float ScrollY() const override { return popupScrollOffset_; }
			void SetScrollY(float value) override {
				const float clamped = (std::clamp)(value, 0.0f, PopupMaxScrollOffset());
				if (NearlyEqual(clamped, popupScrollOffset_, 0.01f)) {
					return;
				}
				popupScrollOffset_ = clamped;
				MarkCacheDirty();
				popupBar_.ContentScrolled();
			}
			void OnScrollbarPage(int direction) override {
				SetScrollY(popupScrollOffset_ + static_cast<float>(direction) * PopupViewportHeight());
			}
			void OnScrollbarReveal() override { popupBar_.ContentScrolled(); }

			D2D1_RECT_F PopupRowRect(const D2D1_RECT_F& popupContent, size_t index) const {
				const float rowTop = popupContent.top + static_cast<float>(index) * PopupRowHeight() - popupScrollOffset_;
				return D2D1::RectF(popupContent.left + 1.0f, rowTop + 1.0f, popupContent.right - 1.0f, rowTop + PopupRowHeight() - 3.0f);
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
				popupBar_.SetHostHovered(false);
				AssignAndDirty(hoveredIndex_, items_.empty() ? std::optional<size_t>{} : std::optional<size_t>(selectedIndex_));
				EnsureSelectedVisible();
				MarkCacheDirty();
				Animate(openAnimation_, 1.0f, 0.16, 0.3, 0.3);
			}

			void ClosePopup() {
				open_ = false;
				popupBar_.SetHostHovered(false);
				AssignAndDirty(hoveredIndex_, std::optional<size_t>{});
				MarkCacheDirty();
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
				const D2D1_RECT_F popupContent = PopupContentBounds(popup, PopupReservesScrollbar());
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
				auto* self = const_cast<ComboBox*>(this);
				self->popupBar_.bounds = self->PopupBarBounds(self->PopupBounds(openAnimation_.Value()));
				const bool insidePopup = HasOpenPopup() && PointInRect(self->PopupBounds(openAnimation_.Value()), point);
				self->popupBar_.SetHostHovered(insidePopup);
				const D2D1_POINT_2F local = LocalPoint(point);
				const bool overBar = self->popupBar_.VisibleForTest() && self->popupBar_.HitBar(local);
				self->popupBar_.OnHover(overBar);
				if (insidePopup) {
					std::optional<size_t> row;
					if (!overBar) {
						row = self->PopupRowFromPoint(point);
					}
					if (self->hoveredIndex_ != row) {
						self->hoveredIndex_ = row;
						self->MarkCacheDirty();
					}
				}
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
			bool popupBarPress_ = false;
			bool popupOverlay_ = false;   // R35：默认预留条宽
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
			// R24/R38：弹层候选列表唯一滚动条实现（自动隐藏；预留 10 DIP 独立带）。
			UnifiedScrollBar popupBar_{ UnifiedScrollBar::Options{ .vertical = true, .overlay = false, .thickness = 10.0f, .minThumb = 24.0f } };
			static constexpr size_t kPopupMaxVisibleRows = 5;

		public:
			// 逐边/逐角定制入口：闭合框的边框不再硬编码。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
			// 闭合框内容视区 = 外框 - 四边边框 - 内边距；文字绘制用它。
			// 箭头仍按 ChevronGeometry()（与 kCornerRadius 绑定），不改几何探针契约。
			[[nodiscard]] D2D1_RECT_F ContentViewport() const { return SurfaceViewport(bounds_, surface_); }

			// ---- R24/R35/R38 探针 ----
			[[nodiscard]] D2D1_RECT_F PopupBoundsForTest() const { return PopupBounds(openAnimation_.Value()); }
			[[nodiscard]] D2D1_RECT_F PopupBarBoundsForTest() const { return PopupBarBounds(PopupBounds(openAnimation_.Value())); }
			[[nodiscard]] D2D1_RECT_F PopupContentRectForTest() const { return PopupContentRect(); }
			[[nodiscard]] float PopupScrollOffsetForTest() const { return popupScrollOffset_; }
			[[nodiscard]] bool PopupOpenForTest() const { return HasOpenPopup(); }
			[[nodiscard]] size_t PopupRowFromPointForTest(D2D1_POINT_2F point) const {
				const auto row = PopupRowFromPoint(point);
				return row ? *row : static_cast<size_t>(-1);
			}
			[[nodiscard]] UnifiedScrollBar& popupBarForTest() { return popupBar_; }
			[[nodiscard]] bool PopupScrollbarOverlay() const { return popupOverlay_; }
			void SetPopupScrollbarOverlay(bool overlay) {
				if (popupOverlay_ == overlay) {
					return;
				}
				popupOverlay_ = overlay;
				MarkContentChanged();
			}
		};


	} // namespace detail
} // namespace fusion::ui