#pragma once

// 主题：不可变值类型，App 持有一份，控件在创建时读取。
//
// 线程契约（R27）：
//   · 读 Theme（GetTheme）  任意线程 / 读一份值拷贝 / 一次拷贝；
//   · SetTheme              建议在 Run() 之前调用（见 app.hpp 注释）；
//                           运行期替换只影响之后创建的控件与根背景，
//                           **已创建控件不追溯**（它们在构造时已取走颜色/字号）。
//
// 这里只放"颜色 + 常用字号"，不放任何与具体控件绑定的状态：
// 主题是可复制的普通结构，App::SetTheme 整体替换，不做原地修改。

#include <d2d1.h>

namespace ui {

	struct Theme {
		// 根背景 / 控件表面。窗口 clear 与卡片默认表面都用它。
		D2D1_COLOR_F surfaceColor{ 1.0f, 1.0f, 1.0f, 1.0f };
		// 描边 / 分隔线。
		D2D1_COLOR_F outlineColor{ 0.89f, 0.89f, 0.91f, 1.0f };
		// 正文。
		D2D1_COLOR_F textColor{ 0.09f, 0.09f, 0.11f, 1.0f };
		// 主色：主按钮、选中态、滚动条拇指。
		D2D1_COLOR_F accentColor{ 0.106f, 0.165f, 0.325f, 1.0f };
		// 次要文字（提示、占位符）。
		D2D1_COLOR_F mutedTextColor{ 0.45f, 0.45f, 0.50f, 1.0f };

		// 常用字号（逻辑像素）。控件 Options 里的 fontSize = 0 表示"用主题值"。
		float bodyFontSize = 14.0f;
		float captionFontSize = 12.0f;
		float titleFontSize = 20.0f;
	};

} // namespace ui