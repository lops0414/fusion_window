// 第 5b-1 步：24 个 facade 的最小可编译/可运行用例。
// Column 还不能滚动，所以拆三页、每页 8 个，保证没有控件被裁掉；
// 三页合起来正好覆盖 24 个 facade。事件只验证 OnClick / OnInput / OnFocus / OnBlur。

#include "ui/app.hpp"
#include "ui/widgets.hpp"

#include <cstdlib>
#include <format>
#include <string>

namespace {

	int Part() {
		const char* text = std::getenv("FUSION_SMOKE_PART");
		return (text && text[0] >= '0' && text[0] <= '2') ? (text[0] - '0') : 0;
	}

} // namespace

int main() {
	ui::App app({ .title = L"24 facades smoke", .size = { 720, 760 } });
	auto& form = app.Root(ui::Column{ .gap = 8, .padding = 16 });
	ui::TextBlock& status = form.Add<ui::TextBlock>({ .text = L"事件：无", .fontSize = 12 });

	auto mark = [&status](std::wstring_view what) {
		status.text = std::format(L"事件：{}", what);
	};

	const int part = Part();
	if (part == 0) {
		form.Add<ui::Avatar>({ .initials = L"FX" });
		form.Add<ui::Badge>({ .text = L"NEW" });
		auto& button = form.Add<ui::Button>({ .text = L"Button" });
		button.OnClick([&mark] { mark(L"Button.OnClick"); });
		button.OnFocus([&mark] { mark(L"Button.OnFocus"); });
		button.OnBlur([&mark] { mark(L"Button.OnBlur"); });
		form.Add<ui::Checkbox>({ .text = L"Checkbox" });
		form.Add<ui::ChipStrip>({ .label = L"Chips", .items = { L"Alpha", L"Beta" } });
		auto& combo = form.Add<ui::ComboBox>({ .items = { L"One", L"Two" } });
		combo.OnInput([&mark](std::wstring_view value) { mark(std::format(L"ComboBox {}", value)); });
		form.Add<ui::ExpandableNote>({ .title = L"Note", .body = L"body" });
		auto& imageButton = form.Add<ui::ImageButton>({ .text = L"ImageButton" });
		imageButton.OnClick([&mark] { mark(L"ImageButton.OnClick"); });
	}
	else if (part == 1) {
		form.Add<ui::ImageFrame>({});
		form.Add<ui::Knob>({ .label = L"Knob", .value = 0.4f });
		form.Add<ui::ListBox>({ .items = { L"One", L"Two" } });
		form.Add<ui::ProgressBar>({ .label = L"Progress" });
		form.Add<ui::RadioButton>({ .text = L"Radio" });
		form.Add<ui::ScrollBar>({});
		form.Add<ui::Separator>({ .label = L"Separator" });
		form.Add<ui::ScrollArea>({ .contentHeight = 300.0f });
	}
	else {
		auto& slider = form.Add<ui::Slider>({ .label = L"Slider", .value = 0.3f });
		slider.OnInput([&mark](float value) { mark(std::format(L"Slider {:.2f}", value)); });
		form.Add<ui::Switch>({ .text = L"Switch" }).preferredHeight = 28.0f;
		form.Add<ui::Table>({ .headers = { L"A", L"B" }, .rows = { { L"1", L"2" } } }).preferredHeight = 80.0f;
		auto& tabs = form.Add<ui::Tabs>({ .items = { L"One", L"Two" }, .selected = 0 });
		tabs.preferredHeight = 32.0f;
		tabs.OnInput([&mark](int index) { mark(std::format(L"Tabs {}", index)); });
		form.Add<ui::TextBlock>({ .text = L"TextBlock" }).preferredHeight = 20.0f;
		form.Add<ui::TextInput>({ .placeholder = L"TextInput" }).preferredHeight = 34.0f;
		auto& toggle = form.Add<ui::ToggleButton>({ .text = L"Toggle" });
		toggle.preferredHeight = 36.0f;
		toggle.OnInput([&mark](bool pressed) { mark(std::format(L"Toggle {}", pressed)); });
		// Spinner 放在最后：它是动态控件，Render 里会 SetTransform(Identity)，
		// 排在它后面的兄弟控件在当前宿主路径下会被画到错误坐标（5c 修宿主/控件时一起收）。
		form.Add<ui::Spinner>({});
	}

	app.Run();
	return 0;
}