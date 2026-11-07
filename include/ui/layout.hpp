#pragma once

// 布局：v2 第 1 步只落地 Column（竖向堆叠）。
//
// Column 的参数：
//   · gap     ：相邻控件之间的垂直间距；
//   · padding ：内容视区四边的内边距。
//
// 排列规则（与 docs/API_DESIGN.md §1 一致）：
//   y 从视区上沿 + padding 开始；Add<T> 按控件默认高度累加：
//       bounds = { view.left + padding, y, view.right - padding, y + height }
//   height 优先取控件自己的 PreferredHeight()，没有就查 App 侧的内置表
//   （Button 44 / TextBlock 26 / TextInput 60（多行 132）/ ListBox 132 /
//     Checkbox 32 / Switch 32）。TextInput 单行取 60 而不是 44：控件内部
//     固定预留 20px 的 label 带，44 会把文字顶部裁掉。
//
// 线程契约（R27）：
//   · Root()/Add<T>() 触及场景结构：本步只允许在 App::Run() 之前调用，
//     由 App 在帧首一次性建好；第 3 步会放开到任意线程，结构变更经 MPSC
//     投递到帧边界（本步还没有 MPSC，所以在那之前仍必须 Run 前构建）；
//   · 属性写（widget.text = ...）任意线程，下一帧生效（第 1 步直写底层
//     Property；无锁 cell 与帧首 commit 是第 4 步）。

#include <utility>

namespace ui {

	class App;

	struct Column {
		float gap = 12.0f;
		float padding = 20.0f;
	};

	// 根容器。目前是扁平的一列（Add<T> 只能加在当前 Container 上）；
	// Row/ScrollView/嵌套容器在后续步骤按 docs/API_DESIGN.md §2 补齐。
	class Container {
	public:
		Container() = default;
		explicit Container(App* owner)
			: owner_(owner) {
		}

		// 创建 T（必须派生自 ui::WidgetFacade）并追加到列尾，返回 facade 引用。
		// 引用在 App 生命周期内稳定；底层控件归宿主所有，App 析构时一起释放。
		// 线程约束：本步只允许在 App::Run() 之前调用（结构直接进场景）；
		// 第 3 步会放开到任意线程，结构变更改走 MPSC 入帧边界。
		template <typename T>
		T& Add(typename T::Options options);

		[[nodiscard]] Column LayoutOptions() const {
			return column_;
		}

		// App::Root 使用：布局参数只在还没有控件时生效。
		void SetLayoutOptions(Column options) {
			column_ = options;
		}

		[[nodiscard]] App* Owner() const {
			return owner_;
		}

	private:
		App* owner_ = nullptr;
		Column column_{};
	};

} // namespace ui