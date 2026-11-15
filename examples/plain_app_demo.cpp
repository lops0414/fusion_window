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
// R53：装饰器可选——不写 `|` 时就是普通 App 窗口（原生 caption、客户区从 caption 下方开始）。
// 这是默认路径回归用例：App 构造不建窗；Root()/WindowHandle()/Run() 首次需要时建窗。


int main() {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	fusion::platform::UiWindowConfig config{};
	config.title = L"Plain App Demo";   // 只写真正定制的项

	fusion::platform::UiWindowHooks hooks{};
	hooks.onFrame = [](fusion::ui::UiHost&) {};
	ui::App app(config, hooks);
	auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 });
	form.Add<ui::TextBlock>({
		.text = L"Plain App（无装饰器）· 原生 caption", .fontSize = 18.0f, .bold = true })
		.preferredHeight = 30.0f;
	form.Add<ui::TextBlock>({
		.text = L"没有 band、没有 app.menus 要求；客户区从系统 caption 下方开始。" })
		.preferredHeight = 24.0f;
	auto& run = form.Add<ui::Button>({ .text = L"普通按钮", .primary = true });
	run.preferredHeight = 40.0f;
	auto& progress = form.Add<ui::ProgressBar>({ .label = L"进度" });
	progress.preferredHeight = 44.0f;
	progress.value = 0.62f;
	return app.Run();
}