#include "ui/api/app.hpp"
#include "ui/api/widgets.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <format>
#include <memory>
#include <string>
#include <thread>

// v2 11a：ui_hello 的 transition 展示区。
// 一行文本用隐式 transition（opacity 1→0.35→1、translateX 0→24→0，120ms EaseInOut）；
// 另一行配置同样的 transition，但点击时用显式 facade.animate() 覆盖（显式动画优先，
// OnFinish 后恢复隐式过渡），trace 里能同时看到两条通道的 Active 状态。
namespace {

	std::ofstream& TraceStream() {
		static std::ofstream stream = [] {
			const char* path = std::getenv("FUSION_HELLO_TRACE");
			if (path == nullptr || path[0] == '\0') {
				return std::ofstream{};
			}
			return std::ofstream(path, std::ios::out | std::ios::trunc);
		}();
		return stream;
	}

	double NowMs() {
		using clock = std::chrono::steady_clock;
		static const clock::time_point origin = clock::now();
		return std::chrono::duration<double, std::milli>(clock::now() - origin).count();
	}

	struct HelloState {
		ui::TextBlock* transitionText = nullptr;
		ui::TextBlock* animateText = nullptr;
		ui::Button* transitionButton = nullptr;
		ui::Button* animateButton = nullptr;
		ui::Transition transitionBinding;
		ui::Transition animateBinding;
		int transitionPhase = 0;
		int animatePhase = 0;
		double transitionClick = 0.0;
		double animateClick = 0.0;
		double transitionSettle = -1.0;
		double animateSettle = -1.0;
		bool layoutLogged = false;
	};

} // namespace

int main() {
	auto state = std::make_shared<HelloState>();

	fusion::platform::UiWindowConfig config;
	config.title = L"Hello · transition";
	config.logicalWidth = 760;
	config.logicalHeight = 640;
	config.resizable = false;
	config.showDiagnostics = false;

	fusion::platform::UiWindowHooks hooks;
	hooks.onFrame = [state](fusion::ui::UiHost&) {
		const double now = NowMs();
		if (!state->layoutLogged && state->transitionButton != nullptr) {
			const D2D1_RECT_F trans = state->transitionButton->Component()->Bounds();
			const D2D1_RECT_F anim = state->animateButton->Component()->Bounds();
			if (trans.right - trans.left > 40.0f && anim.right - anim.left > 40.0f) {
				TraceStream() << std::format("layout transBtn={:.1f},{:.1f},{:.1f},{:.1f} animBtn={:.1f},{:.1f},{:.1f},{:.1f}\n",
					trans.left, trans.top, trans.right, trans.bottom, anim.left, anim.top, anim.right, anim.bottom);
				state->layoutLogged = true;
			}
		}
		if (state->transitionPhase == 1 && now - state->transitionClick >= 170.0) {
			state->transitionPhase = 2;
			state->transitionText->opacity = 1.0f;
			state->transitionText->translateX = 0.0f;
			TraceStream() << std::format("trans reverse t={:.1f}\n", now);
		}
		if (state->animatePhase == 1 && now - state->animateClick >= 170.0) {
			state->animatePhase = 2;
			state->animateText->animate(state->animateText->opacity, {
				{ 0.0f, static_cast<float>(state->animateText->opacity) }, { 1.0f, 1.0f },
			}, ui::Timing{ .duration = 0.13, .easing = ui::Easing::EaseInOut, .iterations = 1.0 });
			state->animateText->animate(state->animateText->translateX, {
				{ 0.0f, static_cast<float>(state->animateText->translateX) }, { 1.0f, 0.0f },
			}, ui::Timing{ .duration = 0.13, .easing = ui::Easing::EaseInOut, .iterations = 1.0 });
			TraceStream() << std::format("anim reverse t={:.1f}\n", now);
		}

		if (state->transitionPhase == 1 && state->transitionSettle < 0.0
			&& state->transitionText->opacity <= 0.351f) {
			state->transitionSettle = now - state->transitionClick;
			TraceStream() << std::format("trans settle t={:.1f} ms={:.1f} opacity={:.3f} x={:.2f}\n",
				now, state->transitionSettle, static_cast<float>(state->transitionText->opacity),
				static_cast<float>(state->transitionText->translateX));
		}
		if (state->animatePhase == 1 && state->animateSettle < 0.0
			&& state->animateText->opacity <= 0.351f) {
			state->animateSettle = now - state->animateClick;
			TraceStream() << std::format("anim settle t={:.1f} ms={:.1f} opacity={:.3f} x={:.2f}\n",
				now, state->animateSettle, static_cast<float>(state->animateText->opacity),
				static_cast<float>(state->animateText->translateX));
		}

		TraceStream() << std::format("h t={:.1f} to={:.3f} tx={:.2f} ta={} ao={:.3f} ax={:.2f} aa={} pt={} pa={}\n",
			now, static_cast<float>(state->transitionText->opacity),
			static_cast<float>(state->transitionText->translateX), state->transitionBinding.Active() ? 1 : 0,
			static_cast<float>(state->animateText->opacity),
			static_cast<float>(state->animateText->translateX), state->animateBinding.Active() ? 1 : 0,
			state->transitionPhase, state->animatePhase);
		TraceStream().flush();
	};

	ui::App app(config, hooks);

	auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 });
	auto& hint = form.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });
	hint.accentColor = ui::rgb(0x7A2E2E);
	ui::TextBlock& status = form.Add<ui::TextBlock>({ .text = L"等待后台更新…", .fontSize = 12 });
	ui::TextInput& name = form.Add<ui::TextInput>({ .placeholder = L"名字…" });
	auto& ok = form.Add<ui::Button>({ .text = L"确定", .primary = true });
	auto& quit = form.Add<ui::Button>({ .text = L"退出" });

	// transition 展示区。
	auto& title = form.Add<ui::TextBlock>({ .text = L"transition 展示（120ms · EaseInOut）", .fontSize = 18, .bold = true });
	title.accentColor = ui::rgb(0x1B2A53);
	ui::TextBlock& transitionText = form.Add<ui::TextBlock>({
		.text = L"隐式 transition：opacity 1 → 0.35 → 1，translateX 0 → 24 → 0", .fontSize = 17 });
	ui::TextBlock& animateText = form.Add<ui::TextBlock>({
		.text = L"显式 animate 覆盖：同一组属性，transition 被暂停", .fontSize = 17 });
	transitionText.accentColor = ui::rgb(0x7A2E2E);
	animateText.accentColor = ui::rgb(0x245A2E);

	const ui::TransitionTiming timing{ .duration = 0.12, .delay = 0.0, .easing = ui::Easing::EaseInOut };
	const ui::TransitionSpec spec{ .opacity = timing, .translateX = timing };
	state->transitionBinding = transitionText.transition(spec);
	state->animateBinding = animateText.transition(spec);
	// 首次外部写是 primed（直落），先把初值落定，后续点击才是真过渡。
	transitionText.opacity = 1.0f;
	transitionText.translateX = 0.0f;
	animateText.opacity = 1.0f;
	animateText.translateX = 0.0f;

	auto& transitionButton = form.Add<ui::Button>({ .text = L"transition 播放", .primary = true });
	auto& animateButton = form.Add<ui::Button>({ .text = L"animate 显式覆盖" });
	state->transitionText = &transitionText;
	state->animateText = &animateText;
	state->transitionButton = &transitionButton;
	state->animateButton = &animateButton;

	transitionButton.OnClick([state] {
		state->transitionPhase = 1;
		state->transitionClick = NowMs();
		state->transitionSettle = -1.0;
		state->transitionText->opacity = 0.35f;
		state->transitionText->translateX = 24.0f;
		TraceStream() << std::format("trans click t={:.1f}\n", state->transitionClick);
	});
	animateButton.OnClick([state] {
		state->animatePhase = 1;
		state->animateClick = NowMs();
		state->animateSettle = -1.0;
		state->animateText->animate(state->animateText->opacity, {
			{ 0.0f, static_cast<float>(state->animateText->opacity) }, { 1.0f, 0.35f },
		}, ui::Timing{ .duration = 0.13, .easing = ui::Easing::EaseInOut, .iterations = 1.0 });
		state->animateText->animate(state->animateText->translateX, {
			{ 0.0f, static_cast<float>(state->animateText->translateX) }, { 1.0f, 24.0f },
		}, ui::Timing{ .duration = 0.13, .easing = ui::Easing::EaseInOut, .iterations = 1.0 });
		TraceStream() << std::format("anim click t={:.1f} explicit=1\n", state->animateClick);
	});
	ok.OnClick([&] { app.title = std::format(L"你好，{}", name.text); });
	quit.OnClick([&] { app.Quit(); });

	std::atomic<bool> stop{ false };
	std::thread worker([&] {
		for (int i = 0; i < 5 && !stop.load(std::memory_order_acquire); ++i) {
			name.text = std::format(L"名字 {}", i);
			status.text = std::format(L"后台更新 {}", i);
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
		}
	});

	app.Run();
	stop.store(true, std::memory_order_release);
	worker.join();
	return 0;
}
