#ifndef FUSION_UI_API_LAYOUT_HPP
#define FUSION_UI_API_LAYOUT_HPP

// 布局（5c）：Column / Row / ScrollView / Overlay 四种策略 + Container 树。
//
// 归属（docs/ARCHITECTURE_V2.md §13.1）：嵌套容器归 facade 树，host 只认一份
// 扁平的绘制列表与一个 LayoutBase。布局策略只决定"每个子项拿到哪块 rect"，
// 不碰绘制；绘制顺序 = 树的 DFS 展开（在 Add 时按树序进场景）。
//
// 度量（每个子项统一读这几个值，不区分"控件"还是"容器"）：
//   preferredWidth / preferredHeight  —— 期望尺寸；0 = 不指定
//   stretch（= spec.grow）             —— >0 参与父容器剩余空间按比例瓜分
//   minWidth / maxWidth / minHeight / maxHeight —— 约束（0 = 该方向不限制）
//
// 主轴分配 = 标准 Flexbox（docs/LAYOUT_FLEX.md）：固定项保持自然尺寸、拉伸项按
// grow 比例瓜分剩余；Row 里的容器节点不写 grow 时自动吃横向剩余（纵向高度由内容
// 决定，要占剩余高度必须显式写 `.grow`），叶子（Button/Text/Input）保持内容宽。
//
// 线程契约（R27）：Add 与布局参数只能在 App::Run() 之前写；布局在渲染线程
// 帧首读这些值（与现有 PreferredHeight 相同，是第 4 步要换成无锁 cell 的技术债）。
//
// 包含写法保持 "ui/api/layout.hpp"（include/ 是搜索根）。

#include "fusion/ui/core/align.hpp"
#include "fusion/ui/core/anchors.hpp"
#include "fusion/ui/core/grid_track.hpp"
#include "fusion/ui/core/ui_component.hpp"
#include "fusion/ui/components/data/scroll_lane.hpp"
#include "fusion/ui/theme/theme.hpp"

#include <d2d1.h>


// ==== 以下来自原 ui/core/layout.hpp（R58：布局只保留这一个文件） ====

namespace ui::detail {
	class LayerHost;
}

namespace fusion::ui {

	class UIComponent;

	// 能进 FacadeComponent 骨架的组件：派生自 UIComponent 且有 Options/Slots/Events 三件套。
	// 放在这里是为给 FacadeComponent 的前置声明用（约束必须与定义一致）。
	template <class T>
	concept ComponentLike =
		std::derived_from<T, UIComponent>
		&& requires {
			typename T::Options;
			typename T::Slots;
			typename T::Events;
		};

	template <ComponentLike T> class FacadeComponent;

	// 帧首布局入口（终稿 §四 4.2）：UiHost 只认识"一棵内容根"这个机制，
	// 不认识具体布局。场景把 ui::Container 树（或任意实现）交给宿主：
	//   · ArrangeViewport(viewport) —— 排整棵树，返回内容高度；
	//   · SyncScrollState()        —— 滚动条/滚轮改了自己的偏移、需要下一帧重排。

	class LayoutBase {
	public:
		virtual ~LayoutBase() = default;
		virtual float Arrange(std::span<UIComponent*> items, const D2D1_RECT_F& bounds, float dpiScale, float scrollOffset = 0.0f) = 0;
	};

	class VerticalStackLayout final : public LayoutBase {
	public:
		VerticalStackLayout(float padding, float gap) : padding_(padding), gap_(gap) {}

		float Arrange(std::span<UIComponent*> items, const D2D1_RECT_F& bounds, float, float scrollOffset = 0.0f) override {
			float y = bounds.top + padding_ - scrollOffset;
			float contentHeight = padding_;
			bool hasVisibleItems = false;
			for (auto* item : items) {
				if (!item || !item->Visible()) {
					continue;
				}
				if (hasVisibleItems) {
					contentHeight += gap_;
				}
				const float availableWidth = (std::max)(1.0f, (bounds.right - bounds.left) - padding_ * 2.0f);
				const float intrinsicWidth = (std::max)(1.0f, item->Bounds().right - item->Bounds().left);
				const float height = (std::max)(1.0f, item->Bounds().bottom - item->Bounds().top);
				float arrangedWidth = availableWidth;
				float x = bounds.left + padding_;
				switch (item->HorizontalLayoutAlign()) {
				case LayoutHorizontalAlign::Left:
					arrangedWidth = (std::min)(intrinsicWidth, availableWidth);
					x = bounds.left + padding_;
					break;
				case LayoutHorizontalAlign::Center:
					arrangedWidth = (std::min)(intrinsicWidth, availableWidth);
					x = bounds.left + padding_ + (availableWidth - arrangedWidth) * 0.5f;
					break;
				case LayoutHorizontalAlign::Right:
					arrangedWidth = (std::min)(intrinsicWidth, availableWidth);
					x = bounds.right - padding_ - arrangedWidth;
					break;
				case LayoutHorizontalAlign::Stretch:
				default:
					arrangedWidth = availableWidth;
					x = bounds.left + padding_;
					break;
				}
				const D2D1_RECT_F arrangedBounds = D2D1::RectF(x, y, x + arrangedWidth, y + height);
				const auto& currentBounds = item->Bounds();
				if (std::fabs(currentBounds.left - arrangedBounds.left) > 0.01f
					|| std::fabs(currentBounds.top - arrangedBounds.top) > 0.01f
					|| std::fabs(currentBounds.right - arrangedBounds.right) > 0.01f
					|| std::fabs(currentBounds.bottom - arrangedBounds.bottom) > 0.01f) {
					item->SetLayoutManagedBounds(arrangedBounds);
				}
				y += height + gap_;
				contentHeight += height;
				hasVisibleItems = true;
			}
			return contentHeight + padding_;
		}

	private:
		float padding_ = 0.0f;
		float gap_ = 0.0f;
	};

	class HorizontalStackLayout final : public LayoutBase {
	public:
		HorizontalStackLayout(float padding, float gap) : padding_(padding), gap_(gap) {}

		float Arrange(std::span<UIComponent*> items, const D2D1_RECT_F& bounds, float, float scrollOffset = 0.0f) override {
			float x = bounds.left + padding_ - scrollOffset;
			float contentWidth = padding_;
			bool hasVisibleItems = false;
			for (auto* item : items) {
				if (!item || !item->Visible()) {
					continue;
				}
				if (hasVisibleItems) {
					contentWidth += gap_;
				}
				const float availableHeight = (std::max)(1.0f, (bounds.bottom - bounds.top) - padding_ * 2.0f);
				const float width = (std::max)(1.0f, item->Bounds().right - item->Bounds().left);
				const float intrinsicHeight = (std::max)(1.0f, item->Bounds().bottom - item->Bounds().top);
				float arrangedHeight = availableHeight;
				float y = bounds.top + padding_;
				switch (item->VerticalLayoutAlign()) {
				case LayoutVerticalAlign::Top:
					arrangedHeight = (std::min)(intrinsicHeight, availableHeight);
					y = bounds.top + padding_;
					break;
				case LayoutVerticalAlign::Center:
					arrangedHeight = (std::min)(intrinsicHeight, availableHeight);
					y = bounds.top + padding_ + (availableHeight - arrangedHeight) * 0.5f;
					break;
				case LayoutVerticalAlign::Bottom:
					arrangedHeight = (std::min)(intrinsicHeight, availableHeight);
					y = bounds.bottom - padding_ - arrangedHeight;
					break;
				case LayoutVerticalAlign::Stretch:
				default:
					arrangedHeight = availableHeight;
					y = bounds.top + padding_;
					break;
				}
				const D2D1_RECT_F arrangedBounds = D2D1::RectF(x, y, x + width, y + arrangedHeight);
				item->SetLayoutManagedBounds(arrangedBounds);
				x += width + gap_;
				contentWidth += width;
				hasVisibleItems = true;
			}
			return contentWidth + padding_;
		}

	private:
		float padding_ = 0.0f;
		float gap_ = 0.0f;
	};

	class AlignmentLayout final : public LayoutBase {
	public:
		AlignmentLayout(float padding, LayoutHorizontalAlign horizontalAlign, LayoutVerticalAlign verticalAlign)
			: padding_(padding), horizontalAlign_(horizontalAlign), verticalAlign_(verticalAlign) {}

		float Arrange(std::span<UIComponent*> items, const D2D1_RECT_F& bounds, float, float scrollOffset = 0.0f) override {
			float maxBottom = bounds.top + padding_;
			for (auto* item : items) {
				if (!item || !item->Visible()) {
					continue;
				}
				const float availableWidth = (std::max)(1.0f, (bounds.right - bounds.left) - padding_ * 2.0f);
				const float availableHeight = (std::max)(1.0f, (bounds.bottom - bounds.top) - padding_ * 2.0f);
				const float width = (std::min)((std::max)(1.0f, item->Bounds().right - item->Bounds().left), availableWidth);
				const float height = (std::min)((std::max)(1.0f, item->Bounds().bottom - item->Bounds().top), availableHeight);

				const auto resolveX = [&](LayoutHorizontalAlign align) {
					switch (align) {
					case LayoutHorizontalAlign::Left:
						return bounds.left + padding_;
					case LayoutHorizontalAlign::Center:
						return bounds.left + padding_ + (availableWidth - width) * 0.5f;
					case LayoutHorizontalAlign::Right:
						return bounds.right - padding_ - width;
					case LayoutHorizontalAlign::Stretch:
					default:
						return bounds.left + padding_;
					}
				};

				const auto resolveY = [&](LayoutVerticalAlign align) {
					switch (align) {
					case LayoutVerticalAlign::Top:
						return bounds.top + padding_ - scrollOffset;
					case LayoutVerticalAlign::Center:
						return bounds.top + padding_ + (availableHeight - height) * 0.5f - scrollOffset;
					case LayoutVerticalAlign::Bottom:
						return bounds.bottom - padding_ - height - scrollOffset;
					case LayoutVerticalAlign::Stretch:
					default:
						return bounds.top + padding_ - scrollOffset;
					}
				};

				const LayoutHorizontalAlign resolvedHorizontal = item->HorizontalLayoutAlign() == LayoutHorizontalAlign::Stretch ? horizontalAlign_ : item->HorizontalLayoutAlign();
				const LayoutVerticalAlign resolvedVertical = item->VerticalLayoutAlign() == LayoutVerticalAlign::Stretch ? verticalAlign_ : item->VerticalLayoutAlign();
				const float x = resolveX(resolvedHorizontal);
				const float y = resolveY(resolvedVertical);
				item->SetLayoutManagedBounds(D2D1::RectF(x, y, x + width, y + height));
				maxBottom = (std::max)(maxBottom, y + height);
			}
			return (maxBottom - bounds.top) + padding_;
		}

	private:
		float padding_ = 0.0f;
		LayoutHorizontalAlign horizontalAlign_ = LayoutHorizontalAlign::Left;
		LayoutVerticalAlign verticalAlign_ = LayoutVerticalAlign::Top;
	};


} // namespace fusion::ui

namespace fusion::ui {
	class UIComponent;
	class LayoutBase;
	namespace detail {
		class ScrollSurface;
		class ScrollBar;
	}
}

namespace ui {

	class App;
	class Container;
	class WidgetFacade;

	namespace detail {
		struct WidgetContext;
	}

	// 滚动是**能力**，不是类型（终稿 §二·法则 3）。
	//   Visible：不裁剪（CSS: visible）
	//   Hidden ：裁剪、不滚动（CSS: hidden）
	//   Scroll ：裁剪 + 溢出时预留条（R38 的淡入淡出由唯一 ScrollBar 负责）
	//   Auto   ：裁剪 + 溢出才预留条
	enum class Overflow {
		Visible,
		Hidden,
		Scroll,
		Auto,
	};

	inline bool OverflowClips(Overflow value) {
		return value != Overflow::Visible;
	}

	inline bool OverflowScrolls(Overflow value) {
		return value == Overflow::Scroll || value == Overflow::Auto;
	}

	struct Column {
		float gap = 12.0f;
		float padding = 20.0f;
		// 终稿 §二·法则 3：任何容器都可以声明溢出策略。
		Overflow overflowX = Overflow::Visible;
		Overflow overflowY = Overflow::Visible;
		// 主轴权重：>0 = 参与父容器剩余空间按比例瓜分（= 旧写法 `<容器>.stretch`）。
		float grow = 0.0f;
		// ---- 柔性约束（契约 §2.5）：min/max 裁剪 + ideal 首选值 ----
		float minWidth = 0.0f;
		float maxWidth = 0.0f;
		float minHeight = 0.0f;
		float maxHeight = 0.0f;
		Size idealWidth{};
		Size idealHeight{};
	};

	struct Row {
		float gap = 12.0f;
		float padding = 0.0f;
		Overflow overflowX = Overflow::Visible;
		Overflow overflowY = Overflow::Visible;
		// 主轴权重（横向）：>0 = 按比例瓜分剩余宽度。
		float grow = 0.0f;
		float minWidth = 0.0f;
		float maxWidth = 0.0f;
		float minHeight = 0.0f;
		float maxHeight = 0.0f;
		Size idealWidth{};
		Size idealHeight{};
	};

	// 竖向滚动容器：内容按 Column 规则堆叠，视口裁剪 + 滚轮滚动。
	struct ScrollView {
		float gap = 8.0f;
		float padding = 2.0f;
		// 分轴 padding：-1 = 沿用 padding。用于两栏卡片宽度/内缩相差半像素时
		// 只调水平边距、不破坏已经对齐的纵向节奏。
		float paddingX = -1.0f;
		float paddingY = -1.0f;
		Overflow overflowX = Overflow::Visible;
		Overflow overflowY = Overflow::Auto;
		// 主轴权重（纵向）：>0 = 按比例瓜分剩余高度。
		float grow = 0.0f;
		float minWidth = 0.0f;
		float maxWidth = 0.0f;
		float minHeight = 0.0f;
		float maxHeight = 0.0f;
		Size idealWidth{};
		Size idealHeight{};
	};

	// 层内绝对定位：子项直接写 `child.bounds = ...`，z 序 = 子项加入顺序，
	// `BringToFront(child)` 把子项挪到末尾（= 最上层），`SendToBack` 挪到最前；
	// `HitTest(point)` 按层内 z 从上到下返回命中的控件（与宿主 Pick 同口径）。
	// z 契约（8d 写进文档）：卡片 0 / 容器表面 1 / 普通控件 2 / Overlay 子项 3+ /
	// 诊断浮层 1000 / Popup lane 2000；Overlay 只在**本层内**改序，不做跨层搬家。
	struct Overlay {};

	// 一维流式折行（契约 §2.3 / §3.2）：标签云、工具栏、自适应按钮组。
	// Measure 用假想宽度 W 估算行数/高度；Arrange 按实际宽度**重算并覆盖**。
	struct Flow {
		float gapX = 8.0f;
		float gapY = 8.0f;
		float padding = 0.0f;
		// 行内交叉轴对齐（Start/Center/End/Stretch，= Align::Left/Center/Right/Stretch）。
		Align crossAlign = Align::Stretch;
		// 未排满行的主轴对齐（Start/Center/End）。
		Align mainAlign = Align::Start;
		Overflow overflowX = Overflow::Visible;
		Overflow overflowY = Overflow::Visible;
		// 主轴权重（参与父容器剩余高度分配）。
		float grow = 0.0f;
		float minWidth = 0.0f;
		float maxWidth = 0.0f;
		float minHeight = 0.0f;
		float maxHeight = 0.0f;
		Size idealWidth{};
		Size idealHeight{};
	};

	// 二维网格（契约 §2.4 / §3.3）。轨道列表长度决定网格维度。
	struct Grid {
		std::vector<GridTrack> columns{ GridTrack::Fr(1.0f) };
		std::vector<GridTrack> rows{ GridTrack::Auto() };
		float gapX = 8.0f;
		float gapY = 8.0f;
		float padding = 0.0f;
		Overflow overflowX = Overflow::Visible;
		Overflow overflowY = Overflow::Visible;
		float grow = 0.0f;
		float minWidth = 0.0f;
		float maxWidth = 0.0f;
		float minHeight = 0.0f;
		float maxHeight = 0.0f;
		Size idealWidth{};
		Size idealHeight{};
	};

	enum class ContainerKind { Column, Row, ScrollView, Overlay, Flow, Grid, Free };

	// 布局规格是 `Add<T>` 的模板实参（`page.Add<ui::Row>({ .gap = 0 })`）。
	// 禁止 `Add(ui::Column{...})` 这种非模板写法：容器创建只有一条路径。
	// `Free` 不在此列：它只由 ComponentFacade 的 Add 内部创建（契约 §2.1 自由定位容器）。
	template <typename T>
	concept ContainerSpec = std::same_as<T, Column> || std::same_as<T, Row>
		|| std::same_as<T, ScrollView> || std::same_as<T, Overlay>
		|| std::same_as<T, Flow> || std::same_as<T, Grid>;

	namespace detail {

		// 标准 Flexbox 主轴分配（TODO#15）：扣固定 → 按比例瓜分剩余 → 递归向下传递。
		//
		//   ① 分两阵营：grow == 0 的固定项保持自然（测量）尺寸；grow > 0 的拉伸项
		//      不参与自然尺寸，只瓜分剩余；
		//   ② fixedSpace = Σ固定项自然尺寸 + (n−1)×gap（innerExtent 已扣过 padding）；
		//   ③ remaining = innerExtent − fixedSpace；
		//   ④ 拉伸项 extent = remaining × grow/Σgrow —— **直接等于 share，不再叠加
		//      初始测量宽**（旧实现 `width + share` 把 grow 当成"在极小测量宽上叠剩余"，
		//      嵌套时中间容器吃不到剩余就塌成细线）；
		//   ⑤ 弹性推断（只对**横向**）：容器节点（Row/Column/ScrollView）在 Row 里既没
		//      写 grow、也没写显式宽度时，自动按 (1 − Σ显式grow)/可推断节点数 补一个
		//      grow（Σ显式grow == 0 时补 1.0），于是 "Spacer(0.25) + Column(推断) +
		//      Spacer(0.25)" 正好分成 25/50/25，纯容器并列时等分；叶子不参与推断。
		//      纵向**不推断**：列的主轴尺寸就是内容高度，容器要吃剩余高度必须显式写
		//      `.grow`（否则一行标签会被拉成整屏，见 ColumnLayout::Arrange 注释）；
		//   ⑥ Σgrow 不做 1.0 上限要求：公式本身就按 Σgrow 归一化（1.0/2.0 = 0.5），
		//      Σ显式grow > 1 时（剩余空间被写超）Debug 下给一次告警，不改变结果。
		struct FlexItem {
			float grow = 0.0f;        // 入参 = 显式 grow；出参 = 生效 grow（含推断）
			float natural = 0.0f;     // 固定项的自然（测量）尺寸；拉伸项忽略
			float minExtent = 0.0f;   // 主轴最小尺寸（0 = 不限制）
			float maxExtent = 0.0f;   // 主轴最大尺寸（0 = 不限制）
			bool inferGrow = false;   // 弹性推断候选（容器节点且没有显式尺寸/grow）
			float extent = 0.0f;      // 出参：最终主轴尺寸
		};

		// 受控诊断（R2）：设了 FUSION_LAYOUT_TRACE=<path> 才输出，一次进程只写一遍。
		inline std::ostream* LayoutTraceStream() {
			static std::ofstream stream = [] {
				std::ofstream file;
				if (const char* path = std::getenv("FUSION_LAYOUT_TRACE")) {
					file.open(path, std::ios::binary | std::ios::trunc);
				}
				return file;
			}();
			return stream.is_open() ? &stream : nullptr;
		}

		inline void WarnGrowNormalized(float explicitGrow, float innerExtent) {
			if (explicitGrow <= 1.0f) {
				return;
			}
			static std::atomic<bool> warned{ false };
			if (warned.exchange(true, std::memory_order_acq_rel)) {
				return;
			}
			if (std::ostream* stream = LayoutTraceStream()) {
				utils::console(*stream,
					"[layout] grow 总和 > 1（Σ={:.3f}, inner={:.1f}）：按 Σgrow 归一化分配\n",
					explicitGrow, innerExtent);
			}
		}

		inline void DistributeFlexMainAxis(std::span<FlexItem> items, float innerExtent, float gap) {
			const float gapTotal = items.size() > 1
				? gap * static_cast<float>(items.size() - 1)
				: 0.0f;
			float explicitGrow = 0.0f;
			std::size_t inferCount = 0;
			for (const FlexItem& item : items) {
				if (item.grow > 0.0f) {
					explicitGrow += item.grow;
				}
				else if (item.inferGrow) {
					++inferCount;
				}
			}
			WarnGrowNormalized(explicitGrow, innerExtent);
			float inferred = 0.0f;
			if (inferCount > 0) {
				// 显式权重已占掉 1.0 的一部分时，容器只吃剩下的那一份，保证
				// "Spacer(0.25) + 推断容器 + Spacer(0.25)" = 25/50/25。
				inferred = explicitGrow > 0.0f
					? (std::max)(0.0f, (1.0f - explicitGrow) / static_cast<float>(inferCount))
					: 1.0f;
			}
			// 契约 §3.1：柔性约束的裁剪必须对**固定项**也生效（min/max 不依赖 grow）。
			const auto clampExtent = [](const FlexItem& item, float extent) {
				float value = extent;
				if (item.minExtent > 0.0f) {
					value = (std::max)(value, item.minExtent);
				}
				if (item.maxExtent > 0.0f) {
					value = (std::min)(value, item.maxExtent);
				}
				return (std::max)(value, 0.0f);
			};
			float growTotal = 0.0f;
			float fixedSpace = gapTotal;
			for (FlexItem& item : items) {
				if (item.grow <= 0.0f && item.inferGrow) {
					item.grow = inferred;
				}
				if (item.grow > 0.0f) {
					growTotal += item.grow;
				}
				else {
					item.extent = clampExtent(item, item.natural);
					fixedSpace += item.extent;
				}
			}
			const float remaining = innerExtent - fixedSpace;

			// 第一轮：按权重分剩余，再裁剪到 [min, max]；被裁剪项的差额进 delta。
			std::vector<float> initial(items.size(), 0.0f);
			std::vector<bool> growable(items.size(), false);
			std::vector<bool> frozen(items.size(), false);
			for (std::size_t i = 0; i < items.size(); ++i) {
				FlexItem& item = items[i];
				if (item.grow <= 0.0f) {
					continue;
				}
				growable[i] = true;
				initial[i] = (growTotal > 0.0f && remaining > 0.0f)
					? remaining * item.grow / growTotal
					: 0.0f;
				const float clamped = clampExtent(item, initial[i]);
				if (std::fabs(clamped - initial[i]) > 0.01f) {
					frozen[i] = true;
				}
				item.extent = clamped;
			}
			// 第二轮：差额回流给**未被裁剪**的 grow 项；再裁剪后不再回流（契约 §2.5.3）。
			float delta = 0.0f;
			for (std::size_t i = 0; i < items.size(); ++i) {
				if (growable[i]) {
					delta += initial[i] - items[i].extent;
				}
			}
			if (std::fabs(delta) > 0.01f) {
				float openWeight = 0.0f;
				for (std::size_t i = 0; i < items.size(); ++i) {
					if (growable[i] && !frozen[i]) {
						openWeight += items[i].grow;
					}
				}
				if (openWeight > 0.0f) {
					for (std::size_t i = 0; i < items.size(); ++i) {
						if (!growable[i] || frozen[i]) {
							continue;
						}
						const float candidate = items[i].extent + delta * items[i].grow / openWeight;
						items[i].extent = clampExtent(items[i], candidate);
					}
				}
			}
			// 边界防呆：remaining <= 0（固定项已写满/写超）时拉伸项保持最小可辨尺寸，
			// 布局允许溢出，不把控件压成 0 宽 0 高。
			for (std::size_t i = 0; i < items.size(); ++i) {
				if (growable[i] && items[i].extent < 1.0f && items[i].minExtent <= 0.0f) {
					items[i].extent = 1.0f;
				}
			}
		}

	} // namespace detail

	// 布局期写入、绘制期读取的内联裁剪链（终稿 §四 4.1）。
	struct ClipChain {
		std::array<fusion::ui::ClipViewport, 4> viewports{};
		std::uint8_t depth = 0;

		void Push(const fusion::ui::ClipViewport& viewport) {
			if (depth < viewports.size()) {
				viewports[depth++] = viewport;
			}
		}

		[[nodiscard]] bool Empty() const {
			return depth == 0;
		}
	};

	// 布局策略（终稿 §四 4.3）：Container 单一实现 + 可替换策略。
	// 语义与迁移前的 ColumnArrange/RowArrange/ScrollArrange/OverlayArrange 逐字一致。
	class LayoutPolicy {
	public:
		virtual ~LayoutPolicy() = default;
		// contentRect 已是内容区（裁剪内缩 + 预留条，不含 padding）；
		// scrollX/scrollY 是本容器本帧的滚动偏移。返回内容高度（含 padding）。
		virtual float Arrange(Container& owner, const D2D1_RECT_F& contentRect,
			float scrollX, float scrollY) = 0;
	};

	class ColumnLayout final : public LayoutPolicy {
	public:
		float Arrange(Container& owner, const D2D1_RECT_F& contentRect,
			float scrollX, float scrollY) override;
	};

	class RowLayout final : public LayoutPolicy {
	public:
		float Arrange(Container& owner, const D2D1_RECT_F& contentRect,
			float scrollX, float scrollY) override;
	};

	class ScrollLayout final : public LayoutPolicy {
	public:
		float Arrange(Container& owner, const D2D1_RECT_F& contentRect,
			float scrollX, float scrollY) override;
	};

	class OverlayLayout final : public LayoutPolicy {
	public:
		float Arrange(Container& owner, const D2D1_RECT_F& contentRect,
			float scrollX, float scrollY) override;
	};

	// 一维折行（契约 §3.2）。
	class FlowLayout final : public LayoutPolicy {
	public:
		float Arrange(Container& owner, const D2D1_RECT_F& contentRect,
			float scrollX, float scrollY) override;
	};

	// 二维网格（契约 §3.3）：两阶段测量（内容轨道 → Fr 分配），Arrange 按实际尺寸重算。
	class GridLayout final : public LayoutPolicy {
	public:
		float Arrange(Container& owner, const D2D1_RECT_F& contentRect,
			float scrollX, float scrollY) override;
	};

	// 自由定位（契约 §2.1：Panel / Button / TextInput 的内嵌容器）：
	// 子节点靠 anchors 摆；既没 anchors 也没显式 bounds 的子节点按流式堆叠 + Debug warning。
	class FreeLayout final : public LayoutPolicy {
	public:
		float Arrange(Container& owner, const D2D1_RECT_F& contentRect,
			float scrollX, float scrollY) override;
	};

	// 内容内缩（与 ScrollArea 的 2 DIP 布局/命中契约同口径）。
	inline constexpr float kContentInset = 2.0f;

	// 按 ContainerKind 选默认策略（定义在 app.hpp）。
	std::unique_ptr<LayoutPolicy> MakeLayoutPolicy(ContainerKind kind);

	// 一棵布局树。根容器由 App::Root(...) 返回；子容器用 Add<ui::Row>({...}) 创建。
	class Container : public fusion::ui::ContentRoot {
	public:
		Container() : anchors(ui::anchors::EnsureContainerSet(anchorSet_, this)) {}
		Container(App* owner, ContainerKind kind, Column options);
		~Container();

		Container(const Container&) = delete;
		Container& operator=(const Container&) = delete;

		// ---- 添加子项 ----
		// 控件：T 必须是 WidgetFacade 的派生类（阶段 4 前仍有一批走这条路）。
		template <typename T>
		T& Add(typename T::Options options = {});

		// R62 / 阶段 2：**新组件**（有 Options/Slots/Events 三件套）走 FacadeComponent 骨架。
		// 返回外壳引用：外壳继承 Options/Slots/Events，所以 `tb.text` 就是 Options::text。
		// 与上面那条是重载关系（这条约束更紧，组件优先命中）。
		template <typename T>
			requires (std::derived_from<T, fusion::ui::UIComponent>
				&& requires { typename T::Options; typename T::Slots; typename T::Events; })
		fusion::ui::FacadeComponent<T>& Add(typename T::Options options = {});

		// 子容器（返回它自己的 Container，继续 Add）：
		//   auto& row = page.Add<ui::Row>({ .gap = 0, .padding = 0 });
		// 四种布局规格（Column / Row / ScrollView / Overlay）只能走模板写法，
		// `Add(ui::Column{...})` 这条老重载已删除（一个容器一条创建路径）。
		template <ContainerSpec T>
		Container& Add(T spec = {});

		// 收养一个**现成组件**参与布局（建造场景时的低层原语）：
		//   · 所有权仍在调用方/宿主（本容器只记裸指针，不 delete）；
		//   · height > 0 时按它布局，否则按组件当前 bounds 的高度；
		//   · 场景构建期使用（App::Run 之前 / 首帧回调里摆场景）。
		Container& AddRaw(fusion::ui::UIComponent* component, float height = 0.0f);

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

		// ---- 能力分层 / 内嵌容器（docs/LAYOUT_V7.md §2）----
		// 本容器是某个 ComponentFacade 的内嵌容器时记录宿主，供 `anchors::parent` 解析。
		void SetOwnerFacade(WidgetFacade* facade) {
			ownerFacade_ = facade;
		}

		[[nodiscard]] WidgetFacade* OwnerFacade() const {
			return ownerFacade_;
		}

	private:
		// 必须在 `anchors` 之前声明：引用成员的初始化式依赖它。
		ui::anchors::Set* anchorSet_ = nullptr;

	public:
		// 锚点（契约 §2.6）：容器可以作为**锚定目标**被读边
		// （`btn.anchors.left = root.anchors.left + 10`，root 是根容器）。
		// 容器自身不参与 SplitAnchoredChildren —— 它由父策略布局。
		// 实现：懒分配的 Set + 引用成员。引用/指针的**声明**不要求完整类型，
		// 于是导入本模块的使用方不必在类体内实例化 anchors::Set（MSVC C2079）。
		ui::anchors::Set& anchors;

		// 父布局把 bounds 写进宿主 facade 之后递归进来（ComponentFacade::ArrangeInner）。
		void ArrangeInto(const D2D1_RECT_F& rect) {
			ArrangeInternal(rect);
		}

		// Flow / Grid 的规格（App 创建容器时写入；运行期改需显式请求重排）。
		void SetFlowOptions(Flow options) {
			flow_ = options;
		}

		void SetGridOptions(Grid options) {
			grid_ = options;
		}

		[[nodiscard]] Flow FlowOptions() const {
			return flow_;
		}

		[[nodiscard]] Grid GridOptions() const {
			return grid_;
		}

		// Grid 占位（与 WidgetFacade 同语义：1-based、左闭右开；不写 = 自动排布）。
		ui::GridSpan gridColumn{};
		ui::GridSpan gridRow{};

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
		// 只返回**显式写过的** preferredHeight（0 = 没写）。弹性推断用：写了显式
		// 高度的容器是"定高"，不该再自动吃剩余。
		[[nodiscard]] float ExplicitHeight() const {
			return preferredHeightValue_;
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

		// 理想尺寸（契约 §2.5）：Unset = 按 Measure；写数字 = grow==0 项的首选尺寸。
		[[nodiscard]] Size IdealWidth() const {
			return idealWidthValue_;
		}

		[[nodiscard]] Size IdealHeight() const {
			return idealHeightValue_;
		}

		// 容器自身的布局参数（R29：属性，不是 SetXxx）。
		Property<float&> preferredHeight = Property<float&>(
			[this] { return preferredHeightValue_; },
			[this](float value) { preferredHeightValue_ = value > 0.0f ? value : 0.0f; RequestRedraw(); });
		Property<float&> preferredWidth = Property<float&>(
			[this] { return preferredWidthValue_; },
			[this](float value) { preferredWidthValue_ = value > 0.0f ? value : 0.0f; RequestRedraw(); });
		Property<float&> stretch = Property<float&>(
			[this] { return stretchValue_; },
			[this](float value) { stretchValue_ = value > 0.0f ? value : 0.0f; RequestRedraw(); });
		Property<float&> minWidth = Property<float&>(
			[this] { return minWidthValue_; },
			[this](float value) { minWidthValue_ = value > 0.0f ? value : 0.0f; RequestRedraw(); });
		Property<float&> maxWidth = Property<float&>(
			[this] { return maxWidthValue_; },
			[this](float value) { maxWidthValue_ = value > 0.0f ? value : 0.0f; RequestRedraw(); });
		Property<float&> minHeight = Property<float&>(
			[this] { return minHeightValue_; },
			[this](float value) { minHeightValue_ = value > 0.0f ? value : 0.0f; RequestRedraw(); });
		Property<float&> maxHeight = Property<float&>(
			[this] { return maxHeightValue_; },
			[this](float value) { maxHeightValue_ = value > 0.0f ? value : 0.0f; RequestRedraw(); });
		Property<Size&> idealWidth = Property<Size&>(
			[this] { return idealWidthValue_; },
			[this](const Size& value) { idealWidthValue_ = value; RequestRedraw(); });
		Property<Size&> idealHeight = Property<Size&>(
			[this] { return idealHeightValue_; },
			[this](const Size& value) { idealHeightValue_ = value; RequestRedraw(); });

		// ScrollView 的滚动偏移（R29 属性）。读 = 当前偏移；写 = 夹到
		// [0, maxScroll] 并请求下一帧重排。其它容器上写是 no-op。
		Property<float&> scrollOffset;

		// ---- 终稿 §二·法则 3：溢出能力（任何容器都有）----
		// 内容内缩 2 DIP + 滚动条预留 8 DIP（R35/R43）由 ContentClipRect() 统一给出；
		// 滚动条本体仍是唯一实现 ui::ScrollBar（BindScrollBar 绑定）。
		Property<Overflow&> overflowX;
		Property<Overflow&> overflowY;
		Property<float&> scrollOffsetX;
		Property<float&> scrollOffsetY;
		bool alwaysVisible = false;   // R38 例外位：滚动条常驻可见
		bool overlay = false;         // R35 例外位：条浮在内容上、不挤内容

		[[nodiscard]] D2D1_RECT_F ContentClipRect() const;
		// 本容器本帧的布局矩形（锚点求解拿目标帧用，不含内缩）。
		[[nodiscard]] D2D1_RECT_F Bounds() const {
			return bounds_;
		}
		// 内容自然宽度（横向滚动用）：Row 是子项宽度和，Column/Overlay 是最大右缘。
		[[nodiscard]] float ContentWidth() const {
			return contentWidth_;
		}
		// 两轴的滚动条（唯一 ScrollBar 实现；没有对应轴/没有溢出时为空）。
		[[nodiscard]] std::array<fusion::ui::detail::ScrollBar*, 2> ScrollBars() const;
		// 把 Lane 宿主下发给整棵容器树（App/场景在场景建好后调用一次）。
		void SetScrollBarLaneHost(::ui::detail::LayerHost* host) override;
		// R36/P0：ScrollBarLane 自动接管开关。默认 true（显式使用者按 R36 走 Lane）；
		// App 内置场景置 false，条回内容层按 TrackBounds 绘制（R55 允许的两条路径之一）。
		// 只影响"容器自动建 lane"，不改变显式 ScrollBarLane 用法与 LayerHost 供给。
		void SetScrollBarLaneAutoAttach(bool enabled) {
			laneAutoAttach_ = enabled;
			for (const Child& child : children_) {
				if (child.container != nullptr) {
					child.container->SetScrollBarLaneAutoAttach(enabled);
				}
			}
		}
		// 取证（A6 横滚探针）：条 Lane 是否建了、画了几次。
		[[nodiscard]] bool ScrollLaneCreated() const;
		[[nodiscard]] int ScrollLaneDrawsForTest() const;
		// 本容器本帧的裁剪视口（终稿 §四 4.1 的 ClipViewport 口径）：
		// 滚动容器 = 内部 ScrollSurface 的内容裁剪框 + 滚动偏移；普通容器 = 自身内容区。
		// 布局/绘制/命中/验收共用同一个值，避免测试再 dynamic_cast 具体控件类型。
		[[nodiscard]] fusion::ui::ClipViewport ClipViewportNow() const;
		[[nodiscard]] bool NeedsVerticalScrollBar() const;
		[[nodiscard]] bool NeedsHorizontalScrollBar() const;
		// 把唯一滚动条实现绑到本容器的可滚动内容上（R24：条只负责显示/改 ScrollY）。
		void BindScrollBar(fusion::ui::detail::ScrollBar& bar);
		// 布局期写下的"最近滚动视口"组件（供宿主做滚动悬停/弹层锚点兜底）。
		[[nodiscard]] fusion::ui::UIComponent* ScrollComponent() const;
		// 是否是滚动容器（overflow != Visible）。
		[[nodiscard]] bool IsScrollContainer() const;

		// R19.5 子树主题作用域：写一个 Theme 后本容器及其所有后代用该主题绘制，
		// 不写（nullopt）= 继承父容器/窗口全局主题。切换只影响本子树：
		//   sidebar.theme = ui::Theme::Dark();   // 暗色侧栏嵌在亮色窗口
		//   sidebar.theme = std::nullopt;        // 恢复继承
		Property<std::optional<Theme>&> theme = Property<std::optional<Theme>&>(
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

		// ContentRoot（宿主帧首唯一入口）。
		float ArrangeViewport(const D2D1_RECT_F& viewport) override {
			return Arrange(viewport, 0.0f);
		}
		bool SyncScrollState() override;

		// 场景自建容器（宿主不是 App）时用它请求重排；App 场景用 owner_->RequestLayout。
		void SetRedrawCallback(std::function<void()> callback) {
			redrawRequest_ = std::move(callback);
		}

		// App::CreateContainer 用来把 options 里的 overflow 落到能力属性上。
		void SetOverflowOptions(Overflow x, Overflow y);

		// ScrollView 专用：在 App 构建场景时创建内部的 ScrollArea 组件。
		void CreateScrollComponent(const detail::WidgetContext& context);
		[[nodiscard]] fusion::ui::UIComponent* Component() const;
		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent();
		[[nodiscard]] float ScrollOffset() const;
		// 8b：ScrollView 的滚动范围（= max(0, 内容高 − 视口高)）。内容变高后
		// 下一帧布局就会更新；非 ScrollView 返回 0。自检用它证明 SizeHint 生效。
		[[nodiscard]] float MaxScrollY() const;
		[[nodiscard]] float ContentHeight() const;

		// Overlay：把子项提到最上层（vector 末尾），下一次布局生效。
		void BringToFront(WidgetFacade& child);
		// Overlay：把子项压到最下层（vector 开头），下一次布局生效。
		void SendToBack(WidgetFacade& child);
		// Overlay：按层内 z 从上到下命中（考虑可见性与显式 bounds）。未命中返回 nullptr。
		[[nodiscard]] WidgetFacade* HitTest(D2D1_POINT_2F point);

		// ---- 锚点校验（契约 §3.4.4：Debug 抛错 / Release 降级）----
		// Arrange 恒不抛异常（渲染线程不能崩）：环与冲突在 Arrange 里按 Release 语义降级并 warning。
		// 需要"Debug 抛错并打印环路径"的调用方（验收/工具）显式调用本函数：
		//   Debug   → 抛 std::runtime_error（消息含 `A → B → C → A` 完整路径）
		//   Release → 返回违规列表（不抛），调用方自行决定是否降级。
		// 两者共用同一套 Kahn 拓扑排序 + 环路径还原代码。
		[[nodiscard]] std::vector<std::string> ValidateAnchors() const;

	private:
		friend class App;
		friend class ColumnLayout;
		friend class RowLayout;
		friend class ScrollLayout;
		friend class OverlayLayout;
		friend class FlowLayout;
		friend class GridLayout;
		friend class FreeLayout;

		struct Child {
			WidgetFacade* facade = nullptr;
			Container* container = nullptr;
			// AddRaw 收养的现成组件（所有权不在本容器）。
			fusion::ui::UIComponent* raw = nullptr;
			float rawHeight = 0.0f;
			// 本轮 Arrange 该子项是否有 anchors 绑定（= 从流式布局里剥离，最后按拓扑序解）。
			bool anchored = false;
		};

		void AddFacade(WidgetFacade* facade);
		void AddChildContainer(Container* child);
		// 横向滚动适配器：ScrollableContent 是纵向契约（不改它），这里把 ScrollY 映射到
		// 本容器的 scrollOffsetX（夹紧到 [0, contentWidth - viewportWidth]）。
		class HorizontalAdapter final : public fusion::ui::ScrollableContent {
		public:
			explicit HorizontalAdapter(Container& owner) : owner_(owner) {}
			[[nodiscard]] float ContentHeight() const override {
				return owner_.contentWidth_;
			}
			[[nodiscard]] float ViewportHeight() const override;
			[[nodiscard]] float ScrollY() const override {
				return owner_.scrollOffsetXValue_;
			}
			void SetScrollY(float value) override;
			void OnScrollbarReveal() override;
		private:
			Container& owner_;
		};
		// 帧首同步 ScrollBar Lane（App/场景已 SetScrollBarLaneHost 时才建 Lane）。
		void SyncScrollBarLane();
		// owner_ == nullptr 的场景自建容器（gallery/demo 用 UiHost 直接摆场景）：
		// 子容器由本容器持有，Add(Column/Row/ScrollView/Overlay) 走这条路。
		Container& AddOwnedContainer(ContainerKind kind, Column column, Row row, ScrollView scroll);
		void RequestRedraw() const;

		[[nodiscard]] bool ChildVisible(const Child& child) const;
		[[nodiscard]] fusion::ui::UIComponent* ChildComponent(const Child& child) const;
		[[nodiscard]] float ChildMeasureWidth(const Child& child) const;
		[[nodiscard]] float ChildMeasureHeight(const Child& child, float availableWidth) const;
		float ArrangeInternal(const D2D1_RECT_F& rect);
		// 策略实现公用：写 bounds（含 parent=最近滚动视口）+ 递归子容器。
		void ArrangeChild(const Child& child, const D2D1_RECT_F& bounds);
		// 布局期写入内联裁剪链（终稿 §四 4.1）：本层 overflow != Visible 才追加；
		// 有弹层 / floatingLane 的组件链深恒 0（弹层画到 bounds 外也必须完整可见）。
		void WriteClipChains(const ClipChain& inherited);
		// 策略实现公用：把子项 bounds 写进组件（含 parent=最近滚动视口）。
		void PlaceChild(const Child& child, const D2D1_RECT_F& bounds);

		// ---- 锚点融合（契约 §3.8）：所有策略统一三步 ----
		//   ① SplitAnchoredChildren()：把有绑定的子项标 anchored 并返回；
		//   ② 策略自己排流式子项；
		//   ③ SolveAnchoredChildren()：建图 → Kahn 拓扑排序（O(V+E)）→ 环检测 → 按序解。
		std::vector<const Child*> SplitAnchoredChildren();
		void SolveAnchoredChildren(const D2D1_RECT_F& frame);

		App* owner_ = nullptr;
		Container* parent_ = nullptr;
		ContainerKind kind_ = ContainerKind::Column;
		Column column_{};
		Row row_{};
		ScrollView scroll_{};
		Flow flow_{};
		Grid grid_{};
		// 内嵌容器的宿主 facade（普通容器为 nullptr）。
		WidgetFacade* ownerFacade_ = nullptr;
		std::vector<Child> children_;
		std::vector<std::unique_ptr<Container>> ownedChildren_;
		std::unique_ptr<LayoutPolicy> policy_;
		std::unique_ptr<fusion::ui::detail::ScrollSurface> scrollArea_;
		// ReleaseComponent() 之后 unique_ptr 交出去，但布局仍需读滚动状态/设 bounds，
		// 所以保留一个裸指针（组件由 host 持有，host 析构前 Container 不会再用它）。
		fusion::ui::detail::ScrollSurface* scrollRaw_ = nullptr;
		float lastScrollOffset_ = -1.0f;
		// 内容高度（含 padding）：宿主只读回这个值，布局算法不在宿主里。
		float contentHeight_ = 0.0f;
		// 内容自然宽度（横向滚动用，由 LayoutPolicy 每帧写）。
		float contentWidth_ = 0.0f;
		// 横向滚动：ScrollableContent 适配器 + ScrollBarLane 宿主/实例。
		std::unique_ptr<HorizontalAdapter> horizontalAdapter_;
		::ui::detail::LayerHost* laneHost_ = nullptr;
		// R36/P0：容器自动建 lane 的开关（App 内置场景 false → 条走内容层）。
		bool laneAutoAttach_ = true;
		std::unique_ptr<fusion::ui::ScrollBarLane> scrollBarLane_;
		// 场景自己造的容器（gallery/demo 用 UiHost 直接摆场景）没有 App 时可挂一个
		// 重绘请求回调；有 App 时走 owner_->RequestLayout()。
		std::function<void()> redrawRequest_;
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
		Size idealWidthValue_{};
		Size idealHeightValue_{};
		// 能力属性的存储（Property 的 getter/setter 直读直写）。
		Overflow overflowXValue_ = Overflow::Visible;
		Overflow overflowYValue_ = Overflow::Visible;
		float scrollOffsetXValue_ = 0.0f;
		float scrollOffsetYValue_ = 0.0f;
		// 本容器本帧的布局矩形（ContentClipRect 的基准）。
		D2D1_RECT_F bounds_{ D2D1::RectF() };
		// 裁剪链代数（段 key 用）：每次写入链时 +1。
		std::uint32_t clipGeneration_ = 1;
	};

} // namespace ui

#endif  // FUSION_UI_API_LAYOUT_HPP
