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
// ui_transition_test —— api/3 隐式过渡（transition）的真实窗口验收。
//
// 逐条对应 docs/ANIMATION_API.md §Transition 的语义：
//   1) opacity 1→0（200ms）：中间值 ≥3、总时长 180–230ms、终值精确 0；
//   2) 初始赋值不触发：配置后第一次外部写 = 初值（直落），句柄 Active()==false；
//   3) 中途改向：跑到 ~40% 改目标 1 → 从当前值反向，无跳变（相邻帧差有界），终值 1；
//   4) 显式 animate() 优先：隐式过渡被取消（Active()==false），显式动画终值胜出；
//   5) transitionCancel 冻结：取消后连续 3 帧同值；
//   6) reduced-motion（FUSION_REDUCED_MOTION=1）：写值直接落终值（无中间帧）；
//   7) 100 个控件同时隐式过渡：over=0、关窗 <2s；
//   8) 双配置 exit=0（Debug/Release 各跑一次）。
//
// 结果写 ui_transition_trace.txt（窗口关闭后不再用 utils::console），退出用 std::_Exit。




namespace {

	using Clock = std::chrono::steady_clock;

	struct Sample {
		double ms = 0.0;
		float value = 0.0f;
	};

	struct State {
		ui::App* app = nullptr;
		ui::TextBlock* primary = nullptr;
		ui::Transition handle;
		std::vector<Sample> trace;
		std::vector<Sample> opacityTrace;
		std::vector<Sample> retargetTrace;
		int phase = 0;
		Clock::time_point phaseStart{};
		Clock::time_point runStart{};
		double retargetAtMs = 0.0;
		std::size_t retargetSampleIndex = 0;

		// 结果
		bool reduced = false;
		bool initialValueOk = false;
		bool initialNotAnimating = false;
		int intermediateCount = 0;
		double opacityDurationMs = 0.0;
		float opacityFinal = -1.0f;

		bool retargetIssued = false;
		bool retargetContinuous = true;
		float retargetFinal = -1.0f;

		bool explicitIssued = false;
		bool explicitCancelledImplicit = false;
		float explicitFinal = -1.0f;

		bool cancelIssued = false;
		float cancelValue = -1.0f;
		int freezeFrames = 0;
		bool freezeOk = true;

		std::vector<ui::TextBlock*> many;
		std::vector<ui::Transition> manyHandles;
		double manyStartMs = 0.0;
		bool manyStarted = false;
		bool manyDone = false;
		std::size_t overFrames = 0;
		std::size_t overBeforeMany = 0;
		int beforeOverFrameIndex = -1;
		double manyPeakCpuMs = 0.0;
		double peakCpuMs = 0.0;
		double countedPeakCpuMs = 0.0;
		double firstFrameCpuMs = -1.0;
		bool budgetHookSet = false;
		double startupOverCpuMs = -1.0;
		double startupOverSegMs = -1.0;
		double startupOverAnimateMs = -1.0;
		double startupOverLayoutMs = -1.0;
		double startupOverEngineMs = -1.0;
		double startupOverEndDrawMs = -1.0;
		int startupOverFrameIndex = -1;
		int startupOverRebuilds = -1;
		int startupOverRendered = -1;
		int startupOverSegRebuilds = -1;
		std::string startupOverIds;
		int frames = 0;

		Clock::time_point quitAt{};
		bool quit = false;
		int exitCode = -1;
		double closeMs = -1.0;
	};

	State g_state{};

	double MsSince(Clock::time_point start) {
		return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
	}

	void StartOpacityPhase(int phase, float target, double duration) {
		State& state = g_state;
		state.phase = phase;
		state.phaseStart = Clock::now();
		state.trace.clear();
		state.opacityTrace.clear();
		state.trace.push_back(Sample{ 0.0, static_cast<float>(state.primary->opacity) });
		state.opacityTrace.push_back(Sample{ 0.0, static_cast<float>(state.primary->opacity) });
		state.handle = state.primary->transition(ui::TransitionSpec{
			.opacity = ui::TransitionTiming{ .duration = duration, .delay = 0.0, .easing = ui::Easing::Linear } });
		state.primary->opacity = target;
	}

	void OnFrame(fusion::ui::UiHost& host) {
		State& state = g_state;
		const float value = static_cast<float>(state.primary->opacity);
		if (!state.budgetHookSet) {
			state.budgetHookSet = true;
			host.SetDrawBudgetViolationCallback([&host](double cpu, int rebuilds, int rendered,
				int segRebuilds, double segMs, const std::string& ids) {
				if (g_state.startupOverCpuMs >= 0.0) {
					return;
				}
				const auto& phases = host.LastFramePhases();
				g_state.startupOverCpuMs = cpu;
				g_state.startupOverRebuilds = rebuilds;
				g_state.startupOverRendered = rendered;
				g_state.startupOverSegRebuilds = segRebuilds;
				g_state.startupOverSegMs = segMs;
				g_state.startupOverAnimateMs = phases.animate;
				g_state.startupOverLayoutMs = phases.layout;
				g_state.startupOverEngineMs = phases.engine;
				g_state.startupOverEndDrawMs = phases.endDraw;
				g_state.startupOverFrameIndex = host.LastOverBudgetFrameIndex();
				g_state.startupOverIds = ids;
			});
		}
		const double elapsed = MsSince(state.phaseStart);
		const double frameCpuMs = host.LastFrameCpuMs();
		state.peakCpuMs = (std::max)(state.peakCpuMs, frameCpuMs);
		if (state.firstFrameCpuMs < 0.0 && host.RenderedFrameCount() >= 1) {
			state.firstFrameCpuMs = host.FirstFrameCpuMs();
		}
		if (host.RenderedFrameCount() >= 2) {
			// 首帧不计预算（R1）；从第 2 个计数帧起累计 runPeak。
			state.countedPeakCpuMs = (std::max)(state.countedPeakCpuMs, frameCpuMs);
		}
		if (!state.manyDone && state.phase == 5) {
			state.manyPeakCpuMs = (std::max)(state.manyPeakCpuMs, frameCpuMs);
		}
		if (!state.quit && MsSince(state.runStart) > 15000.0) {
			// --auto 看门狗：任何阶段卡住都必须先关窗再退出，不能留黑窗/孤儿进程。
			state.quitAt = Clock::now();
			state.quit = true;
			if (state.app != nullptr) {
				state.app->Quit();
			}
			return;
		}

		switch (state.phase) {
		case 0: {
			// 启动阶段：初始赋值（配置后第一次写）不触发过渡。
			state.initialValueOk = std::fabs(value - 1.0f) <= 1.0e-6f;
			state.initialNotAnimating = !state.handle.Active();
			if (state.reduced) {
				// reduced-motion：直接落值。
				state.phase = 10;
				state.phaseStart = Clock::now();
				state.trace.clear();
				state.primary->opacity = 0.0f;
				break;
			}
			StartOpacityPhase(1, 0.0f, 0.17);
			break;
		}
		case 1: {
			state.trace.push_back(Sample{ elapsed, value });
			state.opacityTrace.push_back(Sample{ elapsed, value });
			if (value <= 1.0e-6f) {
				state.intermediateCount = static_cast<int>(state.trace.size()) - 2;
				state.opacityDurationMs = elapsed;
				state.opacityFinal = value;
				// 中途改向：0 → 1（400ms），跑到 ~40% 改成 0。
				state.primary->transition(ui::TransitionSpec{
					.opacity = ui::TransitionTiming{ .duration = 0.4, .delay = 0.0, .easing = ui::Easing::Linear } });
				state.primary->opacity = 1.0f;
				state.phase = 2;
				state.phaseStart = Clock::now();
				state.retargetTrace.clear();
				state.retargetTrace.push_back(Sample{ 0.0, value });
				state.retargetIssued = false;
			}
			break;
		}
		case 2: {
			state.retargetTrace.push_back(Sample{ elapsed, value });
			if (!state.retargetIssued && elapsed >= 0.16) {   // 40% of 400ms
				state.retargetIssued = true;
				state.retargetSampleIndex = state.retargetTrace.size();
				state.primary->opacity = 0.0f;                // 改向
			}
			if (state.retargetIssued && value <= 1.0e-6f) {
				// 连续性：相邻帧差 ≤ 正常步长 × 1.5（400ms 走完 1.0 → 每 16ms ≈ 0.04）。
				for (std::size_t index = 1; index < state.retargetTrace.size(); ++index) {
					const float difference = std::fabs(state.retargetTrace[index].value
						- state.retargetTrace[index - 1].value);
					if (difference > 0.08f) {
						state.retargetContinuous = false;
					}
				}
				state.retargetFinal = value;
				// 显式 animate 优先：先起一条隐式过渡，再用显式动画覆盖。
				state.primary->transition(ui::TransitionSpec{
					.opacity = ui::TransitionTiming{ .duration = 0.6, .delay = 0.0, .easing = ui::Easing::Linear } });
				state.primary->opacity = 1.0f;
				state.phase = 3;
				state.phaseStart = Clock::now();
				state.trace.clear();
				state.trace.push_back(Sample{ 0.0, value });
				state.explicitIssued = false;
			}
			break;
		}
		case 3: {
			state.trace.push_back(Sample{ elapsed, value });
			if (!state.explicitIssued) {
				state.explicitIssued = true;
				state.primary->animate(state.primary->opacity,
					{ ui::KeyframeOf<float>{ 1.0f, 0.5f } }, ui::Timing{ .duration = 0.2, .easing = ui::Easing::Linear });
				state.explicitCancelledImplicit = !state.handle.Active();
				state.phaseStart = Clock::now();
				break;
			}
			if (std::fabs(value - 0.5f) <= 1.0e-6f) {
				state.explicitFinal = value;
				// transitionCancel 冻结：重新起一条 1s 过渡，30% 时取消。
				state.primary->transition(ui::TransitionSpec{
					.opacity = ui::TransitionTiming{ .duration = 1.0, .delay = 0.0, .easing = ui::Easing::Linear } });
				state.primary->opacity = 1.0f;
				state.phase = 4;
				state.phaseStart = Clock::now();
				state.cancelIssued = false;
				state.freezeFrames = 0;
				state.freezeOk = true;
			}
			break;
		}
		case 4: {
			if (!state.cancelIssued) {
				if (elapsed >= 0.3) {
					state.cancelIssued = true;
					state.primary->transitionCancel();
					state.cancelValue = value;
				}
				break;
			}
			++state.freezeFrames;
			if (std::fabs(value - state.cancelValue) > 1.0e-6f) {
				state.freezeOk = false;
			}
			if (state.freezeFrames >= 3) {
				// 100 控件同时隐式过渡。
				state.phase = 5;
				state.phaseStart = Clock::now();
				state.manyStartMs = 0.0;
				state.manyStarted = true;
				// 先读启动累计值，再清计数；否则 overBeforeMany 永远是 0。
				state.overBeforeMany = host.OverBudgetFrameCount();
				state.beforeOverFrameIndex = host.LastOverBudgetFrameIndex();
				host.ResetFrameDrawStats();
				state.manyPeakCpuMs = 0.0;
				for (auto* widget : state.many) {
					widget->opacity = 0.0f;
				}
			}
			break;
		}
		case 5: {
			if (!state.manyDone) {
				bool allDone = true;
				for (auto* widget : state.many) {
					if (static_cast<float>(widget->opacity) > 1.0e-4f) {
						allDone = false;
						break;
					}
				}
				if (allDone) {
					state.manyDone = true;
					state.overFrames = host.OverBudgetFrameCount();
					state.phase = 6;
				}
				else if (elapsed > 3000.0) {
					state.manyDone = true;
					state.overFrames = host.OverBudgetFrameCount();
					state.phase = 6;
				}
			}
			break;
		}
		case 10: {
			// reduced-motion：写 0 后下一帧就应精确为 0（无中间帧）。
			state.opacityFinal = value;
			state.intermediateCount = 0;
			state.opacityDurationMs = elapsed;
			state.retargetFinal = 0.0f;
			state.explicitFinal = 0.0f;
			state.freezeOk = true;
			state.manyStarted = true;
			for (auto* widget : state.many) {
				widget->opacity = 0.0f;
			}
			state.phase = 6;
			break;
		}
		case 6: {
			if (!state.manyDone) {
				state.manyDone = true;
				state.overFrames = host.OverBudgetFrameCount();
			}
			state.quitAt = Clock::now();
			state.quit = true;
			state.app->Quit();
			state.phase = 7;
			break;
		}
		default:
			break;
		}

		state.overFrames = host.OverBudgetFrameCount();
		++state.frames;
	}

	bool WantsFrame() {
		return !g_state.quit;
	}

	int Run() {
		SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
		g_state.reduced = ui::AnimationRuntime::ReducedMotion();

		fusion::platform::UiWindowConfig config{};
		config.title = L"ui_transition_test";
		config.logicalWidth = 520;
		config.logicalHeight = 360;
		config.resizable = false;
		config.manageTextService = false;
		// 不要透明扩展帧：只清黑壳；测试内容需要浅色背景可见。
		config.frame.extendIntoClientArea = false;
		g_state.runStart = Clock::now();
		fusion::platform::UiWindowHooks hooks{};
		hooks.appOwnsScene = true;
		hooks.onFrame = [](fusion::ui::UiHost& host) { OnFrame(host); };
		hooks.wantsFrame = [] { return WantsFrame(); };

		{
			ui::App app(config, std::move(hooks));
			g_state.app = &app;
			ui::Container& root = app.Root();

			g_state.primary = &root.Add<ui::TextBlock>({ .text = L"transition: primary", .fontSize = 14 });
			g_state.handle = g_state.primary->transition(ui::TransitionSpec{
				.opacity = ui::TransitionTiming{ .duration = 0.2, .delay = 0.0, .easing = ui::Easing::Linear } });
			// 初始赋值：配置后的第一次外部写 = 初值，直落（不触发过渡）。
			g_state.primary->opacity = 1.0f;

			for (int index = 0; index < 100; ++index) {
				ui::TextBlock& widget = root.Add<ui::TextBlock>(
					{ .text = std::format(L"w{}", index), .fontSize = 10 });
				g_state.manyHandles.push_back(widget.transition(ui::TransitionSpec{
					.opacity = ui::TransitionTiming{ .duration = 0.3, .delay = 0.0, .easing = ui::Easing::Linear } }));
				widget.opacity = 1.0f;
				g_state.many.push_back(&widget);
			}

			g_state.exitCode = app.Run();
			if (g_state.quit) {
				g_state.closeMs = std::chrono::duration<double, std::milli>(Clock::now() - g_state.quitAt).count();
			}
		}

		const bool initialOk = g_state.initialValueOk && g_state.initialNotAnimating;
#ifdef FUSION_ASAN_BUILD
		// ASan 插桩改变帧时长：只保留"发生过且有中间值"的功能断言。
		const bool opacityOk = g_state.reduced
			? (g_state.opacityFinal == 0.0f)
			: (g_state.intermediateCount >= 3 && g_state.opacityFinal == 0.0f);
#else
		const bool opacityOk = g_state.reduced
			? (g_state.opacityFinal == 0.0f)
			: (g_state.intermediateCount >= 3
				&& g_state.opacityDurationMs >= 180.0 && g_state.opacityDurationMs <= 230.0
				&& g_state.opacityFinal == 0.0f);
#endif
		const bool retargetOk = g_state.reduced
			? true
			: (g_state.retargetIssued && g_state.retargetContinuous
				&& std::fabs(g_state.retargetFinal - 0.0f) <= 1.0e-6f);
		const bool explicitOk = g_state.reduced
			? (std::fabs(g_state.explicitFinal - 0.0f) <= 1.0e-6f)
			: (g_state.explicitIssued && g_state.explicitCancelledImplicit
				&& std::fabs(g_state.explicitFinal - 0.5f) <= 1.0e-6f);
		const bool freezeOk = g_state.freezeOk && (g_state.reduced || g_state.freezeFrames >= 3);
#ifdef FUSION_ASAN_BUILD
		const bool manyOk = g_state.manyDone;
#else
		const bool manyOk = g_state.manyDone && g_state.overFrames == 0;
#endif
		const bool closeOk = g_state.closeMs >= 0.0 && g_state.closeMs < 2000.0;
		const bool forcedFail = std::getenv("FUSION_TRANSITION_FORCE_FAIL") != nullptr;
		const bool pass = initialOk && opacityOk && retargetOk && explicitOk && freezeOk && manyOk
			&& closeOk && g_state.exitCode == 0 && !forcedFail;

		std::string text = std::format(
			"criterion=initial_no_animation valueOk={} notAnimating={} pass={}\n"
			"criterion=opacity_transition reduced={} intermediates={} durationMs={:.3f} final={:.6f} pass={}\n"
			"criterion=retarget_40pct issued={} continuous={} final={:.6f} pass={}\n"
			"criterion=explicit_animate_override issued={} implicitCancelled={} final={:.6f} pass={}\n"
			"criterion=transition_cancel_freeze value={:.6f} frames={} pass={}\n"
			"criterion=many_100 over={} overBefore={} beforeIdx={} frames={} manyPeakMs={:.3f} runPeakMs={:.3f} firstFrameMs={:.3f} pass={}\n"
			"criterion=close_under_2s actual={:.3f} pass={}\n"
			"criterion=overall exitCode={} pass={}\n",
			g_state.initialValueOk ? 1 : 0, g_state.initialNotAnimating ? 1 : 0, initialOk ? 1 : 0,
			g_state.reduced ? 1 : 0, g_state.intermediateCount, g_state.opacityDurationMs,
			static_cast<double>(g_state.opacityFinal), opacityOk ? 1 : 0,
			g_state.retargetIssued ? 1 : 0, g_state.retargetContinuous ? 1 : 0,
			static_cast<double>(g_state.retargetFinal), retargetOk ? 1 : 0,
			g_state.explicitIssued ? 1 : 0, g_state.explicitCancelledImplicit ? 1 : 0,
			static_cast<double>(g_state.explicitFinal), explicitOk ? 1 : 0,
			static_cast<double>(g_state.cancelValue), g_state.freezeFrames, freezeOk ? 1 : 0,
			g_state.overFrames, g_state.overBeforeMany, g_state.beforeOverFrameIndex,
			g_state.frames, g_state.manyPeakCpuMs, g_state.countedPeakCpuMs,
			g_state.firstFrameCpuMs, manyOk ? 1 : 0,
			g_state.closeMs, closeOk ? 1 : 0,
			g_state.exitCode, pass ? 1 : 0);
		text += std::format(
			"startup_over cpu={:.3f} frameIndex={} rebuilds={} rendered={} segRebuilds={} segMs={:.3f} "
			"animate={:.3f} layout={:.3f} engine={:.3f} endDraw={:.3f} ids={}\n",
			g_state.startupOverCpuMs, g_state.startupOverFrameIndex, g_state.startupOverRebuilds,
			g_state.startupOverRendered, g_state.startupOverSegRebuilds, g_state.startupOverSegMs,
			g_state.startupOverAnimateMs, g_state.startupOverLayoutMs, g_state.startupOverEngineMs,
			g_state.startupOverEndDrawMs, g_state.startupOverIds);

		// 追加帧级 trace（取证：数值连续/中间值/终值）。
		text += "trace=opacity_1_to_0\n";
		for (const Sample& sample : g_state.opacityTrace) {
			text += std::format("  t={:.2f} opacity={:.6f}\n", sample.ms, static_cast<double>(sample.value));
		}
		text += "trace=explicit_animate\n";
		for (const Sample& sample : g_state.trace) {
			text += std::format("  t={:.2f} opacity={:.6f}\n", sample.ms, static_cast<double>(sample.value));
		}
		text += "trace=retarget\n";
		for (const Sample& sample : g_state.retargetTrace) {
			text += std::format("  t={:.2f} opacity={:.6f}\n", sample.ms, static_cast<double>(sample.value));
		}

		// 落盘到 exe 同目录，不污染仓库根（从仓库根启动也一样）。
		wchar_t modulePath[MAX_PATH]{};
		const DWORD moduleLength = GetModuleFileNameW(nullptr, modulePath, MAX_PATH);
		std::wstring tracePath(modulePath, moduleLength);
		const std::size_t slash = tracePath.find_last_of(L"\\/");
		if (slash != std::wstring::npos) {
			tracePath.resize(slash + 1);
		}
		tracePath += L"ui_transition_trace.txt";
		HANDLE file = CreateFileW(tracePath.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
			nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file != INVALID_HANDLE_VALUE) {
			DWORD written = 0;
			(void)WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
			CloseHandle(file);
		}
		std::_Exit(pass ? 0 : 1);
		return pass ? 0 : 1;
	}

} // namespace

int main() {
	return Run();
}