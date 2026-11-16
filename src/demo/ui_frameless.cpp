#include "prelude/legacy_prelude.hpp"
#include <windows.h>
#include <windowsx.h>
#include <stdio.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wrl.h>
import fusion;
// ui_frameless —— 5f-4/6：WindowFrame::Frameless + Win11 原生风格 ui::TitleBar。
//
// 真实窗口（DComp + swapchain + 输入路径）：
//   · 三键 = TitleBar 里的 CaptionButton（Segoe Fluent Icons 字体图标，R13）；
//   · 命中 = platform/dwm.hpp 的 NCHITTEST 分区：App 图标 HTSYSMENU、三键
//     HTMINBUTTON/HTMAXBUTTON/HTCLOSE、标题带 HTCAPTION、四边四角 HTLEFT…；
//   · 平台把非客户区鼠标消息转成客户端消息，控件的 hover/press 用 UIAnimation
//     120ms/100ms 渐变；点击仍调 app.minimize()/maximize()/close()。
//
// 运行：
//   ui_frameless                 正常启动（Release/Debug 的 build\ 目录，R34）
//   ui_frameless --system-titlebar
//       在 System 窗口上构造 ui::TitleBar → aver::verify 失败（R30 的证据）。
//
// 取证环境变量：
//   FUSION_CAPTION_TRACE=<path>       TitleBar 发布给平台的 icon/三键 bounds（DIP）
//   FUSION_CAPTION_ANIM_TRACE=<path>  hover/press 的 UIAnimation 中间值（R6）



namespace {

	int RunFrameless() {
		fusion::platform::UiWindowConfig config;
		config.title = L"ui_frameless";
		config.className = L"UiFramelessClass";
		config.logicalWidth = 720;
		config.logicalHeight = 420;
		config.resizable = true;
		config.clearColor = D2D1::ColorF(0.953f, 0.953f, 0.957f, 1.0f);
		// R30：Frameless 必须同时 customCaption；三键由 TitleBar 的控件拥有。
		config.frame.frameless = true;
		config.frame.customCaption = true;
		config.frame.uiCaptionButtons = true;
		// 以下两个值 = 让平台在窗口创建后按系统公式/系统度量填写：
		// captionHeightLogical = StandardCaptionHeight(hwnd)/dpiScale（不写死 32/36），
		// captionButtonsWidth = 3 × SM_CXSIZE / dpiScale（不写死 138）。
		config.captionHeight = 0.0f;
		config.captionButtonsWidth = 0.0f;

		// R13：标题栏必须从客户区 (0,0) 起、右缘贴客户区右缘。App 默认的
		// RootViewport 为了抵消 UiHost 卡片内缩会再偏 (-2,-2)，标题栏就会整体
		// 上/左移 2 DIP（三键区压到 y=-2..30）。示例用自己的 hostViewport 把
		// 卡片内容精确摆回客户区，不改平台的共享布局（避免影响 demo/gallery）。
		std::atomic<HWND> appWindow{ nullptr };
		fusion::platform::UiWindowHooks hooks;
		// R1：绘制耗时自报（设了 FUSION_FRAMELESS_PERF 才写文件；函数内静态流，
		// 不 new 流对象、不在渲染路径上做同步 IO 之外的额外工作）。
		hooks.onFrame = [](fusion::ui::UiHost& host) {
			static std::ofstream stream = [] {
				std::ofstream file;
				if (const wchar_t* path = _wgetenv(L"FUSION_FRAMELESS_PERF")) {
					if (path[0] != L'\0') {
						file.open(path, std::ios::binary | std::ios::out | std::ios::trunc);
					}
				}
				return file;
			}();
			if (!stream.is_open()) {
				return;
			}
			static auto lastWrite = std::chrono::steady_clock::now();
			const auto now = std::chrono::steady_clock::now();
			if (now - lastWrite < std::chrono::milliseconds(200)) {
				return;
			}
			lastWrite = now;
			stream << std::format(
				"perf frames={} firstCpuMs={:.3f} lastCpuMs={:.3f} lastWallMs={:.3f} "
				"maxCpuMs={:.3f} maxWallMs={:.3f} over={}\n",
				host.RenderedFrameCount(), host.FirstFrameCpuMs(), host.LastFrameCpuMs(),
				host.LastFrameDrawMs(), host.MaxFrameDrawMs(), host.MaxFrameWallMs(),
				host.OverBudgetFrameCount());
			stream.flush();
		};
		hooks.onCreated = [&appWindow](HWND hwnd) { appWindow.store(hwnd, std::memory_order_release); };
		hooks.hostViewport = [&appWindow]() -> D2D1_RECT_F {
			const HWND hwnd = appWindow.load(std::memory_order_acquire);
			if (hwnd == nullptr) {
				return D2D1::RectF();
			}
			RECT client{};
			GetClientRect(hwnd, &client);
			const float scale = static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f;
			const float width = static_cast<float>(client.right - client.left) / scale;
			const float height = static_cast<float>(client.bottom - client.top) / scale;
			constexpr float kHostInset = 24.0f;
			return D2D1::RectF(-kHostInset, -kHostInset, width + kHostInset, height + kHostInset);
		};

		ui::App app(config, std::move(hooks));
		ui::App& appRef = app;
		auto& root = app.Root(ui::Column{ .gap = 0.0f, .padding = 0.0f });

		// 标题栏占满整宽：icon 在左、三键贴客户区右缘（宽 = SM_CXSIZE）。
		// height = 0 → 用平台写入的 app.frame.captionHeightLogical（系统标准高度）。
		ui::TitleBar bar(appRef, root, ui::TitleBar::Options{
			.title = L"ui_frameless", .height = 0.0f, .buttonWidth = 0.0f });
		bar.minimizeButton->OnClick([&appRef] { appRef.minimize(); });
		bar.maximizeButton->OnClick([&appRef] { appRef.maximize(); });
		bar.closeButton->OnClick([&appRef] { appRef.close(); });

		auto& body = root.Add<ui::Column>({ .gap = 12.0f, .padding = 16.0f });
		body.stretch = 1.0f;
		body.Add<ui::TextBlock>({ .text = L"Frameless window + ui::TitleBar", .fontSize = 18.0f, .bold = true })
			.preferredHeight = 30.0f;
		body.Add<ui::TextBlock>({ .text = L"Caption buttons are font icons (Segoe Fluent Icons); NCHITTEST returns HTSYSMENU/HTMINBUTTON/HTMAXBUTTON/HTCLOSE.", .fontSize = 12.0f })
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