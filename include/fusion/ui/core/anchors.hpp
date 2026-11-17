#ifndef FUSION_UI_CORE_ANCHORS_HPP
#define FUSION_UI_CORE_ANCHORS_HPP

// QML 风格 anchors（docs/LAYOUT_V7.md §6）：**Node 层的属性**，不是布局策略。
//
// 用户写法（契约 §2.6 十项，全部编译通过）：
//   bg.anchors.fill              = root;                       // 组件/容器/父哨兵
//   bg.anchors.fill              = ui::anchors::parent;
//   dialog.anchors.centerIn      = root;
//   btn.anchors.left             = root.anchors.left + 10.0f;  // 锚线 + 偏移
//   btn.anchors.top              = ui::anchors::parent.top + 10.0f;
//   btn.anchors.vCenter          = root.anchors.vCenter;       // 别名 = verticalCenter
//   label.anchors.baseline       = root.anchors.baseline;
//   btn.anchors.top              = ui::anchors::unset;         // 解绑
//
// 必须编译失败（契约 §2.6 反例）：
//   bg.anchors.fill = root.anchors.left;    // fill 右值是 AnchorNodeRef，AnchorSource 转不进去
//   ui::Panel* p    = ui::anchors::parent;  // 父哨兵没有 operator 组件指针
//
// 依赖图（契约 §3.4）：`fill` 在 operator= 里**展开成 4 条绑定**、`centerIn` 展开 2 条，
// 之后一条绑定 = 一条边（target → owner）。解绑（unset / 目标销毁）清空绑定即清空边，
// 因此不存在“求解期动态展开”和“解绑后残留边”。拓扑排序与环检测在布局求解器里
// （Kahn，O(V+E)），本文件只存数据。

#include <array>
#include <cstdint>

namespace ui {
	class WidgetFacade;
	class Container;
} // namespace ui

// 归属 `ui::anchors`：锚点是 Node（`ui::WidgetFacade`）层的属性，而 facade 公共 API 在 `::ui`；
// 组件层是 `::fusion::ui`（靠 widgets.hpp 的 `using fusion::ui::Size` 之类桥接）。
// 因此本文件所有类型都落在 `::ui::anchors`，用户写 `ui::anchors::parent`、`node.anchors.fill`。
namespace ui::anchors {
	// 七条锚线（baseline 只在有文本度量的一侧有意义）。
	enum class AnchorLineId : std::uint8_t {
		Left,
		Right,
		Top,
		Bottom,
		HorizontalCenter,
		VerticalCenter,
		Baseline,
	};

	// “父哨兵”：`ui::anchors::parent` 的类型。**故意不做 operator WidgetFacade***，
	// 所以 `Panel* p = ui::anchors::parent;` 编译失败（契约 §2.6 反例②）。
	struct ParentAnchorSentinel {
		// `ui::anchors::parent.top + 8.0f` → AnchorSource（见本文件末尾的 operator+）。
		struct LineRef {
			AnchorLineId line = AnchorLineId::Top;
		};
		// 数据成员（不是函数）：契约原文就写 `parent.top`，带括号的写法不可接受。
		LineRef left{ AnchorLineId::Left };
		LineRef right{ AnchorLineId::Right };
		LineRef top{ AnchorLineId::Top };
		LineRef bottom{ AnchorLineId::Bottom };
		LineRef hCenter{ AnchorLineId::HorizontalCenter };
		LineRef vCenter{ AnchorLineId::VerticalCenter };
		LineRef baseline{ AnchorLineId::Baseline };
	};

	// 解绑标记：`line = ui::anchors::unset`。
	struct AnchorUnsetTag {};

	// 一条锚线绑定的落点。facade / container 二选一；parentTarget = 解析为 owner 的父节点。
	struct AnchorBinding {
		bool bound = false;
		bool parentTarget = false;
		ui::WidgetFacade* facade = nullptr;
		ui::Container* container = nullptr;
		AnchorLineId targetLine = AnchorLineId::Left;
		float offset = 0.0f;

		void Clear() {
			bound = false;
			parentTarget = false;
			facade = nullptr;
			container = nullptr;
			targetLine = AnchorLineId::Left;
			offset = 0.0f;
		}
	};

	// 可读锚线（右值）：`other.anchors.left`、`ui::anchors::parent.top`、以及 `± 偏移`。
	class AnchorSource {
	public:
		AnchorSource() = default;

		AnchorSource(ui::WidgetFacade* facade, ui::Container* container, bool parent,
			AnchorLineId line, float offset)
			: facade_(facade), container_(container), parent_(parent), line_(line), offset_(offset) {}

		[[nodiscard]] AnchorSource operator+(float delta) const {
			AnchorSource copy = *this;
			copy.offset_ += delta;
			return copy;
		}

		[[nodiscard]] AnchorSource operator-(float delta) const {
			AnchorSource copy = *this;
			copy.offset_ -= delta;
			return copy;
		}

		[[nodiscard]] ui::WidgetFacade* Facade() const { return facade_; }
		[[nodiscard]] ui::Container* Container() const { return container_; }
		[[nodiscard]] bool IsParent() const { return parent_; }
		[[nodiscard]] AnchorLineId Line() const { return line_; }
		[[nodiscard]] float Offset() const { return offset_; }
		[[nodiscard]] bool Valid() const { return parent_ || facade_ != nullptr || container_ != nullptr; }

	private:
		ui::WidgetFacade* facade_ = nullptr;
		ui::Container* container_ = nullptr;
		bool parent_ = false;
		AnchorLineId line_ = AnchorLineId::Left;
		float offset_ = 0.0f;
	};

	// 可写锚线（左值）：`node.anchors.left`。
	//   · 右值形态（`other.anchors.left + 8`）返回**本节点自己的这条边**（+ 偏移），
	//     这是契约 §2.6 的语义：`btn.anchors.left = root.anchors.left + 10` 里
	//     `root.anchors.left` 指的是 root 的左边缘，不是 root 绑到了谁；
	//   · 赋值形态注册绑定（= 建边）。
	class AnchorLine {
	public:
		AnchorLine() = default;
		AnchorLine(AnchorBinding* binding, AnchorLineId line) : binding_(binding), line_(line) {}

		AnchorLine& operator=(const AnchorSource& source) {
			if (binding_ == nullptr) {
				return *this;
			}
			if (!source.Valid()) {
				binding_->Clear();   // 右值是空锚线 → 等价 unset
				return *this;
			}
			binding_->bound = true;
			binding_->parentTarget = source.IsParent();
			binding_->facade = source.Facade();
			binding_->container = source.Container();
			binding_->targetLine = source.Line();
			binding_->offset = source.Offset();
			return *this;
		}

		// `a.left = b.left`：右边是同一类型的左值，编译器会优先选**隐式拷贝赋值**，
		// 于是"绑定"会退化成"把槽指针拷过来"（看起来成功、其实没建边）。
		// 显式定义成绑定语义，契约 §2.6 的写法才成立。
		AnchorLine& operator=(const AnchorLine& other) {
			return *this = static_cast<AnchorSource>(other);
		}

		AnchorLine& operator=(AnchorUnsetTag) {
			if (binding_ != nullptr) {
				binding_->Clear();
			}
			return *this;
		}

		// 右值形态：本节点自己的这条边（`other.anchors.left`、`other.anchors.left + 8`）。
		operator AnchorSource() const { // NOLINT(google-explicit-constructor)
			if (owner_ == nullptr) {
				return {};
			}
			if (ownerIsContainer_) {
				return AnchorSource{ nullptr, static_cast<ui::Container*>(owner_), false, line_, 0.0f };
			}
			return AnchorSource{ static_cast<ui::WidgetFacade*>(owner_), nullptr, false, line_, 0.0f };
		}

		[[nodiscard]] AnchorSource operator+(float delta) const {
			return static_cast<AnchorSource>(*this) + delta;
		}

		[[nodiscard]] AnchorSource operator-(float delta) const {
			return static_cast<AnchorSource>(*this) - delta;
		}

		[[nodiscard]] bool IsBound() const { return binding_ != nullptr && binding_->bound; }
		[[nodiscard]] const AnchorBinding* Binding() const { return binding_; }
		[[nodiscard]] AnchorLineId Line() const { return line_; }

		// 由 Set 在宿主构造时写入（facade 或容器，二者只能有一个）。
		void AttachOwner(void* owner, bool isContainer) {
			owner_ = owner;
			ownerIsContainer_ = isContainer;
		}

	private:
		AnchorBinding* binding_ = nullptr;
		void* owner_ = nullptr;
		bool ownerIsContainer_ = false;
		AnchorLineId line_ = AnchorLineId::Left;
	};

	// fill / centerIn 的右值：只能从组件、容器、父哨兵构造。
	// 故意**没有**从 AnchorSource 的转换 → `fill = root.anchors.left` 编译失败。
	class AnchorNodeRef {
	public:
		AnchorNodeRef() = default;
		AnchorNodeRef(ParentAnchorSentinel) : parent_(true) {} // NOLINT(google-explicit-constructor)
		AnchorNodeRef(ui::WidgetFacade& node);                 // 定义在 api/widgets.hpp
		AnchorNodeRef(ui::Container& node);                    // 定义在 api/widgets.hpp

		[[nodiscard]] ui::WidgetFacade* Facade() const { return facade_; }
		[[nodiscard]] ui::Container* Container() const { return container_; }
		[[nodiscard]] bool IsParent() const { return parent_; }
		[[nodiscard]] bool Valid() const { return parent_ || facade_ != nullptr || container_ != nullptr; }

	private:
		ui::WidgetFacade* facade_ = nullptr;
		ui::Container* container_ = nullptr;
		bool parent_ = false;
	};

	// fill / centerIn 的属性槽：赋值时**按注册阶段展开**成多条绑定（一条绑定 = 一条边）。
	class AnchorNode {
	public:
		// fill：4 条边（left/right/top/bottom）；centerIn：2 条（hCenter/vCenter）。
		struct Slots {
			AnchorBinding* fillEdges[4] = { nullptr, nullptr, nullptr, nullptr };
			AnchorBinding* centerEdges[2] = { nullptr, nullptr };
		};

		AnchorNode() = default;
		AnchorNode(Slots slots, bool fill) : slots_(slots), fill_(fill) {}

		AnchorNode& operator=(AnchorUnsetTag) {
			for (AnchorBinding* binding : slots_.fillEdges) {
				if (binding != nullptr) {
					binding->Clear();
				}
			}
			for (AnchorBinding* binding : slots_.centerEdges) {
				if (binding != nullptr) {
					binding->Clear();
				}
			}
			bound_ = false;
			return *this;
		}

		// 展开只写绑定字段（不需要完整类型）→ 注册阶段一次完成，求解期不再展开。
		AnchorNode& operator=(const AnchorNodeRef& target) {
			if (!target.Valid()) {
				return *this;
			}
			if (fill_) {
				constexpr AnchorLineId kLines[4] = { AnchorLineId::Left, AnchorLineId::Right,
					AnchorLineId::Top, AnchorLineId::Bottom };
				for (int index = 0; index < 4; ++index) {
					Write(slots_.fillEdges[index], target, kLines[index]);
				}
			}
			else {
				constexpr AnchorLineId kLines[2] = { AnchorLineId::HorizontalCenter,
					AnchorLineId::VerticalCenter };
				for (int index = 0; index < 2; ++index) {
					Write(slots_.centerEdges[index], target, kLines[index]);
				}
			}
			bound_ = true;
			return *this;
		}

		[[nodiscard]] bool IsBound() const { return bound_; }
		[[nodiscard]] bool IsFill() const { return fill_; }

	private:
		static void Write(AnchorBinding* slot, const AnchorNodeRef& target, AnchorLineId line) {
			if (slot == nullptr) {
				return;
			}
			slot->bound = true;
			slot->parentTarget = target.IsParent();
			slot->facade = target.Facade();
			slot->container = target.Container();
			slot->targetLine = line;
			slot->offset = 0.0f;
		}

		Slots slots_{};
		bool fill_ = true;
		bool bound_ = false;
	};

	// 一个节点上的完整锚点状态（`WidgetFacade::anchors` 的成员）。
	// 用户直接写 `node.anchors.left = ...` / `node.anchors.fill = ...`（数据成员，不是函数）。
	class Set {
	private:
		// 绑定必须声明在 AnchorLine 之前（AnchorLine 持有指向它们的槽指针）。
		AnchorBinding leftBinding_{};
		AnchorBinding rightBinding_{};
		AnchorBinding topBinding_{};
		AnchorBinding bottomBinding_{};
		AnchorBinding hCenterBinding_{};
		AnchorBinding vCenterBinding_{};
		AnchorBinding baselineBinding_{};

	public:
		AnchorLine left{ &leftBinding_, AnchorLineId::Left };
		AnchorLine right{ &rightBinding_, AnchorLineId::Right };
		AnchorLine top{ &topBinding_, AnchorLineId::Top };
		AnchorLine bottom{ &bottomBinding_, AnchorLineId::Bottom };
		AnchorLine horizontalCenter{ &hCenterBinding_, AnchorLineId::HorizontalCenter };
		AnchorLine verticalCenter{ &vCenterBinding_, AnchorLineId::VerticalCenter };
		AnchorLine baseline{ &baselineBinding_, AnchorLineId::Baseline };
		// 契约里两种写法都出现：hCenter/horizontalCenter、vCenter/verticalCenter。
		AnchorLine& hCenter = horizontalCenter;
		AnchorLine& vCenter = verticalCenter;

		AnchorNode fill{};
		AnchorNode centerIn{};

		Set() {
			fill = AnchorNode{ AnchorNode::Slots{
				{ &leftBinding_, &rightBinding_, &topBinding_, &bottomBinding_ }, {} }, true };
			centerIn = AnchorNode{ AnchorNode::Slots{
				{}, { &hCenterBinding_, &vCenterBinding_ } }, false };
		}

		// 容器上的锚点集合（只作**目标**被读边，容器自身由父策略布局）。
		Set(void* owner, bool isContainer) : Set() { AttachOwner(owner, isContainer); }

		// 宿主（facade）构造时调用：把"本节点自己的边"写进每条锚线，供右值形态使用。
		void Attach(void* owner) { AttachOwner(owner, false); }

		void AttachOwner(void* owner, bool isContainer) {
			owner_ = owner;
			for (AnchorLine* line : Lines()) {
				line->AttachOwner(owner, isContainer);
			}
		}

		[[nodiscard]] const AnchorBinding& Left() const { return leftBinding_; }
		[[nodiscard]] const AnchorBinding& Right() const { return rightBinding_; }
		[[nodiscard]] const AnchorBinding& Top() const { return topBinding_; }
		[[nodiscard]] const AnchorBinding& Bottom() const { return bottomBinding_; }
		[[nodiscard]] const AnchorBinding& HCenter() const { return hCenterBinding_; }
		[[nodiscard]] const AnchorBinding& VCenter() const { return vCenterBinding_; }
		[[nodiscard]] const AnchorBinding& Baseline() const { return baselineBinding_; }

		[[nodiscard]] bool FillBound() const { return fill.IsBound(); }
		[[nodiscard]] bool CenterInBound() const { return centerIn.IsBound(); }
		[[nodiscard]] void* Owner() const { return owner_; }

		// 是否有任何绑定（= 需要从流式布局里剥离）。
		[[nodiscard]] bool Any() const {
			return leftBinding_.bound || rightBinding_.bound || topBinding_.bound
				|| bottomBinding_.bound || hCenterBinding_.bound || vCenterBinding_.bound
				|| baselineBinding_.bound;
		}

		void ClearAll() {
			fill = AnchorUnsetTag{};
			centerIn = AnchorUnsetTag{};
		}

		// 目标被销毁时由宿主调用：只清指向该节点的绑定（不碰其它边）。
		void ClearTarget(const void* node) {
			ClearTargetIn(leftBinding_, node);
			ClearTargetIn(rightBinding_, node);
			ClearTargetIn(topBinding_, node);
			ClearTargetIn(bottomBinding_, node);
			ClearTargetIn(hCenterBinding_, node);
			ClearTargetIn(vCenterBinding_, node);
			ClearTargetIn(baselineBinding_, node);
		}

	private:
		// 七条锚线（Attach 时统一写 owner）。
		[[nodiscard]] std::array<AnchorLine*, 7> Lines() {
			return { &left, &right, &top, &bottom, &horizontalCenter, &verticalCenter, &baseline };
		}

		static void ClearTargetIn(AnchorBinding& binding, const void* node) {
			if (!binding.bound) {
				return;
			}
			if (static_cast<const void*>(binding.facade) == node
				|| static_cast<const void*>(binding.container) == node) {
				binding.Clear();
			}
		}

		void* owner_ = nullptr;
	};

	// 父哨兵的锚线形态：`ui::anchors::parent.top + 10.0f`。
	// ADL：LineRef 是 ParentAnchorSentinel 的嵌套类型，operator 放在本命名空间即可被找到。
	inline AnchorSource operator+(ParentAnchorSentinel::LineRef ref, float delta) {
		return AnchorSource{ nullptr, nullptr, true, ref.line, delta };
	}

	inline AnchorSource operator-(ParentAnchorSentinel::LineRef ref, float delta) {
		return AnchorSource{ nullptr, nullptr, true, ref.line, -delta };
	}

	// 容器锚点集合的懒分配（定义在 api/app.hpp）：容器只作为**目标**被读边，
	// 不需要为每个容器常驻一个 Set。声明只需要前置声明 Set（引用返回不需要完整类型）。
	class Set;
	Set& EnsureContainerSet(Set*& slot, const void* owner);
	void ReleaseContainerSet(Set*& slot);

	// 父哨兵与解绑标记（契约原文写法：`ui::anchors::parent` / `ui::anchors::unset`）。
	inline constexpr ParentAnchorSentinel parent{};
	inline constexpr AnchorUnsetTag unset{};

} // namespace ui::anchors

#endif // FUSION_UI_CORE_ANCHORS_HPP
