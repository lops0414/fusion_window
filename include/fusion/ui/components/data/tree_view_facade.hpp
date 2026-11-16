#ifndef FUSION_UI_COMPONENTS_DATA_TREE_VIEW_FACADE_HPP
#define FUSION_UI_COMPONENTS_DATA_TREE_VIEW_FACADE_HPP

// R17.2：`ui::TreeView` 公开 facade（构造即 Container::Add<ui::TreeView>(...)）。
//
//   auto& tree = root.Add<ui::TreeView>({ .tree = { .rowHeight = 28.0f, .checkable = true } });
//   tree.AddNode(L"", { .id = L"root", .text = L"根", .hasChildren = true });
//   tree.AddNode(L"root", { .id = L"a", .text = L"A" });
//   tree.expand(L"root");
//   tree.selectedId = L"a";
//   auto conn = tree.OnSelectionChanged([](std::wstring_view id) { /* ... */ });
//
// 状态一律 Property（R4）：selectedId / selectedIds / checkedIds / multiSelect。
// 动作带括号：expand/collapse/toggleExpand/expandAll/collapseAll/selectRow/scrollToRowAnimated。
// 实现是 `fusion::ui::detail::TreeView`（基于 VirtualList，R21）。
//
// 生命周期：Run() 之后 facade 不再持有组件（ReleaseComponent 已交给宿主），
// 所有方法都通过 component_（Raw()）访问底层组件，属性 getter/setter 同理。

#include "fusion/ui/components/data/tree_view.hpp"
#include "fusion/ui/api/widgets.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ui {

	using fusion::ui::TreeNode;

	// R17.2：树控件选项（行高/缩进/复选/多选）。
	struct TreeViewOptions {
		float rowHeight = 28.0f;   // shadcn 紧凑行；M2 接 ThemeTokens 几何 token
		float indent = 16.0f;
		bool checkable = false;
		bool multiSelect = false;
	};

	// 虚拟化/复用池读数（R21 验收输出用）。
	struct TreeViewMetrics {
		std::size_t rows = 0;
		std::size_t visible = 0;
		std::size_t peakVisible = 0;
		std::size_t realized = 0;
		std::size_t poolSize = 0;
		std::size_t poolCreated = 0;
		std::uint64_t binds = 0;
		std::uint64_t reuseBinds = 0;
		std::uint64_t heightHits = 0;
		std::uint64_t heightMisses = 0;
		double heightHitRate = 1.0;
	};

	class TreeView final : public WidgetFacade {
	public:
		struct Options {
			TreeViewOptions tree{};
			// 0 = 默认 320 DIP。
			float preferredHeight = 0.0f;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		TreeView(const detail::WidgetContext& context, Options options)
			: options_(options),
			  widget_(std::make_unique<fusion::ui::detail::TreeView>(
				  fusion::ui::detail::TreeView::Options{
					  .rowHeight = options_.tree.rowHeight,
					  .indent = options_.tree.indent,
					  .checkable = options_.tree.checkable,
					  .multiSelect = options_.tree.multiSelect,
				  },
				  MakeTextFormat(context),
				  context.dwriteFactory,
				  MakeIconFormat(context),
				  context.tokens)) {
			component_ = widget_.get();
			InitPreferredHeight(context, options_.preferredHeight > 0.0f ? options_.preferredHeight : 320.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		// ---- 数据（R4：帧边界合并）----
		void AddNode(std::wstring_view parentId, fusion::ui::TreeNode node) {
			if (auto* widget = Raw()) {
				widget->AddNode(parentId, std::move(node));
			}
		}
		void RemoveNode(std::wstring_view id) {
			if (auto* widget = Raw()) {
				widget->RemoveNode(id);
			}
		}
		void Clear() {
			if (auto* widget = Raw()) {
				widget->Clear();
			}
		}

		// ---- 展开/收起 ----
		void expand(std::wstring_view id) {
			if (auto* widget = Raw()) {
				widget->expand(id);
			}
		}
		void collapse(std::wstring_view id) {
			if (auto* widget = Raw()) {
				widget->collapse(id);
			}
		}
		void toggleExpand(std::wstring_view id) {
			if (auto* widget = Raw()) {
				widget->toggleExpand(id);
			}
		}
		void expandAll() {
			if (auto* widget = Raw()) {
				widget->expandAll();
			}
		}
		void collapseAll() {
			if (auto* widget = Raw()) {
				widget->collapseAll();
			}
		}
		[[nodiscard]] bool IsExpanded(std::wstring_view id) const {
			const auto* widget = Raw();
			return widget != nullptr && widget->IsExpanded(id);
		}

		// ---- 选择/复选（动作）----
		void selectRow(std::size_t row, const fusion::ui::KeyModifiers& modifiers = {}) {
			if (auto* widget = Raw()) {
				widget->selectRow(row, modifiers);
			}
		}
		void toggleCheck(std::wstring_view id) {
			if (auto* widget = Raw()) {
				widget->toggleCheck(id);
			}
		}
		void scrollToRowAnimated(std::size_t row, bool alignTop) {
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

		// ---- 事件 ----
		::ui::Connection OnSelectionChanged(std::function<void(std::wstring_view)> callback) {
			auto* widget = Raw();
			return widget != nullptr ? widget->OnSelectionChanged(std::move(callback)) : ::ui::Connection{};
		}
		::ui::Connection OnCheckedChanged(std::function<void(std::wstring_view, bool)> callback) {
			auto* widget = Raw();
			return widget != nullptr ? widget->OnCheckedChanged(std::move(callback)) : ::ui::Connection{};
		}
		// R25：行内容可组合（文本/图标/Badge/复选框/行内控件）。
		void RowFactory(fusion::ui::RowFactoryFn factory) {
			if (auto* widget = Raw()) {
				widget->RowFactory(std::move(factory));
			}
		}

		// ---- 只读观测（测试/诊断）----
		[[nodiscard]] std::size_t NodeCount() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->NodeCount() : 0;
		}
		[[nodiscard]] std::size_t FlatRowCount() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->FlatRowCount() : 0;
		}
		[[nodiscard]] std::size_t VisibleRowCountForTest() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->VisibleRowCountForTest() : 0;
		}
		[[nodiscard]] std::wstring RowId(std::size_t row) const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->RowId(row) : std::wstring{};
		}
		[[nodiscard]] std::wstring HitTestRowId(D2D1_POINT_2F clientPoint) {
			auto* widget = Raw();
			return widget != nullptr ? widget->HitTestRowId(clientPoint) : std::wstring{};
		}
		[[nodiscard]] std::size_t RowFromClientPoint(D2D1_POINT_2F clientPoint) {
			auto* widget = Raw();
			return widget != nullptr ? widget->RowFromClientPoint(clientPoint) : fusion::ui::detail::kNoVirtualRow;
		}
		[[nodiscard]] std::size_t RowIndexOf(std::wstring_view id) const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->RowIndexOf(id) : fusion::ui::detail::kNoVirtualRow;
		}
		[[nodiscard]] float scrollOffset() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->ScrollY() : 0.0f;
		}
		[[nodiscard]] float maxScrollOffset() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->MaxScrollY(widget->ViewportHeightForTest()) : 0.0f;
		}
		[[nodiscard]] float ExpandProgress(std::wstring_view id) const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->ExpandProgress(id) : 0.0f;
		}
		[[nodiscard]] float ScrollAnimationProgress() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->ScrollAnimationProgress() : 0.0f;
		}
		[[nodiscard]] float RowTopForTest(std::size_t row) {
			auto* widget = Raw();
			return widget != nullptr ? widget->RowTopForTest(row) : 0.0f;
		}
		[[nodiscard]] bool RowFullyVisible(std::size_t row) const {
			const auto* widget = Raw();
			return widget != nullptr && widget->RowFullyVisible(row);
		}
		[[nodiscard]] std::wstring CurrentRowId() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->CurrentRowId() : std::wstring{};
		}
		[[nodiscard]] int NodeDepth(std::wstring_view id) const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->NodeDepth(id) : -1;
		}
		[[nodiscard]] TreeViewMetrics Metrics() const {
			TreeViewMetrics metrics;
			const auto* widget = Raw();
			if (widget == nullptr) {
				return metrics;
			}
			const auto stats = widget->ListStats();
			metrics.rows = stats.rows;
			metrics.visible = stats.visible;
			metrics.peakVisible = stats.peakVisible;
			metrics.realized = stats.realized;
			metrics.poolSize = stats.poolSize;
			metrics.poolCreated = stats.poolCreated;
			metrics.binds = stats.binds;
			metrics.reuseBinds = stats.reuseBinds;
			metrics.heightHits = stats.heightHits;
			metrics.heightMisses = stats.heightMisses;
			metrics.heightHitRate = stats.heightHitRate;
			return metrics;
		}

		// ---- 公共状态（Property，R4）----
		Property<std::wstring> selectedId = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->selectedId.Get() : std::wstring{}; },
			[this](const std::wstring& value) {
				if (auto* widget = Raw()) {
					widget->selectedId = value;
				}
			});

		Property<std::vector<std::wstring>> selectedIds = Property<std::vector<std::wstring>>(
			[this] { const auto* widget = Raw(); return widget ? widget->selectedIds.Get() : std::vector<std::wstring>{}; },
			[this](const std::vector<std::wstring>& value) {
				if (auto* widget = Raw()) {
					widget->selectedIds = value;
				}
			});

		Property<std::vector<std::wstring>> checkedIds = Property<std::vector<std::wstring>>(
			[this] { const auto* widget = Raw(); return widget ? widget->checkedIds.Get() : std::vector<std::wstring>{}; },
			[this](const std::vector<std::wstring>& value) {
				if (auto* widget = Raw()) {
					widget->checkedIds = value;
				}
			});

		Property<bool> multiSelect = Property<bool>(
			[this] { const auto* widget = Raw(); return widget ? widget->multiSelect.Get() : false; },
			[this](bool value) {
				if (auto* widget = Raw()) {
					widget->multiSelect = value;
				}
			});

		// R24/R25 观测
		[[nodiscard]] bool scrollbarVisible() {
			auto* widget = Raw();
			return widget != nullptr && widget->scrollbarForTest().VisibleForTest();
		}
		[[nodiscard]] float scrollbarThumbPx() {
			auto* widget = Raw();
			return widget != nullptr ? widget->scrollbarForTest().ThumbLengthForTest() : 0.0f;
		}
		[[nodiscard]] float scrollbarTrackPx() {
			auto* widget = Raw();
			return widget != nullptr ? widget->scrollbarForTest().TrackLengthForTest() : 0.0f;
		}
		[[nodiscard]] float scrollbarOpacity() {
			auto* widget = Raw();
			return widget != nullptr ? widget->scrollbarForTest().OpacityForTest() : 0.0f;
		}
		[[nodiscard]] float scrollbarWidthPx() {
			auto* widget = Raw();
			return widget != nullptr ? widget->scrollbarForTest().WidthForTest() : 0.0f;
		}
		[[nodiscard]] size_t ExpandAnimationCount() {
			auto* widget = Raw();
			return widget != nullptr ? widget->ExpandAnimationCount() : 0;
		}
		[[nodiscard]] size_t CheckedCallbackCount() {
			auto* widget = Raw();
			return widget != nullptr ? widget->CheckedCallbackCount() : 0;
		}
		[[nodiscard]] D2D1_RECT_F CheckboxRect(std::size_t row) {
			auto* widget = Raw();
			return widget != nullptr ? widget->CheckboxRectForTest(row) : D2D1::RectF();
		}
		[[nodiscard]] std::wstring RowInlineClickId() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->RowInlineClickId() : std::wstring{};
		}
		// R28 验收探针（只读）：真实行槽位 / 行窗口 / 行高；1M 行同步插入（测试）。
		[[nodiscard]] fusion::ui::detail::TreeView::RowLayoutProbe ProbeRowLayout(std::size_t row) {
			auto* widget = Raw();
			return widget != nullptr ? widget->ProbeRowLayout(row)
				: fusion::ui::detail::TreeView::RowLayoutProbe{};
		}
		[[nodiscard]] fusion::ui::detail::TreeView::RowWindowStats ProbeRowWindow() {
			auto* widget = Raw();
			return widget != nullptr ? widget->ProbeRowWindow()
				: fusion::ui::detail::TreeView::RowWindowStats{};
		}
		[[nodiscard]] float RowHeightForTest(std::size_t row) const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->RowHeightForTest(row) : 0.0f;
		}
		void AddNodeImmediateForTest(std::wstring_view parentId, fusion::ui::TreeNode node) {
			if (auto* widget = Raw()) {
				widget->AddNodeImmediateForTest(parentId, std::move(node));
			}
		}
		[[nodiscard]] fusion::ui::detail::UnifiedScrollBar& scrollbar() {
			return Raw()->scrollbarForTest();
		}

	private:
		fusion::ui::detail::TreeView* Raw() {
			return static_cast<fusion::ui::detail::TreeView*>(component_);
		}
		[[nodiscard]] const fusion::ui::detail::TreeView* Raw() const {
			return static_cast<const fusion::ui::detail::TreeView*>(component_);
		}

		static Microsoft::WRL::ComPtr<IDWriteTextFormat> MakeIconFormat(const detail::WidgetContext& context) {
			fusion::ui::FontSpec spec;
			spec.families = { L"Segoe Fluent Icons", L"Segoe MDL2 Assets", L"Segoe UI" };
			spec.size = context.tokens.fontSm > 0.0f ? context.tokens.fontSm : 14.0f;
			return detail::CreateWidgetTextFormat(context, spec,
				DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP);
		}

		static Microsoft::WRL::ComPtr<IDWriteTextFormat> MakeTextFormat(const detail::WidgetContext& context) {
			// R16：字号走 FontSpec / FontRegistry（正文 400，tokens.fontSm），不写死 family。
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
		std::unique_ptr<fusion::ui::detail::TreeView> widget_;
	};

} // namespace ui

#endif  // FUSION_UI_COMPONENTS_DATA_TREE_VIEW_FACADE_HPP
