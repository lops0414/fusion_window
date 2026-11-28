#ifndef FUSION_UI_COMPONENTS_DATA_LIST_BOX_HPP
#define FUSION_UI_COMPONENTS_DATA_LIST_BOX_HPP

// ListBox：单选高亮 + 滚动。
//
// R21：行数学**全部走 VirtualList**（固定行高 26、复用池、区间只算可见行），
// 选择状态跟行序号（items_ 的 row id）；滚动条范围由 VirtualList::TotalHeight() 提供。
// 兼容项：画廊动画探针仍读 RowHoverKey(2)/RowSelectedKey(2)；前 64 行保留逐行
// 动画槽（数量有界，不随 items 增长），第 65 行起走 2 槽交叉淡入（池固定）。

#include "fusion/ui/components/data/scroll_bar.hpp"
#include "fusion/ui/components/inputs/text_input.hpp"
#include "fusion/ui/components/data/virtual_list.hpp"
#include "fusion/ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class ListRowView;

		class ListBox final : public UIComponent, public VirtualList, public ScrollableContent {
		public:
			// 前 64 行保留"逐行槽"（兼容画廊探针），超过部分固定 2 槽交叉淡入。
			static constexpr size_t kRowSlotLimit = 64;
			static constexpr float kRowStride = 26.0f;
			static constexpr float kContentInset = 10.0f;
			// R24：竖条 10 DIP；overlay=false 时内容右侧扣掉条宽（默认 overlay 不挤压）。
			static constexpr float kScrollbarThickness = 10.0f;

			// ---- 三件套（R62 / 阶段 4，双向状态：选中项由控件自己改）----
			struct Options {
				// 只读镜像：组件在选中变化时**写回**它（外壳读、外部写不生效，与改造前一致）。
				Property<std::wstring> selected{};
				std::vector<std::wstring> items;      // 构造期常量
				D2D1_COLOR_F surfaceColor{};
				D2D1_COLOR_F accentColor{};
				D2D1_COLOR_F outlineColor{};
				D2D1_COLOR_F textColor{};
				Size width{};
				Size height{};
			};

			struct Slots {};
			struct Events { ::ui::Signal<std::wstring_view> selectionChanged; };

			static constexpr bool kAcceptsChildren = true;

			template <class Context>
			ListBox(Options& options, Slots&, Events& events, const Context& context)
				: options_(options),
				  events_(events),
				  items_(options.items),
				  dwriteFactory_(context.dwriteFactory),
				  surfaceColor_(options.surfaceColor),
				  accentColor_(options.accentColor),
				  outlineColor_(options.outlineColor),
				  textColor_(options.textColor) {
				onChanged_ = [this](std::wstring_view value) {
					options_.selected.StoreSilently(std::wstring(value));
					events_.selectionChanged.Emit(value);
				};
				SyncSurface();
				SetFixedRowHeight(kRowStride);
				SetRowCount(items_.size());
				scrollbar_.Bind(this);
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			ListBox(std::vector<std::wstring> items, ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor, std::function<void(std::wstring_view)> onChanged)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(storage_->events),
				  items_(std::move(items)),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(surfaceColor),
				  accentColor_(accentColor),
				  outlineColor_(outlineColor),
				  textColor_(textColor),
				  onChanged_(std::move(onChanged)),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor_), [this]() { textStyleOverride_ = true; MarkContentChanged(); })) {
				options_.items = items_;
				SyncSurface();
				SetFixedRowHeight(kRowStride);
				SetRowCount(items_.size());
				scrollbar_.Bind(this);
			}

		public:
			// 框架引导：format 与主题色由 facade 注入（颜色是构造期常量）。
			void InitializeLook(ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor) {
				format_ = std::move(format);
				surfaceColor_ = surfaceColor;
				accentColor_ = accentColor;
				outlineColor_ = outlineColor;
				textColor_ = textColor;
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor_);
				});
				SyncSurface();
			}

		private:
			void SyncSurface() {
				surface_ = SurfaceStyle::Uniform(1.0f, outlineColor_, 12.0f,
					EdgeInsets{ kContentInset, kContentInset, kContentInset, kContentInset });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Events& events_;

		public:

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || scrollbar_.WantsHostFrameTick(); }
			bool WantsFrameTick() const override { return IsAnimating(); }

			// ---- 画廊动画探针兼容（只对前 kRowSlotLimit 行有意义）----
			static std::wstring RowHoverKey(size_t index) {
				return L"listRowHover" + std::to_wstring(index);
			}

			static std::wstring RowSelectedKey(size_t index) {
				return L"listRowSelected" + std::to_wstring(index);
			}

			void OnAttachAnimations() override {
				const size_t slotRows = (std::min)(items_.size(), kRowSlotLimit);
				for (size_t index = 0; index < slotRows; ++index) {
					RegisterAnimationSlot(RowHoverKey(index), 0.0f);
					RegisterAnimationSlot(RowSelectedKey(index), index == selectedIndex_ ? 1.0f : 0.0f);
				}
				for (size_t slot = 0; slot < kCrossfadeSlots; ++slot) {
					RegisterAnimationSlot(HoverSlotKey(slot), 0.0f);
					RegisterAnimationSlot(SelectedSlotKey(slot), 0.0f);
				}
				// R24：统一滚动条的淡入/淡出与 hover 过渡必须接到同一个动画系统。
				scrollbar_.AttachAnimationSystem(animator_);
			}

			void BindOnScrollChanged(std::function<void(float)> onScrollChanged) {
				onScrollChanged_ = std::move(onScrollChanged);
			}

			void ApplyScrollNormalized(float value) {
				SetScrollY((std::clamp)(value, 0.0f, 1.0f) * MaxScrollY(ContentViewHeight()));
				scrollbar_.ContentScrolled();
				NotifyScrollChanged();
				MarkCacheDirty();
			}

			float ScrollNormalized() const {
				const float maxOffset = MaxScrollY(ContentViewHeight());
				return maxOffset > 0.01f ? (std::clamp)(ScrollY() / maxOffset, 0.0f, 1.0f) : 0.0f;
			}

			// R24：行绘制区域。overlay=true（默认）时滚动条浮在内容上、不挤压；
			// overlay=false 时右侧扣掉条宽（10 DIP），滚动条不盖内容。
			[[nodiscard]] D2D1_RECT_F RowArea() const {
				D2D1_RECT_F area = ContentViewport();
				if (!overlay_ && NeedsScrollBar()) {
					area.right = (std::max)(area.left + 1.0f, area.right - scrollbar_.ReserveExtent());
				}
				return area;
			}

			void Render(ID2D1DeviceContext* context) override {
				// 表面：填充 + 边框（与原实现一致）。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, bounds_, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				DrawSurfaceBorder(context, bounds_, frame.Scaled(1.0f + FocusProgress(), 0.5f + 0.5f * FocusProgress()),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));

				const D2D1_RECT_F rowArea = RowArea();
				context->PushAxisAlignedClip(rowArea, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				const auto window = BindWindow((std::max)(1.0f, rowArea.bottom - rowArea.top));
				for (const WindowRow& row : window) {
					if (row.row >= items_.size()) {
						continue;
					}
					const float rowTop = rowArea.top + row.top - ScrollY();
					if (rowTop + kRowStride <= rowArea.top || rowTop >= rowArea.bottom) {
						continue;
					}
					DrawRow(context, row.row, D2D1::RectF(rowArea.left, rowTop, rowArea.right, rowTop + kRowStride));
				}
				context->PopAxisAlignedClip();
				// R24：唯一滚动条实现（滑块/轨道全部由 UnifiedScrollBar 画）。
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.Render(context);
			}

			// 行绘制（RowView 转发；公开给复用池）。
			void RenderRowView(ID2D1DeviceContext* context, size_t row, const D2D1_RECT_F& rowRect) {
				DrawRow(context, row, rowRect);
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.SetHostHovered(true);
				const D2D1_POINT_2F local = LocalPoint(point);
				// R24：overlay=true 时轨道区穿透到行（只有 滑块 可拖）；overlay=false 时
				// 条占独立 gutter，轨道点击翻页。
				const bool overBar = scrollbar_.VisibleForTest() && scrollbar_.HitBar(local);
				if (overBar && (scrollbar_.HitThumb(local) || !overlay_)) {
					scrollbar_.OnPointerDown(point);
					CapturePointer(ActivePointerId());
					MarkCacheDirty();
					return;
				}
				SelectRow(RowFromPoint(point));
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.OnPointerUp(point);
				ReleasePointer(ActivePointerId());
				UIComponent::OnPointerUp(point);
				MarkCacheDirty();
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				scrollbar_.bounds = ScrollbarBounds();
				// R38：指针在宿主内（含预留带）就让条淡入；离开由 OnHover(false) 处理。
				scrollbar_.SetHostHovered(ContainsPoint(point));
				if (scrollbar_.DraggingForTest()) {
					scrollbar_.OnPointerMove(point);
					NotifyScrollChanged();
					MarkCacheDirty();
					return;
				}
				const D2D1_POINT_2F local = LocalPoint(point);
				const bool overBar = scrollbar_.VisibleForTest() && scrollbar_.HitBar(local);
				if (overBar) {
					scrollbar_.OnHover(true);
					scrollbar_.OnPointerMove(point);
					UpdateHoverRow(std::nullopt);
					return;
				}
				scrollbar_.OnHover(false);
				UpdateHoverRow(RowFromPoint(point));
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				// R38：指针进入/离开宿主 ⇒ 滚动条淡入 / 800ms 后淡出。
				scrollbar_.SetHostHovered(hovered);
				if (!hovered && !scrollbar_.DraggingForTest()) {
					scrollbar_.OnHover(false);
					UpdateHoverRow(std::nullopt);
				}
			}

			void OnFocus(bool focused) override {
				UIComponent::OnFocus(focused);
				scrollbar_.SetFocused(focused);
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!ContainsPoint(point) || !NeedsScrollBar()) {
					return false;
				}
				const float previous = ScrollY();
				SetScrollY(ScrollY() + (delta > 0 ? -3.0f * kRowStride : 3.0f * kRowStride));
				const bool changed = std::fabs(ScrollY() - previous) > 0.05f;
				if (changed) {
					NotifyScrollChanged();
					MarkCacheDirty();
					scrollbar_.ContentScrolled();
				}
				return changed;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers& modifiers) override {
				if (items_.empty()) {
					return;
				}
				const float before = ScrollY();
				switch (key) {
				case VK_UP:
					SelectIndex(selectedIndex_ > 0 ? selectedIndex_ - 1 : 0);
					break;
				case VK_DOWN:
					SelectIndex((std::min)(selectedIndex_ + 1, items_.size() - 1));
					break;
				case VK_HOME:
					SelectIndex(0);
					break;
				case VK_END:
					SelectIndex(items_.size() - 1);
					break;
				case VK_PRIOR:
					SelectIndex(selectedIndex_ > PageRows() ? selectedIndex_ - PageRows() : 0);
					break;
				case VK_NEXT:
					SelectIndex((std::min)(selectedIndex_ + PageRows(), items_.size() - 1));
					break;
				case VK_RETURN:
				case VK_SPACE:
					SelectIndex(selectedIndex_);
					break;
				default:
					(void)modifiers;
					break;
				}
				if (std::fabs(ScrollY() - before) > 0.01f) {
					scrollbar_.ContentScrolled();
					MarkCacheDirty();
				}
			}

			// 行悬停的公开入口：宿主鼠标移动走 CursorAt，外部测试走这里。
			void HoverAt(D2D1_POINT_2F point) {
				UpdateHoverRow(RowFromPoint(point));
			}

			// 逐边/逐角定制入口：外表边框不再硬编码。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
			[[nodiscard]] D2D1_RECT_F ContentViewport() const { return SurfaceViewport(bounds_, surface_); }
			[[nodiscard]] D2D1_RECT_F ContentViewport() { return SurfaceViewport(bounds_, surface_); }
			[[nodiscard]] Stats ListStats() const { return StatsNow(); }
			[[nodiscard]] size_t RowCountForTest() const { return items_.size(); }
			[[nodiscard]] size_t SelectedRow() const { return selectedIndex_; }
			[[nodiscard]] size_t RowFromPointForTest(D2D1_POINT_2F point) {
				const auto row = RowFromPoint(point);
				return row ? *row : kNoVirtualRow;
			}
			[[nodiscard]] float RowTopForTest(size_t row) {
				return ContentViewport().top + static_cast<float>(VirtualList::RowTop(row)) - ScrollY();
			}
			[[nodiscard]] bool RowVisibleForTest(size_t row) {
				const float top = RowTopForTest(row);
				const D2D1_RECT_F content = ContentViewport();
				return top >= content.top - 0.01f && top + kRowStride <= content.bottom + 0.01f;
			}

			CursorKind Cursor() const override { return CursorKind::Arrow; }

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				auto* self = const_cast<ListBox*>(this);
				self->scrollbar_.bounds = self->ScrollbarBounds();
				self->scrollbar_.SetHostHovered(ContainsPoint(point));
				const D2D1_POINT_2F local = LocalPoint(point);
				const bool overBar = self->scrollbar_.VisibleForTest() && self->scrollbar_.HitBar(local);
				self->scrollbar_.OnHover(overBar);
				if (overBar) {
					self->UpdateHoverRow(std::nullopt);
					return CursorKind::Arrow;
				}
				self->UpdateHoverRow(self->RowFromPoint(point));
				return CursorKind::Arrow;
			}

			// ---- R24 ScrollableContent（滚动条只驱动这些）----
			[[nodiscard]] float ContentHeight() const override {
				return TotalHeight();
			}
			[[nodiscard]] float ViewportHeight() const override {
				return ContentViewHeight();
			}
			[[nodiscard]] float ScrollY() const override {
				return VirtualList::ScrollY();
			}
			void SetScrollY(float value) override {
				VirtualList::SetScrollY(value);
				MarkCacheDirty();
			}
			void OnScrollbarPage(int direction) override {
				VirtualList::SetScrollY(ScrollY() + static_cast<float>(direction) * ViewportHeight());
				scrollbar_.ContentScrolled();
				MarkCacheDirty();
			}
			void OnScrollbarReveal() override {
				scrollbar_.ContentScrolled();
			}

			// ---- R24 探针 ----
			[[nodiscard]] bool ScrollbarOverlay() const { return overlay_; }
			void SetScrollbarOverlay(bool overlay) {
				if (overlay_ == overlay) {
					return;
				}
				overlay_ = overlay;
				MarkContentChanged();
			}
			[[nodiscard]] D2D1_RECT_F ScrollbarBounds() const {
				// R43：视口交给 ScrollbarState；条带只负责 track(8)+edgePadding(2)。
				return D2D1::RectF(bounds_.right - 13.0f, bounds_.top, bounds_.right, bounds_.bottom);
			}
			[[nodiscard]] float RowAreaWidthForTest() const { return RowArea().right - RowArea().left; }
			[[nodiscard]] UnifiedScrollBar& scrollbarForTest() { return scrollbar_; }

		protected:
			std::unique_ptr<RowView> CreateRowView() override;

		private:
			static constexpr size_t kCrossfadeSlots = 2;

			[[nodiscard]] static std::wstring HoverSlotKey(size_t slot) {
				return L"listHoverFade" + std::to_wstring(slot);
			}
			[[nodiscard]] static std::wstring SelectedSlotKey(size_t slot) {
				return L"listSelectFade" + std::to_wstring(slot);
			}

			bool NeedsScrollBar() const {
				return TotalHeight() > ContentViewHeight() + 0.5f;
			}

			float ContentViewHeight() const {
				return (std::max)(1.0f, ContentViewport().bottom - ContentViewport().top);
			}

			size_t PageRows() const {
				return static_cast<size_t>((std::max)(1.0f, std::floor(ContentViewHeight() / kRowStride)));
			}

			[[nodiscard]] std::optional<size_t> RowFromPoint(D2D1_POINT_2F point) {
				if (!ContainsPoint(point)) {
					return std::nullopt;
				}
				const D2D1_POINT_2F local = LocalPoint(point);
				const D2D1_RECT_F content = ContentViewport();
				if (local.x < content.left || local.x > content.right || local.y < content.top || local.y > content.bottom) {
					return std::nullopt;
				}
				const auto window = BindWindow(ContentViewHeight());
				const float contentY = local.y - content.top + ScrollY();
				for (const WindowRow& row : window) {
					if (contentY >= row.top && contentY < row.top + kRowStride) {
						return row.row < items_.size() ? std::optional<size_t>(row.row) : std::nullopt;
					}
				}
				return std::nullopt;
			}

			void SelectRow(std::optional<size_t> row) {
				if (row && *row < items_.size()) {
					SelectIndex(*row);
				}
			}

			// 悬停：前 64 行走逐行槽；其余走 2 槽交叉淡入（槽数固定）。
			void UpdateHoverRow(std::optional<size_t> row) {
				if (row == hoveredRow_) {
					return;
				}
				const std::optional<size_t> previous = hoveredRow_;
				hoveredRow_ = row;
				if (previous && *previous < items_.size() && *previous < kRowSlotLimit) {
					AnimateSlot(RowHoverKey(*previous), 0.0f, 0.16, 0.3, 0.3);
				}
				if (previous && *previous < items_.size() && *previous >= kRowSlotLimit) {
					if (hoverFadeRow_[hoverActiveSlot_] == *previous) {
						AnimateSlot(HoverSlotKey(hoverActiveSlot_), 0.0f, 0.16);
					}
				}
				if (row && *row < items_.size()) {
					if (*row < kRowSlotLimit) {
						AnimateSlot(RowHoverKey(*row), 1.0f, 0.16, 0.3, 0.3);
					}
					else {
						const size_t next = 1 - hoverActiveSlot_;
						hoverFadeRow_[next] = *row;
						hoverActiveSlot_ = next;
						AnimateSlot(HoverSlotKey(next), 1.0f, 0.16);
					}
				}
				MarkCacheDirty();
			}

			float HoverAlpha(size_t row) const {
				if (row < kRowSlotLimit) {
					return (std::clamp)(AnimationSlotValue(RowHoverKey(row), 0.0f), 0.0f, 1.0f);
				}
				float alpha = 0.0f;
				for (size_t slot = 0; slot < kCrossfadeSlots; ++slot) {
					if (hoverFadeRow_[slot] == row) {
						alpha = (std::max)(alpha, AnimationSlotValue(HoverSlotKey(slot), 0.0f));
					}
				}
				return (std::clamp)(alpha, 0.0f, 1.0f);
			}

			void SelectIndex(size_t index) {
				if (index >= items_.size()) {
					return;
				}
				const size_t previousIndex = selectedIndex_;
				selectedIndex_ = index;
				EnsureVisible(index, ContentViewHeight());
				if (onChanged_) {
					onChanged_(items_[selectedIndex_]);
				}
				if (previousIndex != selectedIndex_) {
					if (previousIndex < items_.size() && previousIndex < kRowSlotLimit) {
						AnimateSlot(RowSelectedKey(previousIndex), 0.0f, 0.16, 0.3, 0.3);
					}
					if (previousIndex < items_.size() && previousIndex >= kRowSlotLimit
						&& selectFadeRow_[selectActiveSlot_] == previousIndex) {
						AnimateSlot(SelectedSlotKey(selectActiveSlot_), 0.0f, 0.16);
					}
					if (selectedIndex_ < kRowSlotLimit) {
						AnimateSlot(RowSelectedKey(selectedIndex_), 1.0f, 0.16, 0.3, 0.3);
					}
					else {
						const size_t next = 1 - selectActiveSlot_;
						selectFadeRow_[next] = selectedIndex_;
						selectActiveSlot_ = next;
						AnimateSlot(SelectedSlotKey(next), 1.0f, 0.16);
					}
				}
				NotifyScrollChanged();
				MarkCacheDirty();
			}

			float SelectedAlpha(size_t row) const {
				if (row < kRowSlotLimit) {
					return (std::clamp)(AnimationSlotValue(RowSelectedKey(row), 0.0f), 0.0f, 1.0f);
				}
				float alpha = row == selectedIndex_ ? 1.0f : 0.0f;
				for (size_t slot = 0; slot < kCrossfadeSlots; ++slot) {
					if (selectFadeRow_[slot] == row) {
						alpha = (std::max)(alpha, AnimationSlotValue(SelectedSlotKey(slot), 0.0f));
					}
				}
				return (std::clamp)(alpha, 0.0f, 1.0f);
			}

			void DrawRow(ID2D1DeviceContext* context, size_t row, const D2D1_RECT_F& rowRect) {
				if (row >= items_.size()) {
					return;
				}
				const D2D1_RECT_F pill = D2D1::RectF(rowRect.left + 2.0f, rowRect.top + 2.0f,
					rowRect.right - 2.0f, rowRect.bottom - 2.0f);
				const float selected = SelectedAlpha(row);
				if (selected > 0.002f) {
					context->FillRoundedRectangle(D2D1::RoundedRect(pill, 8.0f, 8.0f),
						PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_,
							(0.16f + 0.12f * FocusProgress()) * selected));
				}
				const float hover = HoverAlpha(row);
				if (hover > 0.002f) {
					context->FillRoundedRectangle(D2D1::RoundedRect(pill, 8.0f, 8.0f),
						PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_,
							(0.08f + 0.08f * HoverProgress()) * hover));
				}
				auto* textBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
					textStyleOverride_ ? textStyle_->color : textColor_);
				if (!textStyleOverride_ && format_ && dwriteFactory_ && textBrush != nullptr) {
					// R16 精神：layout 只在行首次可见时建一次，滚动帧只重放（Debug 也不爆帧）。
					if (layoutCache_.size() > 256) {
						layoutCache_.clear();
					}
					ComPtr<IDWriteTextLayout>& layout = layoutCache_[row];
					if (!layout) {
						const float width = (std::max)(32.0f, (ContentViewport().right - ContentViewport().left) - 24.0f);
						if (FAILED(dwriteFactory_->CreateTextLayout(items_[row].c_str(),
							static_cast<UINT32>(items_[row].size()), format_.Get(), width, kRowStride, &layout))) {
							layout.Reset();
						}
					}
					if (layout) {
						context->DrawTextLayout(D2D1::Point2F(rowRect.left + 12.0f, rowRect.top), layout.Get(), textBrush);
						return;
					}
				}
				const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), items_[row],
					textStyleOverride_ ? &textStyle_.Get() : nullptr);
				const float textTop = rowRect.top + (std::max)(0.0f,
					std::floor(((rowRect.bottom - rowRect.top) - (std::max)(metrics.height, detail::kLineHeight)) * 0.5f));
				const D2D1_RECT_F textRect = D2D1::RectF(rowRect.left + 12.0f, textTop,
					rowRect.right - 12.0f, textTop + (std::max)(metrics.height, detail::kLineHeight) + 1.0f);
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), textBrush,
					items_[row], textRect, textStyleOverride_ ? &textStyle_.Get() : nullptr);
			}

			void NotifyScrollChanged() {
				if (onScrollChanged_) {
					onScrollChanged_(ScrollNormalized());
				}
			}

			std::vector<std::wstring> items_;
			mutable std::unordered_map<size_t, ComPtr<IDWriteTextLayout>> layoutCache_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F accentColor_{};
			D2D1_COLOR_F outlineColor_{};
			D2D1_COLOR_F textColor_{};
			TextStyleProperty textStyle_;
			bool textStyleOverride_ = false;
			size_t selectedIndex_ = 0;
			std::optional<size_t> hoveredRow_;
			bool overlay_ = false;   // R35：默认预留条宽；显式 overlay=true 才浮层覆盖
			std::function<void(std::wstring_view)> onChanged_;
			std::function<void(float)> onScrollChanged_;
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 12.0f,
				EdgeInsets{ kContentInset, kContentInset, kContentInset, kContentInset });
			// R24：整套滚动条（track/滑块/拖动/翻页/淡入淡出/取色）只在 UnifiedScrollBar 里。
			UnifiedScrollBar scrollbar_{};

			size_t hoverFadeRow_[kCrossfadeSlots]{ kNoVirtualRow, kNoVirtualRow };
			size_t selectFadeRow_[kCrossfadeSlots]{ kNoVirtualRow, kNoVirtualRow };
			size_t hoverActiveSlot_ = 0;
			size_t selectActiveSlot_ = 0;
		};

		// 行控件：只转发到 owner（复用池元素不持有动画 owner）。
		class ListRowView final : public RowView {
		public:
			explicit ListRowView(ListBox* owner)
				: owner_(owner) {
			}

			void Bind(size_t row, float rowHeight) override {
				MarkBound(row, rowHeight);
			}

			void Unbind() override {
				MarkUnbound();
			}

			void Render(ID2D1DeviceContext* context, const D2D1_RECT_F& rowRect) override {
				if (owner_ != nullptr) {
					owner_->RenderRowView(context, BoundRow(), rowRect);
				}
			}

		private:
			ListBox* owner_ = nullptr;
		};

		inline std::unique_ptr<RowView> ListBox::CreateRowView() {
			return std::make_unique<ListRowView>(this);
		}

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_LIST_BOX_HPP
