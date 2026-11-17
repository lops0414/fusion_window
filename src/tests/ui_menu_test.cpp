#include "prelude/legacy_prelude.hpp"
#include "utils/fatal_trap.hpp"   // 断言/越界 → 写证据 + 非 0 退出（不弹窗）
#include <windows.h>
#include <windowsx.h>
#include <stdio.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wrl.h>
import fusion;
// 5f-2g/6: menu edge cases on a real window.
//
// The menu bar sits in the bottom-right corner of the client area:
//   Column{ Spacer(grow), Row{ Spacer(grow), MenuBar } }
// so the popup has to open upwards (6c) and the child flyout has to flip to
// the left of the popup (6c) and shift up when it would overflow the bottom.
//
// The item table mirrors demo_scene.cpp's DemoMenuItems(), with:
//   * six "recent project" children under "Open Recent" (a tall flyout forces
//     the 6c shift-up clamp), and
//   * the first of those children disabled (6 / R43.2 disabled-item checks).
//
// Command hits are counted and written into the window title
// ("menu-test triggers=N") so the probe script can assert that clicking a
// disabled row does not increase the count.



namespace {

	std::vector<ui::MenuBar::Item> MenuItems() {
		using Item = ui::MenuBar::Item;
		return {
			Item{ .text = L"\u6587\u4EF6(F)", .accelerator = L'F', .children = {
				Item{ .text = L"\u65B0\u5EFA\u753B\u5E03 (New)", .shortcut = L"Ctrl+N", .command = 3001 },
				Item{ .text = L"\u6253\u5F00\u8FD1\u671F (Open Recent)", .children = {
					// Disabled leaf: visible, never highlighted, never triggered.
					Item{ .text = L"\u9879\u76EE: \u8D5B\u535A\u7A7A\u95F4", .enabled = false, .command = 3002 },
					Item{ .text = L"\u9879\u76EE: \u6781\u7B80\u6253\u9776\u573A", .command = 3003 },
					Item{ .text = L"\u9879\u76EE: \u5F39\u5E55\u5B9E\u9A8C\u5BA4", .command = 3010 },
					Item{ .text = L"\u9879\u76EE: \u8F68\u9053\u5DE5\u5382", .command = 3011 },
					Item{ .text = L"\u9879\u76EE: \u6DF1\u6D77\u89C2\u6D4B", .command = 3012 },
					Item{ .text = L"\u9879\u76EE: \u6C99\u76D2 A", .command = 3013 } } },
				Item{ .separator = true },
				Item{ .text = L"\u9000\u51FA (Exit)", .shortcut = L"Alt+F4", .command = 2002 } } },
			Item{ .text = L"\u7F16\u8F91(E)", .accelerator = L'E', .children = {
				Item{ .text = L"\u64A4\u9500\u5F39\u5B54 (Undo)", .shortcut = L"Ctrl+Z", .command = 2001 },
				Item{ .text = L"\u6E05\u7A7A\u6240\u6709 (Clear All)", .shortcut = L"C", .command = 3004 } } },
			Item{ .text = L"\u89C6\u56FE(V)", .accelerator = L'V', .children = {
				Item{ .text = L"\u663E\u793A\u7F51\u683C (Show Grid)", .checked = true, .command = 3005 },
				Item{ .text = L"\u6027\u80FD\u76D1\u63A7\u9762\u677F (Perf Overlay)", .command = 3006 } } },
			Item{ .text = L"\u5E2E\u52A9(H)", .accelerator = L'H', .children = {
				Item{ .text = L"\u5173\u4E8E D2D \u5F15\u64CE (About)...", .command = 3007 } } },
		};
	}

} // namespace

int main() {
	ui::App app({ .title = L"menu-test triggers=0", .size = { 640, 420 } });

	std::atomic<int> triggers{ 0 };

	// Bottom-right placement: the grow spacers push the row to the bottom and
	// the menu to the right edge (R6c needs the right/bottom space to run out).
	auto& root = app.Root(ui::Column{ .gap = 0, .padding = 0 });
	root.Add<ui::Spacer>({ .grow = 1.0f });
	auto& bottom = root.Add<ui::Row>({ .gap = 0, .padding = 0 });
	bottom.Add<ui::Spacer>({ .grow = 1.0f });
	auto& menu = bottom.Add<ui::MenuBar>({ .items = MenuItems() });
	menu.preferredWidth = 300.0f;
	menu.preferredHeight = 28.0f;
	// Floating + popup lane: the popup is not clipped by a card and draws above
	// the diagnostics overlay (R37.2). MenuBar is also auto-routed to the host's
	// Alt accelerator path by ShadowHost.
	menu.floatingLane = true;
	menu.popupLane = true;

	menu.OnTriggered([&app, &triggers](int) {
		const int count = triggers.fetch_add(1, std::memory_order_acq_rel) + 1;
		app.title = std::format(L"menu-test triggers={}", count);
	});

	return app.Run();
}