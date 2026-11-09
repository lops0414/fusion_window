#pragma once

// ListBox：单选高亮 + 滚动。

#include "ui/components/text_input.hpp"
#include "ui/core/surface_style.hpp"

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
				// 表面：旧硬编码是 RoundedRect(bounds_, 12, 12) + 1px 边框，内容四边内缩 10。
				// 边框颜色跟随 outlineColor（属性颜色见 SyncSurfaceColor 的约定）。
				surface_ = SurfaceStyle::Uniform(1.0f, outlineColor, 12.0f, EdgeInsets{ 10.0f, 10.0f, 10.0f, 10.0f });
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || embeddedBar_.IsAnimating(); }
			bool WantsFrameTick() const override {
				return IsAnimating() || ScrollRevealActive() || ScrollBarOpacity() > 0.01f || scrollBarHovered_ || draggingScroll_;
			}

			// 每行一个悬停权重 / 一个选中权重。槽只在行号变化那一次被 Animate：
			// 补间期间不再标脏，靠 IsAnimating() 要帧，Render 直接读插值。
			static std::wstring RowHoverKey(size_t index) {
				return L"listRowHover" + std::to_wstring(index);
			}

			static std::wstring RowSelectedKey(size_t index) {
				return L"listRowSelected" + std::to_wstring(index);
			}

			void OnAttachAnimations() override {
				for (size_t index = 0; index < items_.size(); ++index) {
					RegisterAnimationSlot(RowHoverKey(index), 0.0f);
					RegisterAnimationSlot(RowSelectedKey(index), index == selectedIndex_ ? 1.0f : 0.0f);
				}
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
				// 表面：填充 + 边框。焦点调制保持原乘数（宽度 1→2、描边 alpha 0.5→1）；
				// alpha 烘进边框色，画刷不透明度固定 1.0。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, bounds_, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				DrawSurfaceBorder(context, bounds_, frame.Scaled(1.0f + FocusProgress(), 0.5f + 0.5f * FocusProgress()),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));
				constexpr float kRowStride = 26.0f;
				const bool showScrollBar = NeedsScrollBar();
				const bool renderScrollBar = showScrollBar || ScrollBarOpacity() > 0.01f;
				// 行栅格（10px 内缩 / 26px 行距 / 可见行数）是命中测试、滚轮和滚动条状态
				// 共用的布局契约（见 VisibleRows / RowFromPoint / MakeScrollState），继续用
				// 固定常量；SurfaceStyle 只驱动外表绘制，内容视区见 ContentViewport()。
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
					// 选中/悬停都是逐行 0..1 权重：进入/退出各补间一次，
					// 端点值与原来一致（选中 0.16 + 0.12*Focus；悬停 0.08 + 0.08*Hover）。
					const float selected = (std::clamp)(AnimationSlotValue(RowSelectedKey(index),
						index == selectedIndex_ ? 1.0f : 0.0f), 0.0f, 1.0f);
					if (selected > 0.002f) {
						context->FillRoundedRectangle(D2D1::RoundedRect(rowRect, 8.0f, 8.0f),
							PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_,
								(0.16f + 0.12f * FocusProgress()) * selected));
					}
					const float hover = (std::clamp)(AnimationSlotValue(RowHoverKey(index),
						hoveredRow_ && *hoveredRow_ == index ? 1.0f : 0.0f), 0.0f, 1.0f);
					if (hover > 0.002f) {
						context->FillRoundedRectangle(D2D1::RoundedRect(rowRect, 8.0f, 8.0f),
							PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_,
								(0.08f + 0.08f * HoverProgress()) * hover));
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
				UpdateHoverRow(RowFromPoint(point));
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered && !draggingScroll_) {
					AssignAndDirty(scrollBarHovered_, false);
					UpdateHoverRow(std::nullopt);
				}
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!ContainsPoint(point) || !NeedsScrollBar()) {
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

			// 行悬停的公开入口：宿主鼠标移动走 CursorAt，探针/外部测试走这里。
			// 只有行号真的变了才启动补间。
			void HoverAt(D2D1_POINT_2F point) {
				UpdateHoverRow(RowFromPoint(point));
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
				// 行悬停只能从指针位置来：宿主对鼠标移动的目标调用的是
				// CursorAt(point)，OnPointerMove 只发给按下捕获的控件。
				const_cast<ListBox*>(this)->UpdateHoverRow(RowFromPoint(point));
				if (scrollBarHovered_) {
					TouchScrollReveal();
				}
				const_cast<ListBox*>(this)->UpdateScrollBarAnimation(ShouldRevealScrollBar());
				return CursorKind::Arrow;
			}

			std::optional<size_t> RowFromPoint(D2D1_POINT_2F point) const {
				if (!ContainsPoint(point)) {
					return std::nullopt;
				}
				const D2D1_POINT_2F local = LocalPoint(point);
				const float relativeY = local.y - bounds_.top - 10.0f;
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

			// 只有悬停行真的变了才启动补间并标脏；补间过程中不会再进这里。
			void UpdateHoverRow(std::optional<size_t> row) {
				if (row == hoveredRow_) {
					return;
				}
				const std::optional<size_t> previous = hoveredRow_;
				hoveredRow_ = row;
				if (previous && *previous < items_.size()) {
					AnimateSlot(RowHoverKey(*previous), 0.0f, 0.16, 0.3, 0.3);
				}
				if (row && *row < items_.size()) {
					AnimateSlot(RowHoverKey(*row), 1.0f, 0.16, 0.3, 0.3);
				}
				// 槽动画只改插值、不标脏；若本控件被录进静态段，旧行的悬停底色会
				// 一直留在段里（滑过几行就留下几块残影）。补一次标脏，让包含它的段重录。
				MarkCacheDirty();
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
				if (previousSelectedIndex != selectedIndex_) {
					// 旧行淡出、新行淡入，各一次 0.16s；不再整块 MarkCacheDirty。
					if (previousSelectedIndex < items_.size()) {
						AnimateSlot(RowSelectedKey(previousSelectedIndex), 0.0f, 0.16, 0.3, 0.3);
					}
					AnimateSlot(RowSelectedKey(selectedIndex_), 1.0f, 0.16, 0.3, 0.3);
					// 槽动画不标脏 → 旧行选中底色会留在静态段里（切几次页叠出好几块）。
					MarkCacheDirty();
					return;
				}
				if (previousTopIndex != topIndex_) {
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
			// 外表样式（旧硬编码：r=12、1px 边框、四边 10px 内缩）。公开入口见 SetSurfaceStyle。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 12.0f,
				EdgeInsets{ 10.0f, 10.0f, 10.0f, 10.0f });
			ScrollBar embeddedBar_{ ScrollOrientation::Vertical, surfaceColor_, accentColor_, outlineColor_, 0.0f, 0.5f, nullptr };
			static constexpr float kScrollGutter = 18.0f;

		public:
			// 逐边/逐角定制入口：外表边框不再硬编码。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
			// 内容视区 = 外框 - 四边边框 - 内边距。行布局仍走上面的固定栅格，
			// 所以这里只给绘制/外部布局用，不改命中测试。
			[[nodiscard]] D2D1_RECT_F ContentViewport() const { return SurfaceViewport(bounds_, surface_); }
		};


	} // namespace detail
} // namespace fusion::ui