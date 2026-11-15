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
// R53：FramelessWindow facade 示例 —— App 先写，chrome 只是 pipe 装饰器。
//
//   ui::App app(config, hooks);
//   app.menus = { ... };
//   auto& form = app.Root(ui::Column{...}) | ui::FramelessWindow;
//
// 与 chrome_window_demo 同样的非 Canvas 内容；区别是 Frameless + ui::TitleBar
// 自绘 HICON/标题/E921/E922/E923 三键。hostViewport 是 Frameless 的 root 校准
// （同 examples/ui_frameless.cpp），仍属于用户 hooks 自由度。



namespace {
	std::vector<ui::MenuBar::Item> DemoMenus() {
		using Item = ui::MenuBar::Item;
		return {
			Item{ .text = L"文件(F)", .accelerator = L'F', .children = {
				Item{ .text = L"新建", .shortcut = L"Ctrl+N", .command = 4101 },
				Item{ .text = L"打开…", .shortcut = L"Ctrl+O", .command = 4102 },
				Item{ .separator = true },
				Item{ .text = L"退出", .shortcut = L"Alt+F4", .command = 4103 } } },
			Item{ .text = L"编辑(E)", .accelerator = L'E', .children = {
				Item{ .text = L"撤销", .shortcut = L"Ctrl+Z", .command = 4111 },
				Item{ .text = L"重做", .shortcut = L"Ctrl+Y", .command = 4112 } } },
			Item{ .text = L"视图(V)", .accelerator = L'V', .children = {
				Item{ .text = L"显示网格", .checked = true, .command = 4121 },
				Item{ .text = L"缩放 +", .shortcut = L"Ctrl++", .command = 4122 } } },
		};
	}
} // namespace

int main() {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	fusion::platform::UiWindowConfig config{};
	config.title = L"FramelessWindow Demo";   // 只写真正定制的项；frame/三键由装饰器覆盖

	std::atomic<HWND> window{ nullptr };
	fusion::platform::UiWindowHooks hooks{};
	hooks.onCreated = [&window](HWND hwnd) { window.store(hwnd, std::memory_order_release); };
	// Frameless 的 root 坐标校准（同 examples/ui_frameless.cpp）：hostViewport 外扩 24，
	// 与 UiHost 卡片的 24DIP 内缩抵消，TitleBar/内容从客户区 (0,0) 起。
	hooks.hostViewport = [&window]() -> D2D1_RECT_F {
		const HWND hwnd = window.load(std::memory_order_acquire);
		if (hwnd == nullptr) {
			return D2D1::RectF();
		}
		RECT client{};
		GetClientRect(hwnd, &client);
		const float scale = static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f;
		const float width = static_cast<float>(client.right) / scale;
		const float height = static_cast<float>(client.bottom) / scale;
		constexpr float kHostInset = 24.0f;
		return D2D1::RectF(-kHostInset, -kHostInset, width + kHostInset, height + kHostInset);
	};
	hooks.onFrame = [](fusion::ui::UiHost&) {};
	ui::App app(config, hooks);
	app.menus = DemoMenus();

	auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 }) | ui::FramelessWindow;
	form.Add<ui::TextBlock>({
		.text = L"FramelessWindow · 任意内容（无 Canvas）", .fontSize = 18.0f, .bold = true })
		.preferredHeight = 30.0f;
	form.Add<ui::TextBlock>({
		.text = L"自绘三键 E921/E922/E923；band 与菜单双态；内容仍是同一套 Add<T>()。" })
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