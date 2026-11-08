#include "ui/app.hpp"
#include "ui/widgets.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <format>
#include <string>
#include <thread>

// v2 第 1 步的验收示例：docs/API_DESIGN.md §1 的骨架。
// 这里额外加了一个「退出」按钮，用来验证 App::Quit() 的关闭路径；
// 后台线程只写 5 次属性（任意线程写、下一帧生效），保证关窗时不会拖长退出时间。
// v2 第 3 步：对外状态一律是属性（R29）——app.title / name.text 直接赋值与读取，
// 并在 std::format 里直接格式化 Property<std::wstring>（formatter 特化的编译验证）。
int main() {
	ui::App app({ .title = L"Hello", .size = { 520, 360 } });

	// 6a'-0a 字体来源验收钩子：FUSION_UI_FONT 覆盖 Theme.fontFamily（默认 Segoe UI）。
	// 证明 facade 的文本格式确实从 Theme 取字体族，而不是各自硬编码；测试脚本用它
	// 与默认字体做像素 diff（artifacts/m1_visual/6a0/）。
	if (const wchar_t* family = _wgetenv(L"FUSION_UI_FONT"); family != nullptr && family[0] != L'\0') {
		ui::Theme theme = app.theme;
		theme.fontFamily = family;
		app.theme = theme;
	}

	auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 });
	auto& hint = form.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });
	// 第 4 步：accentColor 也走 WidgetCell（写 inbox，帧首 commit 进 TextStyle）。
	hint.accentColor = ui::rgb(0x7A2E2E);
	ui::TextBlock& status = form.Add<ui::TextBlock>({ .text = L"等待后台更新…", .fontSize = 12 });

	ui::TextInput& name = form.Add<ui::TextInput>({ .placeholder = L"名字…" });
	auto& ok = form.Add<ui::Button>({ .text = L"确定", .primary = true });
	auto& quit = form.Add<ui::Button>({ .text = L"退出" });

	ok.OnClick([&] { app.title = std::format(L"你好，{}", name.text); });
	quit.OnClick([&] { app.Quit(); });

	std::atomic<bool> stop{ false };
	std::thread worker([&] {
		for (int i = 0; i < 5 && !stop.load(std::memory_order_acquire); ++i) {
			name.text = std::format(L"名字 {}", i);        // 任意线程直接写属性
			status.text = std::format(L"后台更新 {}", i);  // TextBlock 走 WidgetCell
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
		}
	});

	app.Run();  // 阻塞到窗口关闭 / Quit() 返回
	stop.store(true, std::memory_order_release);
	worker.join();
	return 0;
}