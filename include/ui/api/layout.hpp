#pragma once

// 布局（5c）：Column / Row / ScrollView / Overlay 四种策略 + Container 树。
//
// 归属（docs/ARCHITECTURE_V2.md §13.1）：嵌套容器归 facade 树，host 只认一份
// 扁平的绘制列表与一个 LayoutBase。布局策略只决定"每个子项拿到哪块 rect"，
// 不碰绘制；绘制顺序 = 树的 DFS 展开（在 Add 时按树序进场景）。
//
// 度量（每个子项统一读这几个值，不区分"控件"还是"容器"）：
//   preferredWidth / preferredHeight  —— 期望尺寸；0 = 不指定
//   stretch                            —— >0 参与父容器剩余空间按权重分配
//   minWidth / maxWidth / minHeight / maxHeight —— 约束（0 = 该方向不限制）
//
// 线程契约（R27）：Add 与布局参数只能在 App::Run() 之前写；布局在渲染线程
// 帧首读这些值（与现有 PreferredHeight 相同，是第 4 步要换成无锁 cell 的技术债）。
//
// 包含写法保持 "ui/api/layout.hpp"（include/ 是搜索根）。

#include "ui/core/property.hpp"
#include "ui/theme/theme.hpp"

#include <d2d1.h>

#include <memory>
#include <utility>
#include <vector>

namespace fusion::ui {
	class UIComponent;
	class LayoutBase;
	namespace detail {
		class ScrollArea;
	}
}

namespace ui {

	class App;
	class Container;
	class WidgetFacade;

	namespace detail {
		struct WidgetContext;
	}

	struct Column {
		float gap = 12.0f;
		float padding = 20.0f;
	};

	struct Row {
		float gap = 12.0f;
		float padding = 0.0f;
	};

	// 竖向滚动容器：内容按 Column 规则堆叠，视口裁剪 + 滚轮滚动。
	struct ScrollView {
		float gap = 8.0f;
		float padding = 2.0f;
		// 分轴 padding：-1 = 沿用 padding。用于两栏卡片宽度/内缩相差半像素时
		// 只调水平边距、不破坏已经对齐的纵向节奏。
		float paddingX = -1.0f;
		float paddingY = -1.0f;
	};

	// 层内绝对定位：子项直接写 `child.bounds = ...`，z 序 = 子项加入顺序，
	// `BringToFront(child)` 把子项挪到末尾（= 最上层），`SendToBack` 挪到最前；
	// `HitTest(point)` 按层内 z 从上到下返回命中的控件（与宿主 Pick 同口径）。
	// z 契约（8d 写进文档）：卡片 0 / 容器表面 1 / 普通控件 2 / Overlay 子项 3+ /
	// 诊断浮层 1000 / Popup lane 2000；Overlay 只在**本层内**改序，不做跨层搬家。
	struct Overlay {};

	enum class ContainerKind { Column, Row, ScrollView, Overlay };

	// 一棵布局树。根容器由 App::Root(...) 返回；子容器用 Add(ui::Row{...}) 创建。
	class Container {
	public:
		Container() = default;
		Container(App* owner, ContainerKind kind, Column options);
		~Container();

		Container(const Container&) = delete;
		Container& operator=(const Container&) = delete;

		// ---- 添加子项 ----
		// 控件：T 必须是 WidgetFacade 的派生类。
		template <typename T>
		T& Add(typename T::Options options);

		// 子容器（返回它自己的 Container，继续 Add）。
		Container& Add(Column options);
		Container& Add(Row options);
		Container& Add(ScrollView options);
		Container& Add(Overlay options);

		// R53：把「刚由 App::Root(spec) 返回、children 为空」的 root 重挂成
		//   Column{ bandSpec, content(原 column_ spec) }
		// 返回 band / content 两个容器；用户 spec（padding/gap）原样落到 content，
		// band 不继承用户 padding。只允许紧跟 Root 且 children 为空——
		// 有子控件时 aver::verify 失败，**不静默搬 children**。
		struct WrapResult {
			Container& band;
			Container& content;
		};
		WrapResult WrapWith(Column bandSpec);

		// ---- 动态删除（R4：结构变更投递到帧边界合并）----
		// 语义（docs/LIFECYCLE.md）：
		//   · 调用即生效的**可见性/可命中性**：子项立刻 visible=false、脱离布局序列、
		//     动画 owner 立刻 DetachOwner；本帧内不再绘制、Pick 不再命中。
		//   · 真正的销毁/释放投递到帧边界（下一帧帧首、输入派发与 Arrange 之前）合并执行，
		//     顺序 R9：visible=false → detach layer visual → 释放组件（命中索引同帧重建）。
		//   · 返回 true = 本次真的移除了（重复 Remove / 不存在 → false，便于合并去重）。
		//   · 删除后 WidgetFacade 句柄在帧边界后失效（Component() == nullptr）；不要再读写它。
		//   · 线程契约：只能在 App 的帧回调线程（onFrame/输入回调）或 Run() 之前调用。
		bool Remove(WidgetFacade& child);
		bool Remove(fusion::ui::UIComponent& component);
		// 移除全部子项（递归；子容器本身也作为子项被移除）。根容器自身保留。
		void Clear();

		// ---- 只读信息 ----
		[[nodiscard]] ContainerKind Kind() const {
			return kind_;
		}

		// 当前子项数（已投递删除的项立刻从计数里消失）。
		[[nodiscard]] std::size_t ChildCount() const {
			return children_.size();
		}

		[[nodiscard]] App* Owner() const {
			return owner_;
		}

		[[nodiscard]] Container* Parent() const {
			return parent_;
		}

		// 兼容旧写法：根容器的 Column 参数。
		[[nodiscard]] Column LayoutOptions() const {
			return column_;
		}

		void SetLayoutOptions(Column options) {
			column_ = options;
		}

		// ---- 布局度量（父布局读，不区分控件/容器）----
		// 8b：availableWidth > 0 时，没有显式高度的子项按内容在该宽度下算高度
		// （TextBlock 排版行数 / TextInput 多行 / ImageFrame 比例）。
		[[nodiscard]] float PreferredHeight(float availableWidth = 0.0f) const;
		[[nodiscard]] float PreferredWidth() const;
		// 只返回**显式写过的** preferredWidth（0 = 没写）。布局用这个值决定
		// "要不要按自身宽度落位"；PreferredWidth() 可能算的是子项固有宽度，
		// 不能拿来当显式宽度（会把 ScrollView 夹成内容最宽子项的 4px）。
		[[nodiscard]] float ExplicitWidth() const {
			return preferredWidthValue_;
		}
		[[nodiscard]] float Stretch() const {
			return stretchValue_;
		}

		[[nodiscard]] float MinWidth() const {
			return minWidthValue_;
		}

		[[nodiscard]] float MaxWidth() const {
			return maxWidthValue_;
		}

		[[nodiscard]] float MinHeight() const {
			return minHeightValue_;
		}

		[[nodiscard]] float MaxHeight() const {
			return maxHeightValue_;
		}

		// 容器自身的布局参数（R29：属性，不是 SetXxx）。
		Property<float> preferredHeight = Property<float>(
			[this] { return preferredHeightValue_; },
			[this](float value) { preferredHeightValue_ = value > 0.0f ? value : 0.0f; RequestRedraw(); });
		Property<float> preferredWidth = Property<float>(
			[this] { return preferredWidthValue_; },
			[this](float value) { preferredWidthValue_ = value > 0.0f ? value : 0.0f; RequestRedraw(); });
		Property<float> stretch = Property<float>(
			[this] { return stretchValue_; },
			[this](float value) { stretchValue_ = value > 0.0f ? value : 0.0f; RequestRedraw(); });
		Property<float> minWidth = Property<float>(
			[this] { return minWidthValue_; },
			[this](float value) { minWidthValue_ = value > 0.0f ? value : 0.0f; RequestRedraw(); });
		Property<float> maxWidth = Property<float>(
			[this] { return maxWidthValue_; },
			[this](float value) { maxWidthValue_ = value > 0.0f ? value : 0.0f; RequestRedraw(); });
		Property<float> minHeight = Property<float>(
			[this] { return minHeightValue_; },
			[this](float value) { minHeightValue_ = value > 0.0f ? value : 0.0f; RequestRedraw(); });
		Property<float> maxHeight = Property<float>(
			[this] { return maxHeightValue_; },
			[this](float value) { maxHeightValue_ = value > 0.0f ? value : 0.0f; RequestRedraw(); });

		// ScrollView 的滚动偏移（R29 属性）。读 = 当前偏移；写 = 夹到
		// [0, maxScroll] 并请求下一帧重排。其它容器上写是 no-op。
		Property<float> scrollOffset;

		// R19.5 子树主题作用域：写一个 Theme 后本容器及其所有后代用该主题绘制，
		// 不写（nullopt）= 继承父容器/窗口全局主题。切换只影响本子树：
		//   sidebar.theme = ui::Theme::Dark();   // 暗色侧栏嵌在亮色窗口
		//   sidebar.theme = std::nullopt;        // 恢复继承
		Property<std::optional<Theme>> theme = Property<std::optional<Theme>>(
			[this] { return ownTheme_; },
			[this](const std::optional<Theme>& value) {
				ownTheme_ = value;
				themeScopeDirty_ = true;
				RequestRedraw();
			});

		// 父容器/窗口给本容器的继承主题（空 = 全局）。由 App/父容器维护。
		void SetInheritedTheme(std::optional<Theme> value);
		[[nodiscard]] std::optional<Theme> EffectiveTheme() const;
		// 把本容器生效主题下发到组件（Arrange 帧首消费 themeScopeDirty_）。
		void ApplyThemeScope();

		// 递归布局：给本容器分配 rect，返回内容高度（给卡片的滚动度量）。
		float Arrange(const D2D1_RECT_F& rect, float scrollOffset = 0.0f);

		// ScrollView 专用：在 App 构建场景时创建内部的 ScrollArea 组件。
		void CreateScrollComponent(const detail::WidgetContext& context);
		[[nodiscard]] fusion::ui::UIComponent* Component() const;
		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent();
		[[nodiscard]] float ScrollOffset() const;
		// 8b：ScrollView 的滚动范围（= max(0, 内容高 − 视口高)）。内容变高后
		// 下一帧布局就会更新；非 ScrollView 返回 0。自检用它证明 SizeHint 生效。
		[[nodiscard]] float MaxScrollY() const;
		[[nodiscard]] float ContentHeight() const;
		// ScrollView 的滚动偏移变了就返回 true（ShadowHost 帧首据此重排）。
		[[nodiscard]] bool SyncScrollState();

		// Overlay：把子项提到最上层（vector 末尾），下一次布局生效。
		void BringToFront(WidgetFacade& child);
		// Overlay：把子项压到最下层（vector 开头），下一次布局生效。
		void SendToBack(WidgetFacade& child);
		// Overlay：按层内 z 从上到下命中（考虑可见性与显式 bounds）。未命中返回 nullptr。
		[[nodiscard]] WidgetFacade* HitTest(D2D1_POINT_2F point);

	private:
		friend class App;

		struct Child {
			WidgetFacade* facade = nullptr;
			Container* container = nullptr;
		};

		void AddFacade(WidgetFacade* facade);
		void AddChildContainer(Container* child);
		void RequestRedraw() const;

		[[nodiscard]] bool ChildVisible(const Child& child) const;
		[[nodiscard]] float ChildMeasureWidth(const Child& child) const;
		[[nodiscard]] float ChildMeasureHeight(const Child& child, float availableWidth) const;
		// clipOwner：ScrollView 把自己传下去，让所有后代（含嵌套容器里的控件）
		// 的 parent 都指向它——host 现有的 componentClipOwners_ 据此裁剪。
		float ArrangeInternal(const D2D1_RECT_F& rect, float scrollOffset, fusion::ui::UIComponent* clipOwner);
		[[nodiscard]] float ColumnArrange(const D2D1_RECT_F& inner, float scrollOffset, fusion::ui::UIComponent* clipOwner);
		[[nodiscard]] float RowArrange(const D2D1_RECT_F& inner, fusion::ui::UIComponent* clipOwner);
		[[nodiscard]] float ScrollArrange(const D2D1_RECT_F& rect);
		[[nodiscard]] float OverlayArrange(const D2D1_RECT_F& rect, fusion::ui::UIComponent* clipOwner);

		App* owner_ = nullptr;
		Container* parent_ = nullptr;
		ContainerKind kind_ = ContainerKind::Column;
		Column column_{};
		Row row_{};
		ScrollView scroll_{};
		std::vector<Child> children_;
		std::unique_ptr<fusion::ui::detail::ScrollArea> scrollArea_;
		// ReleaseComponent() 之后 unique_ptr 交出去，但布局仍需读滚动状态/设 bounds，
		// 所以保留一个裸指针（组件由 host 持有，host 析构前 Container 不会再用它）。
		fusion::ui::detail::ScrollArea* scrollRaw_ = nullptr;
		float lastScrollOffset_ = -1.0f;
		// R19.5：本容器自己的主题覆盖 + 从父级继承的主题。
		std::optional<Theme> ownTheme_{};
		std::optional<Theme> inheritedTheme_{};
		bool themeScopeDirty_ = true;

	public:
		// 构造函数按 kind 取各自的选项：Column 参数是唯一带默认的公开入口，
		// 其余三种由 App 在创建子容器时填。
		void SetRowOptions(Row options) {
			row_ = options;
		}

		void SetScrollOptions(ScrollView options) {
			scroll_ = options;
		}

	private:
		float preferredHeightValue_ = 0.0f;
		float preferredWidthValue_ = 0.0f;
		float stretchValue_ = 0.0f;
		float minWidthValue_ = 0.0f;
		float maxWidthValue_ = 0.0f;
		float minHeightValue_ = 0.0f;
		float maxHeightValue_ = 0.0f;
	};

} // namespace ui