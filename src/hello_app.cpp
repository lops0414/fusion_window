#include "ui/api/app.hpp"
#include "ui/api/widgets.hpp"

#include <atomic>
#include <chrono>
#include <ctime>
#include <format>
#include <memory>
#include <string>
#include <thread>

// ui_hello：后台线程每秒改「时分秒」的每一位，只有变化的那一位做翻页过渡。
//
// · 标题栏三键下方（客户区右上）一行等宽数字：HH : MM : SS，字体不加粗。
// · 后台线程直接写每一位对应的 TextBlock.text（Property 任意线程可写，R4），
//   并原子发布 packed 时间；帧首比较新时间，**哪一位变了就只让那一位翻页**：
//   新数字从上方 -12DIP 落位、透明度 0.25→1，140ms EaseOut。
// · 确定 / 退出 两个按钮放在同一 Row，各占一半。
namespace {

	struct HelloState {
		ui::TextBlock* digit[6] = {};
		std::wstring shown = L"000000";
		std::atomic<int> packed{ 0 };
		int lastPacked = -1;
	};

	int PackTime(const std::tm& local) {
		return local.tm_hour * 10000 + local.tm_min * 100 + local.tm_sec;
	}

	std::tm LocalNow() {
		const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
		std::tm local{};
		localtime_s(&local, &now);
		return local;
	}

	std::wstring PackedDigits(int packed) {
		return std::format(L"{:06}", packed % 1000000);
	}

} // namespace

int main() {
	auto state = std::make_shared<HelloState>();

	fusion::platform::UiWindowConfig config;
	config.title = L"Hello · 后台时钟";
	config.logicalWidth = 760;
	config.logicalHeight = 560;
	config.resizable = false;
	config.showDiagnostics = false;

	fusion::platform::UiWindowHooks hooks;
	hooks.onFrame = [state](fusion::ui::UiHost&) {
		const int packed = state->packed.load(std::memory_order_acquire);
		if (packed == state->lastPacked) {
			return;
		}
		state->lastPacked = packed;
		const std::wstring next = PackedDigits(packed);
		for (int i = 0; i < 6; ++i) {
			if (state->digit[i] == nullptr || next[static_cast<size_t>(i)] == state->shown[static_cast<size_t>(i)]) {
				continue;
			}
			// 只有变化的那一位翻页：从上方落位 + 淡入。
			state->digit[i]->animate(state->digit[i]->translateY, {
				{ 0.0f, -12.0f }, { 1.0f, 0.0f },
			}, ui::Timing{ .duration = 0.14, .easing = ui::Easing::EaseOut, .iterations = 1.0 });
			state->digit[i]->animate(state->digit[i]->opacity, {
				{ 0.0f, 0.25f }, { 1.0f, 1.0f },
			}, ui::Timing{ .duration = 0.14, .easing = ui::Easing::EaseOut, .iterations = 1.0 });
		}
		state->shown = next;
	};

	ui::App app(config, hooks);

	auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 });

	// 顶部行：时钟推到最右，落在系统三键下方；每位独立 TextBlock，等宽、不加粗。
	auto& topRow = form.Add(ui::Row{ .gap = 8, .padding = 0 });
	topRow.Add<ui::Spacer>({ .grow = 1.0f });
	auto& clockRow = topRow.Add(ui::Row{ .gap = 0, .padding = 0 });
	const std::tm initialTime = LocalNow();
	const std::wstring initial = PackedDigits(PackTime(initialTime));
	state->shown = initial;
	for (int i = 0; i < 6; ++i) {
		auto& digit = clockRow.Add<ui::TextBlock>({
			.text = std::wstring(1, initial[static_cast<size_t>(i)]),
			.fontSize = 22.0f,
			.bold = false,
			.fontFamily = L"Consolas",
			.wrap = DWRITE_WORD_WRAPPING_NO_WRAP,
		});
		digit.preferredWidth = 15.0f;
		digit.accentColor = ui::rgb(0x1B2A53);
		state->digit[i] = &digit;
		if (i == 1 || i == 3) {
			auto& colon = clockRow.Add<ui::TextBlock>({
				.text = L":", .fontSize = 22.0f, .bold = false, .fontFamily = L"Consolas",
				.wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
			colon.preferredWidth = 8.0f;
			colon.accentColor = ui::rgb(0x1B2A53);
		}
	}

	auto& hint = form.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });
	hint.accentColor = ui::rgb(0x7A2E2E);
	ui::TextInput& name = form.Add<ui::TextInput>({ .placeholder = L"名字…" });

	// 确定 / 退出 同一行，各占一半。
	auto& buttons = form.Add(ui::Row{ .gap = 12, .padding = 0 });
	auto& ok = buttons.Add<ui::Button>({ .text = L"确定", .primary = true });
	auto& quit = buttons.Add<ui::Button>({ .text = L"退出" });
	ok.stretch = 1.0f;
	quit.stretch = 1.0f;

	ok.OnClick([&] { app.title = std::format(L"你好，{}", name.text); });
	quit.OnClick([&] { app.Quit(); });

	std::atomic<bool> stop{ false };
	std::thread worker([&] {
		while (!stop.load(std::memory_order_acquire)) {
			const std::tm local = LocalNow();
			const int packed = PackTime(local);
			// 后台线程直接写每一位的 text（R4：Property 任意线程可写），
			// 再原子发布 packed，让帧首只对变化位做翻页过渡。
			const std::wstring digits = PackedDigits(packed);
			for (int i = 0; i < 6; ++i) {
				if (state->digit[i] != nullptr) {
					state->digit[i]->text = std::wstring(1, digits[static_cast<size_t>(i)]);
				}
			}
			state->packed.store(packed, std::memory_order_release);
			for (int i = 0; i < 10 && !stop.load(std::memory_order_acquire); ++i) {
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			}
		}
	});

	app.Run();

	stop.store(true, std::memory_order_release);
	worker.join();
	return 0;
}