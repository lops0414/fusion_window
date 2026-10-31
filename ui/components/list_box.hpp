#pragma once

// ListBox：单选高亮 + 滚动。

#include "ui/components/text_input.hpp"

namespace fusion::ui {
	namespace detail {

		class ListBox final : public UIComponent {
		public:
			ListBox(std::vector<std::wstring> items,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				std::function<void(std::wstring_view)> onChanged)
				: items_(std::move(items)), dwriteFactory_(std::move(dwriteFactory)), format_(std::move(format)), surfaceColor_(surfaceColor), accentColor_(accentColor), outlineColor_(outlineColor), textColor_(textColor), onChanged_(std::move(onChanged)), textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor_), [this]() { textStyleOverride_ = true; MarkContentChanged(); })) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || embeddedBar_.IsAnimating(); }
			bool WantsFrameTick() const override {
				return IsAnimating() || ScrollRevealActive() || ScrollBarOpacity() > 0.01f || scrollBarHovered_ || draggingScroll_;
			}

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"scrollbarVisibility", 0.0f);
				embeddedBar_.AttachAnimationSystem(animator_);
			}

			void BindOnScrollChanged(std::function<void(float)> onScrollChanged) {
				onScrollChanged_ = std::move(onScrollChanged);
			}

			void ApplyScrollNormalized(float value) {
				const size_t maxOffset = items_.size() > VisibleRows() ? items_.size() - VisibleRows() : 0;
				topIndex_ = static_cast<size_t>(Clamp01(value) * static_cast<float>(maxOffset));
				NotifyScrollChanged();
				MarkCacheDirty();
			}

			float ScrollNormalized() const {
				const size_t maxOffset = items_.size() > VisibleRows() ? items_.size() - VisibleRows() : 0;
				if (maxOffset == 0) {
					return 0.0f;
				}
				return static_cast<float>(topIndex_) / static_cast<float>(maxOffset);
			}

			void Render(ID2D1DeviceContext* context) override {
				UpdateScrollBarAnimation(ShouldRevealScrollBar());
				context->FillRoundedRectangle(D2D1::RoundedRect(bounds_, 12.0f, 12.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->DrawRoundedRectangle(D2D1::RoundedRect(bounds_, 12.0f, 12.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.5f + 0.5f * FocusProgress()), 1.0f + FocusProgress());
				constexpr float kRowStride = 26.0f;
				const bool showScrollBar = NeedsScrollBar();
				const bool renderScrollBar = showScrollBar || ScrollBarOpacity() > 0.01f;
				D2D1_RECT_F content = InflateRect(bounds_, 10.0f);
				if (renderScrollBar) {
					content.right -= kScrollGutter;
				}
				context->PushAxisAlignedClip(content, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				for (size_t row = 0; row < VisibleRows(); ++row) {
					size_t index = topIndex_ + row;
					if (index >= items_.size()) {
						break;
					}
					const float rowTop = content.top + row * kRowStride;
					D2D1_RECT_F rowRect = D2D1::RectF(content.left + 2.0f, rowTop + 2.0f, content.right - 2.0f, rowTop + kRowStride - 2.0f);
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), items_[index], textStyleOverride_ ? &textStyle_.Get() : nullptr);
					const float textTop = rowRect.top + (std::max)(0.0f, std::floor(((rowRect.bottom - rowRect.top) - (std::max)(metrics.height, detail::kLineHeight)) * 0.5f));
					const D2D1_RECT_F textRect = D2D1::RectF(rowRect.left + 12.0f, textTop, rowRect.right - 12.0f, textTop + (std::max)(metrics.height, detail::kLineHeight) + 1.0f);
					if (index == selectedIndex_) {
						context->FillRoundedRectangle(D2D1::RoundedRect(rowRect, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.16f + 0.12f * FocusProgress()));
					}
					if (hoveredRow_ && *hoveredRow_ == index) {
						context->FillRoundedRectangle(D2D1::RoundedRect(rowRect, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.08f + 0.08f * HoverProgress()));
					}
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, textStyleOverride_ ? textStyle_->color : textColor_), items_[index], textRect, textStyleOverride_ ? &textStyle_.Get() : nullptr);
				}
				context->PopAxisAlignedClip();
				if (renderScrollBar) {
					const auto state = MakeScrollState();
					const float ext = state.contentExtent > 0.01f ? state.contentExtent : 1.0f;
					const float vp = state.viewport.bottom - state.viewport.top;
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
					dragOriginY_ = point.y;
					originTopIndex_ = topIndex_;
					return;
				}
				SelectRow(RowFromPoint(point));
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				draggingScroll_ = false;
				AssignAndDirty(scrollBarHovered_, NeedsScrollBar() && MakeScrollState().HitTrack(point));
				if (scrollBarHovered_) {
					TouchScrollReveal();
				}
				UIComponent::OnPointerUp(point);
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				if (draggingScroll_ && NeedsScrollBar()) {
					TouchScrollReveal();
					const auto state = MakeScrollState();
					const auto track = state.TrackBounds();
					const auto thumb = state.ThumbBounds();
					const float thumbHeight = thumb.bottom - thumb.top;
					const float trackHeight = (std::max)(1.0f, (track.bottom - track.top) - thumbHeight);
					const size_t maxOffset = items_.size() > VisibleRows() ? items_.size() - VisibleRows() : 0;
					if (maxOffset > 0) {
						const float deltaRatio = (point.y - dragOriginY_) / trackHeight;
						const size_t nextTopIndex = (std::min)(maxOffset, static_cast<size_t>((std::max)(0.0f, std::round(originTopIndex_ + deltaRatio * maxOffset))));
						if (nextTopIndex != topIndex_) {
							topIndex_ = nextTopIndex;
							NotifyScrollChanged();
							MarkCacheDirty();
						}
					}
					return;
				}
				AssignAndDirty(hoveredRow_, RowFromPoint(point));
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
				const size_t previous = topIndex_;
				if (delta > 0 && topIndex_ > 0) {
					--topIndex_;
				}
				else if (delta < 0 && topIndex_ + VisibleRows() < items_.size()) {
					++topIndex_;
				}
				const bool changed = previous != topIndex_;
				if (changed) {
					NotifyScrollChanged();
					MarkCacheDirty();
					TouchScrollReveal();
				}
				return changed;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (items_.empty()) {
					return;
				}
				if (key == VK_UP && selectedIndex_ > 0) {
					SelectIndex(selectedIndex_ - 1);
				}
				if (key == VK_DOWN && selectedIndex_ + 1 < items_.size()) {
					SelectIndex(selectedIndex_ + 1);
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
				scrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(650);
			}

			bool ShouldRevealScrollBar() const {
				return NeedsScrollBar() && (scrollBarHovered_ || draggingScroll_ || ScrollRevealActive());
			}

			void UpdateScrollBarAnimation(bool visible) {
				if (visible == scrollBarVisibleTarget_) {
					return;
				}
				scrollBarVisibleTarget_ = visible;
				AnimateSlotLinear(L"scrollbarVisibility", visible ? 1.0f : 0.0f, 0.16);
			}

			bool NeedsScrollBar() const {
				return items_.size() > VisibleRows();
			}

			size_t VisibleRows() const {
				return static_cast<size_t>((std::max)(1.0f, std::floor((bounds_.bottom - bounds_.top - 20.0f) / 26.0f)));
			}

			ScrollbarState MakeScrollState() const {
				ScrollbarState state{ ScrollOrientation::Vertical };
				state.viewport = bounds_;
				state.contentExtent = static_cast<float>(items_.size()) * 26.0f + 20.0f;
				state.offset = static_cast<float>(topIndex_) * 26.0f;
				state.inset = 10.0f;
				state.edgePadding = 2.0f;
				state.hovered = scrollBarHovered_ || draggingScroll_;
				state.dragging = draggingScroll_;
				return state;
			}

			CursorKind Cursor() const override { return CursorKind::Arrow; }

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				AssignAndDirty(scrollBarHovered_, NeedsScrollBar() && MakeScrollState().HitTrack(point));
				if (scrollBarHovered_) {
					TouchScrollReveal();
				}
				const_cast<ListBox*>(this)->UpdateScrollBarAnimation(ShouldRevealScrollBar());
				return CursorKind::Arrow;
			}

			std::optional<size_t> RowFromPoint(D2D1_POINT_2F point) const {
				if (!PointInRect(bounds_, point)) {
					return std::nullopt;
				}
				const float relativeY = point.y - bounds_.top - 10.0f;
				if (relativeY < 0.0f) {
					return std::nullopt;
				}
				size_t row = static_cast<size_t>(relativeY / 26.0f);
				if (row >= VisibleRows()) {
					return std::nullopt;
				}
				return topIndex_ + row;
			}

			void SelectRow(std::optional<size_t> row) {
				if (row && *row < items_.size()) {
					SelectIndex(*row);
				}
			}

			void SelectIndex(size_t index) {
				const size_t previousSelectedIndex = selectedIndex_;
				const size_t previousTopIndex = topIndex_;
				selectedIndex_ = index;
				if (selectedIndex_ < topIndex_) {
					topIndex_ = selectedIndex_;
				}
				if (selectedIndex_ >= topIndex_ + VisibleRows()) {
					topIndex_ = selectedIndex_ - VisibleRows() + 1;
				}
				if (onChanged_) {
					onChanged_(items_[selectedIndex_]);
				}
				if (previousSelectedIndex != selectedIndex_ || previousTopIndex != topIndex_) {
					MarkCacheDirty();
				}
			}

			void NotifyScrollChanged() {
				if (onScrollChanged_) {
					onScrollChanged_(ScrollNormalized());
				}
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
			size_t topIndex_ = 0;
			std::optional<size_t> hoveredRow_;
			mutable bool scrollBarHovered_ = false;
			bool draggingScroll_ = false;
			bool scrollBarVisibleTarget_ = false;
			float dragOriginY_ = 0.0f;
			size_t originTopIndex_ = 0;
			mutable std::chrono::steady_clock::time_point scrollRevealUntil_{};
			std::function<void(std::wstring_view)> onChanged_;
			std::function<void(float)> onScrollChanged_;
			ScrollBar embeddedBar_{ ScrollOrientation::Vertical, surfaceColor_, accentColor_, outlineColor_, 0.0f, 0.5f, nullptr };
			static constexpr float kScrollGutter = 18.0f;
		};


	} // namespace detail
} // namespace fusion::ui