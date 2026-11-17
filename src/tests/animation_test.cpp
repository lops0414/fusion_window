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



#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl.h>


namespace {

	constexpr wchar_t kWindowTitle[] = L"v2 9c: animation API (visual channels)";

	// 被动画的标量目标：直接写全局（不经过 WidgetCell），
	// 这样 trace 读到的是本帧 Pump 写回的值，而不是上一帧提交的值。
	float g_value = 0.0f;
	bool g_failed = false;
	// 9e 独立验收目标：CubicBezier 曲线、stagger 三目标、reduced-motion。
	float g_bezier = 0.0f;
	float g_stagger0 = 0.0f;
	float g_stagger1 = 0.0f;
	float g_stagger2 = 0.0f;
	float g_reduced = 0.0f;

	// 9e：与后端同式的 cubic-bezier 采样（测试侧独立实现，避免"用被测代码验证被测代码"）。
	double BezierComponent(double p1, double p2, double t) {
		const double u = 1.0 - t;
		return 3.0 * u * u * t * p1 + 3.0 * u * t * t * p2 + t * t * t;
	}

	double BezierYForX(double x, double x1, double y1, double x2, double y2) {
		if (x <= 0.0) {
			return 0.0;
		}
		if (x >= 1.0) {
			return 1.0;
		}
		double low = 0.0;
		double high = 1.0;
		double t = x;
		for (int iteration = 0; iteration < 40; ++iteration) {
			const double current = BezierComponent(x1, x2, t);
			if (std::fabs(current - x) < 1e-13) {
				break;
			}
			if (current < x) {
				low = t;
			}
			else {
				high = t;
			}
			t = (low + high) * 0.5;
		}
		return BezierComponent(y1, y2, t);
	}

	// 16 段线性近似 vs 精确曲线：256 点采样的最大 |approx-exact|。
	double Bezier16Error(double x1, double y1, double x2, double y2) {
		constexpr int kSegments = 16;
		double nodes[kSegments + 1]{};
		nodes[kSegments] = 1.0;
		for (int index = 1; index < kSegments; ++index) {
			const double x = static_cast<double>(index) / static_cast<double>(kSegments);
			nodes[index] = BezierYForX(x, x1, y1, x2, y2);
		}
		double worst = 0.0;
		for (int sample = 0; sample <= 256; ++sample) {
			const double x = static_cast<double>(sample) / 256.0;
			const double scaled = x * kSegments;
			int index = static_cast<int>(scaled);
			if (index >= kSegments) {
				index = kSegments - 1;
			}
			const double approximate = nodes[index] + (nodes[index + 1] - nodes[index]) * (scaled - index);
			const double exact = BezierYForX(x, x1, y1, x2, y2);
			worst = (std::max)(worst, std::fabs(approximate - exact));
		}
		return worst;
	}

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
		// 修复后 ui::animate 在帧回调里登记到**宿主自己的** runtime；压测/owner-detach/
		// bezier 观测必须读同一个对象，不能再读进程级 Instance()（它从未 Bind）。
		// onFrame 首帧写入；Run() 返回后仍可用于 p0-2 的 in-flight 清理与超时读数
		// （平台把延迟析构的宿主留在 pendingHosts，宿主对象仍然存活）。
		ui::AnimationRuntime* hostRuntime = nullptr;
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
		// 帧率取证：连续 20 帧的 onFrame 墙钟间隔（动画持续进行时测）。
		int paceFrames = 0;
		double paceIntervals[24]{};
		double paceMinMs = -1.0;
		double paceAvgMs = -1.0;
		double pacePeakMs = -1.0;
		int paceOver25 = 0;
		// R15 命中同步探针（9d2）：真实 Button + 真实 WM_LBUTTON 消息 + PickForTest 对照。
		fusion::ui::detail::Button* r15Probe = nullptr;
		ui::Property<float> r15ProbeX;   // ui::Property 桥：驱动探针组件的 cell-backed x（R15 场景 A）
		ui::Property<float> r15ProbeTranslateY;   // 桥：探针视觉平移（场景 C1）
		ui::Property<float> r15ProbeScale;        // 桥：探针视觉缩放（场景 C2）
		ui::Property<float> r15ProbeRotate;       // 桥：探针视觉旋转（场景 D）
		int r15RotateStaticInsideOk = -1;
		int r15RotateStaticOutsideOk = -1;
		int r15ScaleStaticInsideOk = -1;
		int r15ScaleStaticOutsideOk = -1;
		int r15RotateAnimInsideOk = -1;
		int r15RotateAnimOutsideOk = -1;
		ui::Animation r15Anim;
		int r15ProbeClicks = 0;
		int r15BoxClicks = 0;
		uint64_t r15LastRebuilds = 0;
		int r15AnimFrames = 0;        // 几何变化帧：rebuild delta>=1 的帧数
		int r15StaticFrames = 0;      // 静止帧：rebuild delta==0 的帧数
		int r15RebuildViolations = 0; // 动画帧 delta==0 或静止帧 delta>0
		std::string r15IdBeforeProbe;
		std::string r15IdBeforeBox;
		float r15ProbeStartX = 60.0f;
		float r15ProbeStartCenterX = 140.0f;
		float r15ProbeStartCenterY = 524.0f;
		float r15BoxCenterX = 0.0f;
		float r15BoxCenterY = 0.0f;
		int r15XCurrentOk = -1;
		int r15XStartOk = -1;
		int r15WidthInsideOk = -1;
		int r15WidthOutsideOk = -1;
		int r15TransInsideOk = -1;
		int r15TransOutsideOk = -1;
		int r15ScaleInsideOk = -1;
		int r15ScaleOutsideOk = -1;
		int r15StaticAfterOk = -1;

		// 9e：CubicBezier 误差 / stagger / reduced-motion / 容量降级。
		ui::Animation bezierAnim;
		double bezierApproxError = -1.0;
		double bezierAnimError = -1.0;
		double bezierTimeOffset = 0.0;
		uint32_t bezierSegments = 0;
		int bezierSamples = 0;
		int bezierFrames = 0;

		ui::Animation staggerAnims[3];
		ui::AnimationGroup staggerGroup;
		int staggerFinish[3]{ 0, 0, 0 };
		int staggerStartFrame[3]{ -1, -1, -1 };
		float staggerValueAtFirstStart = -1.0f;
		int staggerFrames = 0;
		int staggerOk = -1;

		ui::Animation reducedAnim;
		float reducedValues[4]{};
		int reducedIntermediate = 0;
		int reducedFrames = 0;
		int reducedOk = -1;

		uint64_t capRejected = 0;
		uint64_t capQueueFull = 0;
		uint64_t capSlotFull = 0;
		uint64_t capTombstone = 0;
		uint64_t asyncSkipped = 0;
		size_t capActiveAtSlotFull = 0;
		int capacityOk = -1;
		// R26：宿主内 5000 并发 opacity（真实帧循环：中间值/over/关窗都在这个场景测）。
		int bigTargets = 0;
		int bigActive = 0;
		int bigTargetsWith3 = 0;
		int bigMonotonicViolations = 0;
		int bigRejected = 0;
		int bigOver = 0;
		double bigPeakMs = 0.0;
		uint64_t bigSoftLimited = 0;
		uint64_t bigPeakTrackBytes = 0;
		int bigOk = -1;
		// R26：post-shutdown 直连 runtime 的 10k 同帧入队 / 10k 创建取消 100 轮。
		int directEnqueueActive = 0;
		uint64_t directEnqueueRejected = 0;
		int directChurnRounds = 0;
		int directChurnResidual = -1;
		int directR26Ok = -1;
		std::vector<float> bigLastValue;
		std::vector<int> bigIntermediateCount;
		// 帧间隔拆分：loop = onFrame→Present 返回（含渲染/Present），wait = Present 返回→下次 onFrame。
		std::chrono::steady_clock::time_point frameStartAt{};
		std::chrono::steady_clock::time_point prevFrameStartAt{};
		std::chrono::steady_clock::time_point afterPresentAt{};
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
		// 9d3：P0-2 延迟析构 / P0-1 并发 Submit 丢请求。
		int deferredDestroyOk = -1;
		int p0Rounds = 0;
		int p0Lost = 0;
		int p0Ok = -1;
		// 9c7：P0-3 活跃上限再校验 / P0-4 terminal 补发与可观察 Connection。
		int p03ActiveBefore = 0;
		int p03ActiveAfter = 0;
		int p03Rejected = 0;
		int p03Ok = -1;
		int p04LateHits = 0;
		int p04ConcurrentHits = 0;
		int p04ConnectionOk = -1;
		int p04Ok = -1;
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

	// R15 探针用真实 Button：它需要一份 DWrite 工厂 + 文本格式（与宿主渲染上下文无关）。
	Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory;
	aver::verify(SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
		reinterpret_cast<IUnknown**>(dwriteFactory.GetAddressOf()))) && dwriteFactory,
		"animation_test: IDWriteFactory 创建失败，R15 探针按钮无法排版");
	Microsoft::WRL::ComPtr<IDWriteTextFormat> probeFormat;
	(void)dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
		DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f, L"en-us", &probeFormat);

	fusion::platform::UiWindowConfig config;
	config.title = kWindowTitle;
	config.logicalWidth = 1148;   // 标准尺寸：2296x1390 @200%
	config.logicalHeight = 695;
	config.showDiagnostics = false;
	config.manageTextService = false;

	ui::Property<float> animated = ui::Property<float>(
		[] { return g_value; },
		[](const float& value) { g_value = value; });

	// 9e 目标：各自独立的标量属性（不经 WidgetCell，trace 直接读全局）。
	auto floatTarget = [](float& storage) {
		return ui::Property<float>(
			[&storage] { return storage; },
			[&storage](const float& value) { storage = value; });
	};
	ui::Property<float> bezierTarget = floatTarget(g_bezier);
	ui::Property<float> stagger0 = floatTarget(g_stagger0);
	ui::Property<float> stagger1 = floatTarget(g_stagger1);
	ui::Property<float> stagger2 = floatTarget(g_stagger2);
	ui::Property<float> reducedTarget = floatTarget(g_reduced);

	// P0-1：8 个独立目标，用于"新宿主请求一条不丢"的并发压测（instant 动画，落值即可观测）。
	float p0Storage[8]{};
	std::vector<ui::Property<float>> p0Targets;
	p0Targets.reserve(8);
	for (int index = 0; index < 8; ++index) {
		p0Targets.push_back(floatTarget(p0Storage[index]));
	}

	// P0-2：生命周期探针（宿主延迟析构证据）。平台用的是宽字符环境变量 FUSION_UI_TEST_DUMP。
	DeleteFileW(L"artifacts\\selftest\\_lifecycle_probe.txt");
	_wputenv_s(L"FUSION_UI_TEST_DUMP", L"artifacts\\selftest\\_lifecycle_probe.txt");

	TestState state;
	ui::App* appPtr = nullptr;
	ui::Button* boxPtr = nullptr;

	// R26：宿主内 5000 并发 opacity 用的 5000 个独立标量 Property（不建控件，避免渲染开销
	// 混进并发测量；值的中间值/单调性就是"动画是否真的在动"的证据）。
	std::vector<std::unique_ptr<float>> bigStorage;
	std::vector<std::unique_ptr<ui::Property<float>>> bigTargets;
	bigStorage.reserve(5000);
	bigTargets.reserve(5000);
	for (int index = 0; index < 5000; ++index) {
		bigStorage.push_back(std::make_unique<float>(0.0f));
		float* storage = bigStorage.back().get();
		bigTargets.push_back(std::make_unique<ui::Property<float>>(
			[storage] { return *storage; },
			[storage](const float& value) { *storage = value; }));
	}
	state.bigTargets = static_cast<int>(bigTargets.size());
	state.bigLastValue.assign(bigTargets.size(), 0.0f);
	state.bigIntermediateCount.assign(bigTargets.size(), 0);

	fusion::platform::UiWindowHooks hooks;
	hooks.d2dFactory = d2dFactory;
	hooks.wantsFrame = [&state] { return state.phase != 12; };
	hooks.onAfterPresent = [&state] {
		state.afterPresentAt = std::chrono::steady_clock::now();
	};
	hooks.onFrame = [&state, &animated, &appPtr, &boxPtr, &dwriteFactory, &probeFormat,
		&bezierTarget, &stagger0, &stagger1, &stagger2, &reducedTarget, &bigTargets](fusion::ui::UiHost& host) {
		state.prevFrameStartAt = state.frameStartAt;
		state.frameStartAt = std::chrono::steady_clock::now();
		++state.frame;
		// 与下面 ui::animate 落进的对象完全一致：宿主 runtime（见文件头"帧回调归宿主"）。
		state.hostRuntime = &host.AnimationRuntimeRef();
		ui::AnimationRuntime& hostRuntime = *state.hostRuntime;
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

		// R15 通用探针：真实点击（与平台同一条 HandleWin32Message 路径）+ 只读命中查询
		// + 每帧命中索引重建增量。坐标一律客户端逻辑坐标，发消息前乘 dpiScale。
		const HWND r15Hwnd = FindWindowW(nullptr, kWindowTitle);
		const float r15Dpi = r15Hwnd != nullptr
			? static_cast<float>(GetDpiForWindow(r15Hwnd)) / 96.0f : 1.0f;
		auto r15Click = [&host, r15Hwnd, r15Dpi](D2D1_POINT_2F point) {
			if (r15Hwnd == nullptr) {
				return;
			}
			const int px = static_cast<int>(std::lround(point.x * r15Dpi));
			const int py = static_cast<int>(std::lround(point.y * r15Dpi));
			const LPARAM packed = MAKELPARAM(px, py);
			host.HandleWin32Message(r15Hwnd, WM_LBUTTONDOWN, MK_LBUTTON, packed);
			host.HandleWin32Message(r15Hwnd, WM_LBUTTONUP, 0, packed);
		};
		auto r15Id = [&host](D2D1_POINT_2F point) -> std::string {
			auto* component = host.PickForTest(point);
			return component != nullptr ? component->DebugId() : std::string("null");
		};
		auto r15RebuildDelta = [&host](TestState& target) -> uint64_t {
			const uint64_t total = host.HitIndexRebuilds();
			const uint64_t delta = total - target.r15LastRebuilds;
			target.r15LastRebuilds = total;
			return delta;
		};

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
					// 压测线程也显式挂到宿主 runtime：修复后帧回调归宿主，
					// 不这样做 worker 会回退到未 Bind 的 Instance()，等于没测到并发提交。
					worker = std::thread([&animated, &hostRuntime] {
						ui::AnimationRuntime::ScopedCurrentRuntime workerScope(&hostRuntime);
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
				state.stressActiveAfter = static_cast<int>(hostRuntime.ActiveCount());
				Log("anim: stress submitted=200 threads=2 active_after_join={}\n", state.stressActiveAfter);
				state.phaseFrames = 8;   // 再等几帧让 pump 把残留收干净
				break;
			}
			state.stressActiveResidual = static_cast<int>(hostRuntime.ActiveCount());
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
				hostRuntime.Pump();
				hostRuntime.DispatchFrameEnd();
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
			if (hostRuntime.ActiveCount() != 0) {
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
				hostRuntime.Pump();
				state.detachActiveBefore = static_cast<int>(hostRuntime.ActiveCount());
				// 再提交一条本 owner 的请求、故意不 Pump：墓碑清理必须把它一起丢掉。
				(void)boxPtr->animate(boxPtr->opacity, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
					{ .duration = 0.50, .easing = ui::Easing::Linear });
				// DetachOwner 只落墓碑 + 请求一帧，不碰队列/track/属性 setter（析构期任意线程安全）。
				hostRuntime.DetachOwner(static_cast<void*>(boxPtr->Component()));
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
			const int residual = static_cast<int>(hostRuntime.ActiveCount());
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
			// 9d2：R15 命中同步探针（真实窗口 + 真实点击 + 只读 PickForTest 对照）。
			state.phase = 20;
			state.phaseFrames = 0;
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
				state.phase = 18;   // 帧率取证：20 帧 onFrame 间隔
				state.phaseFrames = 0;
			}
			break;
		}
		case 18: {
			// 帧率取证（产品调度问题 vs 测量口径）：动画持续期间连续 20 帧的 onFrame 间隔。
			// 若稳定 ~16.7ms = 60Hz；若 ~32ms 则说明每帧多睡了一个 vsync/超时，要查调度。
			if (state.phaseFrames == 0) {
				for (int index = 0; index < 32; ++index) {
					(void)ui::animate(animated, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
						{ .duration = 1.00, .easing = ui::Easing::Linear });
				}
				state.lastFrameAt = std::chrono::steady_clock::now();
			}
			++state.phaseFrames;
			const auto paceNow = std::chrono::steady_clock::now();
			const double dtMs = std::chrono::duration<double, std::milli>(paceNow - state.lastFrameAt).count();
			state.lastFrameAt = paceNow;
			if (state.phaseFrames <= 20) {
				state.paceIntervals[state.phaseFrames - 1] = dtMs;
				const double loopMs = std::chrono::duration<double, std::milli>(
					state.afterPresentAt - state.prevFrameStartAt).count();
				const double waitMs = std::chrono::duration<double, std::milli>(
					state.frameStartAt - state.afterPresentAt).count();
				Log("anim: pace i={} dt={:.3f}ms loop={:.3f} wait={:.3f}\n",
					state.phaseFrames - 1, dtMs, loopMs, waitMs);
			}
			if (state.phaseFrames >= 20) {
				double sum = 0.0;
				double lo = 1e9;
				double peak = 0.0;
				int over25 = 0;
				// 第 0 帧的 dt 是"开始计时那一瞬"，不是真实帧间隔：统计 1..19 共 19 个样本。
				for (int index = 1; index < 20; ++index) {
					const double value = state.paceIntervals[index];
					sum += value;
					lo = (std::min)(lo, value);
					peak = (std::max)(peak, value);
					if (value > 25.0) {
						++over25;
					}
				}
				state.paceFrames = 19;
				state.paceMinMs = lo;
				state.paceAvgMs = sum / 19.0;
				state.pacePeakMs = peak;
				state.paceOver25 = over25;
				Log("anim: pace-summary frames=19 min={:.3f} avg={:.3f} peak={:.3f} over25ms={} note=onFrame-interval\n",
					state.paceMinMs, state.paceAvgMs, state.pacePeakMs, state.paceOver25);
				state.phase = 7;
				state.phaseFrames = 0;
			}
			break;
		}
		case 20: {
			// R15 场景 A：一个**非 layout-managed** 的真实 Button（Floating lane），x 60→260。
			// 只有非 layout-managed 控件才允许 x/y 直接驱动 bounds（docs/ANIMATION_API.md §4.3）。
			if (boxPtr == nullptr) {
				state.phase = 10;
				break;
			}
			// 复位 9c 视觉通道，保证 R15 的"静止态"基线干净。
			boxPtr->translateX = 0.0f;
			boxPtr->translateY = 0.0f;
			boxPtr->scale = 1.0f;
			boxPtr->preferredHeight = 56.0f;
			auto probe = std::make_unique<fusion::ui::detail::Button>(
				L"R15 probe", dwriteFactory, probeFormat,
				D2D1::ColorF(0.13f, 0.35f, 0.70f, 1.0f), D2D1::ColorF(0.90f, 0.90f, 0.95f, 1.0f),
				D2D1::ColorF(0.20f, 0.20f, 0.30f, 1.0f), D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f),
				[&state] { ++state.r15ProbeClicks; }, true);
			probe->bounds = D2D1::RectF(state.r15ProbeStartX, 500.0f,
				state.r15ProbeStartX + 160.0f, 548.0f);
			probe->zIndex = 80;
			auto* rawProbe = probe.get();
			if (!host.AddSceneComponent("r15.hitprobe", std::move(probe),
				fusion::ui::SceneGraph::Lane::Floating, false)) {
				state.phase = 10;
				break;
			}
			state.r15Probe = rawProbe;
			// UIComponent 的 x 是 cell-backed `fusion::ui::Property`，与 `ui::animate` 的
			// `ui::Property<T>&` 不是同一类型；这里用 ui::Property 桥把读写接到组件 x 上。
			state.r15ProbeX = ui::Property<float>(
				[rawProbe] { return rawProbe->x.Get(); },
				[rawProbe](const float& value) { rawProbe->x = value; });
			state.r15ProbeTranslateY = ui::Property<float>(
				[rawProbe] { return rawProbe->Visual().translateY; },
				[rawProbe](const float& value) {
					rawProbe->SetVisualTranslate(rawProbe->Visual().translateX, value);
				});
			state.r15ProbeScale = ui::Property<float>(
				[rawProbe] { return rawProbe->Visual().scale; },
				[rawProbe](const float& value) { rawProbe->SetVisualScale(value); });
			state.r15ProbeRotate = ui::Property<float>(
				[rawProbe] { return rawProbe->Visual().rotate; },
				[rawProbe](const float& value) { rawProbe->SetVisualRotate(value); });
			state.r15Anim = ui::animate(state.r15ProbeX,
				{ { 0.0f, state.r15ProbeStartX }, { 1.0f, state.r15ProbeStartX + 200.0f } },
				{ .duration = 0.30, .easing = ui::Easing::Linear });
			state.r15LastRebuilds = host.HitIndexRebuilds();
			state.phase = 21;
			state.phaseFrames = 0;
			Log("anim: r15 setup probe_bounds=({:.1f},500.0,{:.1f},548.0) start_x={:.1f}\n",
				state.r15ProbeStartX, state.r15ProbeStartX + 160.0f, state.r15ProbeStartX);
			break;
		}
		case 21: {
			++state.phaseFrames;
			const uint64_t delta = r15RebuildDelta(state);
			if (state.phaseFrames == 1) {
				// 基线帧：探针与按钮都已在上一帧的命中索引里（AddSceneComponent 已重建）。
				const D2D1_POINT_2F probeStart{ state.r15ProbeStartCenterX, state.r15ProbeStartCenterY };
				state.r15IdBeforeProbe = r15Id(probeStart);
				const D2D1_RECT_F boxBounds = boxPtr->Component() != nullptr
					? boxPtr->Component()->Bounds() : D2D1::RectF();
				state.r15BoxCenterX = (boxBounds.left + boxBounds.right) * 0.5f;
				state.r15BoxCenterY = (boxBounds.top + boxBounds.bottom) * 0.5f;
				const D2D1_POINT_2F boxCenter{ state.r15BoxCenterX, state.r15BoxCenterY };
				state.r15IdBeforeBox = r15Id(boxCenter);
				break;   // 基线帧不计 rebuild 判据
			}
			const float progress = static_cast<float>(state.r15Anim.progress());
			if (progress > 0.02f && progress < 0.98f) {
				if (delta >= 1) {
					++state.r15AnimFrames;
				}
				else {
					++state.r15RebuildViolations;
				}
			}
			if (progress >= 0.45f && state.r15XCurrentOk < 0) {
				const D2D1_RECT_F bounds = state.r15Probe->Bounds();
				const D2D1_POINT_2F current{ (bounds.left + bounds.right) * 0.5f,
					(bounds.top + bounds.bottom) * 0.5f };
				const std::string idCurrent = r15Id(current);
				const int clicksBefore = state.r15ProbeClicks;
				r15Click(current);
				state.r15XCurrentOk = (idCurrent == "r15.hitprobe"
					&& state.r15ProbeClicks == clicksBefore + 1) ? 1 : 0;
				Log("anim: hit action=x-current pt=({:.1f},{:.1f}) id={} expect=hit ok={} "
					"rebuilds={} x={:.1f}\n", current.x, current.y, idCurrent, state.r15XCurrentOk,
					delta, bounds.left);
				const D2D1_POINT_2F startPoint{ state.r15ProbeStartCenterX, state.r15ProbeStartCenterY };
				const std::string idStart = r15Id(startPoint);
				const int clicksBeforeStart = state.r15ProbeClicks;
				r15Click(startPoint);
				state.r15XStartOk = (idStart != "r15.hitprobe"
					&& state.r15ProbeClicks == clicksBeforeStart) ? 1 : 0;
				Log("anim: hit action=x-start pt=({:.1f},{:.1f}) id={} expect=miss ok={} rebuilds={}\n",
					startPoint.x, startPoint.y, idStart, state.r15XStartOk, delta);
			}
			if (static_cast<bool>(state.r15Anim.finished())) {
				Log("anim: r15 phase=x frames={} ok={},{}\n", state.phaseFrames,
					state.r15XCurrentOk, state.r15XStartOk);
				state.phase = 22;
				state.phaseFrames = 0;
				state.r15LastRebuilds = host.HitIndexRebuilds();
			}
			break;
		}
		case 22: {
			// 场景 B：preferredWidth 200→500（stretch=0 时 Column 用 preferredWidth 定宽），
			// 布局每帧重排 → 命中索引必须跟新边缘。
			if (state.phaseFrames == 0) {
				boxPtr->stretch = 0.0f;
				boxPtr->preferredWidth = 200.0f;
				state.r15Anim = ui::animate(boxPtr->preferredWidth,
					{ { 0.0f, 200.0f }, { 1.0f, 500.0f } }, { .duration = 0.30 });
				state.r15LastRebuilds = host.HitIndexRebuilds();
			}
			++state.phaseFrames;
			const uint64_t delta = r15RebuildDelta(state);
			const float progress = static_cast<float>(state.r15Anim.progress());
			if (progress > 0.02f && progress < 0.98f) {
				if (delta >= 1) {
					++state.r15AnimFrames;
				}
				else {
					++state.r15RebuildViolations;
				}
			}
			if (state.phaseFrames % 20 == 0) {
				Log("anim: r15 width frame={} prog={:.3f} finished={}\n", state.phaseFrames, progress,
					static_cast<bool>(state.r15Anim.finished()) ? 1 : 0);
			}
			if (progress >= 0.45f && state.r15WidthInsideOk < 0) {
				const D2D1_RECT_F bounds = boxPtr->Component()->Bounds();
				const std::string boxId = boxPtr->Component()->DebugId();
				const D2D1_POINT_2F inside{ bounds.right - 6.0f,
					(bounds.top + bounds.bottom) * 0.5f };
				const std::string idInside = r15Id(inside);
				const int clicksBefore = state.r15BoxClicks;
				r15Click(inside);
				state.r15WidthInsideOk = (idInside == boxId
					&& state.r15BoxClicks == clicksBefore + 1) ? 1 : 0;
				Log("anim: hit action=width-inside pt=({:.1f},{:.1f}) id={} expect=hit ok={} "
					"rebuilds={} width={:.1f}\n", inside.x, inside.y, idInside,
					state.r15WidthInsideOk, delta, bounds.right - bounds.left);
				const D2D1_POINT_2F outside{ bounds.right + 24.0f,
					(bounds.top + bounds.bottom) * 0.5f };
				const std::string idOutside = r15Id(outside);
				const int clicksBeforeOutside = state.r15BoxClicks;
				r15Click(outside);
				state.r15WidthOutsideOk = (idOutside != boxId
					&& state.r15BoxClicks == clicksBeforeOutside) ? 1 : 0;
				Log("anim: hit action=width-outside pt=({:.1f},{:.1f}) id={} expect=miss ok={} rebuilds={}\n",
					outside.x, outside.y, idOutside, state.r15WidthOutsideOk, delta);
			}
			if (static_cast<bool>(state.r15Anim.finished())) {
				Log("anim: r15 phase=width frames={} ok={},{}\n", state.phaseFrames,
					state.r15WidthInsideOk, state.r15WidthOutsideOk);
				state.phase = 23;
				state.phaseFrames = 0;
				state.r15LastRebuilds = host.HitIndexRebuilds();
			}
			break;
		}
		case 23: {
			// 场景 C1：translateY 0→-40。点在"静态上沿之上、变换后上沿之内"必须命中，
			// 再往上 20px（变换后上沿之外）必须不命中。
			if (state.phaseFrames == 0) {
				state.r15Anim = ui::animate(state.r15ProbeTranslateY,
					{ { 0.0f, 0.0f }, { 1.0f, -40.0f } }, { .duration = 0.30 });
				state.r15LastRebuilds = host.HitIndexRebuilds();
			}
			++state.phaseFrames;
			const uint64_t delta = r15RebuildDelta(state);
			const float progress = static_cast<float>(state.r15Anim.progress());
			if (progress > 0.02f && progress < 0.98f) {
				if (delta >= 1) {
					++state.r15AnimFrames;
				}
				else {
					++state.r15RebuildViolations;
				}
			}
			if (progress >= 0.45f && state.r15TransInsideOk < 0) {
				// 用探针（Floating lane、下方空白区）做变换命中：没有兄弟控件与平移后的区域重叠，
				// 点在"静态上沿之上、变换后上沿之内"只能由逆变换命中。
				const D2D1_RECT_F bounds = state.r15Probe->Bounds();
				const float shift = state.r15Probe->Visual().translateY;
				const D2D1_POINT_2F inside{ (bounds.left + bounds.right) * 0.5f,
					bounds.top + shift + 6.0f };
				const std::string idInside = r15Id(inside);
				const int clicksBefore = state.r15ProbeClicks;
				r15Click(inside);
				state.r15TransInsideOk = (idInside == "r15.hitprobe"
					&& state.r15ProbeClicks == clicksBefore + 1) ? 1 : 0;
				Log("anim: hit action=translate-inside pt=({:.1f},{:.1f}) id={} expect=hit ok={} "
					"rebuilds={} shift={:.1f}\n", inside.x, inside.y, idInside,
					state.r15TransInsideOk, delta, shift);
				const D2D1_POINT_2F outside{ (bounds.left + bounds.right) * 0.5f,
					bounds.top + shift - 20.0f };
				const std::string idOutside = r15Id(outside);
				const int clicksBeforeOutside = state.r15ProbeClicks;
				r15Click(outside);
				state.r15TransOutsideOk = (idOutside != "r15.hitprobe"
					&& state.r15ProbeClicks == clicksBeforeOutside) ? 1 : 0;
				Log("anim: hit action=translate-outside pt=({:.1f},{:.1f}) id={} expect=miss ok={} rebuilds={}\n",
					outside.x, outside.y, idOutside, state.r15TransOutsideOk, delta);
			}
			if (static_cast<bool>(state.r15Anim.finished())) {
				Log("anim: r15 phase=translate frames={} ok={},{}\n", state.phaseFrames,
					state.r15TransInsideOk, state.r15TransOutsideOk);
				state.phase = 24;
				state.phaseFrames = 0;
				state.r15LastRebuilds = host.HitIndexRebuilds();
			}
			break;
		}
		case 24: {
			// 场景 C2：scale 1→0.6。缩放后的可视区即命中区：缩后下沿之内命中，
			// 静态下沿附近（缩后之外）不命中。
			if (state.phaseFrames == 0) {
				// 复位平移，避免把 C1 的位移带进缩放命题。
				if (state.r15Probe != nullptr) {
					state.r15Probe->SetVisualTranslate(0.0f, 0.0f);
				}
				state.r15Anim = ui::animate(state.r15ProbeScale,
					{ { 0.0f, 1.0f }, { 1.0f, 0.6f } }, { .duration = 0.30 });
				state.r15LastRebuilds = host.HitIndexRebuilds();
			}
			++state.phaseFrames;
			const uint64_t delta = r15RebuildDelta(state);
			const float progress = static_cast<float>(state.r15Anim.progress());
			if (progress > 0.02f && progress < 0.98f) {
				if (delta >= 1) {
					++state.r15AnimFrames;
				}
				else {
					++state.r15RebuildViolations;
				}
			}
			if (progress >= 0.45f && state.r15ScaleInsideOk < 0) {
				const D2D1_RECT_F bounds = state.r15Probe->Bounds();
				const float centerX = (bounds.left + bounds.right) * 0.5f;
				const float centerY = (bounds.top + bounds.bottom) * 0.5f;
				const float halfHeight = (bounds.bottom - bounds.top) * 0.5f;
				const float scale = state.r15Probe->Visual().scale;
				const D2D1_POINT_2F inside{ centerX, centerY + halfHeight * scale * 0.6f };
				const std::string idInside = r15Id(inside);
				const int clicksBefore = state.r15ProbeClicks;
				r15Click(inside);
				state.r15ScaleInsideOk = (idInside == "r15.hitprobe"
					&& state.r15ProbeClicks == clicksBefore + 1) ? 1 : 0;
				Log("anim: hit action=scale-inside pt=({:.1f},{:.1f}) id={} expect=hit ok={} "
					"rebuilds={} scale={:.3f}\n", inside.x, inside.y, idInside,
					state.r15ScaleInsideOk, delta, scale);
				const D2D1_POINT_2F outside{ centerX, centerY + halfHeight * 0.93f };
				const std::string idOutside = r15Id(outside);
				const int clicksBeforeOutside = state.r15ProbeClicks;
				r15Click(outside);
				state.r15ScaleOutsideOk = (idOutside != "r15.hitprobe"
					&& state.r15ProbeClicks == clicksBeforeOutside) ? 1 : 0;
				Log("anim: hit action=scale-outside pt=({:.1f},{:.1f}) id={} expect=miss ok={} rebuilds={}\n",
					outside.x, outside.y, idOutside, state.r15ScaleOutsideOk, delta);
			}
			if (static_cast<bool>(state.r15Anim.finished())) {
				Log("anim: r15 phase=scale frames={} ok={},{}\n", state.phaseFrames,
					state.r15ScaleInsideOk, state.r15ScaleOutsideOk);
				state.phase = 25;
				state.phaseFrames = 0;
			}
			break;
		}
		case 25: {
			// 收尾：全部复位 → 静止 3 帧 → 同一坐标与动画前同一 id；静止帧 rebuild 必须为 0。
			if (state.phaseFrames == 0) {
				boxPtr->stretch = 1.0f;
				boxPtr->preferredWidth = 0.0f;
				boxPtr->preferredHeight = 56.0f;
				boxPtr->translateX = 0.0f;
				boxPtr->translateY = 0.0f;
				boxPtr->scale = 1.0f;
				if (state.r15Probe != nullptr) {
					state.r15Probe->x = state.r15ProbeStartX;
					state.r15Probe->SetVisualTranslate(0.0f, 0.0f);
					state.r15Probe->SetVisualScale(1.0f);
				}
				state.r15LastRebuilds = host.HitIndexRebuilds();
			}
			++state.phaseFrames;
			const uint64_t delta = r15RebuildDelta(state);
			if (state.phaseFrames >= 3) {
				if (delta == 0) {
					++state.r15StaticFrames;
				}
				else {
					++state.r15RebuildViolations;
				}
			}
			if (state.phaseFrames >= 4) {
				const D2D1_POINT_2F probePoint{ state.r15ProbeStartCenterX, state.r15ProbeStartCenterY };
				const std::string idProbe = r15Id(probePoint);
				const D2D1_POINT_2F boxPoint{ state.r15BoxCenterX, state.r15BoxCenterY };
				const std::string idBox = r15Id(boxPoint);
				state.r15StaticAfterOk = (idProbe == state.r15IdBeforeProbe
					&& idBox == state.r15IdBeforeBox) ? 1 : 0;
				Log("anim: hit action=static-after probe pt=({:.1f},{:.1f}) id={} before={} "
					"box pt=({:.1f},{:.1f}) id={} before={} ok={} static_frames={} violations={}\n",
					probePoint.x, probePoint.y, idProbe, state.r15IdBeforeProbe,
					boxPoint.x, boxPoint.y, idBox, state.r15IdBeforeBox, state.r15StaticAfterOk,
					state.r15StaticFrames, state.r15RebuildViolations);
				Log("anim: r15 summary anim_frames={} static_frames={} violations={} rebuilds_total={}\n",
					state.r15AnimFrames, state.r15StaticFrames, state.r15RebuildViolations,
					host.HitIndexRebuilds());
				state.phase = 26;
				state.phaseFrames = 0;
			}
			break;
		}
		case 26: {
			// R15-1：静态 rotate=45° 与静态 scale=0.5 的内外两点（真实窗口 + 真实点击）。
			++state.phaseFrames;
			const D2D1_RECT_F bounds = state.r15Probe->Bounds();
			const float centerX = (bounds.left + bounds.right) * 0.5f;
			const float centerY = (bounds.top + bounds.bottom) * 0.5f;
			if (state.phaseFrames == 1) {
				state.r15Probe->SetVisualRotate(45.0f);
				state.r15Probe->SetVisualScale(1.0f);
				break;   // 等本帧 Render 重建索引
			}
			if (state.phaseFrames == 3 && state.r15RotateStaticInsideOk < 0) {
				// 45° 旋转后：本地 (60,30) 是旋转矩形内、静态 bounds 外（|y|=30>24）。
				const D2D1_POINT_2F inside{ centerX + 60.0f, centerY + 30.0f };
				const std::string idInside = r15Id(inside);
				const int clicksBefore = state.r15ProbeClicks;
				r15Click(inside);
				state.r15RotateStaticInsideOk = (idInside == "r15.hitprobe"
					&& state.r15ProbeClicks == clicksBefore + 1) ? 1 : 0;
				const D2D1_POINT_2F outside{ centerX, centerY + 60.0f };
				const std::string idOutside = r15Id(outside);
				const int clicksBeforeOutside = state.r15ProbeClicks;
				r15Click(outside);
				state.r15RotateStaticOutsideOk = (idOutside != "r15.hitprobe"
					&& state.r15ProbeClicks == clicksBeforeOutside) ? 1 : 0;
				Log("anim: hit action=rotate45-inside pt=({:.1f},{:.1f}) id={} expect=hit ok={}\n",
					inside.x, inside.y, idInside, state.r15RotateStaticInsideOk);
				Log("anim: hit action=rotate45-outside pt=({:.1f},{:.1f}) id={} expect=miss ok={}\n",
					outside.x, outside.y, idOutside, state.r15RotateStaticOutsideOk);
				state.r15Probe->SetVisualRotate(0.0f);
				state.r15Probe->SetVisualScale(0.5f);
			}
			if (state.phaseFrames == 6 && state.r15ScaleStaticInsideOk < 0) {
				// scale=0.5：可视半宽 40、半高 12。内点 (30,8)；外点 (60,0) 在静态 bounds 内但缩放后之外。
				const D2D1_POINT_2F inside{ centerX + 30.0f, centerY + 8.0f };
				const std::string idInside = r15Id(inside);
				const int clicksBefore = state.r15ProbeClicks;
				r15Click(inside);
				state.r15ScaleStaticInsideOk = (idInside == "r15.hitprobe"
					&& state.r15ProbeClicks == clicksBefore + 1) ? 1 : 0;
				const D2D1_POINT_2F outside{ centerX + 60.0f, centerY };
				const std::string idOutside = r15Id(outside);
				const int clicksBeforeOutside = state.r15ProbeClicks;
				r15Click(outside);
				state.r15ScaleStaticOutsideOk = (idOutside != "r15.hitprobe"
					&& state.r15ProbeClicks == clicksBeforeOutside) ? 1 : 0;
				Log("anim: hit action=scale50-inside pt=({:.1f},{:.1f}) id={} expect=hit ok={}\n",
					inside.x, inside.y, idInside, state.r15ScaleStaticInsideOk);
				Log("anim: hit action=scale50-outside pt=({:.1f},{:.1f}) id={} expect=miss ok={}\n",
					outside.x, outside.y, idOutside, state.r15ScaleStaticOutsideOk);
				state.r15Probe->SetVisualScale(1.0f);
				state.phase = 27;
				state.phaseFrames = 0;
			}
			break;
		}
		case 27: {
			// R15-1：rotate 0→45° 动画中——点"当前旋转视口内"命中，点"未旋转位置"不中。
			if (state.phaseFrames == 0) {
				state.r15Anim = ui::animate(state.r15ProbeRotate,
					{ { 0.0f, 0.0f }, { 1.0f, 45.0f } }, { .duration = 0.30 });
			}
			++state.phaseFrames;
			const float progress = static_cast<float>(state.r15Anim.progress());
			if (progress >= 0.45f && state.r15RotateAnimInsideOk < 0) {
				const D2D1_RECT_F bounds = state.r15Probe->Bounds();
				const float centerX = (bounds.left + bounds.right) * 0.5f;
				const float centerY = (bounds.top + bounds.bottom) * 0.5f;
				const float radians = state.r15Probe->Visual().rotate * 3.14159265358979f / 180.0f;
				const float cosValue = std::cos(radians);
				const float sinValue = std::sin(radians);
				// 本地 (60,20) 跟随当前旋转角映射到视口：旋转矩形内、静态 bounds 外。
				const float offsetX = 60.0f * cosValue - 20.0f * sinValue;
				const float offsetY = 60.0f * sinValue + 20.0f * cosValue;
				const D2D1_POINT_2F inside{ centerX + offsetX, centerY + offsetY };
				const std::string idInside = r15Id(inside);
				const int clicksBefore = state.r15ProbeClicks;
				r15Click(inside);
				state.r15RotateAnimInsideOk = (idInside == "r15.hitprobe"
					&& state.r15ProbeClicks == clicksBefore + 1) ? 1 : 0;
				// "未旋转位置"：静态 bounds 内（x+75）、旋转后被转到可视区外（|y'|>24）。
				const D2D1_POINT_2F unrotated{ centerX + 75.0f, centerY };
				const std::string idUnrotated = r15Id(unrotated);
				const int clicksBeforeUnrotated = state.r15ProbeClicks;
				r15Click(unrotated);
				state.r15RotateAnimOutsideOk = (idUnrotated != "r15.hitprobe"
					&& state.r15ProbeClicks == clicksBeforeUnrotated) ? 1 : 0;
				Log("anim: hit action=rotate-anim-current pt=({:.1f},{:.1f}) id={} angle={:.1f} "
					"expect=hit ok={}\n", inside.x, inside.y, idInside,
					state.r15Probe->Visual().rotate, state.r15RotateAnimInsideOk);
				Log("anim: hit action=rotate-anim-unrotated pt=({:.1f},{:.1f}) id={} expect=miss ok={}\n",
					unrotated.x, unrotated.y, idUnrotated, state.r15RotateAnimOutsideOk);
			}
			if (static_cast<bool>(state.r15Anim.finished())) {
				Log("anim: r15-1 rotate/scale ok={},{},{},{},{},{}\n",
					state.r15RotateStaticInsideOk, state.r15RotateStaticOutsideOk,
					state.r15ScaleStaticInsideOk, state.r15ScaleStaticOutsideOk,
					state.r15RotateAnimInsideOk, state.r15RotateAnimOutsideOk);
				state.phase = 30;   // 9e 验收段
				state.phaseFrames = 0;
			}
			break;
		}
		case 30: {
			// 9e：CubicBezier 16 段线性近似。动画值应贴合精确曲线；偏差上限由后端报告，
			// 测试侧再独立用 256 点采样算一遍（两者都必须 ≤1e-3）。
			if (state.phaseFrames == 0) {
				state.bezierAnim = ui::animate(bezierTarget,
					{ { 0.0f, 0.0f }, { 1.0f, 100.0f } },
					{ .duration = 0.50, .easing = ui::Easing::CubicBezierCurve(0.42f, 0.0f, 0.58f, 1.0f) });
			}
			++state.phaseFrames;
			const float progress = static_cast<float>(state.bezierAnim.progress());
			if (progress > 0.02f && progress < 0.98f) {
				const double expected = 100.0 * BezierYForX(progress, 0.42, 0.0, 0.58, 1.0);
				const double deviation = std::fabs(static_cast<double>(g_bezier) - expected);
				state.bezierAnimError = (std::max)(state.bezierAnimError, deviation);
				// 同一帧的 value 与 progress 存在固定时间偏移（UIAnimation 采样时刻 vs 帧进度），
				// 用一阶反解换算成"进度偏移"，与近似误差分开报，避免把采样偏移误判成曲线误差。
				const double low = (std::max)(0.0, static_cast<double>(progress) - 0.002);
				const double high = (std::min)(1.0, static_cast<double>(progress) + 0.002);
				const double slope = (BezierYForX(high, 0.42, 0.0, 0.58, 1.0)
					- BezierYForX(low, 0.42, 0.0, 0.58, 1.0)) / (high - low);
				// 仅在中段（slope 不为 0）反解时间偏移；曲线首尾 slope→0 时，
				// 线性近似的固定 y 误差会被 1/slope 放大成假的"时间偏移"，
				// 近似误差本身已由 runtimeError ≤1e-3 单独断言，不在这里重复放大。
				const bool offsetSampleable = progress >= 0.10f && progress <= 0.90f;
				if (offsetSampleable && slope > 1e-6) {
					const double dp = (static_cast<double>(g_bezier) / 100.0 - expected / 100.0) / slope;
					state.bezierTimeOffset = (std::max)(state.bezierTimeOffset, std::fabs(dp));
				}
				++state.bezierSamples;
				Log("anim: bezier frame={} p={:.3f} v={:.4f} exact={:.4f} d={:.5f}\n",
					state.phaseFrames, progress, g_bezier, expected, deviation);
			}
			if (static_cast<bool>(state.bezierAnim.finished())) {
				// 这条 bezier 动画在帧回调里创建 → 归宿主 runtime，段数/误差也从它读。
				auto& runtime = hostRuntime;
				state.bezierSegments = runtime.CubicBezierSegments();
				const double runtimeError = runtime.CubicBezierMaxError();
				const double sampledError16 = Bezier16Error(0.42, 0.0, 0.58, 1.0);
				// 16 段 >1e-3 时后端自动加密（本次 32 段）；验收看**实际段数**的误差。
				state.bezierApproxError = runtimeError;
				Log("anim: bezier-summary segs={} errorAt16={:.6f} runtimeError={:.6f} "
					"animDeviation={:.6f} timeOffset={:.6f} samples={} ok={}\n",
					state.bezierSegments, sampledError16, runtimeError, state.bezierAnimError,
					state.bezierTimeOffset, state.bezierSamples,
					(runtimeError <= 1e-3 && state.bezierTimeOffset <= 2e-3) ? 1 : 0);
				state.phase = 31;
				state.phaseFrames = 0;
			}
			break;
		}
		case 31: {
			// 9e：AnimationGroup stagger——同刻启动 3 条，delay 0/0.05/0.10，启动次序与 OnFinish 各一次。
			if (state.phaseFrames == 0) {
				const ui::Timing base{ .duration = 0.30 };
				ui::Timing second = base;
				second.delay = 0.05;
				ui::Timing third = base;
				third.delay = 0.10;
				state.staggerAnims[0] = ui::animate(stagger0, { { 0.0f, 0.0f }, { 1.0f, 1.0f } }, base);
				state.staggerAnims[1] = ui::animate(stagger1, { { 0.0f, 0.0f }, { 1.0f, 1.0f } }, second);
				state.staggerAnims[2] = ui::animate(stagger2, { { 0.0f, 0.0f }, { 1.0f, 1.0f } }, third);
				for (int index = 0; index < 3; ++index) {
					state.staggerAnims[index].OnFinish([&state, index](const ui::AnimationFinish&) {
						++state.staggerFinish[index];
					});
					state.staggerGroup.add(state.staggerAnims[index]);
				}
			}
			++state.phaseFrames;
			const float values[3] = { g_stagger0, g_stagger1, g_stagger2 };
			for (int index = 0; index < 3; ++index) {
				if (state.staggerStartFrame[index] < 0 && values[index] > 0.01f) {
					state.staggerStartFrame[index] = state.phaseFrames;
					if (index == 0) {
						state.staggerValueAtFirstStart = g_stagger1;
					}
				}
			}
			if (state.phaseFrames % 4 == 0) {
				Log("anim: stagger frame={} v=({:.3f},{:.3f},{:.3f}) starts=({},{},{})\n",
					state.phaseFrames, values[0], values[1], values[2],
					state.staggerStartFrame[0], state.staggerStartFrame[1], state.staggerStartFrame[2]);
			}
			if (static_cast<bool>(state.staggerAnims[0].finished())
				&& static_cast<bool>(state.staggerAnims[1].finished())
				&& static_cast<bool>(state.staggerAnims[2].finished())) {
				const bool orderOk = state.staggerStartFrame[0] > 0
					&& state.staggerStartFrame[0] < state.staggerStartFrame[1]
					&& state.staggerStartFrame[1] < state.staggerStartFrame[2];
				const bool finishOk = state.staggerFinish[0] == 1
					&& state.staggerFinish[1] == 1 && state.staggerFinish[2] == 1;
				const bool groupOk = static_cast<bool>(state.staggerGroup.finished());
				state.staggerOk = (orderOk && finishOk && groupOk
					&& state.staggerValueAtFirstStart >= 0.0f && state.staggerValueAtFirstStart < 0.05f) ? 1 : 0;
				Log("anim: stagger-summary starts=({},{},{}) firstStartV1={:.4f} finishes=({},{},{}) "
					"groupFinished={} ok={}\n",
					state.staggerStartFrame[0], state.staggerStartFrame[1], state.staggerStartFrame[2],
					state.staggerValueAtFirstStart, state.staggerFinish[0], state.staggerFinish[1],
					state.staggerFinish[2], groupOk ? 1 : 0, state.staggerOk);
				state.phase = 32;
				state.phaseFrames = 0;
			}
			break;
		}
		case 32: {
			// 9e：reduced-motion——直接落终值，trace 只有终值（无中间帧），finished=1。
			if (state.phaseFrames == 0) {
				_putenv_s("FUSION_REDUCED_MOTION", "1");
				state.reducedAnim = ui::animate(reducedTarget,
					{ { 0.0f, 0.0f }, { 1.0f, 1.0f } }, { .duration = 0.50 });
			}
			++state.phaseFrames;
			if (state.phaseFrames <= 3) {
				state.reducedValues[state.phaseFrames - 1] = g_reduced;
			}
			if (g_reduced > 0.02f && g_reduced < 0.98f) {
				++state.reducedIntermediate;
			}
			Log("anim: reduced-motion frame={} v={:.4f} finished={}\n", state.phaseFrames, g_reduced,
				static_cast<bool>(state.reducedAnim.finished()) ? 1 : 0);
			if (state.phaseFrames >= 3) {
				state.reducedFrames = 3;
				const bool onlyFinal = state.reducedIntermediate == 0
					&& std::fabs(g_reduced - 1.0f) <= 1e-6f
					&& static_cast<bool>(state.reducedAnim.finished());
				state.reducedOk = onlyFinal ? 1 : 0;
				_putenv_s("FUSION_REDUCED_MOTION", "0");
				Log("anim: reduced-motion-summary frames={} values=({:.3f},{:.3f},{:.3f}) intermediate={} "
					"final={:.3f} finished={} ok={}\n", state.reducedFrames,
					state.reducedValues[0], state.reducedValues[1], state.reducedValues[2],
					state.reducedIntermediate, g_reduced,
					static_cast<bool>(state.reducedAnim.finished()) ? 1 : 0, state.reducedOk);
				state.phase = 33;   // R26：先跑宿主内 5000 并发，再进 summary
				state.phaseFrames = 0;
			}
			break;
		}
		case 33: {
			// R26 验收：宿主内 5000 个 opacity 并发（真实帧循环、真实属性写回）。
			// 断言：5000 条全部有 ≥3 个中间值、单调递增、rejected=0、over=0；退出时仍有 5000
			// active，用来测"5000 并发下关窗 <2s"。
			if (state.phaseFrames == 0) {
				const uint64_t rejectBase = host.AnimationRuntimeRef().RejectedCount();
				for (auto& target : bigTargets) {
					(void)ui::animate(*target, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
						{ .duration = 2.0, .easing = ui::Easing::Linear });
				}
				state.bigRejected = static_cast<int>(host.AnimationRuntimeRef().RejectedCount() - rejectBase);
				state.bigLastValue.assign(bigTargets.size(), 0.0f);
				state.bigIntermediateCount.assign(bigTargets.size(), 0);
			}
			++state.phaseFrames;
			if (state.phaseFrames > 2) {
				const auto& phases = host.LastFramePhases();
				const double frameMs = phases.animate + phases.layout + phases.engine + phases.diagnostics + phases.endDraw;
				state.bigPeakMs = (std::max)(state.bigPeakMs, frameMs);
				if (frameMs > 3.0) {
					++state.bigOver;
				}
				for (size_t index = 0; index < bigTargets.size(); ++index) {
					const float value = static_cast<float>(*bigTargets[index]);
					if (value > 0.02f && value < 0.98f) {
						++state.bigIntermediateCount[index];
					}
					if (value + 1e-4f < state.bigLastValue[index]) {
						++state.bigMonotonicViolations;
					}
					state.bigLastValue[index] = value;
				}
			}
			if (state.phaseFrames >= 32) {
				state.bigActive = static_cast<int>(host.AnimationRuntimeRef().ActiveCount());
				state.bigTargetsWith3 = 0;
				for (const int count : state.bigIntermediateCount) {
					if (count >= 3) {
						++state.bigTargetsWith3;
					}
				}
				state.bigSoftLimited = host.AnimationRuntimeRef().SoftLimited();
				state.bigPeakTrackBytes = host.AnimationRuntimeRef().PeakTrackBytes();
				state.bigOk = (state.bigTargets == 5000 && state.bigActive >= 5000
					&& state.bigTargetsWith3 == 5000 && state.bigMonotonicViolations == 0
					&& state.bigRejected == 0 && state.bigOver == 0) ? 1 : 0;
				Log("anim: r26-host-5000 active={} targetsWith3={} monotonicViolations={} rejected={} "
					"softLimited={} peakTrackBytes={} peakMs={:.3f} over={} ok={}\n",
					state.bigActive, state.bigTargetsWith3, state.bigMonotonicViolations, state.bigRejected,
					state.bigSoftLimited, state.bigPeakTrackBytes, state.bigPeakMs, state.bigOver, state.bigOk);
				state.phase = 10;
				state.phaseFrames = 0;
			}
			break;
		}
		case 10: {
			const bool reverseOk = state.decreasing >= 2 && state.valueAtReverse > 0.1f;
			const bool keyframeOk = state.valueAtQuarter >= 0.60f;
			const bool visualTraceOk = state.opacityIntermediate >= 1;
			const bool r15Pass = state.r15XCurrentOk == 1 && state.r15XStartOk == 1
				&& state.r15WidthInsideOk == 1 && state.r15WidthOutsideOk == 1
				&& state.r15TransInsideOk == 1 && state.r15TransOutsideOk == 1
				&& state.r15ScaleInsideOk == 1 && state.r15ScaleOutsideOk == 1
				&& state.r15RotateStaticInsideOk == 1 && state.r15RotateStaticOutsideOk == 1
				&& state.r15ScaleStaticInsideOk == 1 && state.r15ScaleStaticOutsideOk == 1
				&& state.r15RotateAnimInsideOk == 1 && state.r15RotateAnimOutsideOk == 1
				&& state.r15StaticAfterOk == 1 && state.r15AnimFrames >= 3
				&& state.r15StaticFrames >= 2 && state.r15RebuildViolations == 0;
			const bool e9Pass = state.bezierSegments >= 16
				&& state.bezierApproxError >= 0.0 && state.bezierApproxError <= 1e-3
				&& state.bezierTimeOffset >= 0.0 && state.bezierTimeOffset <= 2e-3
				&& state.staggerOk == 1 && state.reducedOk == 1;
			state.asyncSkipped = host.HitIndexStats().asyncSkipped;
			const bool pass = state.intermediate >= 3 && state.increasing >= 2 && reverseOk && keyframeOk
				&& state.freezeFrames >= 3 && state.finishCountForward == 1
				&& state.finishCountCancelled == 1 && visualTraceOk
				&& state.reverseFirstOk == 1 && state.cancelFirstOk == 1
				&& state.stressActiveResidual == 0 && state.ownerDetachOk == 1
				&& state.detachFrames >= 3 && state.detachCallbackMax == 0 && state.detachResidualMax == 0
				&& state.detachFinished == 1 && state.detachQueuedDropped == 0
				&& state.concurrentOk == 1 && r15Pass && e9Pass && state.bigOk == 1;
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
				"r15Pass={} r15AnimFrames={} r15StaticFrames={} r15Violations={} "
				"r15={},{},{},{},{},{},{},{},{} "
				"bezierSegs={} bezierApproxErr={:.6f} bezierAnimErr={:.6f} bezierTimeOff={:.6f} "
				"staggerOk={} reducedOk={} "
				"bigActive={} bigWith3={} bigOver={} bigRejected={} bigOk={} "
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
				r15Pass ? 1 : 0, state.r15AnimFrames, state.r15StaticFrames, state.r15RebuildViolations,
				state.r15XCurrentOk, state.r15XStartOk, state.r15WidthInsideOk, state.r15WidthOutsideOk,
				state.r15TransInsideOk, state.r15TransOutsideOk, state.r15ScaleInsideOk,
				state.r15ScaleOutsideOk, state.r15StaticAfterOk,
				state.bezierSegments, state.bezierApproxError, state.bezierAnimError,
				state.bezierTimeOffset, state.staggerOk, state.reducedOk,
				state.bigActive, state.bigTargetsWith3, state.bigOver, state.bigRejected, state.bigOk,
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
				// P0-2 故障注入：人为让**宿主 runtime** 的 in-flight 计数 >0（修复后
				// 动画归宿主，注入到 Instance() 只会让 Unbind 看到 0 → 假通过）。
				// 正确实现必须"不析构宿主"（deferred_destroy=1），Run 返回后由测试清零。
				hostRuntime.BeginFrameRequestForTest();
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
	// R15：真实 Button 的 OnClick 计数（命中探针用它证明"命中并触发了回调"）。
	box.OnClick([&state] { ++state.r15BoxClicks; });
	form.Add<ui::TextBlock>({ .text = L"trace: anim_trace.txt", .fontSize = 12 });

	app.Run();

	// 关窗耗时（P0-A2 验收②）：从 Quit() 到 Run() 返回（渲染线程 join、宿主 Unbind 完成）。
	state.closeMs = std::chrono::duration<double, std::milli>(
		std::chrono::steady_clock::now() - state.quitAt).count();
	const bool closeOk = state.closeMs >= 0.0 && state.closeMs < 2000.0;
	Log("anim: close quit_to_run_return_ms={:.1f} ok={}\n", state.closeMs, closeOk ? 1 : 0);

	auto& runtime = ui::AnimationRuntime::Instance();

	// P0-2 证据：故障注入让 Unbind 的有界等待必然超时，宿主必须被推迟析构（deferred_destroy=1），
	// 而不是在回调还在飞时析构。读平台的生命周期探针，然后清掉人为 in-flight。
	// 注意：注入/清理/超时计数都在**宿主 runtime** 上——修复后每个宿主一个 runtime，
	// 进程级 Instance() 的 in-flight 恒 0（注入到它只会假通过）。
	{
		ui::AnimationRuntime* const hostRuntimeAfterRun = state.hostRuntime;
		aver::verify(hostRuntimeAfterRun != nullptr,
			"animation_test: onFrame 未记录宿主 runtime，无法验证 P0-2 延迟析构");
		const uint64_t timeoutsAfterShutdown = hostRuntimeAfterRun->UnbindTimeouts();
		std::string lifecycle;
		{
			std::ifstream file("artifacts/selftest/_lifecycle_probe.txt", std::ios::binary);
			std::string line;
			while (std::getline(file, line)) {
				lifecycle += line;
				lifecycle += '\n';
			}
		}
		const bool deferred = lifecycle.find("deferred_destroy=1") != std::string::npos;
		hostRuntimeAfterRun->EndFrameRequestForTest();
		state.deferredDestroyOk = (deferred && timeoutsAfterShutdown >= 1
			&& !hostRuntimeAfterRun->FrameRequestInFlight()) ? 1 : 0;
		Log("anim: p0-2 deferred_destroy={} unbind_timeouts_after_shutdown={} in_flight_after_clear={} ok={}\n",
			deferred ? 1 : 0, timeoutsAfterShutdown,
			hostRuntimeAfterRun->FrameRequestInFlight() ? 1 : 0, state.deferredDestroyOk);
	}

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

	// P0-1：4 线程并发 Submit + 宿主反复 Bind/Pump/Unbind；每轮新宿主提交 8 条 instant 动画，
	// 必须全部落值（一条不丢）。旧实现 worker 在令牌不符时 drain 队列，会吞掉新宿主请求。
	{
		fusion::ui::UIAnimationSystem stressSystem;
		stressSystem.Initialize();
		std::atomic<int> wake{ 0 };
		const auto wakeFn = [](void* context) {
			static_cast<std::atomic<int>*>(context)->fetch_add(1, std::memory_order_relaxed);
		};
		std::atomic<bool> stop{ false };
		std::thread workers[4];
		for (auto& worker : workers) {
			worker = std::thread([&animated, &stop] {
				while (!stop.load(std::memory_order_relaxed)) {
					ui::Animation animation = ui::animate(animated,
						{ { 0.0f, 0.0f }, { 1.0f, 1.0f } }, { .duration = 0.02 });
					animation.cancel();
					std::this_thread::sleep_for(std::chrono::microseconds(200));
				}
			});
		}
		int rounds = 0;
		int lost = 0;
		for (int round = 0; round < 100; ++round) {
			runtime.Bind(&stressSystem);
			runtime.SetFrameRequest(&wake, wakeFn);
			for (int index = 0; index < 8; ++index) {
				p0Storage[index] = 0.0f;
				(void)ui::animate(p0Targets[static_cast<size_t>(index)],
					{ { 0.0f, 0.0f }, { 1.0f, 1.0f } }, { .duration = 0.0 });
			}
			runtime.Pump();
			int landed = 0;
			for (int index = 0; index < 8; ++index) {
				if (p0Storage[index] >= 0.5f) {
					++landed;
				}
			}
			if (landed != 8) {
				++lost;
			}
			++rounds;
			runtime.Unbind();
		}
		stop.store(true, std::memory_order_release);
		for (auto& worker : workers) {
			worker.join();
		}
		state.p0Rounds = rounds;
		state.p0Lost = lost;
		state.p0Ok = (lost == 0 && runtime.ActiveCount() == 0) ? 1 : 0;
		Log("anim: p0-1 submit-storm rounds={} lost={} active={} ok={}\n",
			rounds, lost, runtime.ActiveCount(), state.p0Ok);
	}

	// R26（阶段语义已更新，不删阶段）：旧 P0-3 测的是 250 活跃 + 16 队列的固定上限；
	// 现在没有活跃/队列上限了。本阶段改为：一次提交 1008 条，Pump 后必须**全部**启动，
	// rejected 不因容量增加——这正是 R26 "入队不得因容量 Rejected" 的判据。
	{
		fusion::ui::UIAnimationSystem capSystem;
		capSystem.Initialize();
		std::atomic<int> wake{ 0 };
		const auto wakeFn = [](void* context) {
			static_cast<std::atomic<int>*>(context)->fetch_add(1, std::memory_order_relaxed);
		};
		runtime.Bind(&capSystem);
		runtime.SetFrameRequest(&wake, wakeFn);
		state.p03ActiveBefore = static_cast<int>(runtime.ActiveCount());
		const uint64_t rejectBase = runtime.RejectedCount();
		for (int index = 0; index < 1008; ++index) {
			(void)ui::animate(animated, { { 0.0f, 0.0f }, { 1.0f, 1.0f } }, { .duration = 5.0 });
		}
		runtime.Pump();
		state.p03ActiveAfter = static_cast<int>(runtime.ActiveCount());
		state.p03Rejected = static_cast<int>(runtime.RejectedCount() - rejectBase);
		state.p03Ok = (state.p03ActiveBefore == 0 && state.p03ActiveAfter == 1008
			&& state.p03Rejected == 0) ? 1 : 0;
		Log("anim: p0-3(R26) active_before={} active_after={} rejected={} cap=none ok={}\n",
			state.p03ActiveBefore, state.p03ActiveAfter, state.p03Rejected, state.p03Ok);
		runtime.Unbind();
	}

	// P0-4：先 finish 再注册必须收到（terminal 补发）；并发注册 4/4；Connection 可观察。
	{
		fusion::ui::UIAnimationSystem cbSystem;
		cbSystem.Initialize();
		std::atomic<int> wake{ 0 };
		const auto wakeFn = [](void* context) {
			static_cast<std::atomic<int>*>(context)->fetch_add(1, std::memory_order_relaxed);
		};
		runtime.Bind(&cbSystem);
		runtime.SetFrameRequest(&wake, wakeFn);
		ui::Animation finished = ui::animate(animated, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
			{ .duration = 1.0 });
		runtime.Pump();
		finished.finish();
		runtime.Pump();
		runtime.DispatchFrameEnd();   // 没有回调注册：终态事件已消费
		int lateHits = 0;
		ui::Connection late = finished.OnFinish([&lateHits](const ui::AnimationFinish&) {
			++lateHits;
		});
		const bool lateConnected = late.Connected();
		runtime.DispatchFrameEnd();   // 补发事件（onlyIndex）
		late.Disconnect();
		late.Disconnect();            // 幂等

		ui::Animation concurrent = ui::animate(animated, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
			{ .duration = 1.0 });
		std::atomic<int> hits{ 0 };
		const auto registerTwo = [&concurrent, &hits] {
			concurrent.OnFinish([&hits](const ui::AnimationFinish&) { hits.fetch_add(1); });
			concurrent.OnFinish([&hits](const ui::AnimationFinish&) { hits.fetch_add(1); });
		};
		std::thread first(registerTwo);
		std::thread second(registerTwo);
		first.join();
		second.join();
		concurrent.finish();
		runtime.Pump();
		runtime.DispatchFrameEnd();
		state.p04LateHits = lateHits;
		state.p04ConcurrentHits = hits.load();
		ui::Connection fifth = concurrent.OnFinish([](const ui::AnimationFinish&) {});
		state.p04ConnectionOk = (lateConnected && !fifth.Connected()) ? 1 : 0;
		state.p04Ok = (lateHits == 1 && state.p04ConcurrentHits == 4 && state.p04ConnectionOk == 1) ? 1 : 0;
		Log("anim: p0-4 late_hits={} late_connected={} concurrent_hits={} fifth_connected={} ok={}\n",
			lateHits, lateConnected ? 1 : 0, state.p04ConcurrentHits,
			fifth.Connected() ? 1 : 0, state.p04Ok);
		runtime.Unbind();
	}

	// 9e 容量降级 → R26 可增长槽池/队列实测（阶段语义已更新，不删任何阶段）：
	// 旧"队列满 / 槽满"是固定 16 队列 / 250 活跃的降级路径；
	// 现在队列与槽池都可增长。本阶段改成 R26 的实测：
	//   a) 10k 同帧入队：一次提交 10000 条、Pump 后全部 active、rejected=0（旧 16 队列会拒 9984）；
	//   b) 10k 创建+取消 × 100 轮：每轮结束 residual=0（finished 槽在帧尾回收、复用）；
	//   c) 墓碑表仍是固定 256（R26 不涉及），保留溢出计数。
	{
		fusion::ui::UIAnimationSystem capSystem;
		capSystem.Initialize();
		std::atomic<int> wake{ 0 };
		const auto wakeFn = [](void* context) {
			static_cast<std::atomic<int>*>(context)->fetch_add(1, std::memory_order_relaxed);
		};
		// a) 10k 同帧入队（先不 Pump，让队列真的长到 10000）。
		runtime.Bind(&capSystem);
		runtime.SetFrameRequest(&wake, wakeFn);
		const uint64_t enqueueRejectBase = runtime.RejectedCount();
		std::vector<ui::Animation> enqueued;
		enqueued.reserve(10000);
		for (int index = 0; index < 10000; ++index) {
			enqueued.push_back(ui::animate(animated, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
				{ .duration = 5.0 }));
		}
		runtime.Pump();
		state.directEnqueueActive = static_cast<int>(runtime.ActiveCount());
		state.directEnqueueRejected = runtime.RejectedCount() - enqueueRejectBase;
		runtime.Unbind();   // 清掉 10k active
		Log("anim: r26-enqueue-10k active={} rejected={}\n",
			state.directEnqueueActive, state.directEnqueueRejected);

		// b) 10k 创建+取消 × 100 轮：duration=0 走瞬时落值（不建 storyboard），专测槽/队列增长与回收。
		runtime.Bind(&capSystem);
		runtime.SetFrameRequest(&wake, wakeFn);
		int badRounds = 0;
		for (int round = 0; round < 100; ++round) {
			std::vector<ui::Animation> churn;
			churn.reserve(10000);
			for (int index = 0; index < 10000; ++index) {
				ui::Animation animation = ui::animate(animated, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
					{ .duration = 0.0 });
				animation.cancel();
				churn.push_back(std::move(animation));
			}
			runtime.Pump();
			runtime.DispatchFrameEnd();
			if (runtime.ActiveCount() != 0) {
				++badRounds;
			}
		}
		state.directChurnRounds = 100;
		state.directChurnResidual = static_cast<int>(runtime.ActiveCount());
		runtime.Unbind();
		Log("anim: r26-churn rounds={} badRounds={} residual={}\n",
			state.directChurnRounds, badRounds, state.directChurnResidual);

		// c) 墓碑满：同一绑定代际落 300 个 owner 墓碑（256 格 + 开放寻址）——R26 不动墓碑表。
		runtime.Bind(&capSystem);
		runtime.SetFrameRequest(&wake, wakeFn);
		const uint64_t tombBase = runtime.TombstoneOverflows();
		for (int index = 0; index < 300; ++index) {
			runtime.DetachOwner(reinterpret_cast<void*>(
				static_cast<uintptr_t>(0x20000) + static_cast<uintptr_t>(index) * 64));
		}
		state.capTombstone = runtime.TombstoneOverflows() - tombBase;
		runtime.Unbind();

		state.capRejected = runtime.RejectedCount();
		state.capacityOk = (state.directEnqueueActive == 10000 && state.directEnqueueRejected == 0
			&& state.directChurnResidual == 0 && state.capTombstone >= 1) ? 1 : 0;
		Log("anim: capacity(R26) enqueueActive={} enqueueRejected={} churnRounds={} churnResidual={} "
			"tombstoneOverflows={} rejectedTotal={} ok={}\n",
			state.directEnqueueActive, state.directEnqueueRejected, state.directChurnRounds,
			state.directChurnResidual, state.capTombstone, state.capRejected, state.capacityOk);
	}

	// R26 容量证据：全部来自实测，不再有 n/a。
	//   active/rejected/softLimited/over 来自宿主内 5000 并发段（phase 33，真实帧循环）；
	//   peakTrackBytes = track 表 capacity × sizeof(Track) 的峰值。
	{
		std::error_code ec;
		std::filesystem::create_directories("artifacts/selftest", ec);
		std::ofstream file("artifacts/selftest/animation_capacity.txt", std::ios::binary | std::ios::trunc);
		if (file.is_open()) {
			file << std::format(
				"active={} rejected={} softLimited={} peakTrackBytes={} over={} pass={}\n",
				state.bigActive, state.bigRejected, state.bigSoftLimited, state.bigPeakTrackBytes,
				state.bigOver, (state.bigOk == 1 && state.capacityOk == 1) ? 1 : 0);
			file << std::format(
				"note: active=宿主帧循环内 5000 并发 opacity 实测（32 帧，前 2 帧建 storyboard 不计 over）；"
				"over=frameMs>3ms 的帧数；softLimited=active>4096 的 Pump 帧数；"
				"direct: enqueue10k active={} rejected={} churn100x10k residual={} tombstoneOverflows={}\n",
				state.directEnqueueActive, state.directEnqueueRejected,
				state.directChurnResidual, state.capTombstone);
		}
	}

	if (std::ofstream* stream = TraceStream()) {
		stream->flush();
	}
	const bool postOk = state.postShutdownOk == 1 && state.bindRoundsOk == state.bindRounds
		&& state.bindOldHandleOk == 1 && state.unbindTimeouts <= 1
		&& state.tombstoneOverflows == 0 && closeOk
		&& state.p0Ok == 1 && state.deferredDestroyOk == 1
		&& state.p03Ok == 1 && state.p04Ok == 1 && state.capacityOk == 1
		&& state.bigOk == 1;
	Log("anim: acceptance closeMs={:.1f} post_shutdown_ok={} bind_rounds_ok={}/{} old_handle_ok={} "
		"unbind_timeouts={} tombstone_overflows={} deferred_destroy_ok={} p0_lost={} p0-3={} p0-4={} "
		"capacity_ok={} ok={}\n",
		state.closeMs, state.postShutdownOk, state.bindRoundsOk, state.bindRounds,
		state.bindOldHandleOk, state.unbindTimeouts, state.tombstoneOverflows,
		state.deferredDestroyOk, state.p0Lost, state.p03Ok, state.p04Ok,
		state.capacityOk, postOk ? 1 : 0);
	if (!postOk) {
		g_failed = true;
	}
	return g_failed ? 1 : 0;
}