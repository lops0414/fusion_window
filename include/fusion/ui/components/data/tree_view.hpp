#ifndef FUSION_UI_COMPONENTS_DATA_TREE_VIEW_HPP
#define FUSION_UI_COMPONENTS_DATA_TREE_VIEW_HPP

// R17.2 TreeView（阶段 1）：**基于 VirtualList（R21）** 的树控件。
//
// 设计要点：
//   · 数据扁平存储（NodeRecord 数组 + id→index + children 邻接表），
//     结构变更（AddNode/RemoveNode/Clear）在**帧边界合并**；运行期可任意线程投递
//     （无锁有界 MPSC 队列），构造期（Run 之前）同步生效；
//   · 可见行 = DFS 展平后的 flat_（只含展开节点的子节点），行控件来自 VirtualList
//     复用池 → 1 万节点只实现可见窗口（R21），滚动 O(可见)；
//   · 展开/收起：节点子树高度 90–180ms 动画，走 AnimateSlot（R7/R23），
//     展开中的子树按进度裁剪、其后的行同步位移；命中用同一帧几何（R15）；
//   · 选中/悬停：2 槽交叉淡入淡出（120ms / 100ms），图标+文字同 alpha（R7）；
//   · 键盘：↑↓ 移动、←→ 收起/展开、Home/End、PageUp/PageDown、Enter 展开/选中、
//     Space 复选、Esc 收起/取消、Shift+方向键范围选择、Ctrl+Home/End；
//   · 颜色/圆角/行高：阶段 1 用 ThemeTokens 默认值 + 常量（M2 全量接 ThemeTokens 绘制期解析）。
//
// 线程契约（R4）：
//   | 操作                        | 允许线程        | 同步机制                        | 最坏阻塞             |
//   | AddNode/RemoveNode/Clear    | 任意            | 有界 MPSC 队列（CAS，帧首合并）  | 一次 CAS + 一次 move |
//   | expand/collapse/expandAll   | 帧线程/输入线程 | 普通成员（树结构只在这里改）      | O(子树行数)          |
//   | selectedId 等 Property      | 任意            | ui::Property 既有写路径          | 一次赋值             |
//   | Render / 命中 / 键盘         | 渲染线程        | 普通成员                         | O(可见行)            |
//   | OnSelectionChanged          | 选择变化线程    | Signal 快照 + 令牌复查            | 0（不持锁）          |

#include "fusion/ui/components/data/scroll_bar.hpp"
#include "fusion/ui/components/data/text_layout_cache.hpp"
#include "fusion/ui/components/data/virtual_list.hpp"
#include "fusion/ui/core/ui_component.hpp"
#include "fusion/ui/theme/theme.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace fusion::ui {

	// R17.2：树节点（id 唯一；text 是显示文本；hasChildren 允许"懒加载"占位箭头）。

	struct TreeNode {
		std::wstring id;
		std::wstring text;
		bool hasChildren = false;
	};

	// R25：TreeView 行是可组合的（文本 / 图标 / Badge / 复选框 / 行内自定义控件）。
	struct RowPart {
		enum class Kind {
			Text,
			Icon,
			Badge,
			Checkbox,
			Custom,
		};

		Kind kind = Kind::Text;
		std::wstring text;
		// 文本/Badge 的字体（空 = 控件默认字体）；颜色可选。
		FontSpec font{};
		bool hasColor = false;
		D2D1_COLOR_F color{};
		// 固定宽（DIP）：Icon/Badge/Custom 用它排版；Text 用剩余宽度。
		float width = 0.0f;
		// Custom 部件：命中 id（trace 用）+ 绘制/点击回调（行内控件）。
		std::wstring id;
		std::function<void(ID2D1DeviceContext*, const D2D1_RECT_F&, bool hovered)> drawCustom;
		std::function<void()> onClick;
	};

	struct RowSpec {
		std::vector<RowPart> parts;
		float gap = 8.0f;
	};

	using RowFactoryFn = std::function<RowSpec(const TreeNode&)>;

	namespace detail {

		// 有界无锁 MPSC 队列（Vyukov）：结构变更从任意线程投递，帧首由场景线程合并。
		// 固定容量、零分配；满时丢弃并计数（结构变更频率远低于容量）。
		template <typename T, size_t Capacity>
		class BoundedMpscQueue {
			static_assert(Capacity >= 2 && (Capacity & (Capacity - 1)) == 0,
				"BoundedMpscQueue 容量必须是 2 的幂");

			struct Cell {
				std::atomic<size_t> sequence{ 0 };
				T value{};
			};

		public:
			BoundedMpscQueue() {
				cells_ = std::make_unique<Cell[]>(Capacity);
				for (size_t index = 0; index < Capacity; ++index) {
					cells_[index].sequence.store(index, std::memory_order_relaxed);
				}
			}

			// 任意线程：成功返回 true；队列满返回 false（调用方计数后丢弃）。
			bool Push(T value) {
				size_t position = enqueuePos_.load(std::memory_order_relaxed);
				for (;;) {
					Cell& cell = cells_[position & (Capacity - 1)];
					const size_t sequence = cell.sequence.load(std::memory_order_acquire);
					const std::ptrdiff_t difference =
						static_cast<std::ptrdiff_t>(sequence) - static_cast<std::ptrdiff_t>(position);
					if (difference == 0) {
						if (enqueuePos_.compare_exchange_weak(position, position + 1,
							std::memory_order_relaxed, std::memory_order_relaxed)) {
							cell.value = std::move(value);
							cell.sequence.store(position + 1, std::memory_order_release);
							return true;
						}
					}
					else if (difference < 0) {
						return false;   // 满
					}
					else {
						position = enqueuePos_.load(std::memory_order_relaxed);
					}
				}
			}

			// 场景线程：按投递顺序取。
			bool Pop(T& out) {
				size_t position = dequeuePos_.load(std::memory_order_relaxed);
				for (;;) {
					Cell& cell = cells_[position & (Capacity - 1)];
					const size_t sequence = cell.sequence.load(std::memory_order_acquire);
					const std::ptrdiff_t difference =
						static_cast<std::ptrdiff_t>(sequence) - static_cast<std::ptrdiff_t>(position + 1);
					if (difference == 0) {
						if (dequeuePos_.compare_exchange_weak(position, position + 1,
							std::memory_order_relaxed, std::memory_order_relaxed)) {
							out = std::move(cell.value);
							cell.value = T{};
							cell.sequence.store(position + Capacity, std::memory_order_release);
							return true;
						}
					}
					else if (difference < 0) {
						return false;   // 空
					}
					else {
						position = dequeuePos_.load(std::memory_order_relaxed);
					}
				}
			}

		private:
			std::unique_ptr<Cell[]> cells_;
			std::atomic<size_t> enqueuePos_{ 0 };
			std::atomic<size_t> dequeuePos_{ 0 };
		};

		class TreeView;

		// 行控件：复用池元素，只指向 owner + 行号；不持有动画 owner（动画槽在 TreeView 上，
		// 按节点 id 复用，滚动 re-bind 不重建）。
		class TreeRowView final : public RowView {
		public:
			explicit TreeRowView(TreeView* owner)
				: owner_(owner) {
			}

			void Bind(size_t row, float rowHeight) override {
				MarkBound(row, rowHeight);
			}

			void Unbind() override {
				MarkUnbound();
			}

			void Render(ID2D1DeviceContext* context, const D2D1_RECT_F& rowRect) override;

		private:
			TreeView* owner_ = nullptr;
		};

		class TreeView final : public UIComponent, public VirtualList, public ScrollableContent {
		public:
			struct Options {
				float rowHeight = 28.0f;   // shadcn 紧凑行；M2 接 ThemeTokens 几何 token
				float indent = 16.0f;
				bool checkable = false;
				bool multiSelect = false;
			};

			// R28：行布局探针（测试/诊断只读量；不改控件状态）。
			// rect 全部是客户区坐标（DIP），与绘制/命中用的是同一套几何。
			struct RowPartRect {
				int kind = 0;              // RowPart::Kind
				std::wstring id;
				D2D1_RECT_F rect{};
			};

			struct RowLayoutProbe {
				size_t row = kNoVirtualRow;
				int depth = 0;
				bool hasArrow = false;      // 真实画了展开箭头（叶子行只保留槽位）
				D2D1_RECT_F arrow{};
				bool hasCheckbox = false;   // checkable 时复选框槽（≥20DIP 命中区）
				D2D1_RECT_F checkbox{};
				D2D1_RECT_F rowRect{};
				float rowHeight = 0.0f;
				float indent = 0.0f;        // depth × options_.indent
				std::vector<RowPartRect> parts;
				float textWidth = 0.0f;         // 文本槽宽（flex）
				float textNaturalWidth = 0.0f;  // 不设宽限制时的自然宽度
				float textLaidOutWidth = 0.0f;  // 实际 DWrite 排版宽度（trimming 后）
				bool textTrimming = false;      // Character/Word Ellipsis 生效
				bool textEllipsisSign = false;  // 省略号 inline object 已装
			};

			// R28：一次 BindWindow 的行窗口读数，验证"没有空白池行"。
			struct RowWindowStats {
				size_t bound = 0;     // 复用池里被 bind 的行数（含 overscan）
				size_t rendered = 0;  // 与视口相交、真正绘制的行数
				size_t visible = 0;   // VisibleRowCount（同一 viewport 口径）
				size_t empty = 0;     // 绑定到不存在/零高数据的池行（必须 0）
				size_t first = 0;
				size_t last = 0;
			};

			enum class OpKind {
				Add,
				Remove,
				Clear,
			};

			struct StructureOp {
				OpKind kind = OpKind::Add;
				std::wstring parentId;
				std::wstring id;
				TreeNode node;
			};

			TreeView(Options options, ComPtr<IDWriteTextFormat> format, ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> iconFormat, ::ui::ThemeTokens tokens);
			~TreeView() override = default;

			// R45：宿主可关掉控件外圈的焦点环（默认 true，保持其它控件的 focus-visible 语义）。
			// gallery 左栏要求"键盘焦点只用选中行 accent 体现"，容器不得再画 ring/边框。
			bool focusRing = true;

			TreeView(const TreeView&) = delete;
			TreeView& operator=(const TreeView&) = delete;

			// ---- 数据（R4：帧边界合并；构造期同步生效）----
			void AddNode(std::wstring_view parentId, TreeNode node);
			void RemoveNode(std::wstring_view id);
			void Clear();
			// 帧边界：合并已投递的增删（Render/输入派发前自动调用）。
			void ApplyPendingStructureChanges();

			// ---- 展开/收起（动作带括号，R4）----
			void expand(std::wstring_view id);
			void collapse(std::wstring_view id);
			void toggleExpand(std::wstring_view id);
			void expandAll();
			void collapseAll();
			[[nodiscard]] bool IsExpanded(std::wstring_view id) const;
			[[nodiscard]] size_t NodeCount() const { return nodes_.size(); }
			[[nodiscard]] int NodeDepth(std::wstring_view id) const;

			// ---- 选择（公共状态一律 Property）----
			void selectRow(size_t row, const KeyModifiers& modifiers);
			[[nodiscard]] ::ui::Connection OnSelectionChanged(std::function<void(std::wstring_view)> callback) {
				return onSelectionChanged_.Connect(std::move(callback));
			}
			[[nodiscard]] ::ui::Connection OnCheckedChanged(std::function<void(std::wstring_view, bool)> callback) {
				return onCheckedChanged_.Connect(std::move(callback));
			}
			// R25：行工厂（文本/图标/Badge/复选框/行内控件）。
			void RowFactory(RowFactoryFn factory) {
				rowFactory_ = std::move(factory);
				rowSpecs_.clear();
				MarkContentChanged();
			}
			void toggleCheck(std::wstring_view id);

			// ---- 键盘/指针 ----
			bool IsFocusable() const override { return true; }
			bool IsDynamic() const override { return true; }
			bool SupportsCachedRendering() const override { return false; }
			bool WantsFrameTick() const override { return IsAnimating() || scrollAnimActive_ || scrollAnimRetiring_ || scrollbar_.WantsHostFrameTick(); }
			void Render(ID2D1DeviceContext* context) override;
			void OnHover(bool hovered) override;
			void OnPointerDown(D2D1_POINT_2F point) override;
			void OnPointerUp(D2D1_POINT_2F point) override;
			void OnPointerMove(D2D1_POINT_2F point) override;
			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override;
			void OnKeyDown(WPARAM key, const KeyModifiers& modifiers) override;

			// ---- 观测量（测试/诊断；只读，不加 SetXxx）----
			[[nodiscard]] size_t FlatRowCount() const { return flat_.size(); }
			[[nodiscard]] size_t VisibleRowCountForTest() const {
				return VisibleRowCount((std::max)(1.0f, bounds_.bottom - bounds_.top));
			}
			[[nodiscard]] std::wstring RowId(size_t row) const;
			[[nodiscard]] size_t RowFromClientPoint(D2D1_POINT_2F point);
			[[nodiscard]] std::wstring HitTestRowId(D2D1_POINT_2F point);
			[[nodiscard]] float ExpandProgress(std::wstring_view id) const;
			[[nodiscard]] float RowTopForTest(size_t row);
			[[nodiscard]] size_t RowAtClientY(float y);
			[[nodiscard]] size_t RowIndexOf(std::wstring_view id) const;
			[[nodiscard]] float ViewportHeightForTest() const { return ViewportHeight(); }
			[[nodiscard]] bool RowFullyVisible(size_t row) const {
				return RowTopInView(row) >= -0.01f
					&& RowTopInView(row) + RowHeightForRow(row) <= (std::max)(1.0f, bounds_.bottom - bounds_.top) + 0.01f;
			}
			[[nodiscard]] Stats ListStats() const { return StatsNow(); }
			[[nodiscard]] int LastKeyCode() const { return lastKey_; }
			[[nodiscard]] std::wstring CurrentRowId() const;
			[[nodiscard]] size_t StructureOpsApplied() const { return structureOpsApplied_; }
			[[nodiscard]] size_t StructureOpsDropped() const { return structureOpsDropped_; }

			// ---- R28 验收探针（只读）----
			// 行内槽位 + 文本 trimming 读数；与 RenderRowView/OnPointerDown 用同一套
			// LayoutRowParts 结果，因此断言的是真实几何而不是另算一遍。
			[[nodiscard]] RowLayoutProbe ProbeRowLayout(size_t row);
			// 当前 BindWindow 的行窗口：bound/rendered/visible/empty（R28 #4）。
			[[nodiscard]] RowWindowStats ProbeRowWindow();
			[[nodiscard]] float RowHeightForTest(size_t row) const { return RowHeightForRow(row); }
			// 1M 行验收：从帧线程同步插入（避免逐帧结构队列 4096 上限把节点丢掉）。
			// 只给测试/诊断用；语义与 AddNode 完全相同（同样走 InsertNodeNow）。
			void AddNodeImmediateForTest(std::wstring_view parentId, TreeNode node) {
				(void)InsertNodeNow(parentId, std::move(node), false, 0);
			}

			// R21：带 150–250ms 动画的 ScrollToIndex（顶对齐）。
			void scrollToRowAnimated(size_t row, bool alignTop);
			[[nodiscard]] float ScrollAnimationProgress() const;

			// 行绘制（TreeRowView 转发；公开以便行控件复用池调用）。
			void RenderRowView(ID2D1DeviceContext* context, size_t row, const D2D1_RECT_F& rowRect);

			// ---- R24 ScrollableContent（滚动条只驱动这些）----
			[[nodiscard]] float ContentHeight() const override {
				return TotalHeight();
			}
			[[nodiscard]] float ViewportHeight() const override {
				return (std::max)(1.0f, bounds_.bottom - bounds_.top - 2.0f);
			}
			[[nodiscard]] float ScrollY() const override {
				return VirtualList::ScrollY();
			}
			void SetScrollY(float value) override {
				VirtualList::SetScrollY(value);
				MarkContentChanged();
			}
			void OnScrollbarPage(int direction) override {
				const float page = (std::max)(1.0f, ViewportHeight() * 0.9f);
				VirtualList::SetScrollY(VirtualList::ScrollY() + static_cast<float>(direction) * page);
				MarkContentChanged();
			}
			void OnScrollbarReveal() override {
				scrollbar_.ContentScrolled();
			}

			// 测试/诊断探针
			[[nodiscard]] UnifiedScrollBar& scrollbarForTest() { return scrollbar_; }
			[[nodiscard]] size_t ExpandAnimationCount() const { return expandAnimations_.size(); }
			[[nodiscard]] size_t CheckedCallbackCount() const { return checkedCallbacks_; }
			[[nodiscard]] D2D1_RECT_F CheckboxRectForTest(size_t row) { return RowCheckboxRect(row); }
			[[nodiscard]] std::wstring RowInlineClickId() const { return rowInlineClickId_; }

			// 公共状态
			Property<std::wstring> selectedId;
			Property<std::vector<std::wstring>> selectedIds;
			Property<std::vector<std::wstring>> checkedIds;
			Property<bool> multiSelect;

		protected:
			std::unique_ptr<RowView> CreateRowView() override {
				return std::make_unique<TreeRowView>(this);
			}
			void OnAttachAnimations() override;
			bool IsAnimating() const override { return UIComponent::IsAnimating() || scrollbar_.WantsHostFrameTick(); }

		private:
			struct NodeRecord {
				std::wstring id;
				std::wstring text;
				size_t parent = kNoVirtualRow;
				std::vector<size_t> children;
				int depth = 0;
				bool expanded = false;
				bool collapsing = false;
				bool hasChildrenFlag = false;
				uint8_t checked = 0;   // 0 空 / 1 勾 / 2 半勾
			};

			// 展开/收起动画：**每个节点独立进度槽**（key 按节点生成、按需 Register，
			// 没有固定槽数上限 —— R25/R26）。槽值 = 进度 p（0 收起 / 1 展开）。
			struct ExpandAnimation {
				size_t node = kNoVirtualRow;
				size_t subtreeRows = 0;
				float subtreeHeight = 0.0f;
				float target = 1.0f;
				std::wstring key;
			};

			struct RowGeometry {
				float top = 0.0f;            // 内容坐标（0 = 内容顶），未加 bounds_.top
				float visibleBottom = 0.0f;
				bool clipped = false;
			};

			static constexpr size_t kCrossfadeSlots = 2;
			// R45：展开/收起 180ms（motionBase 160 的相邻档，150–250ms 区间内）。
			static constexpr double kExpandDurationSeconds = 0.18;

			// ---- 结构 ----
			void EnsureFrameState();
			void SyncExternalProperties();
			void RebuildFlat();
			void RebuildIndexById();
			void PublishSelectionState(bool emit);
			void ApplySelectedIdFromProperty();
			void ApplySelectedIdsFromProperty();
			void ApplyCheckedIdsFromProperty();
			void ApplySelectionById(const std::wstring& id, bool emit);
			void StartSelectionFade(size_t row);
			void SetHoverRow(size_t row);
			void MoveCurrent(int delta, bool extend);
			void EnsureRowVisible(size_t row);
			[[nodiscard]] size_t FindNode(std::wstring_view id) const;
			[[nodiscard]] size_t CurrentFlatRow() const;
			[[nodiscard]] std::wstring CurrentSelectionId() const;
			[[nodiscard]] std::vector<std::wstring> SelectedIdList() const;
			[[nodiscard]] std::vector<std::wstring> CheckedIdList() const;
			[[nodiscard]] float RowHeightForRow(size_t row) const {
				return (std::max)(1.0f, options_.rowHeight);
			}
			[[nodiscard]] float RowTopInView(size_t row) const;
			[[nodiscard]] D2D1_RECT_F ContentRect() const {
				return D2D1::RectF(bounds_.left + 1.0f, bounds_.top + 1.0f, bounds_.right - 1.0f, bounds_.bottom - 1.0f);
			}
			// ---- 结构操作（帧线程）----
			void ProcessQueuedOps();
			size_t InsertNodeNow(std::wstring_view parentId, TreeNode node, bool expanded, uint8_t checked);
			void RemoveNodeNow(const std::wstring& id);
			void ClearNow();

			// ---- 动画 ----
			[[nodiscard]] static std::wstring ExpandSlotKey(size_t slot) {
				return L"treeExpand" + std::to_wstring(slot);
			}
			[[nodiscard]] static std::wstring HoverSlotKey(size_t slot) {
				return L"treeHover" + std::to_wstring(slot);
			}
			[[nodiscard]] static std::wstring SelectionSlotKey(size_t slot) {
				return L"treeSelect" + std::to_wstring(slot);
			}
			[[nodiscard]] static std::wstring ScrollSlotKey(size_t slot) {
				return L"treeScroll" + std::to_wstring(slot);
			}
			[[nodiscard]] size_t SubtreeRowCount(size_t flatRow) const;
			void StartExpandAnimation(size_t node, bool expanding);
			void UpdateAnimations();
			void FinalizeExpandAnimation(ExpandAnimation& animation);
			void CancelAllExpandAnimations();
			[[nodiscard]] const ExpandAnimation* FindActiveExpand(size_t node) const;
			[[nodiscard]] bool RowHitCheckbox(size_t row, D2D1_POINT_2F local) const;
			[[nodiscard]] D2D1_RECT_F RowCheckboxRect(size_t row) const;
			[[nodiscard]] IDWriteTextLayout* TextLayoutFor(size_t node, size_t part, const std::wstring& text, float width, float height);
			// R45：chevron 用同一份文本 layout + 每帧 90°×进度 的旋转变换绘制。
			[[nodiscard]] IDWriteTextLayout* ChevronLayout();
			[[nodiscard]] float MeasureTextNaturalWidth(const std::wstring& text) const;
			[[nodiscard]] D2D1_RECT_F ScrollbarBounds() const;
			[[nodiscard]] std::vector<D2D1_RECT_F> LayoutRowParts(size_t node, const RowSpec& spec, const D2D1_RECT_F& rowRect) const;
			[[nodiscard]] const RowSpec& SpecForNode(size_t node);
			[[nodiscard]] std::wstring ExpandSlotKeyForNode(size_t node) const;
			[[nodiscard]] float HoverAlpha(size_t row) const;
			[[nodiscard]] float SelectionAlpha(size_t row) const;

			// ---- 绘制/命中 ----
			[[nodiscard]] float ExpandProgressByNode(size_t node) const;
			[[nodiscard]] RowGeometry GeometryForRow(size_t row) const;
			[[nodiscard]] size_t HitTestRowLocal(D2D1_POINT_2F local);
			[[nodiscard]] bool HitTestArrow(D2D1_POINT_2F local, size_t row) const;
			void DrawRowBackground(ID2D1DeviceContext* context, const D2D1_RECT_F& rowRect, size_t row);
			void DrawFocusRing(ID2D1DeviceContext* context, const D2D1_RECT_F& area);

			// ---- 复选 ----
			void SetSubtreeChecked(size_t node, uint8_t state);
			void RefreshCheckedState(size_t node);
			void RefreshAllCheckedStates();

			// 结构变更队列（容量 4096；满则丢弃并计数）。
			BoundedMpscQueue<StructureOp, 4096> structureQueue_;
			std::atomic<size_t> structureOpsDropped_{ 0 };
			std::atomic<bool> frameStarted_{ false };
			size_t structureOpsApplied_ = 0;

			Options options_;
			ComPtr<IDWriteTextFormat> format_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			::ui::ThemeTokens tokens_{};
			// R16 精神：文本 layout 只在"该行首次可见"时建一次，滚动/动画帧只重放。
			mutable std::unordered_map<size_t, ComPtr<IDWriteTextLayout>> layoutCache_;

			std::vector<NodeRecord> nodes_;
			std::unordered_map<std::wstring, size_t> indexById_;
			std::vector<size_t> roots_;
			std::vector<size_t> flat_;
			std::vector<size_t> flatPos_;
			bool flatDirty_ = true;

			std::unordered_set<size_t> selectedSet_;
			size_t anchorNode_ = kNoVirtualRow;
			size_t currentRow_ = 0;
			std::wstring lastPublishedSelectedId_;
			std::vector<std::wstring> lastPublishedSelectedIds_;
			std::vector<std::wstring> lastPublishedCheckedIds_;
			std::wstring syncedExternalSelection_;

			// 悬停/选中交叉淡入淡出（各 2 槽；槽数不随节点数增长）。
			size_t hoverRow_[kCrossfadeSlots]{ kNoVirtualRow, kNoVirtualRow };
			size_t selectRow_[kCrossfadeSlots]{ kNoVirtualRow, kNoVirtualRow };
			size_t hoverActiveSlot_ = 0;
			size_t selectActiveSlot_ = 0;

			// 节点 → 动画进度槽（可增长；1000 节点随机展开 20 个也各有一个槽）。
			std::unordered_map<size_t, ExpandAnimation> expandAnimations_;
			// 槽值被外部状态翻动（expandAll/collapseAll）后，换一个带代次的新槽，
			// 保证动画从正确起点启动（见 StartExpandAnimation）。
			size_t expandKeyGeneration_ = 0;

			// ScrollToIndex 动画（2 槽交替；150–250ms；用完的槽先退休回 0 再复用）。
			float scrollAnimFrom_ = 0.0f;
			float scrollAnimTo_ = 0.0f;
			int scrollAnimSlot_ = -1;
			bool scrollAnimActive_ = false;
			bool scrollAnimRetiring_ = false;
			std::array<bool, 2> scrollSlotFree_{ true, true };

			// 双击检测（宿主没有 DBLCLK 路由，组件内按时间+行号判定）。
			size_t lastClickNode_ = kNoVirtualRow;
			double lastClickMs_ = -1.0;

			::ui::Signal<std::wstring_view> onSelectionChanged_;
			::ui::Signal<std::wstring_view, bool> onCheckedChanged_;
			RowFactoryFn rowFactory_;
			std::unordered_map<size_t, RowSpec> rowSpecs_;
			ComPtr<IDWriteTextFormat> iconFormat_;
			ComPtr<IDWriteTextLayout> chevronLayout_;
			mutable std::unordered_map<std::uint64_t, ComPtr<IDWriteTextLayout>> textLayouts_;
			UnifiedScrollBar scrollbar_;
			size_t checkedCallbacks_ = 0;
			int lastKey_ = 0;
			std::wstring rowInlineClickId_;
		};

	} // namespace detail
} // namespace fusion::ui

// 实现（header-heavy 项目惯例：声明与实现同文件可见；拆成 impl 头只为控制单文件体积）。
#include "fusion/ui/components/data/tree_view_impl.hpp"

#endif  // FUSION_UI_COMPONENTS_DATA_TREE_VIEW_HPP
