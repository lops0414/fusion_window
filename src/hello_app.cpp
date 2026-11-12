#include "ui/api/app.hpp"
#include "ui/api/widgets.hpp"

#include <atomic>
#include <chrono>
#include <ctime>
#include <format>
#include <memory>
#include <string>
#include <thread>
#include <stop_token>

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

	auto& page = app.Root(ui::Column{ .gap = 0, .padding = 48 });

	// 顶部：时钟靠右，落在系统三键下方；UI 字体 + tabular figures，等宽数字、不加粗。
	ui::FontSpec clockFont{};
	clockFont.families = { L"Segoe UI" };
	clockFont.size = 20.0f;
	clockFont.weight = DWRITE_FONT_WEIGHT_NORMAL;
	clockFont.features.push_back(DWRITE_FONT_FEATURE{ DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1 });
	auto& topRow = page.Add(ui::Row{ .gap = 8, .padding = 0 });
	topRow.Add<ui::Spacer>({ .grow = 1.0f });
	auto& clockRow = topRow.Add(ui::Row{ .gap = 0, .padding = 0 });
	clockRow.preferredWidth = 12.0f * 6.0f + 7.0f * 2.0f;   // 6 位 + 2 个冒号，固定宽度
	const std::tm initialTime = LocalNow();
	const std::wstring initial = PackedDigits(PackTime(initialTime));
	state->shown = initial;
	for (int i = 0; i < 6; ++i) {
		auto& digit = clockRow.Add<ui::TextBlock>({
			.text = std::wstring(1, initial[static_cast<size_t>(i)]),
			.font = clockFont,
			.wrap = DWRITE_WORD_WRAPPING_NO_WRAP,
		});
		digit.preferredWidth = 12.0f;
		digit.accentColor = ui::rgb(0x1B2A53);
		state->digit[i] = &digit;
		if (i == 1 || i == 3) {
			auto& colon = clockRow.Add<ui::TextBlock>({
				.text = L":", .font = clockFont, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
			colon.preferredWidth = 7.0f;
			colon.accentColor = ui::rgb(0x1B2A53);
		}
	}

	// 中间内容整块垂直居中：上下各一个 grow spacer；左右靠 page padding=48 等距。
	// 竖直方向三段弹性空间：time 与红区之间 0.73、红区与按钮之间 0.43、
	// 按钮下方 1.0。这样红区大致落在“时间底边”和“按钮顶边”的垂直中点，
	// 且按钮位置不动。
	page.Add<ui::Spacer>({ .grow = 0.50f });
	auto& hint = page.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });
	hint.accentColor = ui::rgb(0x7A2E2E);
	ui::TextInput& name = page.Add<ui::TextInput>({ .placeholder = L"名字…" });
	page.Add<ui::Spacer>({ .grow = 0.30f });
	auto& buttons = page.Add(ui::Row{ .gap = 12, .padding = 0 });
	auto& ok = buttons.Add<ui::Button>({ .text = L"确定", .primary = true });
	auto& quit = buttons.Add<ui::Button>({ .text = L"退出" });
	ok.stretch = 1.0f;
	quit.stretch = 1.0f;
	page.Add<ui::Spacer>({ .grow = 1.0f });

	ok.OnClick([&] { app.title = std::format(L"你好，{}", name.text); });
	quit.OnClick([&] { app.Quit(); });

	// C++20：std::jthread，析构自动 join；停止用 stop_token。
	std::jthread worker([state](std::stop_token stopToken) {
		while (!stopToken.stop_requested()) {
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
			for (int i = 0; i < 10 && !stopToken.stop_requested(); ++i) {
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			}
		}
	});

	app.Run();
	worker.request_stop();
	return 0;
}