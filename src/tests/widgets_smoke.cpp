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
// 第 5c 步：24 个 facade 放进一个 ScrollView，滚轮滚到底应能看到全部 24 个。
// 布局：根 Column（固定状态行 + 撑满剩余高度的 ScrollView）；ScrollView 内部
// 是内容 Column，子项高度由各自 PreferredHeight 决定，超出视口由 ScrollArea 裁剪。
// Spinner 故意放在列表中间：它之后的控件必须仍然可见（5c 的 D2D 工厂回归点）。
// 事件仍只验证 OnClick / OnInput / OnFocus / OnBlur。



int main() {
	ui::App app({ .title = L"24 facades smoke", .size = { 720, 760 } });
	auto& form = app.Root(ui::Column{ .gap = 8, .padding = 16 });
	ui::TextBlock& status = form.Add<ui::TextBlock>({ .text = L"事件：无", .fontSize = 12 });

	auto mark = [&status](std::wstring_view what) {
		status.text = std::format(L"事件：{}", what);
	};

	auto& scroll = form.Add<ui::ScrollView>({ .gap = 8 });
	scroll.stretch = 1.0f;

	// ---- 1..8 ----
	scroll.Add<ui::Avatar>({ .initials = L"FX" });
	scroll.Add<ui::Badge>({ .text = L"NEW" });
	auto& button = scroll.Add<ui::Button>({ .text = L"Button" });
	button.OnClick([&mark] { mark(L"Button.OnClick"); });
	button.OnFocus([&mark] { mark(L"Button.OnFocus"); });
	button.OnBlur([&mark] { mark(L"Button.OnBlur"); });
	scroll.Add<ui::Checkbox>({ .text = L"Checkbox" });
	scroll.Add<ui::ChipStrip>({ .label = L"Chips", .items = { L"Alpha", L"Beta" } });
	auto& combo = scroll.Add<ui::ComboBox>({ .items = { L"One", L"Two" } });
	combo.OnInput([&mark](std::wstring_view value) { mark(std::format(L"ComboBox {}", value)); });
	scroll.Add<ui::ExpandableNote>({ .title = L"Note", .body = L"body" });
	auto& imageButton = scroll.Add<ui::ImageButton>({ .text = L"ImageButton" });
	imageButton.OnClick([&mark] { mark(L"ImageButton.OnClick"); });

	// ---- 9..16 ----
	scroll.Add<ui::ImageFrame>({});
	scroll.Add<ui::Knob>({ .label = L"Knob", .value = 0.4f });
	scroll.Add<ui::ListBox>({ .items = { L"One", L"Two" } });
	scroll.Add<ui::ProgressBar>({ .label = L"Progress" });
	scroll.Add<ui::RadioButton>({ .text = L"Radio" });
	scroll.Add<ui::ScrollBar>({});
	scroll.Add<ui::Separator>({ .label = L"Separator" });
	scroll.Add<ui::ScrollArea>({ .contentHeight = 300.0f });

	// ---- 17..24 ----
	auto& slider = scroll.Add<ui::Slider>({ .label = L"Slider", .value = 0.3f });
	slider.OnInput([&mark](float value) { mark(std::format(L"Slider {:.2f}", value)); });
	// 回归：Spinner 在列表中间；它之后的兄弟控件必须可见且不错位。
	scroll.Add<ui::Spinner>({});
	scroll.Add<ui::Switch>({ .text = L"Switch" }).preferredHeight = 28.0f;
	scroll.Add<ui::Table>({ .headers = { L"A", L"B" }, .rows = { { L"1", L"2" } } }).preferredHeight = 80.0f;
	auto& tabs = scroll.Add<ui::Tabs>({ .items = { L"One", L"Two" }, .selected = 0 });
	tabs.preferredHeight = 32.0f;
	tabs.OnInput([&mark](int index) { mark(std::format(L"Tabs {}", index)); });
	scroll.Add<ui::TextBlock>({ .text = L"TextBlock" }).preferredHeight = 20.0f;
	scroll.Add<ui::TextInput>({ .placeholder = L"TextInput" }).preferredHeight = 34.0f;
	auto& toggle = scroll.Add<ui::ToggleButton>({ .text = L"Toggle" });
	toggle.preferredHeight = 36.0f;
	toggle.OnInput([&mark](bool pressed) { mark(std::format(L"Toggle {}", pressed)); });

	app.Run();
	return 0;
}