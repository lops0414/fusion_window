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
// R53：ChromeWindow facade 示例 —— App 先写，chrome 只是 pipe 装饰器。
//
//   ui::App app(config, hooks);            // config/hooks 自由
//   app.menus = { ... };                   // 菜单来自 App Property
//   auto& form = app.Root(ui::Column{...}) | ui::ChromeWindow;
//   form.Add<ui::TextBlock>(...);
//
// 内容故意不使用 Canvas：Label + TextInput + Button + ProgressBar，证明 Content/Root
// 可以接任意自定义控件。



namespace {
	std::vector<ui::MenuBar::Item> DemoMenus() {
		using Item = ui::MenuBar::Item;
		return {
			Item{ .text = L"文件(F)", .accelerator = L'F', .children = {
				Item{ .text = L"新建", .shortcut = L"Ctrl+N", .command = 4001 },
				Item{ .text = L"打开…", .shortcut = L"Ctrl+O", .command = 4002 },
				Item{ .separator = true },
				Item{ .text = L"退出", .shortcut = L"Alt+F4", .command = 4003 } } },
			Item{ .text = L"编辑(E)", .accelerator = L'E', .children = {
				Item{ .text = L"撤销", .shortcut = L"Ctrl+Z", .command = 4011 },
				Item{ .text = L"重做", .shortcut = L"Ctrl+Y", .command = 4012 } } },
			Item{ .text = L"视图(V)", .accelerator = L'V', .children = {
				Item{ .text = L"显示网格", .checked = true, .command = 4021 },
				Item{ .text = L"缩放 +", .shortcut = L"Ctrl++", .command = 4022 } } },
		};
	}
} // namespace

int main() {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	fusion::platform::UiWindowConfig config{};
	config.title = L"ChromeWindow Demo";   // 只写真正定制的项；其余走 R53 默认值

	fusion::platform::UiWindowHooks hooks{};
	// config/hooks 自由的证据：用户自己的 onFrame 仍然存在，facade 只在其后追加。
	hooks.onFrame = [](fusion::ui::UiHost&) {};
	ui::App app(config, hooks);
	app.menus = DemoMenus();

	auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 }) | ui::ChromeWindow;
	form.Add<ui::TextBlock>({
		.text = L"ChromeWindow · 任意内容（无 Canvas）", .fontSize = 18.0f, .bold = true })
		.preferredHeight = 30.0f;
	form.Add<ui::TextBlock>({
		.text = L"Label / TextInput / Button / ProgressBar 都通过 form.Add<T>() 加入。" })
		.preferredHeight = 24.0f;
	auto& input = form.Add<ui::TextInput>({ .label = L"名称", .placeholder = L"在这里输入…" });
	input.preferredHeight = 64.0f;
	auto& run = form.Add<ui::Button>({ .text = L"运行", .primary = true });
	run.preferredHeight = 40.0f;
	auto& progress = form.Add<ui::ProgressBar>({ .label = L"进度" });
	progress.preferredHeight = 44.0f;
	progress.value = 0.62f;
	return app.Run();
}