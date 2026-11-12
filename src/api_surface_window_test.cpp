// ui_api_surface_window_test —— api/1b 的真实窗口验收（控制台工具，App + ShadowHost）。
//
// 为什么单独一个 exe：它必须 include ui/api/app.hpp（静态初始化会占 CRT 块），
// 会把同目录 ui_api_surface_test 的"进程级 0 泄漏"判据污染；拆开后 headless 负责
// CRT 0 泄漏，本 exe 负责"真实帧尾 + 关窗 <2s + over=0"。
//
// 验收（全部在真实渲染线程的 onFrame 里推进）：
//   1) 帧尾派发：1000 个属性在 onFrame 里各写 3 次 → 写路径 0 回调；
//      下一帧 onFrame（即上一帧 EndDraw/Present 之后）看到 1000 次回调、每个都是末值 3；
//   2) Property 先于帧尾销毁：写完立即析构 → 帧尾不再进回调、无崩溃；
//   3) 并发写：独立线程持续写 200 个属性（每属性单写者）直到关窗之后，帧尾在渲染线程
//      派发 —— 队列 Post 并发安全、关窗不崩；
//   4) 关窗 < 2s（Quit → Run 返回）；
//   5) over=0（host.OverBudgetFrameCount() == 0，R1 的 3ms 绘制预算）；
//   6) FUSION_PROPERTY_IMMEDIATE=1 时切回 api/1a 的立即派发（同一套断言分支）。
//
// 结果写 api_surface_window.txt（窗口关闭后不再用 utils::console：其后台写线程已收口），
// 退出用 std::_Exit（与 src/lifecycle_test.cpp 同一取舍）。

#include "ui/api/app.hpp"
#include "ui/gfx/color.hpp"
#include "ui/core/ui_component.hpp"
#include "ui/core/events.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <format>

namespace {

	using Clock = std::chrono::steady_clock;

	struct State {
		ui::App* app = nullptr;
		bool immediate = false;
		int phase = 0;
		std::vector<std::unique_ptr<fusion::ui::Property<int>>> properties;
		std::vector<ui::Connection> connections;
		std::vector<int> lastValues;
		std::atomic<int> hits{ 0 };
		int hitsBeforeTail = -1;    // 写完当帧、帧尾之前
		int hitsAfterTail = -1;     // 下一帧开始
		bool finalValuesOk = false;

		// 先于帧尾销毁
		std::unique_ptr<fusion::ui::Property<int>> doomed;
		ui::Connection doomedConnection;
		std::atomic<int> doomedHits{ 0 };

		// 并发写：独立线程写 200 个属性，帧尾在渲染线程派发（队列 Post 并发安全）。
		std::vector<std::unique_ptr<fusion::ui::Property<int>>> workerProperties;
		std::vector<ui::Connection> workerConnections;
		std::atomic<int> workerHits{ 0 };
		std::atomic<bool> workerStop{ false };
		std::thread writer;

		double peakCpuMs = 0.0;
		std::size_t overFrames = 0;
		Clock::time_point quitAt{};
		bool quit = false;
		int frames = 0;
	};

	State g_state{};

	void OnFrame(fusion::ui::UiHost& host) {
		State& state = g_state;
		if (state.phase == 0) {
			constexpr int kProps = 1000;
			state.properties.reserve(kProps);
			state.lastValues.assign(static_cast<std::size_t>(kProps), -1);
			for (int index = 0; index < kProps; ++index) {
				state.properties.push_back(std::make_unique<fusion::ui::Property<int>>(0));
				state.connections.push_back(state.properties.back()->OnChanged(
					[&state, index](const int& current) {
						state.lastValues[static_cast<std::size_t>(index)] = current;
						state.hits.fetch_add(1, std::memory_order_relaxed);
					}));
			}
			for (int write = 1; write <= 3; ++write) {
				for (int index = 0; index < kProps; ++index) {
					*state.properties[static_cast<std::size_t>(index)] = write;
				}
			}
			state.hitsBeforeTail = state.hits.load(std::memory_order_relaxed);

			// 并发写：独立线程写 200 个属性（每属性单写者），帧尾在渲染线程 Drain。
			for (int index = 0; index < 200; ++index) {
				state.workerProperties.push_back(std::make_unique<fusion::ui::Property<int>>(0));
				state.workerConnections.push_back(state.workerProperties.back()->OnChanged(
					[&state](const int&) { state.workerHits.fetch_add(1, std::memory_order_relaxed); }));
			}
			state.writer = std::thread([&state] {
				int value = 0;
				while (!state.workerStop.load(std::memory_order_acquire)) {
					++value;
					for (auto& property : state.workerProperties) {
						*property = value;
					}
				}
			});
			state.phase = 1;
		}
		else if (state.phase == 1) {
			// 上一帧帧尾已经 Drain：这里必须看到 1000 次、且每个都是末值 3。
			state.hitsAfterTail = state.hits.load(std::memory_order_relaxed);
			bool allFinal = true;
			for (const int value : state.lastValues) {
				if (value != 3) {
					allFinal = false;
				}
			}
			state.finalValuesOk = allFinal;

			// 先于帧尾销毁：写完就释放 Property，帧尾不得再进回调。
			state.doomed = std::make_unique<fusion::ui::Property<int>>(0);
			state.doomedConnection = state.doomed->OnChanged(
				[&state](const int&) { state.doomedHits.fetch_add(1, std::memory_order_relaxed); });
			*state.doomed = 1;
			state.doomed.reset();
			state.phase = 2;
		}
		else if (state.phase == 2) {
			// 上一帧帧尾：doomed 已经不在，回调必须还是 0；收工关窗。
			state.quitAt = Clock::now();
			state.quit = true;
			state.app->Quit();
			state.phase = 3;
		}

		state.peakCpuMs = (std::max)(state.peakCpuMs, host.LastFrameCpuMs());
		state.overFrames = host.OverBudgetFrameCount();
		++state.frames;
	}

	bool WantsFrame() {
		return !g_state.quit;
	}

	int Run() {
		SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
		g_state.immediate = ui::detail::PropertyImmediateDispatchEnabled();

		fusion::platform::UiWindowConfig config{};
		config.title = L"ui_api_surface_window_test";
		config.logicalWidth = 420;
		config.logicalHeight = 300;
		config.resizable = false;
		config.manageTextService = false;
		fusion::platform::UiWindowHooks hooks{};
		hooks.appOwnsScene = true;
		hooks.onFrame = [](fusion::ui::UiHost& host) { OnFrame(host); };
		hooks.wantsFrame = [] { return WantsFrame(); };

		int exitCode = -1;
		double closeMs = -1.0;
		int hitsBeforeTail = -1;
		int hitsAfterTail = -1;
		int doomedHits = -1;
		int workerHits = -1;
		bool finalValuesOk = false;
		double peakCpuMs = 0.0;
		std::size_t overFrames = 0;
		int frames = 0;
		{
			ui::App app(config, std::move(hooks));
			g_state.app = &app;
			exitCode = app.Run();
			const auto closedAt = Clock::now();
			if (g_state.quit) {
				closeMs = std::chrono::duration<double, std::milli>(closedAt - g_state.quitAt).count();
			}
			// 并发写线程要活到关窗之后：证明"并发写 + 关窗"不崩；这里再收线。
			g_state.workerStop.store(true, std::memory_order_release);
			if (g_state.writer.joinable()) {
				g_state.writer.join();
			}
			workerHits = g_state.workerHits.load(std::memory_order_relaxed);
			hitsBeforeTail = g_state.hitsBeforeTail;
			hitsAfterTail = g_state.hitsAfterTail;
			doomedHits = g_state.doomedHits.load(std::memory_order_relaxed);
			finalValuesOk = g_state.finalValuesOk;
			peakCpuMs = g_state.peakCpuMs;
			overFrames = g_state.overFrames;
			frames = g_state.frames;
			g_state.doomed.reset();
			g_state.workerConnections.clear();
			g_state.workerProperties.clear();
			g_state.connections.clear();
			g_state.properties.clear();
		}

		const bool dedupeOk = g_state.immediate
			? (hitsAfterTail == 3000)
			: (hitsBeforeTail == 0 && hitsAfterTail == 1000);
		const bool cleanOk = g_state.immediate ? (doomedHits == 1) : (doomedHits == 0);
		// 并发写：200 个属性在独立线程写、渲染线程帧尾派发；至少每个都派发过（不崩、不丢光）。
		const bool workerOk = workerHits >= 200;
		const bool closeOk = closeMs >= 0.0 && closeMs < 2000.0;
		const bool overOk = overFrames == 0;
		const bool pass = dedupeOk && finalValuesOk && cleanOk && workerOk && closeOk && overOk
			&& exitCode == 0;

		// 关窗后不用 utils::console（其后台写线程已收口）：直接落盘（同 ui_lifecycle_test）。
		const std::string text = std::format(
			"criterion=window_frame_tail_dedupe hitsBeforeTail={} hitsAfterTail={} finalValuesOk={} pass={}\n"
			"criterion=destroy_before_tail doomedHits={} pass={}\n"
			"criterion=concurrent_write workerHits={} pass={}\n"
			"criterion=close_under_2s target=2000.000 actual={:.3f} pass={}\n"
			"criterion=over_budget frames={} over={} pass={}\n"
			"criterion=window_overall frames={} exitCode={} peakCpuMs={:.3f} pass={}\n",
			hitsBeforeTail, hitsAfterTail, finalValuesOk ? 1 : 0, dedupeOk ? 1 : 0,
			doomedHits, cleanOk ? 1 : 0,
			workerHits, workerOk ? 1 : 0,
			closeMs, closeOk ? 1 : 0,
			frames, overFrames, overOk ? 1 : 0,
			frames, exitCode, peakCpuMs, pass ? 1 : 0);
		HANDLE file = CreateFileA("api_surface_window.txt", GENERIC_WRITE, FILE_SHARE_READ,
			nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file != INVALID_HANDLE_VALUE) {
			DWORD written = 0;
			(void)WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
			CloseHandle(file);
		}
		// 进程用 _Exit：窗口/D2D 的静态对象不再做 CRT 退出扫描（与 ui_lifecycle_test 一致）。
		std::_Exit(pass ? 0 : 1);
		return pass ? 0 : 1;   // 不可达，仅消除"缺少 return"告警
	}

} // namespace

int main() {
	return Run();
}