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
// 最小复现：静态段被动态控件（Spinner）切开的绘制问题。
// A/B/Spinner/C/D；若 Spinner 之后的 C/D 不显示，即命中。

int main() {
	ui::App app({ .title = L"segment repro", .size = { 640, 560 } });
	auto& form = app.Root(ui::Column{ .gap = 10, .padding = 16 });
	form.Add<ui::TextBlock>({ .text = L"A static before" });
	form.Add<ui::TextBlock>({ .text = L"B static before" });
	form.Add<ui::Spinner>({});
	form.Add<ui::TextBlock>({ .text = L"C static after" });
	form.Add<ui::TextBlock>({ .text = L"D static after" });
	app.Run();
	return 0;
}