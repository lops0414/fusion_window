#ifndef FUSION_DEMO_DEMO_SCENE_HPP
#define FUSION_DEMO_DEMO_SCENE_HPP

// 演示场景（5e）：只用 facade（App + Container + Add<...> + 属性 + 事件）重建
// 原 DefaultUiHost 的全部 UI 控件；不出现任何 detail:: 控件构造。
//
// 与 demo.cpp 的分工（docs/ARCHITECTURE_V2.md §13.3）：
//   · demo_scene：命令面板、左列表、右内容、状态行、TSF 输入——纯 UI；
//   · demo.cpp：平台胶水（canvas 层 draw / 原生面板 / 5f 前的标题菜单 / App 构造与循环）。
// canvas 的绘制回调在 demo.cpp（ui::Canvas 缺失，第 7 步替换），场景只通过
// SceneCallbacks 通知它"网格/准星/半径/重置"这些状态变化。

#include "ui/api/app.hpp"
#include "ui/api/widgets.hpp"

#include <functional>
#include <string>

namespace demo {

	struct SceneCallbacks {
		std::function<void(bool)> gridChanged;
		std::function<void(int)> aimStyleChanged;
		std::function<void(float)> aimRadiusChanged;  // 逻辑像素
		std::function<void()> resetCanvas;
		// 状态行文字（基线在原生面板底部左对齐）。空实现 = 不显示状态。
		std::function<void(std::wstring)> statusChanged;
		// MenuBar 触发项：回传命令号（demo 走 WM_COMMAND，与 v1 原生菜单一致）。
		std::function<void(int)> menuCommand;
		// caption 高度（逻辑像素）：菜单条 = Overlay 的第一行。
		float captionHeight = 28.0f;
		std::wstring titleText;
		fusion::platform::dwm::CaptionFontMetrics captionFont;
	};

	struct SceneHandles {
		// demo.cpp 每帧把 UIAnimation 的进度写进这里（原 "UIAnimation bridge"）。
		ui::ProgressBar* progress = nullptr;
		// 5f-2b（R35）：菜单条在 caption 带内；标题层读 active 决定淡出。
		ui::MenuBar* menu = nullptr;
		ui::TextBlock* title = nullptr;
		// demo.cpp 的命令处理器 / 快捷键可以覆写状态行文字。
		ui::TextBlock* status = nullptr;
	};

	// 在 app.Root(...) 上安装演示场景。必须在 app.Run() 之前调用。
	SceneHandles InstallDemoScene(ui::App& app, SceneCallbacks callbacks);

} // namespace demo

#endif  // FUSION_DEMO_DEMO_SCENE_HPP
