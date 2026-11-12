// 最小复现：静态段被动态控件（Spinner）切开的绘制问题。
// A/B/Spinner/C/D；若 Spinner 之后的 C/D 不显示，即命中。
#include "ui/api/app.hpp"
#include "ui/api/widgets.hpp"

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