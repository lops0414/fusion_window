#ifndef FUSION_UI_COMPONENTS_DATA_VIRTUAL_LIST_VIEW_HPP
#define FUSION_UI_COMPONENTS_DATA_VIRTUAL_LIST_VIEW_HPP

// R21：通用虚拟列表（滚动容器）——`VirtualScrollView` / `VirtualListView`。
//
// 用途：TreeView 之外的"大列表"入口。行数据两种来源：
//   · 显式行（Virtualize(rows)）：id + text，适合 1 万行以内的选择列表；
//   · 生成式（Virtualize(count, textProvider)）：只给行数与文本 provider，
//     100 万行零逐行存储（id 由行号生成），证明"与总行数无关"。
// 懒加载：`SetLoading(true)` 追加一条骨架占位行；`SetMoreCount(n)` 追加 "+N more"
// 尾行（点击发 OnLoadMore）。两者都不改变已有行的 scrollY（不跳）。
//
// R15/R21：命中/选择用 LocalPoint + 已实现行窗口；选择跟 row id，不跟控件实例；
// 滚动条范围来自 VirtualList::TotalHeight()。
// R23：hover/选中 2 槽交叉淡入（100/120ms）；loading 骨架 160ms 淡入。

#include "fusion/ui/components/data/scroll_bar.hpp"
#include "fusion/ui/components/data/text_layout_cache.hpp"
#include "fusion/ui/components/data/virtual_list.hpp"
#include "fusion/ui/core/ui_component.hpp"
#include "fusion/ui/theme/theme.hpp"
#include "fusion/ui/api/widgets.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fusion::ui {

	// 行数据（显式模式）。
	struct VirtualRow {
		std::wstring id;
		std::wstring text;
	};

	namespace detail {

		class VirtualRowView;

		class VirtualListView final : public UIComponent, public VirtualList {
		public:
			struct Options {
				float rowHeight = 28.0f;
				float indent = 12.0f;
				bool showScrollbar = true;
				// R35：默认预留条宽（内容右侧扣 10 DIP）；显式 overlay=true 才浮层覆盖。
				bool overlay = false;
			};

			VirtualListView(Options options, ComPtr<IDWriteTextFormat> format, ComPtr<IDWriteFactory> dwriteFactory, ::ui::ThemeTokens tokens)
				: options_(options),
				  format_(std::move(format)),
				  dwriteFactory_(std::move(dwriteFactory)),
				  tokens_(tokens),
				  selectedId(std::wstring{}, [this]() { MarkContentChanged(); }) {
				options_.rowHeight = (std::clamp)(options_.rowHeight, 16.0f, 64.0f);
				SetFixedRowHeight(options_.rowHeight);
				SetRowCount(0);
				// R24：VirtualScrollView 自己不再画/算滚动条；内容量走 ScrollContent 适配器
				// （本控件既有公开 `ContentHeight()` 表示视口像素高，为兼容 R21 测试保留，
				//   不能直接改语义，因此用适配器实现 ScrollableContent 契约）。
				scrollbar_.Bind(&scrollContent_);
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool SupportsCachedRendering() const override { return false; }
			bool WantsFrameTick() const override { return IsAnimating(); }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || scrollbar_.WantsHostFrameTick(); }

			void OnAttachAnimations() override {
				for (size_t slot = 0; slot < kCrossfadeSlots; ++slot) {
					RegisterAnimationSlot(HoverSlotKey(slot), 0.0f);
					RegisterAnimationSlot(SelectSlotKey(slot), 0.0f);
				}
				RegisterAnimationSlot(L"loadingReveal", 0.0f);
				// R24：统一滚动条接同一个动画系统（150/200ms 淡入淡出、hover 90ms）。
				scrollbar_.AttachAnimationSystem(animator_);
			}

			// ---- 数据 ----
			void SetRows(std::vector<VirtualRow> rows) {
				rows_ = std::move(rows);
				dataRows_ = rows_.size();
				idProvider_ = {};
				textProvider_ = {};
				RefreshRowCount();
			}

			void SetRowCount(size_t count) {
				rows_.clear();
				idProvider_ = {};
				textProvider_ = {};
				dataRows_ = count;
				RefreshRowCount();
			}

			void SetRowCount(size_t count, std::function<std::wstring(size_t)> textProvider) {
				rows_.clear();
				idProvider_ = {};
				textProvider_ = std::move(textProvider);
				dataRows_ = count;
				RefreshRowCount();
			}

			void AppendRows(std::vector<VirtualRow> rows) {
				rows_.insert(rows_.end(), std::make_move_iterator(rows.begin()), std::make_move_iterator(rows.end()));
				dataRows_ = rows_.size();
				RefreshRowCount();
			}

			void SetLoading(bool loading) {
				if (loading_ == loading) {
					return;
				}
				loading_ = loading;
				RefreshRowCount();
				AnimateSlot(L"loadingReveal", loading ? 1.0f : 0.0f, 0.16);
			}

			void SetMoreCount(size_t more) {
				if (moreCount_ == more) {
					return;
				}
				moreCount_ = more;
				RefreshRowCount();
			}

			[[nodiscard]] size_t DataRowCount() const { return dataRows_; }
			[[nodiscard]] size_t TotalRowCount() const { return TotalRows(); }
			[[nodiscard]] bool Loading() const { return loading_; }
			[[nodiscard]] size_t MoreCount() const { return moreCount_; }

			[[nodiscard]] bool RowIsLoading(size_t row) const { return loading_ && row == dataRows_; }
			[[nodiscard]] bool RowIsMore(size_t row) const {
				return moreCount_ > 0 && row == dataRows_ + (loading_ ? 1 : 0);
			}

			[[nodiscard]] std::wstring RowId(size_t row) const {
				if (row >= TotalRows()) {
					return std::wstring{};
				}
				if (row < dataRows_) {
					if (!rows_.empty()) {
						return rows_[row].id;
					}
					if (idProvider_) {
						return idProvider_(row);
					}
					return L"row:" + std::to_wstring(row);
				}
				if (RowIsLoading(row)) {
					return L"@loading";
				}
				return L"@more";
			}

			[[nodiscard]] std::wstring RowText(size_t row) const {
				if (row >= TotalRows()) {
					return std::wstring{};
				}
				if (row < dataRows_) {
					if (!rows_.empty()) {
						return rows_[row].text;
					}
					if (textProvider_) {
						return textProvider_(row);
					}
					return L"Item " + std::to_wstring(row);
				}
				if (RowIsLoading(row)) {
					return L"Loading…";
				}
				return L"+" + std::to_wstring(moreCount_) + L" more";
			}

			// ---- 选择 ----
			void selectRow(size_t row, const KeyModifiers& modifiers) {
				(void)modifiers;
				if (row >= TotalRows()) {
					return;
				}
				if (RowIsMore(row)) {
					// "+N more"：请求下一页，不改变当前选择。
					onLoadMore_.Emit();
					return;
				}
				const std::wstring id = RowId(row);
				selectRowId(id);
			}

			void selectRowId(std::wstring_view id) {
				if (id.empty()) {
					selectedId = std::wstring{};
					selectedRow_ = kNoVirtualRow;
					MarkContentChanged();
					return;
				}
				size_t row = FindRowId(id);
				if (row == kNoVirtualRow) {
					return;
				}
				selectedRow_ = row;
				selectedId = std::wstring(id);
				StartSelectFade(row);
				EnsureVisible(row, ViewportHeight());
				PublishSelection();
				MarkContentChanged();
			}

			[[nodiscard]] size_t SelectedRow() const { return selectedRow_; }
			[[nodiscard]] ::ui::Connection OnSelectionChanged(std::function<void(std::wstring_view)> callback) {
				return onSelectionChanged_.Connect(std::move(callback));
			}
			[[nodiscard]] ::ui::Connection OnLoadMore(std::function<void()> callback) {
				return onLoadMore_.Connect(std::move(callback));
			}

			// ---- 交互 ----
			void Render(ID2D1DeviceContext* context) override {
				if (context == nullptr || !visible_) {
					return;
				}
				const D2D1_RECT_F area = ContentRect();
				if (area.right <= area.left || area.bottom <= area.top) {
					return;
				}
				context->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				const D2D1_RECT_F rowArea = RowArea();
				const auto window = BindWindow((std::max)(1.0f, rowArea.bottom - rowArea.top));
				const float reveal = AnimationSlotValue(L"loadingReveal", loading_ ? 1.0f : 0.0f);
				for (const WindowRow& row : window) {
					const float top = rowArea.top + row.top - ScrollY();
					if (top + options_.rowHeight <= rowArea.top || top >= rowArea.bottom) {
						continue;
					}
					const D2D1_RECT_F rowRect = D2D1::RectF(rowArea.left, top, rowArea.right, top + options_.rowHeight);
					if (RowIsLoading(row.row)) {
						DrawLoadingRow(context, rowRect, reveal);
					}
					else {
						DrawRow(context, row.row, rowRect, RowIsMore(row.row));
					}
				}
				context->PopAxisAlignedClip();
				// R24：唯一滚动条实现（滑块/轨道/拖动/翻页/淡入淡出全在 UnifiedScrollBar）。
				if (options_.showScrollbar) {
					scrollbar_.bounds = ScrollbarBounds();
					scrollbar_.Render(context);
				}
				DrawFocusRing(context, area);
			}

			void RenderRowView(ID2D1DeviceContext* context, size_t row, const D2D1_RECT_F& rowRect) {
				if (RowIsLoading(row)) {
					DrawLoadingRow(context, rowRect, AnimationSlotValue(L"loadingReveal", 1.0f));
				}
				else {
					DrawRow(context, row, rowRect, RowIsMore(row));
				}
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				// R38：指针进入/离开宿主 ⇒ 滚动条淡入 / 800ms 后淡出。
				scrollbar_.SetHostHovered(hovered && options_.showScrollbar);
				if (!hovered && !scrollbar_.DraggingForTest()) {
					SetHoverRow(kNoVirtualRow);
					scrollbar_.OnHover(false);
				}
			}

			void OnFocus(bool focused) override {
				UIComponent::OnFocus(focused);
				scrollbar_.SetFocused(focused && options_.showScrollbar);
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.SetHostHovered(ContainsPoint(point) && options_.showScrollbar);
				if (scrollbar_.DraggingForTest()) {
					scrollbar_.OnPointerMove(point);
					MarkContentChanged();
					return;
				}
				const D2D1_POINT_2F local = LocalPoint(point);
				const bool overBar = options_.showScrollbar && scrollbar_.VisibleForTest() && scrollbar_.HitBar(local);
				if (overBar) {
					scrollbar_.OnHover(true);
					scrollbar_.OnPointerMove(point);
					SetHoverRow(kNoVirtualRow);
					MarkContentChanged();
					return;
				}
				scrollbar_.OnHover(false);
				SetHoverRow(HitTestRowLocal(local));
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.SetHostHovered(true);
				const D2D1_POINT_2F local = LocalPoint(point);
				// R24：overlay=true 时轨道区穿透到行（只有 滑块 可拖）；overlay=false 时轨道翻页。
				const bool overBar = options_.showScrollbar && scrollbar_.VisibleForTest() && scrollbar_.HitBar(local);
				if (overBar && (scrollbar_.HitThumb(local) || !options_.overlay)) {
					scrollbar_.OnPointerDown(point);
					CapturePointer(ActivePointerId());
					MarkContentChanged();
					return;
				}
				const size_t row = HitTestRowLocal(local);
				if (row != kNoVirtualRow) {
					selectRow(row, KeyModifiers{});
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.OnPointerUp(point);
				ReleasePointer(ActivePointerId());
				UIComponent::OnPointerUp(point);
				MarkContentChanged();
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!ContainsPoint(point)) {
					return false;
				}
				const float previous = ScrollY();
				ScrollBy(delta > 0 ? -3.0f * options_.rowHeight : 3.0f * options_.rowHeight);
				const bool changed = std::fabs(ScrollY() - previous) > 0.05f;
				if (changed) {
					scrollbar_.ContentScrolled();
					MarkContentChanged();
				}
				return changed;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers& modifiers) override {
				if (TotalRows() == 0) {
					return;
				}
				const size_t page = (std::max)(1.0f, std::floor(ContentHeight() / options_.rowHeight));
				size_t row = selectedRow_ == kNoVirtualRow ? 0 : selectedRow_;
				switch (key) {
				case VK_UP:
					row = row > 0 ? row - 1 : 0;
					break;
				case VK_DOWN:
					row = (std::min)(row + 1, TotalRows() - 1);
					break;
				case VK_HOME:
					row = 0;
					break;
				case VK_END:
					row = TotalRows() - 1;
					break;
				case VK_PRIOR:
					row = row > page ? row - page : 0;
					break;
				case VK_NEXT:
					row = (std::min)(row + page, TotalRows() - 1);
					break;
				case VK_RETURN:
				case VK_SPACE:
					selectRow(row, modifiers);
					return;
				default:
					return;
				}
				selectRow(row, modifiers);
			}

			CursorKind Cursor() const override { return CursorKind::Arrow; }

			// ---- 滚动动画（R21：150–250ms）----
			void scrollToRowAnimated(size_t row, bool alignTop) {
				if (row >= TotalRows()) {
					return;
				}
				const float viewport = ContentHeight();
				float target = VirtualList::RowTop(row);
				if (!alignTop) {
					const float top = target;
					const float bottom = top + options_.rowHeight;
					if (top < ScrollY()) {
						target = top;
					}
					else if (bottom > ScrollY() + viewport) {
						target = bottom - viewport;
					}
					else {
						return;
					}
				}
				target = (std::clamp)(target, 0.0f, MaxScrollY(viewport));
				if (scrollAnimActive_) {
					SetScrollY(scrollAnimTo_);
					scrollAnimActive_ = false;
				}
				int slot = -1;
				for (size_t index = 0; index < scrollSlotFree_.size(); ++index) {
					if (scrollSlotFree_[index]) {
						slot = static_cast<int>(index);
						break;
					}
				}
				if (slot < 0) {
					SetScrollY(target);
					MarkContentChanged();
					return;
				}
				scrollSlotFree_[static_cast<size_t>(slot)] = false;
				scrollAnimSlot_ = slot;
				scrollAnimFrom_ = ScrollY();
				scrollAnimTo_ = target;
				scrollAnimActive_ = true;
				AnimateSlot(ScrollSlotKey(static_cast<size_t>(slot)), 1.0f, 0.20);
				MarkContentChanged();
			}

			[[nodiscard]] float ScrollAnimationProgress() const {
				if (scrollAnimSlot_ < 0 || !scrollAnimActive_) {
					return 0.0f;
				}
				return AnimationSlotValue(ScrollSlotKey(static_cast<size_t>(scrollAnimSlot_)), 0.0f);
			}

			// ---- 观测 ----
			[[nodiscard]] size_t HitTestRowId(D2D1_POINT_2F point) {
				return HitTestRowLocal(LocalPoint(point));
			}
			[[nodiscard]] std::wstring HitTestRowKey(D2D1_POINT_2F point) {
				return RowId(HitTestRowId(point));
			}
			[[nodiscard]] float RowTopForTest(size_t row) {
				return ContentRect().top + static_cast<float>(VirtualList::RowTop(row)) - ScrollY();
			}
			[[nodiscard]] bool RowVisibleForTest(size_t row) const {
				const float top = static_cast<float>(VirtualList::RowTop(row)) - ScrollY();
				return top >= -0.01f && top + options_.rowHeight <= ContentHeight() + 0.01f;
			}
			[[nodiscard]] Stats ListStats() const { return StatsNow(); }
			[[nodiscard]] ScrollMetrics ScrollbarMetricsForTest() const { return ScrollbarMetrics(ContentHeight()); }
			[[nodiscard]] float ContentHeight() const {
				return (std::max)(1.0f, bounds_.bottom - bounds_.top - 2.0f);
			}
			[[nodiscard]] float RowStride() const { return options_.rowHeight; }
			[[nodiscard]] size_t FindRowId(std::wstring_view id) const {
				// 生成式行 id 是 "row:<n>"：O(1) 解析（100 万行不能线性扫）。
				if (rows_.empty() && id.starts_with(L"row:")) {
					size_t value = 0;
					for (const wchar_t ch : id.substr(4)) {
						if (ch < L'0' || ch > L'9') {
							value = kNoVirtualRow;
							break;
						}
						value = value * 10 + static_cast<size_t>(ch - L'0');
					}
					return value < dataRows_ ? value : kNoVirtualRow;
				}
				const size_t count = TotalRows();
				for (size_t row = 0; row < count; ++row) {
					if (RowId(row) == id) {
						return row;
					}
				}
				return kNoVirtualRow;
			}
			[[nodiscard]] bool RowIsMoreForTest(size_t row) const { return RowIsMore(row); }
			[[nodiscard]] bool RowIsLoadingForTest(size_t row) const { return RowIsLoading(row); }
			[[nodiscard]] std::wstring RowIdForTest(size_t row) const { return RowId(row); }
			[[nodiscard]] std::wstring RowTextForTest(size_t row) const { return RowText(row); }

			// 公共状态
			Property<std::wstring> selectedId;

		protected:
			std::unique_ptr<RowView> CreateRowView() override;

		private:
			static constexpr size_t kCrossfadeSlots = 2;

			[[nodiscard]] static std::wstring HoverSlotKey(size_t slot) {
				return L"vlHover" + std::to_wstring(slot);
			}
			[[nodiscard]] static std::wstring SelectSlotKey(size_t slot) {
				return L"vlSelect" + std::to_wstring(slot);
			}
			[[nodiscard]] static std::wstring ScrollSlotKey(size_t slot) {
				return L"vlScroll" + std::to_wstring(slot);
			}

			[[nodiscard]] size_t TotalRows() const {
				return dataRows_ + (loading_ ? 1 : 0) + (moreCount_ > 0 ? 1 : 0);
			}

			void RefreshRowCount() {
				SetRowCountRows(TotalRows());
			}

			void SetRowCountRows(size_t count) {
				VirtualList::SetRowCount(count);
				if (selectedRow_ != kNoVirtualRow && selectedRow_ >= count) {
					selectedRow_ = count == 0 ? kNoVirtualRow : count - 1;
				}
			}

			[[nodiscard]] D2D1_RECT_F ContentRect() const {
				return D2D1::RectF(bounds_.left + 1.0f, bounds_.top + 1.0f, bounds_.right - 1.0f, bounds_.bottom - 1.0f);
			}

			size_t HitTestRowLocal(D2D1_POINT_2F local) {
				const D2D1_RECT_F area = ContentRect();
				if (local.x < area.left || local.x > area.right || local.y < area.top || local.y > area.bottom) {
					return kNoVirtualRow;
				}
				if (options_.showScrollbar && !options_.overlay
					&& local.x > area.right - scrollbar_.ReserveExtent()) {
					// R38/R35：非 overlay 的预留带归 ScrollBar；overlay 时行命中穿透。
					return kNoVirtualRow;
				}
				const auto window = BindWindow(ContentHeight());
				const float contentY = local.y - area.top + ScrollY();
				for (const WindowRow& row : window) {
					if (contentY >= row.top && contentY < row.top + options_.rowHeight && row.row < TotalRows()) {
						return row.row;
					}
				}
				return kNoVirtualRow;
			}

			void SetHoverRow(size_t row) {
				if (row == hoverRow_[hoverActiveSlot_]) {
					return;
				}
				const size_t previous = hoverActiveSlot_;
				const size_t next = 1 - previous;
				hoverRow_[next] = row;
				hoverActiveSlot_ = next;
				AnimateSlot(HoverSlotKey(previous), 0.0f, 0.10);
				AnimateSlot(HoverSlotKey(next), row == kNoVirtualRow ? 0.0f : 1.0f, 0.10);
				MarkContentChanged();
			}

			float HoverAlpha(size_t row) const {
				float alpha = 0.0f;
				for (size_t slot = 0; slot < kCrossfadeSlots; ++slot) {
					if (hoverRow_[slot] == row) {
						alpha = (std::max)(alpha, AnimationSlotValue(HoverSlotKey(slot), 0.0f));
					}
				}
				return (std::clamp)(alpha, 0.0f, 1.0f);
			}

			void StartSelectFade(size_t row) {
				const size_t previous = selectActiveSlot_;
				const size_t next = 1 - previous;
				selectRow_[next] = row;
				selectActiveSlot_ = next;
				AnimateSlot(SelectSlotKey(previous), 0.0f, 0.12);
				AnimateSlot(SelectSlotKey(next), 1.0f, 0.12);
			}

			float SelectionAlpha(size_t row) const {
				float alpha = row == selectedRow_ ? 1.0f : 0.0f;
				for (size_t slot = 0; slot < kCrossfadeSlots; ++slot) {
					if (selectRow_[slot] == row) {
						alpha = (std::max)(alpha, AnimationSlotValue(SelectSlotKey(slot), 0.0f));
					}
				}
				return (std::clamp)(alpha, 0.0f, 1.0f);
			}

			void PublishSelection() {
				const std::wstring copy = RowId(selectedRow_);
				onSelectionChanged_.Emit(copy);
			}

			// R24：行绘制区域（overlay 默认不挤压；overlay=false 扣 10 DIP）。
			[[nodiscard]] D2D1_RECT_F RowArea() const {
				D2D1_RECT_F area = ContentRect();
				if (options_.showScrollbar && !options_.overlay && ScrollbarOverflow()) {
					area.right = (std::max)(area.left + 1.0f, area.right - scrollbar_.ReserveExtent());
				}
				return area;
			}
			[[nodiscard]] bool ScrollbarOverflow() const {
				return TotalHeight() > ViewportContentHeight() + 0.5f;
			}

			[[nodiscard]] D2D1_RECT_F ScrollbarBounds() const {
				return D2D1::RectF(bounds_.right - 13.0f, bounds_.top, bounds_.right, bounds_.bottom);
			}

			// ScrollableContent 适配器：契约里的 ContentHeight = 内容总高，而本控件既有的
			// `ContentHeight()` 是视口像素高（R21 测试依赖），因此不直接在类上实现接口。
			class ScrollContent final : public ScrollableContent {
			public:
				explicit ScrollContent(VirtualListView* owner) : owner_(owner) {}
				[[nodiscard]] float ContentHeight() const override { return owner_->TotalHeight(); }
				[[nodiscard]] float ViewportHeight() const override { return owner_->ViewportContentHeight(); }
				[[nodiscard]] float ScrollY() const override { return owner_->VirtualList::ScrollY(); }
				void SetScrollY(float value) override {
					owner_->scrollAnimActive_ = false;
					owner_->VirtualList::SetScrollY(value);
					owner_->MarkContentChanged();
				}
				void OnScrollbarPage(int direction) override {
					owner_->scrollAnimActive_ = false;
					owner_->VirtualList::SetScrollY(owner_->VirtualList::ScrollY()
						+ static_cast<float>(direction) * ViewportHeight());
					owner_->scrollbar_.ContentScrolled();
					owner_->MarkContentChanged();
				}
				void OnScrollbarReveal() override { owner_->scrollbar_.ContentScrolled(); }

			private:
				VirtualListView* owner_ = nullptr;
			};

			[[nodiscard]] float ViewportContentHeight() const {
				return (std::max)(1.0f, bounds_.bottom - bounds_.top - 2.0f);
			}
			public:
			// ---- R24/R35/R38 探针与开关（公开给验收测试）----
			[[nodiscard]] bool ScrollbarOverlay() const { return options_.overlay; }
			void SetScrollbarOverlay(bool overlay) {
				if (options_.overlay == overlay) {
					return;
				}
				options_.overlay = overlay;
				MarkContentChanged();
			}
			[[nodiscard]] float RowAreaWidthForTest() const { return RowArea().right - RowArea().left; }
			[[nodiscard]] D2D1_RECT_F ContentRectForTest() const { return RowArea(); }
			[[nodiscard]] D2D1_RECT_F ScrollbarBoundsForTest() const { return ScrollbarBounds(); }
			[[nodiscard]] float MaxScrollForTest() const { return MaxScrollY(ViewportContentHeight()); }
			[[nodiscard]] UnifiedScrollBar& scrollbarForTest() { return scrollbar_; }
			[[nodiscard]] ScrollableContent& scrollContentForTest() { return scrollContent_; }

		private:
			void DrawFocusRing(ID2D1DeviceContext* context, const D2D1_RECT_F& area) {
				const float progress = FocusProgress();
				if (progress <= 0.01f) {
					return;
				}
				context->DrawRoundedRectangle(
					D2D1::RoundedRect(D2D1::RectF(area.left + 1.5f, area.top + 1.5f, area.right - 1.5f, area.bottom - 1.5f),
						tokens_.radiusMd, tokens_.radiusMd),
					PrepareSharedBrush(context, SharedBrushSlot::Tertiary, tokens_.ring, 0.9f * progress), 1.5f);
			}

			void DrawRow(ID2D1DeviceContext* context, size_t row, const D2D1_RECT_F& rowRect, bool more) {
				const D2D1_RECT_F pill = D2D1::RectF(rowRect.left + 2.0f, rowRect.top + 1.0f, rowRect.right - 2.0f, rowRect.bottom - 1.0f);
				const float selected = SelectionAlpha(row);
				if (selected > 0.002f) {
					context->FillRoundedRectangle(D2D1::RoundedRect(pill, tokens_.radiusSm, tokens_.radiusSm),
						PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.accent, selected));
				}
				const float hover = HoverAlpha(row);
				if (hover > 0.002f) {
					context->FillRoundedRectangle(D2D1::RoundedRect(pill, tokens_.radiusSm, tokens_.radiusSm),
						PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.muted, hover * 0.85f));
				}
				const std::wstring text = RowText(row);
				const D2D1_RECT_F textRect = D2D1::RectF(rowRect.left + options_.indent, rowRect.top, rowRect.right - 8.0f, rowRect.bottom);
				AutoTextLayout& cache = layoutFor(row);
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
					more ? tokens_.mutedForeground : tokens_.foreground, 1.0f);
				if (cache.layout && brush != nullptr) {
					context->DrawTextLayout(D2D1::Point2F(textRect.left, textRect.top), cache.layout.Get(), brush);
				}
				else if (brush != nullptr && format_) {
					context->DrawTextW(text.c_str(), static_cast<UINT32>(text.size()), format_.Get(),
						textRect, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
			}

			void DrawLoadingRow(ID2D1DeviceContext* context, const D2D1_RECT_F& rowRect, float reveal) {
				const float alpha = (std::clamp)(reveal, 0.0f, 1.0f) * 0.9f;
				if (alpha <= 0.002f) {
					return;
				}
				const D2D1_RECT_F pill = D2D1::RectF(rowRect.left + 2.0f, rowRect.top + 1.0f, rowRect.right - 2.0f, rowRect.bottom - 1.0f);
				context->FillRoundedRectangle(D2D1::RoundedRect(pill, tokens_.radiusSm, tokens_.radiusSm),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.muted, alpha));
				// 骨架条（静态几何；只有 loading 状态切换有 160ms 过渡）。
				const float barTop = (rowRect.top + rowRect.bottom) * 0.5f - 4.0f;
				context->FillRoundedRectangle(
					D2D1::RoundedRect(D2D1::RectF(rowRect.left + options_.indent, barTop, rowRect.left + options_.indent + 120.0f, barTop + 8.0f), 4.0f, 4.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.mutedForeground, 0.35f * alpha));
				const D2D1_RECT_F textRect = D2D1::RectF(rowRect.left + options_.indent + 132.0f, rowRect.top, rowRect.right - 8.0f, rowRect.bottom);
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, tokens_.mutedForeground, alpha);
				if (brush != nullptr) {
					context->DrawTextW(L"Loading…", 8, format_.Get(), textRect, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
			}

			// 每行文本 layout 缓存：按行号（生成式行文本稳定）缓存，滚动复用。
			struct AutoTextLayout {
				ComPtr<IDWriteTextLayout> layout;
				std::wstring text;
			};

			AutoTextLayout& layoutFor(size_t row) const {
				if (rowLayouts_.size() > 256) {
					rowLayouts_.clear();
				}
				AutoTextLayout& entry = rowLayouts_[row];
				const std::wstring text = RowText(row);
				if (!entry.layout || entry.text != text) {
					entry.layout.Reset();
					if (dwriteFactory_ && format_) {
						if (FAILED(dwriteFactory_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
							format_.Get(), (std::max)(32.0f, bounds_.right - bounds_.left), options_.rowHeight, &entry.layout))) {
							entry.layout.Reset();
						}
					}
					entry.text = text;
				}
				return entry;
			}

			Options options_;
			ComPtr<IDWriteTextFormat> format_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			::ui::ThemeTokens tokens_{};
			std::vector<VirtualRow> rows_;
			size_t dataRows_ = 0;
			bool loading_ = false;
			size_t moreCount_ = 0;
			std::function<std::wstring(size_t)> idProvider_;
			std::function<std::wstring(size_t)> textProvider_;
			size_t selectedRow_ = kNoVirtualRow;
			size_t hoverRow_[kCrossfadeSlots]{ kNoVirtualRow, kNoVirtualRow };
			size_t selectRow_[kCrossfadeSlots]{ kNoVirtualRow, kNoVirtualRow };
			size_t hoverActiveSlot_ = 0;
			size_t selectActiveSlot_ = 0;
			mutable std::unordered_map<size_t, AutoTextLayout> rowLayouts_;
			float scrollAnimFrom_ = 0.0f;
			float scrollAnimTo_ = 0.0f;
			int scrollAnimSlot_ = -1;
			bool scrollAnimActive_ = false;
			std::array<bool, 2> scrollSlotFree_{ true, true };
			// R24：内容量适配器 + 唯一滚动条实现（成员声明顺序：先内容后条）。
			ScrollContent scrollContent_{ this };
			UnifiedScrollBar scrollbar_{};
			static constexpr float kScrollbarThickness = 10.0f;
			::ui::Signal<std::wstring_view> onSelectionChanged_;
			::ui::Signal<> onLoadMore_;
		};

	} // namespace detail
} // namespace fusion::ui
namespace fusion::ui::detail {

	// 行控件：只转发（复用池元素不持有动画 owner）。
	class VirtualRowView final : public RowView {
	public:
		explicit VirtualRowView(VirtualListView* owner)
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
		VirtualListView* owner_ = nullptr;
	};

	inline std::unique_ptr<RowView> VirtualListView::CreateRowView() {
		return std::make_unique<VirtualRowView>(this);
	}

} // namespace fusion::ui::detail

namespace ui {

	using fusion::ui::VirtualRow;

	struct VirtualListViewOptions {
		float rowHeight = 28.0f;
		bool showScrollbar = true;
		// 0 = 默认 320 DIP。
		float preferredHeight = 0.0f;
	};

	// R21：通用虚拟列表 facade（构造即 Add）。
	// 也是 `ScrollView::Virtualize(model)` 的落点：`ui::VirtualScrollView` 就是它的别名。
	class VirtualListView final : public WidgetFacade {
	public:
		struct Options {
			VirtualListViewOptions list{};
			std::vector<fusion::ui::VirtualRow> rows;
			size_t rowCount = 0;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		VirtualListView(const detail::WidgetContext& context, Options options)
			: options_(options),
			  widget_(std::make_unique<fusion::ui::detail::VirtualListView>(
				  fusion::ui::detail::VirtualListView::Options{
					  .rowHeight = options_.list.rowHeight,
					  .showScrollbar = options_.list.showScrollbar,
				  },
				  MakeTextFormat(context),
				  context.dwriteFactory,
				  context.tokens)) {
			component_ = widget_.get();
			InitPreferredHeight(context, options_.list.preferredHeight > 0.0f ? options_.list.preferredHeight : 320.0f);
			if (!options_.rows.empty()) {
				widget_->SetRows(options_.rows);
			}
			else if (options_.rowCount > 0) {
				widget_->SetRowCount(options_.rowCount);
			}
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		// ---- Virtualize：显式行或生成式行（百万行零逐行存储）----
		void Virtualize(std::vector<fusion::ui::VirtualRow> rows) {
			if (auto* widget = Raw()) {
				widget->SetRows(std::move(rows));
			}
		}
		void Virtualize(size_t rowCount, std::function<std::wstring(size_t)> textProvider) {
			if (auto* widget = Raw()) {
				widget->SetRowCount(rowCount, std::move(textProvider));
			}
		}
		void SetRowCount(size_t rowCount) {
			if (auto* widget = Raw()) {
				widget->SetRowCount(rowCount);
			}
		}
		void AppendRows(std::vector<fusion::ui::VirtualRow> rows) {
			if (auto* widget = Raw()) {
				widget->AppendRows(std::move(rows));
			}
		}
		void SetLoading(bool loading) {
			if (auto* widget = Raw()) {
				widget->SetLoading(loading);
			}
		}
		void SetMoreCount(size_t more) {
			if (auto* widget = Raw()) {
				widget->SetMoreCount(more);
			}
		}

		// ---- 状态/事件 ----
		void selectRow(size_t row, const fusion::ui::KeyModifiers& modifiers = {}) {
			if (auto* widget = Raw()) {
				widget->selectRow(row, modifiers);
			}
		}
		void selectRowId(std::wstring_view id) {
			if (auto* widget = Raw()) {
				widget->selectRowId(id);
			}
		}
		void scrollToRowAnimated(size_t row, bool alignTop) {
			if (auto* widget = Raw()) {
				widget->scrollToRowAnimated(row, alignTop);
			}
		}
		void scrollBy(float delta) {
			if (auto* widget = Raw()) {
				widget->ScrollBy(delta);
				widget->MarkContentChanged();
			}
		}
		[[nodiscard]] ::ui::Connection OnSelectionChanged(std::function<void(std::wstring_view)> callback) {
			auto* widget = Raw();
			return widget != nullptr ? widget->OnSelectionChanged(std::move(callback)) : ::ui::Connection{};
		}
		[[nodiscard]] ::ui::Connection OnLoadMore(std::function<void()> callback) {
			auto* widget = Raw();
			return widget != nullptr ? widget->OnLoadMore(std::move(callback)) : ::ui::Connection{};
		}

		Property<std::wstring> selectedId = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->selectedId.Get() : std::wstring{}; },
			[this](const std::wstring& value) {
				if (auto* widget = Raw()) {
					widget->selectRowId(value);
				}
			});

		// ---- 观测（virt= 行 / 测试）----
		[[nodiscard]] std::size_t DataRowCount() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->DataRowCount() : 0;
		}
		[[nodiscard]] std::size_t TotalRowCount() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->TotalRowCount() : 0;
		}
		[[nodiscard]] bool Loading() const {
			const auto* widget = Raw();
			return widget != nullptr && widget->Loading();
		}
		[[nodiscard]] std::size_t MoreCount() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->MoreCount() : 0;
		}
		[[nodiscard]] std::wstring RowId(std::size_t row) const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->RowId(row) : std::wstring{};
		}
		[[nodiscard]] std::wstring RowText(std::size_t row) const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->RowText(row) : std::wstring{};
		}
		[[nodiscard]] bool RowIsLoading(std::size_t row) const {
			const auto* widget = Raw();
			return widget != nullptr && widget->RowIsLoadingForTest(row);
		}
		[[nodiscard]] bool RowIsMore(std::size_t row) const {
			const auto* widget = Raw();
			return widget != nullptr && widget->RowIsMoreForTest(row);
		}
		[[nodiscard]] std::size_t HitTestRow(D2D1_POINT_2F clientPoint) {
			auto* widget = Raw();
			return widget != nullptr ? widget->HitTestRowId(clientPoint) : fusion::ui::detail::kNoVirtualRow;
		}
		[[nodiscard]] std::wstring HitTestRowKey(D2D1_POINT_2F clientPoint) {
			auto* widget = Raw();
			return widget != nullptr ? widget->HitTestRowKey(clientPoint) : std::wstring{};
		}
		[[nodiscard]] std::size_t SelectedRow() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->SelectedRow() : fusion::ui::detail::kNoVirtualRow;
		}
		[[nodiscard]] float RowTopForTest(std::size_t row) {
			auto* widget = Raw();
			return widget != nullptr ? widget->RowTopForTest(row) : 0.0f;
		}
		[[nodiscard]] bool RowVisibleForTest(std::size_t row) const {
			const auto* widget = Raw();
			return widget != nullptr && widget->RowVisibleForTest(row);
		}
		[[nodiscard]] float scrollOffset() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->ScrollY() : 0.0f;
		}
		[[nodiscard]] float ScrollAnimationProgress() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->ScrollAnimationProgress() : 0.0f;
		}
		[[nodiscard]] float RowStride() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->RowStride() : 28.0f;
		}

		struct Metrics {
			std::size_t rows = 0;
			std::size_t visible = 0;
			std::size_t peakVisible = 0;
			std::size_t poolSize = 0;
			std::size_t poolCreated = 0;
			std::uint64_t binds = 0;
			std::uint64_t reuseBinds = 0;
			double heightHitRate = 1.0;
			float contentExtent = 0.0f;
			float maxOffset = 0.0f;
			float normalized = 0.0f;
		};

		[[nodiscard]] Metrics MetricsNow() const {
			Metrics metrics;
			const auto* widget = Raw();
			if (widget == nullptr) {
				return metrics;
			}
			const auto stats = widget->ListStats();
			metrics.rows = stats.rows;
			metrics.visible = stats.visible;
			metrics.peakVisible = stats.peakVisible;
			metrics.poolSize = stats.poolSize;
			metrics.poolCreated = stats.poolCreated;
			metrics.binds = stats.binds;
			metrics.reuseBinds = stats.reuseBinds;
			metrics.heightHitRate = stats.heightHitRate;
			const auto scroll = widget->ScrollbarMetricsForTest();
			metrics.contentExtent = scroll.contentExtent;
			metrics.maxOffset = scroll.maxOffset;
			metrics.normalized = scroll.normalized;
			return metrics;
		}

	private:
		fusion::ui::detail::VirtualListView* Raw() {
			return static_cast<fusion::ui::detail::VirtualListView*>(component_);
		}
		[[nodiscard]] const fusion::ui::detail::VirtualListView* Raw() const {
			return static_cast<const fusion::ui::detail::VirtualListView*>(component_);
		}

		static Microsoft::WRL::ComPtr<IDWriteTextFormat> MakeTextFormat(const detail::WidgetContext& context) {
			fusion::ui::FontSpec spec;
			if (context.fonts != nullptr) {
				spec = context.fonts->DefaultFont.Get();
			}
			spec.size = context.tokens.fontSm > 0.0f ? context.tokens.fontSm : 14.0f;
			spec.weight = DWRITE_FONT_WEIGHT_NORMAL;
			return detail::CreateWidgetTextFormat(context, spec,
				DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::VirtualListView> widget_;
	};

	// `ScrollView::Virtualize(model)` 的落点：ui::ScrollView 是列布局的 options struct，
	// 没有类可挂方法；虚拟滚动容器以这个别名暴露同一入口（Virtualize(rows/count,textProvider)）。
	using VirtualScrollView = VirtualListView;

} // namespace ui

#endif  // FUSION_UI_COMPONENTS_DATA_VIRTUAL_LIST_VIEW_HPP
