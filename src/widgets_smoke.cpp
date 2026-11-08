// 第 5a 步：24 个 facade 的最小可编译/可运行用例。
// 一次只放 12 个（Column 没有滚动），用 FUSION_SMOKE_PART=0/1 分两屏演示；
// 两屏拼起来正好是 24 个 facade。事件只验证 OnClick / OnInput 能回调。

#include "ui/app.hpp"
#include "ui/widgets.hpp"

#include <cstdlib>
#include <format>
#include <string>

namespace {

	int Part() {
		const char* text = std::getenv("FUSION_SMOKE_PART");
		return (text && text[0] == '1') ? 1 : 0;
	}

} // namespace

int main() {
	ui::App app({ .title = L"24 facades smoke", .size = { 720, 760 } });
	auto& form = app.Root(ui::Column{ .gap = 8, .padding = 16 });
	ui::TextBlock& status = form.Add<ui::TextBlock>({ .text = L"事件：无", .fontSize = 12 });

	auto mark = [&status](std::wstring_view what) {
		status.text = std::format(L"事件：{}", what);
	};

	const bool second = Part() == 1;
	if (!second) {
		form.Add<ui::Avatar>({ .initials = L"FX" }).preferredHeight = 40.0f;
		form.Add<ui::Badge>({ .text = L"NEW" }).preferredHeight = 20.0f;
		auto& button = form.Add<ui::Button>({ .text = L"Button" });
		button.preferredHeight = 36.0f;
		button.OnClick([&mark] { mark(L"Button.OnClick"); });
		form.Add<ui::Checkbox>({ .text = L"Checkbox" }).preferredHeight = 28.0f;
		form.Add<ui::ChipStrip>({ .label = L"Chips", .items = { L"Alpha", L"Beta" } }).preferredHeight = 56.0f;
		auto& combo = form.Add<ui::ComboBox>({ .items = { L"One", L"Two" } });
		combo.preferredHeight = 36.0f;
		combo.OnInput([&mark](std::wstring_view value) { mark(std::format(L"ComboBox {}", value)); });
		form.Add<ui::ExpandableNote>({ .title = L"Note", .body = L"body" }).preferredHeight = 64.0f;
		auto& imageButton = form.Add<ui::ImageButton>({ .text = L"ImageButton" });
		imageButton.preferredHeight = 36.0f;
		imageButton.OnClick([&mark] { mark(L"ImageButton.OnClick"); });
		form.Add<ui::ImageFrame>({}).preferredHeight = 48.0f;
		form.Add<ui::Knob>({ .label = L"Knob", .value = 0.4f }).preferredHeight = 72.0f;
		form.Add<ui::ListBox>({ .items = { L"One", L"Two" } }).preferredHeight = 64.0f;
		form.Add<ui::ProgressBar>({ .label = L"Progress" }).preferredHeight = 36.0f;
		form.Add<ui::RadioButton>({ .text = L"Radio" }).preferredHeight = 28.0f;
	}
	else {
		form.Add<ui::ScrollArea>({ .contentHeight = 300.0f }).preferredHeight = 56.0f;
		form.Add<ui::ScrollBar>({}).preferredHeight = 24.0f;
		form.Add<ui::Separator>({ .label = L"Separator" }).preferredHeight = 20.0f;
		auto& slider = form.Add<ui::Slider>({ .label = L"Slider", .value = 0.3f });
		slider.preferredHeight = 36.0f;
		slider.OnInput([&mark](float value) { mark(std::format(L"Slider {:.2f}", value)); });
		form.Add<ui::Spinner>({}).preferredHeight = 32.0f;
		form.Add<ui::Switch>({ .text = L"Switch" }).preferredHeight = 28.0f;
		form.Add<ui::Table>({ .headers = { L"A", L"B" }, .rows = { { L"1", L"2" } } }).preferredHeight = 64.0f;
		auto& tabs = form.Add<ui::Tabs>({ .items = { L"One", L"Two" }, .selected = 0 });
		tabs.preferredHeight = 32.0f;
		tabs.OnInput([&mark](int index) { mark(std::format(L"Tabs {}", index)); });
		form.Add<ui::TextBlock>({ .text = L"TextBlock" }).preferredHeight = 20.0f;
		form.Add<ui::TextInput>({ .placeholder = L"TextInput" }).preferredHeight = 34.0f;
		auto& toggle = form.Add<ui::ToggleButton>({ .text = L"Toggle" });
		toggle.preferredHeight = 36.0f;
		toggle.OnInput([&mark](bool pressed) { mark(std::format(L"Toggle {}", pressed)); });
	}

	app.Run();
	return 0;
}