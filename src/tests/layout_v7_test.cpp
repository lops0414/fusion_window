#include "prelude/legacy_prelude.hpp"
#include "utils/fatal_trap.hpp"   // 断言/越界 → 写证据 + 非 0 退出，不弹窗
#include <windows.h>
#include <stdio.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wrl.h>
#include <cmath>
#include <semaphore>
#include <thread>
import fusion;
import fusion.testing;

// ui_layout_v7_test —— UI 布局引擎 v7 验收（契约 §4 全部用例）。
//
// 覆盖五块（序号与 docs/TODO.md 第 17 条一致）：
//   ① 架构重整：Component 能 Add / Leaf 不能（后者是编译期反例，见 layout_v7_negative.cpp）
//   ② Flex 柔性约束：grow + min/max 两轮裁剪回流、ideal 首选值
//   ③ Flow：按实际宽度折行、Arrange 覆盖 Measure 高度
//   ④ Grid：Fixed/Fr 两阶段分配、显式 span 落位、自动排布
//   ⑤ Anchors + 依赖图：fill / centerIn / 偏移 / 父哨兵 / baseline / unset /
//      链式拓扑序 / 环降级 / NaN 与零尺寸边界
//
// 证据：artifacts/selftest/layout_v7.txt（每行 criterion=... pass=N）。
// 模式同 ui_layout_grow_test：`--auto` 断言后自退，`--auto --hold` 断言后停留。

// ---------------------------------------------------------------------------
// 编译期反例（契约 §2.6 / §5）：这些写法**必须不成立**。
// 用 concept/type-trait 把它们变成 static_assert，编译不过就是契约被破坏——不需要
// 单独的"期望编译失败"脚本，普通构建即守门。
// ---------------------------------------------------------------------------
namespace compile_time_guards {

	// ① Leaf 没有 Add：`label.Add<ui::Button>()` 编译失败（Add 只在 ComponentFacade 上）。
	template <typename T>
	concept HasAddMember = requires(T& node) { node.template Add<ui::Button>(); };

	static_assert(!HasAddMember<ui::Label>, "Leaf（Label）不能有 Add：组件能力分层被破坏");
	static_assert(!HasAddMember<ui::Icon>, "Leaf（Icon）不能有 Add");
	static_assert(!HasAddMember<ui::Tag>, "Leaf（Tag）不能有 Add");
	static_assert(HasAddMember<ui::Panel>, "Component（Panel）必须能 Add");
	static_assert(HasAddMember<ui::Button>, "Component（Button）必须能 Add");

	// ② `fill = root.anchors.left` 编译失败：AnchorSource 转不进 AnchorNodeRef。
	static_assert(!std::is_constructible_v<ui::anchors::AnchorNodeRef, ui::anchors::AnchorSource>,
		"fill/centerIn 的右值不能是锚线（只能组件/容器/父哨兵）");
	static_assert(!std::is_assignable_v<ui::anchors::AnchorNode&, ui::anchors::AnchorSource>,
		"`anchors.fill = other.anchors.left` 必须编译失败");

	// ③ 父哨兵没有到组件指针的转换：`ui::Panel* p = ui::anchors::parent` 编译失败。
	static_assert(!std::is_convertible_v<ui::anchors::ParentAnchorSentinel, ui::Panel*>,
		"ui::anchors::parent 不能隐式转成组件指针");

} // namespace compile_time_guards

namespace {

	using Clock = std::chrono::steady_clock;

	constexpr float kRowWidth = 600.0f;   // 定宽 Row：让比例断言与窗口宽度无关
	constexpr float kHolderWidth = 400.0f;
	constexpr float kHolderHeight = 300.0f;

	struct State {
		ui::App* app = nullptr;
		int phase = 0;
		bool quit = false;
		bool hold = false;
		std::string report;
		std::binary_semaphore* finish = nullptr;
		Clock::time_point quitDeadline{};
		bool deadlineArmed = false;
		double closeMs = -1.0;
		double frameMs = -1.0;
		int hoverSweep = 0;
		Clock::time_point frameStart{};
		Clock::time_point quitat{};

		// ① 架构层
		ui::Panel* archPanel = nullptr;
		ui::Button* archButton = nullptr;
		ui::Label* archLabel = nullptr;

		// ② Flex
		ui::Container* flexRow = nullptr;
		ui::Panel* flexLeft = nullptr;
		ui::Panel* flexMid = nullptr;
		ui::Panel* flexRight = nullptr;
		ui::Panel* idealItem = nullptr;

		// ③ Flow
		ui::Container* flow = nullptr;
		std::vector<ui::Tag*> flowTags;

		// ④ Grid
		ui::Container* grid = nullptr;
		ui::Panel* gridA = nullptr;
		ui::Panel* gridB = nullptr;
		ui::Panel* gridC = nullptr;
		ui::Panel* gridSpan = nullptr;

		// ⑤ Anchors
		ui::Panel* holder = nullptr;
		ui::Panel* fillChild = nullptr;
		ui::Panel* centerChild = nullptr;
		ui::Panel* offsetChild = nullptr;
		ui::Panel* parentChild = nullptr;
		ui::Label* baselineLabel = nullptr;
		ui::Panel* baselineChild = nullptr;
		ui::Panel* unsetChild = nullptr;

		// ⑤ 依赖图
		ui::Panel* chainHolder = nullptr;
		ui::Panel* chainA = nullptr;
		ui::Panel* chainB = nullptr;
		ui::Panel* chainC = nullptr;
		ui::Panel* longChainHolder = nullptr;
		std::vector<ui::Panel*> longChain;
		ui::Panel* cycleHolder = nullptr;
		ui::Panel* cycleA = nullptr;
		ui::Panel* cycleB = nullptr;

		// ⑤ 边界
		ui::Panel* zeroHolder = nullptr;
		ui::Panel* zeroChild = nullptr;
		ui::Panel* nanChild = nullptr;
	};

	State g_state{};

	D2D1_RECT_F RectOf(ui::WidgetFacade& facade) {
		auto* component = facade.Component();
		if (component == nullptr) {
			return D2D1_RECT_F{ 0, 0, 0, 0 };
		}
		return component->Bounds();
	}

	D2D1_RECT_F RectOf(ui::Container& container) {
		return container.Bounds();
	}

	float Width(const D2D1_RECT_F& rect) {
		return rect.right - rect.left;
	}

	float Height(const D2D1_RECT_F& rect) {
		return rect.bottom - rect.top;
	}

	bool Near(float actual, float expected, float tolerance = 1.0f) {
		return std::fabs(actual - expected) <= tolerance;
	}

	void Check(const char* criterion, bool ok, std::string line) {
		g_state.report += std::format("criterion={} {} pass={}\n", criterion, std::move(line),
			ok ? 1 : 0);
	}

	// ---------------------------------------------------------------- 建场
	void BuildArchitecture(ui::Container& page) {
		auto& panel = page.Add<ui::Panel>({ .padding = 8.0f, .width = 240.0f, .height = 100.0f });
		// Component 能 Add，且返回具体类型引用（契约 §2.1）。
		auto& button = panel.Add<ui::Button>({ .text = L"确定", .primary = true });
		auto& label = panel.Add<ui::Label>({ .text = L"说明" });
		g_state.archPanel = &panel;
		g_state.archButton = &button;
		g_state.archLabel = &label;
	}

	void BuildFlex(ui::Container& page) {
		auto& row = page.Add<ui::Row>({ .gap = 0, .padding = 0,
			.minWidth = kRowWidth, .maxWidth = kRowWidth, .minHeight = 60.0f, .maxHeight = 60.0f });
		auto& left = row.Add<ui::Panel>({ .height = 40.0f });
		auto& mid = row.Add<ui::Panel>({ .height = 40.0f });
		auto& right = row.Add<ui::Panel>({ .height = 40.0f });
		left.stretch = 1.0f;
		mid.stretch = 1.0f;
		right.stretch = 1.0f;
		// 中间项封顶 100 → 第一轮被裁，差额回流给另外两个（契约 §2.5.3，最多两轮）。
		mid.maxWidth = 100.0f;

		auto& idealRow = page.Add<ui::Row>({ .gap = 0, .padding = 0,
			.minWidth = kRowWidth, .maxWidth = kRowWidth, .minHeight = 40.0f, .maxHeight = 40.0f });
		auto& ideal = idealRow.Add<ui::Panel>({ .height = 30.0f });
		ideal.idealWidth = 120.0f;   // 没有内容 → 用 ideal 首选宽

		g_state.flexRow = &row;
		g_state.flexLeft = &left;
		g_state.flexMid = &mid;
		g_state.flexRight = &right;
		g_state.idealItem = &ideal;
	}

	void BuildFlow(ui::Container& page) {
		auto& flow = page.Add<ui::Flow>({ .gapX = 10.0f, .gapY = 10.0f, .padding = 0,
			.minWidth = 500.0f, .maxWidth = 500.0f });
		for (int index = 0; index < 6; ++index) {
			auto& tag = flow.Add<ui::Tag>({ .text = L"标签", .width = 120.0f, .height = 24.0f });
			g_state.flowTags.push_back(&tag);
		}
		g_state.flow = &flow;
	}

	void BuildGrid(ui::Container& page) {
		auto& grid = page.Add<ui::Grid>({ .columns = { ui::GridTrack::Fixed(100.0f),
			ui::GridTrack::Fr(1.0f), ui::GridTrack::Fr(1.0f) },
			.rows = { ui::GridTrack::Auto(), ui::GridTrack::Auto() },
			.gapX = 0.0f, .gapY = 0.0f, .padding = 0,
			.minWidth = 500.0f, .maxWidth = 500.0f });
		auto& a = grid.Add<ui::Panel>({ .height = 40.0f });
		auto& b = grid.Add<ui::Panel>({ .height = 40.0f });
		auto& c = grid.Add<ui::Panel>({ .height = 40.0f });
		// 显式跨列：第 2 行、第 2–3 列（1-based 左闭右开）。
		auto& span = grid.Add<ui::Panel>({ .height = 40.0f });
		span.gridColumn = ui::GridSpan(2, 4);
		span.gridRow = ui::GridSpan(2, 3);
		g_state.grid = &grid;
		g_state.gridA = &a;
		g_state.gridB = &b;
		g_state.gridC = &c;
		g_state.gridSpan = &span;
	}

	void BuildAnchors(ui::Container& page) {
		auto& holder = page.Add<ui::Panel>({ .padding = 0.0f, .gap = 0.0f,
			.width = kHolderWidth, .height = kHolderHeight });

		auto& fill = holder.Add<ui::Panel>();
		fill.anchors.fill = holder;

		auto& center = holder.Add<ui::Panel>({ .width = 100.0f, .height = 60.0f });
		center.anchors.centerIn = holder;

		auto& offset = holder.Add<ui::Panel>({ .width = 80.0f, .height = 30.0f });
		offset.anchors.left = holder.anchors.left + 10.0f;
		offset.anchors.top = holder.anchors.top + 20.0f;

		auto& parentChild = holder.Add<ui::Panel>({ .width = 60.0f, .height = 20.0f });
		parentChild.anchors.top = ui::anchors::parent.top + 5.0f;
		parentChild.anchors.left = ui::anchors::parent.left + 7.0f;

		auto& label = holder.Add<ui::Label>({ .text = L"基线", .fontSize = 20.0f });
		label.anchors.left = holder.anchors.left + 200.0f;
		label.anchors.top = holder.anchors.top + 100.0f;
		auto& baselineChild = holder.Add<ui::Panel>({ .width = 40.0f, .height = 16.0f });
		baselineChild.anchors.left = holder.anchors.left + 300.0f;
		baselineChild.anchors.baseline = label.anchors.baseline;

		auto& unset = holder.Add<ui::Panel>({ .width = 30.0f, .height = 30.0f });
		unset.anchors.fill = holder;
		unset.anchors.fill = ui::anchors::unset;   // 解绑：回到流式

		g_state.holder = &holder;
		g_state.fillChild = &fill;
		g_state.centerChild = &center;
		g_state.offsetChild = &offset;
		g_state.parentChild = &parentChild;
		g_state.baselineLabel = &label;
		g_state.baselineChild = &baselineChild;
		g_state.unsetChild = &unset;
	}

	void BuildDependencyGraph(ui::Container& page) {
		auto& holder = page.Add<ui::Panel>({ .width = 300.0f, .height = 200.0f });
		auto& a = holder.Add<ui::Panel>();
		a.anchors.fill = holder;
		auto& b = holder.Add<ui::Panel>();
		b.anchors.fill = a;
		auto& c = holder.Add<ui::Panel>();
		c.anchors.fill = b;
		g_state.chainHolder = &holder;
		g_state.chainA = &a;
		g_state.chainB = &b;
		g_state.chainC = &c;

		// 长链（O(V+E) 实测）：200 个节点，每个 fill 前一个。
		auto& longHolder = page.Add<ui::Panel>({ .width = 200.0f, .height = 120.0f });
		ui::Panel* previous = &longHolder;
		for (int index = 0; index < 200; ++index) {
			auto& node = longHolder.Add<ui::Panel>();
			node.anchors.fill = *previous;
			g_state.longChain.push_back(&node);
			previous = &node;
		}
		g_state.longChainHolder = &longHolder;

		// 环：A ←→ B（任意长度间接环的最小形态）。
		auto& cycleHolder = page.Add<ui::Panel>({ .width = 200.0f, .height = 120.0f });
		auto& cycleA = cycleHolder.Add<ui::Panel>({ .width = 50.0f, .height = 50.0f });
		auto& cycleB = cycleHolder.Add<ui::Panel>({ .width = 60.0f, .height = 60.0f });
		cycleA.anchors.fill = cycleB;
		cycleB.anchors.fill = cycleA;
		g_state.cycleHolder = &cycleHolder;
		g_state.cycleA = &cycleA;
		g_state.cycleB = &cycleB;
	}

	void BuildEdgeCases(ui::Container& page) {
		// 真 0×0 在 R62 语义里无法表达（`Size{Fixed,0}` 等同 Unset → 撑满），
		// 用 1×1 的退化父框代理"父容器几乎没有空间"这一边界。
		auto& zeroHolder = page.Add<ui::Panel>({ .width = 1.0f, .height = 1.0f });
		auto& zeroChild = zeroHolder.Add<ui::Panel>();
		zeroChild.anchors.fill = zeroHolder;
		g_state.zeroHolder = &zeroHolder;
		g_state.zeroChild = &zeroChild;

		auto& nanHolder = page.Add<ui::Panel>({ .width = 200.0f, .height = 80.0f });
		auto& nanChild = nanHolder.Add<ui::Panel>({ .width = 20.0f, .height = 20.0f });
		nanChild.anchors.left = nanHolder.anchors.left + std::nanf("");
		nanChild.anchors.top = nanHolder.anchors.top + 4.0f;
		g_state.nanChild = &nanChild;
	}

	void BuildAll(ui::Container& page) {
		BuildArchitecture(page);
		BuildFlex(page);
		BuildFlow(page);
		BuildGrid(page);
		BuildAnchors(page);
		BuildDependencyGraph(page);
		BuildEdgeCases(page);
	}

	// ---------------------------------------------------------------- 断言
	void AssertArchitecture() {
		// 走到这里 = compile_time_guards 的 8 条 static_assert 全部成立。
		Check("arch_compile_time_guards", true, "leaf_no_add=1 fill_rejects_line=1 parent_no_ptr=1");

		bool ok = g_state.archPanel != nullptr && g_state.archPanel->InnerContainer() != nullptr;
		Check("arch_component_add", ok, std::format("innerContainer={} children={}",
			ok ? 1 : 0,
			g_state.archPanel != nullptr && g_state.archPanel->InnerContainer() != nullptr
				? g_state.archPanel->InnerContainer()->ChildCount() : 0));

		const bool acceptsComponent = g_state.archPanel != nullptr && g_state.archPanel->AcceptsChildren();
		const bool rejectsLeaf = g_state.archLabel != nullptr && !g_state.archLabel->AcceptsChildren();
		Check("arch_leaf_no_children", acceptsComponent && rejectsLeaf,
			std::format("panel={} label={} button={}", acceptsComponent ? 1 : 0,
				g_state.archLabel != nullptr ? (g_state.archLabel->AcceptsChildren() ? 1 : 0) : -1,
				g_state.archButton != nullptr ? (g_state.archButton->AcceptsChildren() ? 1 : 0) : -1));

		// 子节点真被排进去了（非零尺寸）。
		const D2D1_RECT_F buttonRect = RectOf(*g_state.archButton);
		Check("arch_child_arranged", Height(buttonRect) > 1.0f,
			std::format("button={:.2f}x{:.2f}", Width(buttonRect), Height(buttonRect)));
	}

	void AssertFlex() {
		const float rowWidth = Width(RectOf(*g_state.flexRow));
		const float expectedSide = (rowWidth - 100.0f) * 0.5f;
		const float left = Width(RectOf(*g_state.flexLeft));
		const float mid = Width(RectOf(*g_state.flexMid));
		const float right = Width(RectOf(*g_state.flexRight));
		Check("flex_max_clamp_reflux",
			Near(mid, 100.0f) && Near(left, expectedSide) && Near(right, expectedSide),
			std::format("row={:.2f} left={:.2f} mid={:.2f} right={:.2f} expect=({:.2f},100,{:.2f})",
				rowWidth, left, mid, right, expectedSide, expectedSide));

		const float ideal = Width(RectOf(*g_state.idealItem));
		Check("flex_ideal_width", Near(ideal, 120.0f), std::format("ideal={:.2f} expect=120", ideal));
	}

	void AssertFlow() {
		const float flowWidth = Width(RectOf(*g_state.flow));
		const float flowHeight = Height(RectOf(*g_state.flow));
		const float itemWidth = 120.0f;
		const float gap = 10.0f;
		const int perRow = (std::max)(1, static_cast<int>(std::floor((flowWidth + gap) / (itemWidth + gap))));
		const int rows = (6 + perRow - 1) / perRow;
		const float expectedHeight = static_cast<float>(rows) * 24.0f + static_cast<float>(rows - 1) * gap;
		Check("flow_wrap_height", Near(flowHeight, expectedHeight, 1.5f),
			std::format("width={:.2f} perRow={} rows={} height={:.2f} expect={:.2f} mw={:.2f} ph500={:.2f} ph964={:.2f}",
				flowWidth, perRow, rows, flowHeight, expectedHeight, g_state.flow->MaxWidth(),
				g_state.flow->PreferredHeight(500.0f), g_state.flow->PreferredHeight(964.0f)));

		// 第二行的首项 y 必须 > 第一行（确实折行了）。
		bool wrapped = g_state.flowTags.size() == 6 && perRow < 6;
		float secondRowTop = 0.0f;
		if (wrapped) {
			secondRowTop = RectOf(*g_state.flowTags[static_cast<std::size_t>(perRow)]).top;
		}
		const float firstRowTop = g_state.flowTags.empty() ? 0.0f
			: RectOf(*g_state.flowTags[0]).top;
		Check("flow_second_row", !wrapped || secondRowTop > firstRowTop + 1.0f,
			std::format("perRow={} first={:.2f} second={:.2f}", perRow, firstRowTop, secondRowTop));
	}

	void AssertGrid() {
		const D2D1_RECT_F a = RectOf(*g_state.gridA);
		const D2D1_RECT_F b = RectOf(*g_state.gridB);
		const D2D1_RECT_F c = RectOf(*g_state.gridC);
		const float gridWidth = Width(RectOf(*g_state.grid));
		const float expectedFr = (gridWidth - 100.0f) * 0.5f;
		const bool widthsOk = Near(Width(a), 100.0f) && Near(Width(b), expectedFr)
			&& Near(Width(c), expectedFr);
		Check("grid_fixed_fr", widthsOk,
			std::format("grid={:.2f} a={:.2f} b={:.2f} c={:.2f} expect=(100,{:.2f},{:.2f})",
				gridWidth, Width(a), Width(b), Width(c), expectedFr, expectedFr));

		const float origin = RectOf(*g_state.grid).left;
		const bool positionsOk = Near(a.left - origin, 0.0f, 1.5f)
			&& Near(b.left - origin, 100.0f, 1.5f)
			&& Near(c.left - origin, 100.0f + expectedFr, 1.5f);
		Check("grid_auto_placement", positionsOk,
			std::format("origin={:.2f} a.x={:.2f} b.x={:.2f} c.x={:.2f}", origin, a.left - origin,
				b.left - origin, c.left - origin));

		const D2D1_RECT_F span = RectOf(*g_state.gridSpan);
		Check("grid_explicit_span",
			Near(span.left - origin, 100.0f, 1.5f) && Near(Width(span), gridWidth - 100.0f, 1.5f)
				&& span.top > a.top + 1.0f,
			std::format("span=(x={:.2f} y={:.2f} w={:.2f}) expect=(100,{:.2f},{:.2f})",
				span.left - origin, span.top, Width(span), a.bottom, gridWidth - 100.0f));
	}

	void AssertAnchors() {
		const D2D1_RECT_F holder = RectOf(*g_state.holder);

		const D2D1_RECT_F fill = RectOf(*g_state.fillChild);
		Check("anchor_fill",
			Near(fill.left, holder.left, 1.5f) && Near(fill.top, holder.top, 1.5f)
				&& Near(Width(fill), Width(holder), 1.5f) && Near(Height(fill), Height(holder), 1.5f),
			std::format("holder=({:.2f},{:.2f},{:.2f}x{:.2f}) fill=({:.2f},{:.2f},{:.2f}x{:.2f})",
				holder.left, holder.top, Width(holder), Height(holder), fill.left, fill.top,
				Width(fill), Height(fill)));

		const D2D1_RECT_F center = RectOf(*g_state.centerChild);
		const float holderCx = (holder.left + holder.right) * 0.5f;
		const float holderCy = (holder.top + holder.bottom) * 0.5f;
		const float centerCx = (center.left + center.right) * 0.5f;
		const float centerCy = (center.top + center.bottom) * 0.5f;
		Check("anchor_center_in", Near(centerCx, holderCx, 1.5f) && Near(centerCy, holderCy, 1.5f),
			std::format("holderC=({:.2f},{:.2f}) childC=({:.2f},{:.2f})", holderCx, holderCy,
				centerCx, centerCy));

		const D2D1_RECT_F offset = RectOf(*g_state.offsetChild);
		Check("anchor_offset",
			Near(offset.left - holder.left, 10.0f, 1.5f) && Near(offset.top - holder.top, 20.0f, 1.5f),
			std::format("delta=({:.2f},{:.2f}) expect=(10,20)", offset.left - holder.left,
				offset.top - holder.top));

		const D2D1_RECT_F parentChild = RectOf(*g_state.parentChild);
		Check("anchor_parent_sentinel",
			Near(parentChild.left - holder.left, 7.0f, 1.5f)
				&& Near(parentChild.top - holder.top, 5.0f, 1.5f),
			std::format("delta=({:.2f},{:.2f}) expect=(7,5)", parentChild.left - holder.left,
				parentChild.top - holder.top));

		const D2D1_RECT_F label = RectOf(*g_state.baselineLabel);
		const D2D1_RECT_F baselineChild = RectOf(*g_state.baselineChild);
		const float baseline = label.top + 20.0f * 0.8f;   // Label::BaselineOffset = fontSize * 0.8
		// 非文本子项没有基线 → 以底边对齐基线（docs/LAYOUT_V7.md §6.3 的退化规则）。
		const float expectedTop = baseline - Height(baselineChild);
		Check("anchor_baseline", Near(baselineChild.top, expectedTop, 1.5f),
			std::format("labelTop={:.2f} childTop={:.2f} expect={:.2f} any={} baselineBound={}",
				label.top, baselineChild.top, expectedTop,
				g_state.baselineChild->anchors.Any() ? 1 : 0,
				g_state.baselineChild->anchors.Baseline().bound ? 1 : 0));

		const D2D1_RECT_F unset = RectOf(*g_state.unsetChild);
		Check("anchor_unset",
			!g_state.unsetChild->anchors.Any() && Width(unset) < Width(holder) - 10.0f,
			std::format("any={} width={:.2f}", g_state.unsetChild->anchors.Any() ? 1 : 0,
				Width(unset)));
	}

	void AssertDependencyGraph() {
		const D2D1_RECT_F holder = RectOf(*g_state.chainHolder);
		const D2D1_RECT_F a = RectOf(*g_state.chainA);
		const D2D1_RECT_F b = RectOf(*g_state.chainB);
		const D2D1_RECT_F c = RectOf(*g_state.chainC);
		Check("graph_chain",
			Near(Width(a), Width(holder), 1.5f) && Near(Width(b), Width(holder), 1.5f)
				&& Near(Width(c), Width(holder), 1.5f) && Near(c.left, holder.left, 1.5f),
			std::format("holder={:.2f} a={:.2f} b={:.2f} c={:.2f}", Width(holder), Width(a),
				Width(b), Width(c)));

		// O(V+E)：200 节点长链的端到端解算（含首帧整棵树）。线性实现是毫秒级；
		// "while 反复扫边" 或平方复杂度会在这里显著放大。
		bool chainOk = false;
		if (g_state.longChainHolder != nullptr && !g_state.longChain.empty()) {
			const D2D1_RECT_F last = RectOf(*g_state.longChain.back());
			chainOk = Near(Width(last), Width(RectOf(*g_state.longChainHolder)), 2.0f);
		}
		Check("graph_topological_linear",
			chainOk && g_state.frameMs >= 0.0 && g_state.frameMs < 200.0,
			std::format("nodes={} frameMs={:.3f} chainOk={}", g_state.longChain.size(),
				g_state.frameMs, chainOk ? 1 : 0));

		// 环：Release 语义 = 环内节点强制 unset 降级流式（契约 §3.4.4），不崩、不出 NaN。
		const bool clearedA = !g_state.cycleA->anchors.Any();
		const bool clearedB = !g_state.cycleB->anchors.Any();
		const D2D1_RECT_F ca = RectOf(*g_state.cycleA);
		const D2D1_RECT_F cb = RectOf(*g_state.cycleB);
		const bool finite = std::isfinite(ca.left) && std::isfinite(ca.top)
			&& std::isfinite(cb.left) && std::isfinite(cb.top);
		Check("graph_cycle_downgrade", clearedA && clearedB && finite,
			std::format("clearedA={} clearedB={} finite={}", clearedA ? 1 : 0, clearedB ? 1 : 0,
				finite ? 1 : 0));
	}

	void AssertEdgeCases() {
		const D2D1_RECT_F zero = RectOf(*g_state.zeroChild);
		const bool zeroOk = std::isfinite(zero.left) && std::isfinite(zero.top)
			&& Width(zero) <= 1.0f && Height(zero) <= 1.0f;
		Check("edge_zero_parent", zeroOk,
			std::format("parent=1x1 child={:.2f}x{:.2f}", Width(zero), Height(zero)));

		const D2D1_RECT_F nan = RectOf(*g_state.nanChild);
		const bool nanOk = std::isfinite(nan.left) && std::isfinite(nan.top)
			&& std::isfinite(nan.right) && std::isfinite(nan.bottom);
		Check("edge_nan_guard", nanOk,
			std::format("bounds=({:.2f},{:.2f},{:.2f},{:.2f})", nan.left, nan.top, nan.right,
				nan.bottom));
	}

	void AssertAll() {
		AssertArchitecture();
		AssertFlex();
		AssertFlow();
		AssertGrid();
		AssertAnchors();
		AssertDependencyGraph();
		AssertEdgeCases();
	}

	// ---------------------------------------------------------------- 落盘 / 主循环
	void WriteReport() {
		const int pass = g_state.report.find("pass=0") == std::string::npos ? 1 : 0;
		std::string text = std::format("mode=auto hold={} closeMs={:.3f}\n", g_state.hold ? 1 : 0,
			g_state.closeMs);
		text += g_state.report;
		text += std::format("layout_v7 flex=1 flow=1 grid=1 anchors=1 graph=1 pass={}\n", pass);
		const std::string path = std::string(FUSION_SOURCE_DIR) + "/artifacts/selftest/layout_v7.txt";
		HANDLE file = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
			CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file != INVALID_HANDLE_VALUE) {
			DWORD written = 0;
			(void)WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
			CloseHandle(file);
		}
	}

	bool AllPassed() {
		return g_state.report.find("pass=0") == std::string::npos;
	}

	void OnFrame(fusion::ui::UiHost&) {
		State& state = g_state;
		if (state.phase == 0) {
			state.phase = 1;   // 首帧布局在 onFrame 之后才跑完，等下一帧再量
			state.frameStart = Clock::now();
			return;
		}
		if (state.phase == 1) {
			state.frameMs = std::chrono::duration<double, std::milli>(
				Clock::now() - state.frameStart).count();
			AssertAll();
			state.phase = 2;
			state.quitDeadline = Clock::now() + std::chrono::milliseconds(600);
			state.deadlineArmed = !state.hold && state.finish != nullptr;
			return;
		}
		// 交互回归：断言跑完后按 8×8 网格扫过内容区（64 步 WM_MOUSEMOVE），
		// 驱动 hover/过渡/命中测试路径。布局断言的 23 条 criterion 覆盖不到
		// "鼠标真的经过每个控件"这条路径，这里补上（不改变任何断言，只多走一遍派发）。
		if (state.hoverSweep < 64) {
			HWND window = FindWindowW(nullptr, L"ui_layout_v7_test");
			if (window != nullptr) {
				const int step = state.hoverSweep;
				const int x = 40 + (step % 8) * 110;
				const int y = 40 + (step / 8) * 70;
				PostMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(x, y));
			}
			++state.hoverSweep;
		}
		if (state.deadlineArmed && Clock::now() >= state.quitDeadline) {
			state.deadlineArmed = false;
			state.quitat = Clock::now();
			state.quit = true;
			state.finish->release();
		}
	}

	bool WantsFrame() {
		return !g_state.quit;
	}

	int Run(int argc, char** argv) {
		const fusion::ui::detail::TestModeOptions options = fusion::ui::detail::ParseTestMode(argc, argv);
		g_state.hold = options.hold;

		SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

		fusion::platform::UiWindowConfig config{};
		config.title = L"ui_layout_v7_test";
		config.logicalWidth = 960;
		config.logicalHeight = 640;
		// 窗口尺寸可用环境变量覆盖：布局对可用宽高的依赖必须经得起不同视口
		// （FUSION_V7_WINDOW=1920x1080），否则测试只在一种机型上成立。
		if (const char* window = std::getenv("FUSION_V7_WINDOW")) {
			int width = 0;
			int height = 0;
			if (std::sscanf(window, "%dx%d", &width, &height) == 2 && width >= 320 && height >= 240) {
				config.logicalWidth = width;
				config.logicalHeight = height;
			}
		}
		config.resizable = true;
		config.manageTextService = false;
		fusion::platform::UiWindowHooks hooks{};
		hooks.appOwnsScene = true;
		hooks.onFrame = [](fusion::ui::UiHost& host) { OnFrame(host); };
		hooks.wantsFrame = [] { return WantsFrame(); };

		int exitCode = -1;
		{
			ui::App app(config, std::move(hooks));
			g_state.app = &app;
			auto& page = app.Root(ui::Column{ .gap = 0, .padding = 0 });
			BuildAll(page);

			std::binary_semaphore finishSemaphore{ 0 };
			std::thread closer;
			if (!g_state.hold) {
				g_state.finish = &finishSemaphore;
				closer = std::thread([&app, &finishSemaphore] {
					finishSemaphore.acquire();
					app.Quit();
				});
			}
			exitCode = app.Run();
			if (closer.joinable()) {
				finishSemaphore.release();
				closer.join();
			}
			if (g_state.quit) {
				g_state.closeMs = std::chrono::duration<double, std::milli>(
					Clock::now() - g_state.quitat).count();
			}
		}

		WriteReport();
		const bool pass = AllPassed() && (g_state.hold || exitCode == 0);
		std::_Exit(pass ? 0 : 1);
		return pass ? 0 : 1;
	}

} // namespace

int main(int argc, char** argv) {
	return Run(argc, argv);
}
