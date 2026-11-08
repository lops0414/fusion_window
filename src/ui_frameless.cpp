// ui_frameless —— 5f-3 示例：WindowFrame::Frameless + ui::TitleBar + app 动作。
//
// 真实窗口（DComp + swapchain + 输入路径）：
//   · 三键 = TitleBar 里的三个 ImageButton，点击调用 app.minimize()/maximize()/close()；
//   · 拖动/双击最大化/边缘 resize 由 platform/dwm.hpp 的 NCHITTEST 统一返回
//     （caption 带 HTCAPTION、边缘 HTLEFT…），平台在 customCaption + uiCaptionButtons
//     下把 caption 右侧按钮区返回 HTCLIENT，让 ImageButton 收到点击。
//
// 运行：
//   ui_frameless                 正常启动（Release/Debug 的 build\ 目录，R34）
//   ui_frameless --system-titlebar
//       在 System 窗口上构造 ui::TitleBar → aver::verify 失败（R30 的证据）。

#include "ui/title_bar.hpp"

#include <cstring>
#include <string>

namespace {

	int RunFrameless() {
		fusion::platform::UiWindowConfig config;
		config.title = L"ui_frameless";
		config.className = L"UiFramelessClass";
		config.logicalWidth = 720;
		config.logicalHeight = 420;
		config.resizable = true;
		config.clearColor = D2D1::ColorF(0.953f, 0.953f, 0.957f, 1.0f);
		// R30：Frameless 必须同时 customCaption；三键由 TitleBar 的 ImageButton 拥有。
		config.frame.frameless = true;
		config.frame.customCaption = true;
		config.frame.uiCaptionButtons = true;
		config.captionHeight = 32.0f;
		config.captionButtonsWidth = 138.0f;  // 3 × 46：与 TitleBar 三键总宽一致

		ui::App app(config, {});
		ui::App& appRef = app;
		auto& root = app.Root(ui::Column{ .gap = 0.0f, .padding = 0.0f });

		// 标题栏占满整宽：三键落在 caption 带最右侧，与 NCHITTEST 的按钮区对齐。
		ui::TitleBar bar(appRef, root, ui::TitleBar::Options{ .title = L"ui_frameless", .height = 32.0f, .buttonWidth = 46.0f });
		bar.minimizeButton->OnClick([&appRef] { appRef.minimize(); });
		bar.maximizeButton->OnClick([&appRef] { appRef.maximize(); });
		bar.closeButton->OnClick([&appRef] { appRef.close(); });

		auto& body = root.Add(ui::Column{ .gap = 12.0f, .padding = 16.0f });
		body.stretch = 1.0f;
		body.Add<ui::TextBlock>({ .text = L"Frameless window + ui::TitleBar", .fontSize = 18.0f, .bold = true })
			.preferredHeight = 30.0f;
		body.Add<ui::TextBlock>({ .text = L"Caption buttons are ImageButtons; drag/double-click/resize come from platform NCHITTEST.", .fontSize = 12.0f })
			.preferredHeight = 24.0f;
		body.Add<ui::Button>({ .text = L"Body button (proves the client area is live)", .primary = true })
			.preferredHeight = 40.0f;

		return app.Run();
	}

	int RunSystemTitleBarAssert() {
		fusion::platform::UiWindowConfig config;
		config.title = L"ui_frameless --system-titlebar";
		config.className = L"UiFramelessSystemClass";
		config.logicalWidth = 480;
		config.logicalHeight = 320;
		// 默认 System：TitleBar 构造必须失败（R30）。
		ui::App app(config, {});
		auto& root = app.Root(ui::Column{});
		ui::TitleBar bar(app, root, ui::TitleBar::Options{ .title = L"should assert" });
		(void)bar;
		return app.Run();
	}

} // namespace

int main(int argc, char** argv) {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	for (int index = 1; index < argc; ++index) {
		if (std::strcmp(argv[index], "--system-titlebar") == 0) {
			return RunSystemTitleBarAssert();
		}
	}
	return RunFrameless();
}