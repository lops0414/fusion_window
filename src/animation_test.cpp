// v2 9a/10 验收窗口：动画 API M1（animate + UIAnimation 后端 + 帧尾派发）。
//
// 自检在渲染线程的帧首跑（hooks.onFrame），全部结论写数值 trace：
//   · 正向 0→1：≥3 个严格递增中间值（R6）
//   · 50% 处 reverse()：值单调回落且**不从 0 重启**（R7 的反向从当前进度）
//   · cancel()：连续 3 帧值完全相同（冻结）
//   · finished 回调恰好一次（cancel 两次也只一次；另一条已完成路径同样一次）
//   · over=0（逐帧 CPU 预算判据，取自 host.LastFramePhases 的上一帧分阶段耗时）
// trace 文件：FUSION_ANIM_TRACE 指定；未指定时写当前目录 anim_trace.txt。

#include "ui/animation.hpp"
#include "ui/app.hpp"
#include "ui/widgets.hpp"

#include "utils/console.hpp"

#include <d2d1_1.h>
#include <wrl.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>

namespace {

	// 被动画的目标属性：直接写全局（不经过 WidgetCell），
	// 这样 trace 读到的是本帧 Pump 写回的值，而不是上一帧提交的值。
	float g_value = 0.0f;
	bool g_failed = false;

	std::ofstream* TraceStream() {
		static std::ofstream stream = [] {
			std::ofstream file;
			const wchar_t* path = _wgetenv(L"FUSION_ANIM_TRACE");
			if (path != nullptr && path[0] != L'\0') {
				file.open(path, std::ios::binary | std::ios::trunc);
			}
			else {
				file.open("anim_trace.txt", std::ios::binary | std::ios::trunc);
			}
			return file;
		}();
		return stream.is_open() ? &stream : nullptr;
	}

	void Log(const utils::log_format& fmt, auto&&... args) {
		if (std::ofstream* stream = TraceStream()) {
			utils::console(*stream, fmt, std::forward<decltype(args)>(args)...);
		}
	}

	struct TestState {
		int frame = 0;
		int phase = 0;
		int phaseFrames = 0;
		bool quitSent = false;

		ui::Animation forward;
		ui::Animation cancelAnim;
		ui::Animation finishAnim;

		float lastValue = 0.0f;
		float valueAtReverse = 0.0f;
		float lastReverseValue = 1.0f;
		float frozenValue = 0.0f;
		float valueAtQuarter = -1.0f;   // 多关键帧串行判据：25% 处应显著高于线性 0→1

		int intermediate = 0;
		int increasing = 0;
		int reverseIntermediate = 0;
		int decreasing = 0;
		int freezeFrames = 0;
		int finishCountForward = 0;
		int finishCountCancelled = 0;
		double peakMs = 0.0;
		int over = 0;
	};

} // namespace

int main() {
	Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory;
	const HRESULT factoryHr = D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,
		__uuidof(ID2D1Factory1), reinterpret_cast<void**>(d2dFactory.GetAddressOf()));
	aver::verify(SUCCEEDED(factoryHr) && d2dFactory,
		"animation_test: ID2D1Factory1 创建失败，无法建立窗口设备上下文");

	fusion::platform::UiWindowConfig config;
	config.title = L"v2 9a: animation API (animate + UIAnimation)";
	config.logicalWidth = 640;
	config.logicalHeight = 420;
	config.showDiagnostics = false;
	config.manageTextService = false;

	ui::Property<float> animated = ui::Property<float>(
		[] { return g_value; },
		[](const float& value) { g_value = value; });

	TestState state;
	ui::App* appPtr = nullptr;

	fusion::platform::UiWindowHooks hooks;
	hooks.d2dFactory = d2dFactory;
	// 自检期间要连续出帧（否则动画一停就没人叫醒渲染线程，onFrame 不再被调用）。
	hooks.wantsFrame = [&state] { return state.phase < 8; };
	hooks.onFrame = [&state, &animated, &appPtr](fusion::ui::UiHost& host) {
		++state.frame;
		const auto& phases = host.LastFramePhases();
		const double frameMs = phases.animate + phases.layout + phases.engine + phases.diagnostics + phases.endDraw;
		if (state.frame > 4) {
			state.peakMs = (std::max)(state.peakMs, frameMs);
			if (frameMs > 3.0) {
				++state.over;
			}
		}

		// 自检期间强制出帧：动画停了就没帧了，onFrame 再也不会被调（停帧逻辑本身是对的）。
		if (state.phase < 8 && state.frame > 600) {
			Log("anim: FAIL timeout frames={}\n", state.frame);
			state.phase = 8;
			state.phaseFrames = 2;
			g_failed = true;
		}

		switch (state.phase) {
		case 0: {
			if (state.frame >= 4) {
				state.forward = ui::animate(animated,
					{ { 0.0f, 0.0f }, { 0.5f, 0.9f }, { 1.0f, 1.0f } },
					{ .duration = 0.30, .easing = ui::Easing::EaseInOut });
				state.forward.OnFinish([&state](const ui::AnimationFinish& finish) {
					if (finish.reason == ui::FinishReason::Completed) {
						++state.finishCountForward;
					}
					Log("anim: phase=forward finished reason={} count={}\n",
						static_cast<int>(finish.reason), state.finishCountForward);
				});
				state.phase = 1;
				Log("anim: start ch=value from={:.4f} to=1.0000 duration=0.30 keys=2\n", g_value);
			}
			break;
		}
		case 1: {
			const float value = g_value;
			Log("anim: frame={} phase=forward prog={:.3f} v={:.4f} target=1.0000\n",
				state.frame, static_cast<float>(state.forward.progress()), value);
			if (value > 0.02f && value < 0.98f) {
				++state.intermediate;
			}
			if (state.intermediate > 1 && value > state.lastValue + 1e-4f) {
				++state.increasing;
			}
			state.lastValue = value;
			// 多关键帧串行判据：关键帧 {0,0}{0.5,0.9}{1,1}，进度 35%~50% 处第一段已接近走完，
			// 值应 ≥0.6；若 AddTransition 不串行（后段立刻覆盖前段），这里只有 ≈0.35。
			const float progress = static_cast<float>(state.forward.progress());
			if (state.valueAtQuarter < 0.0f && progress >= 0.35f) {
				state.valueAtQuarter = value;
			}
			if (state.valueAtReverse == 0.0f && progress >= 0.45f) {
				state.valueAtReverse = value;
				state.lastReverseValue = value;
				state.forward.reverse();
				Log("anim: action=reverse from={:.4f} to=0.0000 (progress={:.3f})\n",
					value, static_cast<float>(state.forward.progress()));
				state.phase = 2;
				state.phaseFrames = 0;
			}
			break;
		}
		case 2: {
			const float value = g_value;
			++state.phaseFrames;
			Log("anim: frame={} phase=reverse prog={:.3f} v={:.4f} target=0.0000\n",
				state.frame, static_cast<float>(state.forward.progress()), value);
			if (value > 0.02f && value < 0.98f) {
				++state.reverseIntermediate;
			}
			if (state.phaseFrames > 1 && value < state.lastReverseValue - 1e-4f) {
				++state.decreasing;
			}
			state.lastReverseValue = value;
			if (static_cast<bool>(state.forward.finished())) {
				state.phase = 3;
			}
			break;
		}
		case 3: {
			state.cancelAnim = ui::animate(animated, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
				{ .duration = 0.40, .easing = ui::Easing::Linear });
			Log("anim: start ch=value cancel-case from={:.4f} to=0.0000 duration=0.40\n", g_value);
			state.phase = 4;
			state.phaseFrames = 0;
			break;
		}
		case 4: {
			++state.phaseFrames;
			if (state.phaseFrames >= 5) {
				state.cancelAnim.cancel();
				state.frozenValue = g_value;
				Log("anim: action=cancel frozen={:.4f}\n", state.frozenValue);
				state.phase = 5;
				state.phaseFrames = 0;
			}
			break;
		}
		case 5: {
			++state.phaseFrames;
			if (state.phaseFrames == 1) {
				// cancel 在同一帧的 Pump 里落地，冻结值要在落地后取（不要在调用前取）。
				state.frozenValue = g_value;
				++state.freezeFrames;
			}
			else if (std::fabs(g_value - state.frozenValue) <= 1e-6f) {
				++state.freezeFrames;
			}
			Log("anim: frame={} phase=frozen v={:.6f} expected={:.6f}\n", state.frame, g_value, state.frozenValue);
			if (state.phaseFrames >= 3) {
				state.phase = 6;
			}
			break;
		}
		case 6: {
			state.finishAnim = ui::animate(animated, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
				{ .duration = 0.25, .easing = ui::Easing::Linear });
			state.finishAnim.OnFinish([&state](const ui::AnimationFinish& finish) {
				++state.finishCountCancelled;
				Log("anim: phase=cancel-case finished reason={} count={}\n",
					static_cast<int>(finish.reason), state.finishCountCancelled);
			});
			state.finishAnim.cancel();
			state.finishAnim.cancel();
			state.phase = 7;
			state.phaseFrames = 0;
			break;
		}
		case 7: {
			++state.phaseFrames;
			if (state.phaseFrames < 12) {
				break;
			}
			const bool reverseOk = state.decreasing >= 2 && state.valueAtReverse > 0.1f;
			const bool keyframeOk = state.valueAtQuarter >= 0.60f;   // 串行成立才可能到这
			const bool pass = state.intermediate >= 3 && state.increasing >= 2 && reverseOk && keyframeOk
				&& state.freezeFrames >= 3 && state.finishCountForward == 1
				&& state.finishCountCancelled == 1 && state.over == 0;
			Log("anim-test: intermediate={} increasing={} reverseIntermediate={} decreasing={} "
				"valueAtReverse={:.4f} valueAtQuarter={:.4f} keyframeSerial={} frozen={:.4f} freezeFrames={} "
				"finishForward={} finishCancelled={} peakMs={:.3f} over={} pass={}\n",
				state.intermediate, state.increasing, state.reverseIntermediate, state.decreasing,
				state.valueAtReverse, state.valueAtQuarter, keyframeOk ? 1 : 0,
				state.frozenValue, state.freezeFrames,
				state.finishCountForward, state.finishCountCancelled, state.peakMs, state.over, pass ? 1 : 0);
			g_failed = !pass;
			state.phase = 8;
			break;
		}
		default:
			break;
		}

		if (state.phase == 8 && !state.quitSent) {
			state.quitSent = true;
			if (std::ofstream* stream = TraceStream()) {
				stream->flush();
			}
			if (appPtr != nullptr) {
				appPtr->Quit();   // WM_CLOSE：关窗 <2s
			}
		}
	};

	ui::App app(config, hooks);
	appPtr = &app;

	auto& form = app.Root(ui::Column{ .gap = 10, .padding = 16 });
	form.Add<ui::TextBlock>({ .text = L"动画 API M1", .bold = true });
	auto& bar = form.Add<ui::Slider>({ .label = L"value", .value = 0.0f });
	bar.preferredHeight = 44.0f;
	form.Add<ui::TextBlock>({ .text = L"trace: anim_trace.txt", .fontSize = 12 });

	app.Run();
	return g_failed ? 1 : 0;
}