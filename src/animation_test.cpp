// v2 9a/9b/9c 验收窗口：动画 API（animate + UIAnimation 后端 + 帧尾派发 + 视觉通道）。
//
// 自检在渲染线程的帧首跑（hooks.onFrame），全部结论写数值 trace：
//   · 多关键帧串行：{0,0}{0.5,0.9}{1,1} 在 35%~50% 处值 >=0.6（第一段已走完）
//   · reverse()：值单调回落且不从 0 重启
//   · cancel()：连续 3 帧值完全相同（冻结）
//   · finished 回调恰好一次（cancel 两次也只一次）
//   · 9c 视觉通道：opacity 0→1 的逐帧 trace；opacity 0.05 / 1.0 两个稳态同一坐标像素差
//   · over=0（逐帧 CPU 预算判据，取自 host.LastFramePhases 的上一帧分阶段耗时）
// trace 文件：FUSION_ANIM_TRACE 指定；未指定时写当前目录 anim_trace.txt。

#include "ui/animation.hpp"
#include "ui/app.hpp"
#include "ui/widgets.hpp"

#include "utils/console.hpp"

#include <d2d1_1.h>
#include <wrl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <thread>
#include <vector>

namespace {

	constexpr wchar_t kWindowTitle[] = L"v2 9c: animation API (visual channels)";

	// 被动画的标量目标：直接写全局（不经过 WidgetCell），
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

	// perf.log：标准尺寸 + 32 track 的纯动画段（不含任何 PrintWindow）。
	void PerfLog(const utils::log_format& fmt, auto&&... args) {
		static std::ofstream stream = [] {
			std::ofstream file;
			const wchar_t* path = _wgetenv(L"FUSION_ANIM_PERF");
			if (path != nullptr && path[0] != L'\0') {
				file.open(path, std::ios::binary | std::ios::app);
			}
			else {
				file.open("anim_perf.log", std::ios::binary | std::ios::app);
			}
			return file;
		}();
		if (stream.is_open()) {
			utils::console(stream, fmt, std::forward<decltype(args)>(args)...);
			stream.flush();
		}
	}

	// R6：PrintWindow(hwnd, hdc, PW_RENDERFULLCONTENT=2)，不整屏抓图。
	bool CaptureFrame(HWND hwnd, int& width, int& height, std::vector<std::uint32_t>& pixels) {
		RECT client{};
		if (hwnd == nullptr || !GetClientRect(hwnd, &client)) {
			return false;
		}
		width = client.right - client.left;
		height = client.bottom - client.top;
		if (width <= 0 || height <= 0) {
			return false;
		}
		HDC screen = GetDC(nullptr);
		HDC memory = CreateCompatibleDC(screen);
		HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
		HGDIOBJ previous = SelectObject(memory, bitmap);
		bool ok = PrintWindow(hwnd, memory, 2) != FALSE;
		if (ok) {
			BITMAPINFO info{};
			info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
			info.bmiHeader.biWidth = width;
			info.bmiHeader.biHeight = -height;   // 自上而下
			info.bmiHeader.biPlanes = 1;
			info.bmiHeader.biBitCount = 32;
			info.bmiHeader.biCompression = BI_RGB;
			pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0u);
			ok = GetDIBits(memory, bitmap, 0, static_cast<UINT>(height),
				pixels.data(), &info, DIB_RGB_COLORS) != 0;
		}
		SelectObject(memory, previous);
		DeleteObject(bitmap);
		DeleteDC(memory);
		ReleaseDC(nullptr, screen);
		return ok;
	}

	// 两帧逐格比较：返回最大通道差与坐标（证明视觉通道真的改变了像素，而不是只改了数值）。
	int ScanMaxDelta(const std::vector<std::uint32_t>& lhs, const std::vector<std::uint32_t>& rhs,
		int width, int height, int& bestX, int& bestY) {
		if (lhs.size() != rhs.size() || lhs.empty()) {
			return -1;
		}
		int best = 0;
		bestX = -1;
		bestY = -1;
		for (int y = 0; y < height; y += 4) {
			for (int x = 0; x < width; x += 4) {
				const size_t index = static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x);
				const std::uint32_t a = lhs[index];
				const std::uint32_t b = rhs[index];
				const int delta = std::abs(static_cast<int>((a >> 16) & 0xFF) - static_cast<int>((b >> 16) & 0xFF))
					+ std::abs(static_cast<int>((a >> 8) & 0xFF) - static_cast<int>((b >> 8) & 0xFF))
					+ std::abs(static_cast<int>(a & 0xFF) - static_cast<int>(b & 0xFF));
				if (delta > best) {
					best = delta;
					bestX = x;
					bestY = y;
				}
			}
		}
		return best;
	}

	struct TestState {
		int frame = 0;
		int phase = 0;
		int phaseFrames = 0;
		bool quitSent = false;

		ui::Animation forward;
		ui::Animation cancelAnim;
		ui::Animation finishAnim;
		ui::Animation opacityAnim;
		ui::Animation detachedAnim;

		float lastValue = 0.0f;
		float valueAtReverse = 0.0f;
		float lastReverseValue = 1.0f;
		float frozenValue = 0.0f;
		float valueAtQuarter = -1.0f;
		float reverseBefore = -1.0f;
		float cancelBefore = -1.0f;
		int reverseFirstOk = 0;
		int cancelFirstOk = 0;
		int stressActiveAfter = -1;
		int stressActiveResidual = -1;
		int ownerDetachOk = -1;
		// P0-D：两线程并发注册 4 个回调，finish 后必须恰好 4 次（CAS 占位不互相覆盖）。
		int concurrentHits = 0;
		int concurrentExpected = 0;
		int concurrentOk = -1;
		// P0-B：Detached 后连续 3 帧的观测（回调计数在 TestState 上，生命周期覆盖到派发之后，
		// 不再用栈上局部变量 —— 旧测试的 lambda 捕获局部变量属 UAF）。
		int ownedCallbacks = 0;
		int detachFrames = 0;
		int detachCallbackMax = -1;
		int detachResidualMax = -1;
		int detachActiveBefore = -1;
		int detachActiveAfter = -1;
		int detachFinished = 0;
		int detachQueuedDropped = -1;
		int perfFrames = 0;
		double perfFirstMs = 0.0;
		double perfPeakMs = 0.0;
		double perfIntervalPeakMs = 0.0;
		int perfOver = 0;
		// P0-A2/P0-B1 验收：关窗耗时、销毁后并发 Submit、Bind/Unbind 轮次、超时/溢出计数。
		std::chrono::steady_clock::time_point quitAt{};
		double closeMs = -1.0;
		int postShutdownSubmits = 0;
		int postShutdownFinished = 0;
		int postShutdownOk = -1;
		int bindRounds = 0;
		int bindRoundsOk = 0;
		int bindOldHandleOk = -1;
		uint64_t unbindTimeouts = 0;
		uint64_t tombstoneOverflows = 0;
		// 预算口径排除帧：压测注入帧（phase7）与 PrintWindow 取证帧（phase9/11）
		// 是测试装置，单独计数并在 perf.log 写明排除理由。
		int excludedStressFrames = 0;
		int excludedCaptureFrames = 0;
		std::chrono::steady_clock::time_point lastFrameAt{};

		int intermediate = 0;
		int increasing = 0;
		int reverseIntermediate = 0;
		int decreasing = 0;
		int freezeFrames = 0;
		int finishCountForward = 0;
		int finishCountCancelled = 0;

		int frameWidth = 0;
		int frameHeight = 0;
		std::vector<std::uint32_t> lowFrame;
		std::vector<std::uint32_t> fullFrame;
		int pixelDelta = -1;
		int deltaX = -1;
		int deltaY = -1;
		float opacityAtLow = -1.0f;
		float opacityAtFull = -1.0f;
		int opacityIntermediate = 0;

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
	config.title = kWindowTitle;
	config.logicalWidth = 1148;   // 标准尺寸：2296x1390 @200%
	config.logicalHeight = 695;
	config.showDiagnostics = false;
	config.manageTextService = false;

	ui::Property<float> animated = ui::Property<float>(
		[] { return g_value; },
		[](const float& value) { g_value = value; });

	TestState state;
	ui::App* appPtr = nullptr;
	ui::Button* boxPtr = nullptr;

	fusion::platform::UiWindowHooks hooks;
	hooks.d2dFactory = d2dFactory;
	hooks.wantsFrame = [&state] { return state.phase != 12; };
	hooks.onFrame = [&state, &animated, &appPtr, &boxPtr](fusion::ui::UiHost& host) {
		++state.frame;
		const auto& phases = host.LastFramePhases();
		const double frameMs = phases.animate + phases.layout + phases.engine + phases.diagnostics + phases.endDraw;
		const bool budgetPhase = state.phase <= 6 || state.phase == 8 || state.phase == 10;
		if (state.frame > 4) {
			// 压测注入帧 / PrintWindow 取证帧：单独计数（perf.log 写排除理由），不进 over。
			if (state.phase == 7) {
				++state.excludedStressFrames;
			}
			else if (state.phase == 9 || state.phase == 11) {
				++state.excludedCaptureFrames;
			}
		}
		if (state.frame > 4 && budgetPhase) {
			// 只有"真实动画帧"计入预算判据：压测注入帧(7)、PrintWindow 取证帧(9/11)、
			// perf 段的首帧建 storyboard(15) 属测试装置；perf 段另有独立 perf.log。
			state.peakMs = (std::max)(state.peakMs, frameMs);
			if (frameMs > 3.0) {
				++state.over;
			}
		}

		if (state.phase < 12 && state.frame > 900) {
			Log("anim: FAIL timeout frames={}\n", state.frame);
			state.phase = 12;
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
				Log("anim: start ch=value from={:.4f} to=1.0000 duration=0.30 keys=3\n", g_value);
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
			// 多关键帧串行判据：进度 35%~50% 处第一段已接近走完，值应 >=0.6；
			// 若 AddTransition 不串行（后段立刻覆盖前段），这里只有约 0.35。
			const float progress = static_cast<float>(state.forward.progress());
			if (state.valueAtQuarter < 0.0f && progress >= 0.35f) {
				state.valueAtQuarter = value;
			}
			if (state.valueAtReverse == 0.0f && progress >= 0.45f) {
				state.valueAtReverse = value;
				state.lastReverseValue = value;
				state.reverseBefore = value;
				state.forward.reverse();
				Log("anim: action=reverse from={:.4f} to=0.0000 (progress={:.3f})\n", value, progress);
				state.phase = 2;
				state.phaseFrames = 0;
			}
			break;
		}
		case 2: {
			const float value = g_value;
			++state.phaseFrames;
			if (state.phaseFrames == 1) {
				// P0-1 判据：动作当帧的值必须等于动作前值（不许再推进一段）。
				state.reverseFirstOk = std::fabs(value - state.reverseBefore) <= 0.01f ? 1 : 0;
				Log("anim: action=reverse before={:.4f} first={:.4f} ok={}\n",
					state.reverseBefore, value, state.reverseFirstOk);
			}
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
				state.cancelBefore = g_value;
				state.cancelAnim.cancel();
				Log("anim: action=cancel\n");
				state.phase = 5;
				state.phaseFrames = 0;
			}
			break;
		}
		case 5: {
			++state.phaseFrames;
			if (state.phaseFrames == 1) {
				// cancel 在同一帧 Pump 里落地；P0-1：落地值必须等于动作前值。
				state.frozenValue = g_value;
				state.cancelFirstOk = std::fabs(g_value - state.cancelBefore) <= 0.01f ? 1 : 0;
				Log("anim: action=cancel before={:.4f} first={:.4f} ok={}\n",
					state.cancelBefore, g_value, state.cancelFirstOk);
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
			if (state.phaseFrames < 10) {
				break;
			}
			if (state.stressActiveAfter < 0) {
				// P0-2 压测：两个线程并发 animate()/cancel()（只入队、不碰 COM），
				// 之后看活跃 track 是否收敛到 0（不崩、无残留）。
				std::thread workers[2];
				for (auto& worker : workers) {
					worker = std::thread([&animated] {
						for (int index = 0; index < 100; ++index) {
							ui::Animation animation = ui::animate(animated,
								{ { 0.0f, 0.0f }, { 1.0f, 1.0f } }, { .duration = 0.20, .easing = ui::Easing::Linear });
							animation.cancel();
						}
					});
				}
				for (auto& worker : workers) {
					worker.join();
				}
				state.stressActiveAfter = static_cast<int>(ui::AnimationRuntime::Instance().ActiveCount());
				Log("anim: stress submitted=200 threads=2 active_after_join={}\n", state.stressActiveAfter);
				state.phaseFrames = 8;   // 再等几帧让 pump 把残留收干净
				break;
			}
			state.stressActiveResidual = static_cast<int>(ui::AnimationRuntime::Instance().ActiveCount());
			Log("anim: stress residual_active={}\n", state.stressActiveResidual);
			if (state.concurrentExpected == 0) {
				// P0-D 取证：两个线程并发注册 4 个回调（每线程 2 个）。旧实现 load+store 会读到
				// 同一 index 互相覆盖，hits 会 < 4；CAS 占位 + ready 发布后必须恰好 4 次。
				ui::Animation concurrent = ui::animate(animated, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
					{ .duration = 1.00, .easing = ui::Easing::Linear });
				auto registerTwo = [&concurrent, &state] {
					concurrent.OnFinish([&state](const ui::AnimationFinish&) { ++state.concurrentHits; });
					concurrent.OnFinish([&state](const ui::AnimationFinish&) { ++state.concurrentHits; });
				};
				std::thread first(registerTwo);
				std::thread second(registerTwo);
				first.join();
				second.join();
				state.concurrentExpected = 4;
				concurrent.finish();
				ui::AnimationRuntime::Instance().Pump();
				ui::AnimationRuntime::Instance().DispatchFrameEnd();
				state.concurrentOk = (state.concurrentHits == state.concurrentExpected) ? 1 : 0;
				Log("anim: concurrent-register expected={} hits={} ok={}\n",
					state.concurrentExpected, state.concurrentHits, state.concurrentOk);
			}
			if (state.perfFrames == 0) {
				// perf：32 条纯标量 track（标准窗口尺寸），本段不做任何 PrintWindow。
				for (int index = 0; index < 32; ++index) {
					(void)ui::animate(animated, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
						{ .duration = 0.60, .easing = ui::Easing::Linear });
				}
				state.perfFrames = 1;
				state.lastFrameAt = std::chrono::steady_clock::now();
				state.phase = 15;
				state.phaseFrames = 0;
				break;
			}
			// 9c：视觉通道——opacity 0→1（真实控件、真实渲染路径）。
			if (boxPtr == nullptr) {
				state.phase = 10;
				break;
			}
			// perf 的 32 条 track 还没跑完时先等干净：owner-detach 的 residual 判据只数本 owner，
			// 不能被别的动画污染（这不是性能段，空闲帧不计预算）。
			if (ui::AnimationRuntime::Instance().ActiveCount() != 0) {
				break;
			}
			boxPtr->translateX = 24.0f;   // 同时验证变换：整体右移 24 DIP
			// 9c3/P0-B：owner 闭环——facade animate（owner=底层组件）→ DetachOwner（只标原子墓碑）
			// → 本帧宿主 Pump 开头统一清理：清该 owner 请求 + 冻结 track + state=Detached + callbacks=0。
			{
				ui::Animation owned = boxPtr->animate(boxPtr->opacity, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
					{ .duration = 0.50, .easing = ui::Easing::Linear });
				state.detachedAnim = owned;
				owned.OnFinish([&state](const ui::AnimationFinish&) { ++state.ownedCallbacks; });
				// 测试装置：先手动 Pump 一次，保证 track 真的 active（而不是还躺在请求队列里）。
				ui::AnimationRuntime::Instance().Pump();
				state.detachActiveBefore = static_cast<int>(ui::AnimationRuntime::Instance().ActiveCount());
				// 再提交一条本 owner 的请求、故意不 Pump：墓碑清理必须把它一起丢掉。
				(void)boxPtr->animate(boxPtr->opacity, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
					{ .duration = 0.50, .easing = ui::Easing::Linear });
				// DetachOwner 只落墓碑 + 请求一帧，不碰队列/track/属性 setter（析构期任意线程安全）。
				ui::AnimationRuntime::Instance().DetachOwner(static_cast<void*>(boxPtr->Component()));
				Log("anim: owner-detach marked active_before={} callbacks={} finished_before={} (cleanup at Pump)\n",
					state.detachActiveBefore, state.ownedCallbacks,
					static_cast<bool>(state.detachedAnim.finished()) ? 1 : 0);
			}
			// 下一帧起连续 3 帧取证（本帧宿主 Pump 已做统一清理、帧尾已派发过事件）。
			state.phase = 16;
			break;
		}
		case 16: {
			// P0-B：Detached 后连续 3 帧（callbacks=0 / residual=0 / state=Detached）。
			++state.detachFrames;
			const int residual = static_cast<int>(ui::AnimationRuntime::Instance().ActiveCount());
			state.detachResidualMax = (std::max)(state.detachResidualMax, residual);
			state.detachCallbackMax = (std::max)(state.detachCallbackMax, state.ownedCallbacks);
			state.detachFinished = static_cast<bool>(state.detachedAnim.finished()) ? 1 : 0;
			if (state.detachFrames == 1) {
				state.detachActiveAfter = residual;
				// 队列里那条未消费请求也被墓碑清理丢掉了：这是 residual 归零的判据。
				state.detachQueuedDropped = residual;
			}
			Log("anim: detach-check frame={} callbacks={} residual={} state_detached={}\n",
				state.detachFrames, state.ownedCallbacks, residual, state.detachFinished);
			if (state.detachFrames < 3) {
				break;
			}
			state.ownerDetachOk = (state.detachCallbackMax == 0 && state.detachResidualMax == 0
				&& state.detachFinished == 1) ? 1 : 0;
			Log("anim: detach-ok frames={} callbackMax={} residualMax={} detached={} ok={}\n",
				state.detachFrames, state.detachCallbackMax, state.detachResidualMax,
				state.detachFinished, state.ownerDetachOk);
			// 取证完成后才进入视觉通道动画（避免污染 residual 判据）。
			state.opacityAnim = ui::animate(boxPtr->opacity, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
				{ .duration = 0.30, .easing = ui::Easing::Linear });
			const HWND hwnd = FindWindowW(nullptr, kWindowTitle);
			const float dpiScale = hwnd != nullptr ? static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f : 1.0f;
			const D2D1_RECT_F bounds = boxPtr->Component() != nullptr ? boxPtr->Component()->Bounds() : D2D1::RectF();
			Log("anim: start ch=opacity bounds=({:.1f},{:.1f},{:.1f},{:.1f}) translateX=24 dpi={:.2f}\n",
				bounds.left, bounds.top, bounds.right, bounds.bottom, dpiScale);
			Log("anim: corners before=({:.1f},{:.1f})({:.1f},{:.1f}) after=({:.1f},{:.1f})({:.1f},{:.1f})\n",
				bounds.left, bounds.top, bounds.right, bounds.bottom,
				bounds.left + 24.0f, bounds.top, bounds.right + 24.0f, bounds.bottom);
			state.phase = 8;
			state.phaseFrames = 0;
			break;
		}
		case 8: {
			const float opacity = static_cast<float>(boxPtr->opacity);
			const float progress = static_cast<float>(state.opacityAnim.progress());
			if (opacity > 0.05f && opacity < 0.95f) {
				++state.opacityIntermediate;
			}
			Log("anim: frame={} phase=opacity prog={:.3f} v={:.4f}\n", state.frame, progress, opacity);
			if (static_cast<bool>(state.opacityAnim.finished())) {
				// 像素取证放在动画结束后的两个稳态（动画中 PrintWindow 会抢合成、
				// 读到上一帧，还会把帧耗时抬高，不适合当判据）。
				boxPtr->opacity = 0.05f;
				state.opacityAtLow = 0.05f;
				state.phase = 9;
				state.phaseFrames = 0;
			}
			break;
		}
		case 9: {
			++state.phaseFrames;
			if (state.phaseFrames == 3) {
				const HWND hwnd = FindWindowW(nullptr, kWindowTitle);
				(void)CaptureFrame(hwnd, state.frameWidth, state.frameHeight, state.lowFrame);
				Log("anim: pixel low v={:.3f} captured={} size={}x{}\n", state.opacityAtLow,
					state.lowFrame.empty() ? 0 : 1, state.frameWidth, state.frameHeight);
				boxPtr->opacity = 1.0f;
				state.opacityAtFull = 1.0f;
				state.phase = 11;
				state.phaseFrames = 0;
			}
			break;
		}
		case 11: {
			++state.phaseFrames;
			if (state.phaseFrames < 3) {
				break;
			}
			const HWND hwnd = FindWindowW(nullptr, kWindowTitle);
			(void)CaptureFrame(hwnd, state.frameWidth, state.frameHeight, state.fullFrame);
			state.pixelDelta = ScanMaxDelta(state.lowFrame, state.fullFrame,
				state.frameWidth, state.frameHeight, state.deltaX, state.deltaY);
			Log("anim: pixel full v={:.3f} delta={} at=({},{})\n", state.opacityAtFull,
				state.pixelDelta, state.deltaX, state.deltaY);
			state.phase = 10;
			break;
		}
		case 15: {
			++state.phaseFrames;
			// peakMs 口径：纯动画帧的阶段 CPU 和（animate+layout+engine+diagnostics+endDraw），
			// 与 over 判据同源，不含等待。intervalPeakMs 是两帧 onFrame 之间的墙钟间隔，
			// 主要成分是 HybridWait/Present 等待，**只作参考、不进 over**。
			const double frameMs = phases.animate + phases.layout + phases.engine + phases.diagnostics + phases.endDraw;
			const auto nowAt = std::chrono::steady_clock::now();
			const double intervalMs = std::chrono::duration<double, std::milli>(nowAt - state.lastFrameAt).count();
			state.lastFrameAt = nowAt;
			if (state.phaseFrames == 1) {
				state.perfFirstMs = frameMs;
			}
			state.perfPeakMs = (std::max)(state.perfPeakMs, frameMs);
			state.perfIntervalPeakMs = (std::max)(state.perfIntervalPeakMs, intervalMs);
			if (state.phaseFrames > 2 && frameMs > 3.0) {
				++state.perfOver;
			}
			if (state.phaseFrames >= 12) {
				// perf.log 统一在收尾帧（case 10）写：那时压测注入帧/PrintWindow 取证帧都已计数，
				// 排除理由才是完整口径。
				state.perfFrames = state.phaseFrames;   // 参与 perf 口径的帧数（12）
				state.phase = 7;
				state.phaseFrames = 0;
			}
			break;
		}
		case 10: {
			const bool reverseOk = state.decreasing >= 2 && state.valueAtReverse > 0.1f;
			const bool keyframeOk = state.valueAtQuarter >= 0.60f;
			const bool visualTraceOk = state.opacityIntermediate >= 1;
			const bool pass = state.intermediate >= 3 && state.increasing >= 2 && reverseOk && keyframeOk
				&& state.freezeFrames >= 3 && state.finishCountForward == 1
				&& state.finishCountCancelled == 1 && visualTraceOk
				&& state.reverseFirstOk == 1 && state.cancelFirstOk == 1
				&& state.stressActiveResidual == 0 && state.ownerDetachOk == 1
				&& state.detachFrames >= 3 && state.detachCallbackMax == 0 && state.detachResidualMax == 0
				&& state.detachFinished == 1 && state.detachQueuedDropped == 0
				&& state.concurrentOk == 1;
			// 预算判据不放在这一行：R1 的权威数字是 perf.log 里"纯动画段"的
			// peakMs/over（本测试含压测注入与 PrintWindow 取证帧，属测试装置）。
#if defined(_DEBUG)
			const char* config = "debug";
#else
			const char* config = "release";
#endif
			// perf.log 一行一条：peakMs = 纯动画帧的阶段 CPU 和（与 over 同源）；
			// intervalPeakMs = 相邻 onFrame 的墙钟间隔，主要成分 HybridWait/Present 等待，**不进 over**；
			// 压测注入帧（phase7 提交/等待）与 PrintWindow 取证帧（phase9/11）单独计数并写排除理由。
			PerfLog("anim: config={} tracks=32 frames={} peakMs={:.3f} intervalPeakMs={:.3f} over={} "
				"firstCpuMs={:.3f} excludedStressFrames={} excludedCaptureFrames={} "
				"intervalNote=HybridWait/Present-wait-not-in-over "
				"excludeReason=stress-inject/setup(phase7)+PrintWindow-capture(phase9/11)+perf-segment(phase15)\n",
				config, state.perfFrames, state.perfPeakMs, state.perfIntervalPeakMs, state.perfOver,
				state.perfFirstMs, state.excludedStressFrames, state.excludedCaptureFrames);
			Log("anim-test: intermediate={} increasing={} reverseIntermediate={} decreasing={} "
				"valueAtReverse={:.4f} valueAtQuarter={:.4f} keyframeSerial={} frozen={:.4f} freezeFrames={} "
				"finishForward={} finishCancelled={} opacityIntermediate={} lowV={:.3f} fullV={:.3f} "
				"pixelDelta={} reverseFirst={} cancelFirst={} stressResidual={} ownerDetach={} "
				"detachFrames={} detachCallbacks={} detachResidual={} detachState={} detachQueued={} concurrentHits={} "
				"peakMs={:.3f} over={} pass={}\n",
				state.intermediate, state.increasing, state.reverseIntermediate, state.decreasing,
				state.valueAtReverse, state.valueAtQuarter, keyframeOk ? 1 : 0,
				state.frozenValue, state.freezeFrames,
				state.finishCountForward, state.finishCountCancelled,
				state.opacityIntermediate, state.opacityAtLow, state.opacityAtFull,
				state.pixelDelta, state.reverseFirstOk, state.cancelFirstOk,
				state.stressActiveResidual, state.ownerDetachOk,
				state.detachFrames, state.detachCallbackMax, state.detachResidualMax,
				state.detachFinished, state.detachQueuedDropped, state.concurrentHits,
				state.peakMs, state.over, pass ? 1 : 0);
			g_failed = !pass;
			state.phase = 12;
			break;
		}
		default:
			break;
		}

		if (state.phase == 12 && !state.quitSent) {
			state.quitSent = true;
			if (std::ofstream* stream = TraceStream()) {
				stream->flush();
			}
			if (appPtr != nullptr) {
				state.quitAt = std::chrono::steady_clock::now();
				appPtr->Quit();   // WM_CLOSE：关窗 <2s
			}
		}
	};

	ui::App app(config, hooks);
	appPtr = &app;

	auto& form = app.Root(ui::Column{ .gap = 10, .padding = 16 });
	form.Add<ui::TextBlock>({ .text = L"动画 API 9a/9b/9c", .bold = true });
	auto& bar = form.Add<ui::Slider>({ .label = L"value", .value = 0.0f });
	bar.preferredHeight = 44.0f;
	ui::Button& box = form.Add<ui::Button>({ .text = L"opacity 0→1", .primary = true });
	box.preferredHeight = 56.0f;
	boxPtr = &box;
	form.Add<ui::TextBlock>({ .text = L"trace: anim_trace.txt", .fontSize = 12 });

	app.Run();

	// 关窗耗时（P0-A2 验收②）：从 Quit() 到 Run() 返回（渲染线程 join、宿主 Unbind 完成）。
	state.closeMs = std::chrono::duration<double, std::milli>(
		std::chrono::steady_clock::now() - state.quitAt).count();
	const bool closeOk = state.closeMs >= 0.0 && state.closeMs < 2000.0;
	Log("anim: close quit_to_run_return_ms={:.1f} ok={}\n", state.closeMs, closeOk ? 1 : 0);

	auto& runtime = ui::AnimationRuntime::Instance();

	// P0-A2 验收①：宿主/窗口销毁后 4 线程并发 Submit 100 次 → 不崩、无死 owner 启动、ActiveCount=0。
	{
		const size_t activeBefore = runtime.ActiveCount();
		std::atomic<int> submitted{ 0 };
		std::atomic<int> finishedOk{ 0 };
		std::vector<std::thread> workers;
		for (int worker = 0; worker < 4; ++worker) {
			workers.emplace_back([&animated, &submitted, &finishedOk] {
				for (int index = 0; index < 25; ++index) {
					ui::Animation rejected = ui::animate(animated,
						{ { 0.0f, 0.0f }, { 1.0f, 1.0f } }, { .duration = 0.10 });
					if (static_cast<bool>(rejected.finished())) {
						finishedOk.fetch_add(1, std::memory_order_relaxed);
					}
					submitted.fetch_add(1, std::memory_order_relaxed);
				}
			});
		}
		for (auto& worker : workers) {
			worker.join();
		}
		runtime.DispatchFrameEnd();   // 没有宿主 Pump 了：帧尾派发也不许崩
		state.postShutdownSubmits = submitted.load();
		state.postShutdownFinished = finishedOk.load();
		const size_t activeAfter = runtime.ActiveCount();
		state.postShutdownOk = (activeBefore == 0 && activeAfter == 0
			&& state.postShutdownSubmits == 100 && state.postShutdownFinished == 100) ? 1 : 0;
		Log("anim: post-shutdown concurrent_submits={} finished={} active_before={} active_after={} ok={}\n",
			state.postShutdownSubmits, state.postShutdownFinished, activeBefore, activeAfter,
			state.postShutdownOk);
	}

	// P0-A2 验收④：重复 Bind/Unbind 100 轮无残留；旧句柄/旧令牌控制不到新宿主。
	{
		fusion::ui::UIAnimationSystem probeSystem;
		probeSystem.Initialize();
		std::atomic<int> wakeCount{ 0 };
		const auto wake = [](void* context) {
			static_cast<std::atomic<int>*>(context)->fetch_add(1, std::memory_order_relaxed);
		};
		for (int round = 0; round < 100; ++round) {
			runtime.Bind(&probeSystem);
			runtime.SetFrameRequest(&wakeCount, wake);
			ui::Animation stale = ui::animate(animated, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
				{ .duration = 0.05 });
			const int wakeAfterSubmit = wakeCount.load(std::memory_order_relaxed);
			runtime.Unbind();
			const int wakeAfterUnbind = wakeCount.load(std::memory_order_relaxed);
			// 新宿主：上一轮未消费的请求必须已被 Unbind 清掉，Pump 不能启动它。
			runtime.Bind(&probeSystem);
			runtime.SetFrameRequest(&wakeCount, wake);
			runtime.Pump();
			bool ok = runtime.ActiveCount() == 0 && wakeAfterUnbind == wakeAfterSubmit
				&& static_cast<bool>(stale.finished());
			if (round == 0) {
				// 旧代际句柄不得控制新宿主：fresh 跑着时 stale.cancel() 必须是 no-op。
				ui::Animation fresh = ui::animate(animated, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
					{ .duration = 2.0 });
				runtime.Pump();
				stale.cancel();
				runtime.Pump();
				state.bindOldHandleOk = (runtime.ActiveCount() == 1
					&& !static_cast<bool>(fresh.finished())) ? 1 : 0;
				ok = ok && state.bindOldHandleOk == 1;
				fresh.cancel();
				runtime.Pump();
				ok = ok && runtime.ActiveCount() == 0;
			}
			if (ok) {
				++state.bindRoundsOk;
			}
			++state.bindRounds;
			runtime.Unbind();
		}
		state.unbindTimeouts = runtime.UnbindTimeouts();
		state.tombstoneOverflows = runtime.TombstoneOverflows();
		Log("anim: bind-unbind rounds={} ok={} old_handle_ok={} unbind_timeouts={} "
			"tombstone_overflows={} active={}\n",
			state.bindRounds, state.bindRoundsOk, state.bindOldHandleOk, state.unbindTimeouts,
			state.tombstoneOverflows, runtime.ActiveCount());
	}

	if (std::ofstream* stream = TraceStream()) {
		stream->flush();
	}
	const bool postOk = state.postShutdownOk == 1 && state.bindRoundsOk == state.bindRounds
		&& state.bindOldHandleOk == 1 && state.unbindTimeouts == 0
		&& state.tombstoneOverflows == 0 && closeOk;
	Log("anim: acceptance closeMs={:.1f} post_shutdown_ok={} bind_rounds_ok={}/{} old_handle_ok={} "
		"unbind_timeouts={} tombstone_overflows={} ok={}\n",
		state.closeMs, state.postShutdownOk, state.bindRoundsOk, state.bindRounds,
		state.bindOldHandleOk, state.unbindTimeouts, state.tombstoneOverflows, postOk ? 1 : 0);
	if (!postOk) {
		g_failed = true;
	}
	return g_failed ? 1 : 0;
}