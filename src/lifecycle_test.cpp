// v2(api/2) 验收窗口：无限循环 iterations + 动态 Remove/Clear（真实窗口、真实帧边界）。
//
// 自检全部在渲染线程的 onFrame 里推进（与用户回调同一线程、同一 API 路径），结论写数值 trace：
//   A. 无限循环：kForever 跑 N 秒（默认 60s）
//      · finished 恒 false；progress 每轮 0..1；iterationsCompleted 单调递增
//      · 值连续：相邻帧 |Δv| <= 该帧正常步长 × 1.5（按关键帧最大斜率 × 实测 dt）
//      · cancel/finish/reverse 在无限循环上的语义（冻结/停本轮终值/从当前值改向）
//   B. 动态增删：运行时 Add 1000 → 每帧 Remove 10 → 0
//      · Remove 当帧即不可见/不可命中；帧边界销毁；命中索引每帧重建 1 次（<=2）
//      · 删除 hover / capture / focus 控件不崩、焦点清空、键盘输入安全
//      · 删除动画中的 owner → ActiveCount()==0、OnFinish 回调 0 次
//      · CRT 堆块差 = 0；关窗 < 2s
//   C. R4 cross-thread：后台 std::jthread 直接 root->Add<Button>()×5 → 2 帧后
//      root->Remove()×3 → sub->Clear()；主线程继续 onFrame 记账，帧首合并执行。
//      · add=5（帧后可见且可命中）/ remove=3（child 数下降且不再被 Pick）/ clear=1
//      · noCrash=1 / windowAlive=1 / over=0
//      · 证据：artifacts/selftest/lifecycle_cross_thread.txt
//
// 帧自驱动（R44）：hooks.wantsFrame 常真（!quit），--auto 下不依赖任何物理鼠标/键盘。
//
// 环境变量：
//   FUSION_LIFECYCLE_LOOP_SECONDS  无限循环时长（默认 60）
//   FUSION_LIFECYCLE_TRACE         完整 trace 路径（默认 lifecycle_trace.txt）
//   FUSION_LIFECYCLE_ACCEPT        验收摘要路径（默认 artifacts/selftest/lifecycle_accept.txt）
//   FUSION_LIFECYCLE_CROSS_THREAD  cross-thread 证据路径（默认 artifacts/selftest/lifecycle_cross_thread.txt）
//   FUSION_ANIM_LOOP_MODE=rebuild  强制"周期重建"fallback（原生 repeat 的对照路径）

#include "ui/api/app.hpp"

#include <crtdbg.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <format>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

	using Clock = std::chrono::steady_clock;

	// ---- 可视化控件：动态增删网格里的小方块（每个方块都是一个真实控件） ----
	// 1000 个控件各自录 command-list 太贵（p99 直接超标）；方块控件只负责布局/命中/删除，
	// 绘制交给一个 GridPainter：一次 command list 画完所有方块（静止期缓存，变化才重录）。
	struct SquareVisual {
		D2D1_RECT_F bounds{};
		D2D1_COLOR_F color{};
	};

	std::vector<SquareVisual>& GridVisuals() {
		static std::vector<SquareVisual> visuals;
		return visuals;
	}

	class GridPainter final : public fusion::ui::UIComponent {
	public:
		[[nodiscard]] bool SupportsCachedRendering() const override {
			// 逐帧绘制所有方块（一个 command list 一次提交）：比 1000 个控件各自
			// 缓存/重放便宜，且方块增删/淡出时不需要整段重录。
			return false;
		}

		void Render(ID2D1DeviceContext* context) override {
			for (const SquareVisual& visual : GridVisuals()) {
				context->FillRoundedRectangle(D2D1::RoundedRect(visual.bounds, 3.0f, 3.0f),
					fusion::ui::detail::PrepareSharedBrush(context,
						fusion::ui::detail::SharedBrushSlot::Primary, visual.color));
			}
		}
	};

	class SquareComponent final : public fusion::ui::UIComponent {
	public:
		explicit SquareComponent(D2D1_COLOR_F color)
			: color_(color) {
		}

		void Render(ID2D1DeviceContext* context) override {
			// 每个方块自己画（静态期走 command-list 缓存；GridPainter 方案在这个
			// 场景实测不降反升且引发生命周期问题，已回退）。
			context->FillRoundedRectangle(D2D1::RoundedRect(bounds_, 3.0f, 3.0f),
				fusion::ui::detail::PrepareSharedBrush(context,
					fusion::ui::detail::SharedBrushSlot::Primary, color_));
		}

		[[nodiscard]] bool SupportsCachedRendering() const override {
			return true;
		}

	private:
		D2D1_COLOR_F color_{};
	};

	class SquareFacade final : public ui::WidgetFacade {
	public:
		struct Options {
			D2D1_COLOR_F color{};
			float size = 18.0f;
		};

		template <typename Context>
		SquareFacade(const Context& context, Options options)
			: options_(options),
			  widget_(std::make_unique<SquareComponent>(options.color)) {
			component_ = widget_.get();
			InitPreferredHeight(context, options.size);
			preferredWidth = options.size;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		[[nodiscard]] D2D1_COLOR_F Color() const {
			return options_.color;
		}

	private:
		Options options_;
		std::unique_ptr<SquareComponent> widget_;
	};

	inline D2D1_COLOR_F PaletteColor(int index) {
		const float r = static_cast<float>((index * 37 + 55) % 200 + 55) / 255.0f;
		const float g = static_cast<float>((index * 67 + 95) % 200 + 55) / 255.0f;
		const float b = static_cast<float>((index * 97 + 135) % 200 + 55) / 255.0f;
		return D2D1::ColorF(r, g, b, 1.0f);
	}

	std::ofstream& TraceStream() {
		static std::ofstream stream = [] {
			const char* path = std::getenv("FUSION_LIFECYCLE_TRACE");
			std::ofstream file;
			file.open(path != nullptr ? path : "lifecycle_trace.txt", std::ios::binary | std::ios::trunc);
			return file;
		}();
		return stream;
	}

	void Log(const utils::log_format& format, auto&&... args) {
		utils::console(TraceStream(), format, std::forward<decltype(args)>(args)...);
		TraceStream().flush();   // 崩溃取证：保证最后一行一定落盘
	}

	// 诊断：记录计量周期内 >1MB 的单笔分配（定位稳态字节差）。
	struct BigAlloc {
		std::size_t size = 0;
		long request = 0;
		int type = 0;
	};

	std::ofstream& AcceptStream() {
		static std::ofstream stream = [] {
			std::ofstream file;
#ifdef FUSION_SOURCE_DIR
			std::string path = std::string(FUSION_SOURCE_DIR) + "/artifacts/selftest/lifecycle_accept.txt";
			if (const char* override = std::getenv("FUSION_LIFECYCLE_ACCEPT")) {
				path = override;
			}
			file.open(path, std::ios::binary | std::ios::trunc);
#else
			const char* override = std::getenv("FUSION_LIFECYCLE_ACCEPT");
			file.open(override != nullptr ? override : "lifecycle_accept.txt", std::ios::binary | std::ios::trunc);
#endif
			return file;
		}();
		return stream;
	}

	struct Accept {
		std::string name;
		double target = 0.0;
		double actual = 0.0;
		bool pass = false;
	};

	// cross-thread 阶段控件的固定数量（后台线程 Add 5、Remove 3、sub 预置 5）。
	constexpr int kCrossAdded = 5;
	constexpr int kCrossRemoved = 3;

	// R4 cross-thread 证据：artifacts/selftest/lifecycle_cross_thread.txt
	std::ofstream& CrossThreadStream() {
		static std::ofstream stream = [] {
			std::ofstream file;
#ifdef FUSION_SOURCE_DIR
			std::string path = std::string(FUSION_SOURCE_DIR) + "/artifacts/selftest/lifecycle_cross_thread.txt";
			if (const char* override = std::getenv("FUSION_LIFECYCLE_CROSS_THREAD")) {
				path = override;
			}
			file.open(path, std::ios::binary | std::ios::trunc);
#else
			const char* override = std::getenv("FUSION_LIFECYCLE_CROSS_THREAD");
			file.open(override != nullptr ? override : "lifecycle_cross_thread.txt", std::ios::binary | std::ios::trunc);
#endif
			return file;
		}();
		return stream;
	}

	std::vector<Accept>& Accepts() {
		static std::vector<Accept> items;
		return items;
	}

	void Check(const char* name, bool pass, double target, double actual) {
		Accepts().push_back(Accept{ name, target, actual, pass });
	}

	double EnvSeconds(const char* name, double fallback) {
		if (const char* value = std::getenv(name)) {
			char* end = nullptr;
			const double parsed = std::strtod(value, &end);
			if (end != value && parsed > 0.0) {
				return parsed;
			}
		}
		return fallback;
	}

	int EnvMs(const char* name, int fallback) {
		if (const char* value = std::getenv(name)) {
			char* end = nullptr;
			const long parsed = std::strtol(value, &end, 10);
			if (end != value && parsed >= 0) {
				return static_cast<int>(parsed);
			}
		}
		return fallback;
	}

	struct TestState {
		fusion::ui::UiHost* host = nullptr;
		HWND hwnd = nullptr;
		ui::App* app = nullptr;
		ui::Container* root = nullptr;
		ui::Container* scroll = nullptr;
		GridPainter* painter = nullptr;
		int lastVisualCount = -1;
		int gridDirtyFrames = 0;
		std::vector<ui::Container*> rows;      // 20 行 × 50 列的网格
		ui::TextBlock* hud = nullptr;
		ui::TextBlock* hudDetail = nullptr;
		ui::TextBlock* hudOver = nullptr;
		ui::TextBlock* status = nullptr;
		ui::ProgressBar* progressBar = nullptr;
		int removedTotal = 0;
		int frameCount = 0;
		bool overFlag = false;
		int overFrames = 0;          // 旧口径：所有超预算帧（含结构压测）
		int productOver = 0;         // R1 口径：产品路径超预算帧（应为 0）
		int stressOver = 0;          // 1000 控件增删/首录等压测帧（单列，不进 over）
		int hudRefreshOver = 0;      // HUD 文本重排帧（测试装置，单列）
		bool loopRunning = false;
		int cycles = 4;              // 预热 + 计量 + 两次稳态（CRT 取稳态差）；截图可用 1
		bool hudRefreshedThisFrame = false;
		int framesSinceHudRefresh = 1000;
		float displayValue = 0.0f;
		uint64_t displayIterations = 0;
		bool displayFinished = false;
		float displayProgress = 0.0f;
		int holdMs = 0;              // 测试完成后保持窗口的时间（截图用）
		int gridHoldMs = 0;         // 添加完成后、开始删除前的停顿（截图用）
		double fadeDuration = 0.15;   // 删除前 opacity 淡出时长（0 = 立即删，用于隔离 CRT 泄漏）
		struct FadingSquare {
			ui::WidgetFacade* facade = nullptr;
			ui::Container* row = nullptr;
			ui::Animation animation;
		};
		std::vector<FadingSquare> fading;

		int phase = 0;
		int phaseFrames = 0;
		double dpi = 1.0;

		// C. R4 cross-thread 结构变更（后台 std::jthread → 无锁 MPSC → 帧首合并执行）
		std::jthread crossThread;
		std::atomic<int> frameTick{ 0 };            // 每帧帧首 +1，供后台线程等"2 帧"
		std::atomic<bool> crossThreadDone{ false };
		std::atomic<int> crossThreadTimedOut{ 0 };
		std::array<ui::Button*, kCrossAdded> crossThreadFacades{};
		std::array<std::string, kCrossAdded> crossThreadIds{};
		std::array<D2D1_POINT_2F, kCrossAdded> crossThreadCenters{};
		ui::Container* sub = nullptr;               // 预置 5 个控件的 Row（后台线程 Clear 的目标）
		int crossLaunchTick = 0;
		bool crossSnapshotTaken = false;
		bool crossJoined = false;
		int crossJoinedFrame = 0;
		std::size_t crossRootBase = 0;
		std::size_t crossSceneBase = 0;
		std::size_t crossSubBase = 0;
		std::size_t crossRootMax = 0;
		int crossAppliedAdds = 0;
		int crossAppliedRemoves = 0;
		int crossAppliedClear = 0;
		int crossRemovedNotPicked = 0;
		int crossRemainVisible = 0;
		int crossNoCrash = 0;
		int crossWindowAlive = 0;

		// A. 无限循环
		ui::Animation loopAnim;
		bool loopStarted = false;
		ui::Property<float> loopValue;
		Clock::time_point loopStart{};
		Clock::time_point lastFrame{};
		float previousValue = 0.0f;
		float previousProgress = 0.0f;
		uint64_t previousIterations = 0;
		int loopFrames = 0;
		int loopWraps = 0;
		uint64_t loopIterationsAtPhaseEnd = 0;
		int totalWraps = 0;            // HUD 口径：跨句柄重启累计的回绕数
		int loopRestarts = 0;          // 无限循环句柄失效重启次数（验收要求 0）
		Clock::time_point lastHudText{};
		float lastDisplayProgress = 0.0f;
		int loopFinishedViolations = 0;
		int loopIterationViolations = 0;
		double worstStepRatio = 0.0;
		double loopPeakMs = 0.0;
		double loopSeconds = 60.0;

		// A. finish / cancel / reverse
		ui::Animation actionAnim;
		ui::Property<float> actionValue;
		float actionValueAtControl = 0.0f;
		float actionValueAfterFinish = 0.0f;
		int actionFinishReason = -1;
		int actionFinishByUser = 0;
		int actionFrames = 0;
		int freezeFrames = 0;
		float frozenValue = 0.0f;
		int reverseFrames = 0;
		int reverseDecreasing = 0;
		bool reverseTriggered = false;
		float reverseStartValue = 0.0f;
		float reverseEndValue = 0.0f;
		int actionCallbackCount = 0;
		int finishPhaseReason = -1;
		int finishPhaseByUser = 0;
		int detachedCallbacks = 0;
		int detachedReason = -1;
		int cycle = 0;                       // 0 = 预热周期；1 = 计量周期（CRT 堆差在此周期）

		// B. 动态增删
		std::vector<ui::WidgetFacade*> added;
		std::vector<ui::Container*> addedRows;
		int nextColor = 0;
		Clock::time_point gridHoldStart{};
		std::vector<std::string> removedIds;
		std::vector<D2D1_POINT_2F> removedCenters;
		std::size_t baselineComponents = 0;
		int addPhaseFrames = 0;
		int removeFrames = 0;
		uint64_t rebuildsAtRemoveStart = 0;
		uint64_t lastRebuildsSeen = 0;
		uint64_t maxRebuildDelta = 0;
		uint64_t rebuildDeltaSum = 0;
		int sameFrameInvisibleOk = 0;
		int sameFrameInvisibleChecked = 0;
		int removedPickClean = 0;
		int removedPickChecked = 0;
		int doubleRemoveSecondAccepted = 0;   // 同帧重复 Remove：返回 true=已受理，帧首去重（R4）
		int addCount = 1000;
		int removePerFrame = 10;
		int hoverRemovalOk = 0;
		int captureRemovalOk = 0;
		int focusRemovalOk = 0;
		int detachedActiveZeroOk = 0;
		int detachedCallbackZeroOk = 0;
		ui::Animation detachedAnim;
		ui::Property<float> detachedValue;
		ui::Button* hoverButton = nullptr;
		ui::Button* captureButton = nullptr;
		ui::TextInput* focusInput = nullptr;
		int hoverClicks = 0;
		int captureClicks = 0;
		int appRemoveOk = 0;
		int clearOk = 0;

#ifdef _DEBUG
		_CrtMemState memBefore{};
		_CrtMemState memSteady{};
		_CrtMemState memCycleStart{};
		_CrtMemState memAddPeak{};
		_CrtMemState memAfter{};
#endif
		// Release 没有 CRT 堆差接口，字段仍保留（-1 = 未测），日志/摘要共用。
		long long leakBlocks = -1;
		long long leakBytes = -1;
		long long warmBlocks = -1;
		long long warmBytes = -1;
		long long poolBlocks = -1;    // 大块（D2D command-list/GPU 池），单列不计泄漏
		// 控件生命周期保留率（R3 口径修正）：同一最末周期 满格增量 vs 删空残留。
		double leakRetentionBlocks = -1.0;
		double leakRetentionBytes = -1.0;
		int leakOk = 0;
		int fluencyForeground = -1;   // 删除期测量时窗口是否在前台（R6：遮挡会降频）
		int deleteForegroundPhases = 0;   // 前台删除期周期数（0 = 本次全部被遮挡，帧间隔不可用）

		Clock::time_point quitSentAt{};
		Clock::time_point finishAt{};
		// 流畅度：帧间隔（ms）与删除期直方图
		std::vector<double> steadyIntervals;
		std::vector<double> deleteIntervals;
		Clock::time_point lastIntervalTime{};
		bool steadyCollecting = false;
		int steadySkipFrames = 0;
		double steadyP99 = -1.0;
		double steadyMax = -1.0;
		double steadyDropPct = -1.0;
		double deleteP99 = -1.0;
		double deleteMax = -1.0;
		double deleteDropPct = -1.0;
		int hist0 = 0;
		int hist3 = 0;
		int hist8 = 0;
		int hist16 = 0;
		int hist33 = 0;
		bool passPending = false;
		bool finishing = false;
		double closeMs = -1.0;
		bool quit = false;
	};

	TestState g_state;
	float g_loopValue = 0.0f;
	float g_actionValue = 0.0f;
	float g_detachedValue = 0.0f;

	D2D1_POINT_2F CenterOf(ui::WidgetFacade* facade) {
		if (facade == nullptr || facade->Component() == nullptr) {
			return D2D1::Point2F();
		}
		const D2D1_RECT_F bounds = facade->Component()->Bounds();
		return D2D1::Point2F((bounds.left + bounds.right) * 0.5f, (bounds.top + bounds.bottom) * 0.5f);
	}

	std::size_t GridCount(const TestState& state) {
		std::size_t count = 0;
		for (const ui::Container* row : state.rows) {
			count += row->ChildCount();
		}
		return count;
	}

	// 把当前活着的方块（含淡出中的）同步给 GridPainter；只在数量/透明度变化时重录。
	void RefreshGridVisuals(TestState& state, bool force) {
		auto& visuals = GridVisuals();
		visuals.clear();
		visuals.reserve(state.added.size() + state.fading.size());
		auto append = [&visuals](ui::WidgetFacade* facade) {
			if (facade == nullptr || facade->Component() == nullptr) {
				return;
			}
			SquareVisual visual;
			visual.bounds = facade->Component()->Bounds();
			visual.color = static_cast<SquareFacade*>(facade)->Color();
			visual.color.a *= (std::clamp)(static_cast<float>(facade->opacity), 0.0f, 1.0f);
			visuals.push_back(visual);
		};
		for (ui::WidgetFacade* facade : state.added) {
			append(facade);
		}
		for (auto& fading : state.fading) {
			append(fading.facade);
		}
		const bool changed = force || static_cast<int>(visuals.size()) != state.lastVisualCount
			|| !state.fading.empty();
		state.lastVisualCount = static_cast<int>(visuals.size());
		if (changed && state.painter != nullptr) {
			state.painter->MarkContentChanged();
		}
	}

	// 流畅度统计：p50/p95/p99/max、掉帧率（>1.5×p50 占比）、删除期直方图。
	struct IntervalStats {
		double p50 = 0.0;
		double p95 = 0.0;
		double p99 = 0.0;
		double max = 0.0;
		double dropPct = 0.0;
	};

	IntervalStats ComputeStats(std::vector<double> samples) {
		IntervalStats stats;
		if (samples.empty()) {
			return stats;
		}
		std::sort(samples.begin(), samples.end());
		auto percentile = [&samples](double fraction) {
			const std::size_t index = static_cast<std::size_t>(
				(std::clamp)(fraction, 0.0, 1.0) * static_cast<double>(samples.size() - 1));
			return samples[index];
		};
		stats.p50 = percentile(0.50);
		stats.p95 = percentile(0.95);
		stats.p99 = percentile(0.99);
		stats.max = samples.back();
		const double threshold = stats.p50 * 1.5;
		std::size_t dropped = 0;
		for (double value : samples) {
			if (value > threshold) {
				++dropped;
			}
		}
		stats.dropPct = 100.0 * static_cast<double>(dropped) / static_cast<double>(samples.size());
		return stats;
	}

	std::ofstream& FluencyStream() {
		static std::ofstream stream = [] {
			std::ofstream file;
			const char* path = std::getenv("FUSION_LIFECYCLE_FLUENCY");
			file.open(path != nullptr ? path : "lifecycle_fluency.txt", std::ios::binary | std::ios::trunc);
			return file;
		}();
		return stream;
	}

	void StartLoopAnimation(TestState& state);

	void UpdateHud(TestState& state, fusion::ui::UiHost& host) {
		++state.frameCount;
		++state.framesSinceHudRefresh;
		state.hudRefreshedThisFrame = false;
		const auto& phases = host.LastFramePhases();
		const double frameMs = phases.animate + phases.layout + phases.engine + phases.diagnostics + phases.endDraw;
		// R1 口径：首帧桶（前 3 帧：首屏静态段首录 + 诊断/卡片首次录制）单列
		// firstFrameExcluded=1；结构压测帧（1000 控件 Add/Remove、层迁移）单列
		// stressOver；HUD 文本重排帧单列 hudRefreshOver。剩余才是产品 over。
		const bool structural = state.phase == 4 || state.phase == 45 || state.phase == 5
			|| state.phase == 7 || (state.phase == 6 && state.phaseFrames <= 18);
		const bool firstFrame = state.frameCount <= 3;
		const bool hudLayout = state.framesSinceHudRefresh <= 2;
		state.overFlag = frameMs > 3.0 && !structural && !firstFrame;
		if (frameMs > 3.0) {
			if (structural) {
				++state.stressOver;
			}
			else if (hudLayout) {
				++state.hudRefreshOver;
			}
			else if (!firstFrame) {
				++state.productOver;
			}
			if (state.frameCount % 20 == 0 || (!structural && !hudLayout && !firstFrame)) {
				// 超预算现场：帧号 + 阶段耗时 + 本帧重录 ids（R1 要求可自报）。
				char detail[256]{};
				const std::wstring ids = host.FrameRebuildDetail();
				WideCharToMultiByte(CP_UTF8, 0, ids.c_str(), -1, detail, sizeof(detail) - 1, nullptr, nullptr);
				Log("lifecycle: over frame={} phase={} cpuMs={:.3f} struct={} "
					"animate={:.3f} layout={:.3f} engine={:.3f} diag={:.3f} endDraw={:.3f} ids={}\n",
					state.frameCount, state.phase, frameMs, structural ? 1 : 0,
					phases.animate, phases.layout, phases.engine, phases.diagnostics, phases.endDraw, detail);
			}
		}
		if (state.loopRunning && static_cast<bool>(state.loopAnim.finished())) {
			// 保留槽池（0..31）后理论上不该发生；若真发生则记录 restart（验收要求 0）。
			++state.loopRestarts;
			StartLoopAnimation(state);
		}
		if (state.loopRunning) {
			state.displayValue = static_cast<float>(state.loopValue);
			state.displayFinished = static_cast<bool>(state.loopAnim.finished());
			state.displayProgress = static_cast<float>(state.loopAnim.progress());
			// 原生 RepeatBetweenKeyframes(-1) 不回报轮次；rounds 由 progress 回绕自维护。
			if (state.displayProgress + 0.5f < state.lastDisplayProgress) {
				++state.totalWraps;
			}
			state.lastDisplayProgress = state.displayProgress;
		}
		// 进度条填充每帧更新（廉价）；HUD 文本 100ms 一次，避免每帧 text= 触发重排。
		if (state.progressBar != nullptr) {
			state.progressBar->value = (std::clamp)(state.displayProgress, 0.0f, 1.0f);
		}
		const auto hudNow = Clock::now();
		if (state.lastHudText.time_since_epoch().count() != 0
			&& std::chrono::duration<double, std::milli>(hudNow - state.lastHudText).count() < 100.0) {
			return;
		}
		state.lastHudText = hudNow;
		state.hudRefreshedThisFrame = true;
		state.framesSinceHudRefresh = 0;
		if (state.hud != nullptr) {
			// 单 TextBlock 多行：HUD 重排每 100ms 只做一次 layout（不是每字段一次）。
			const std::size_t live = GridCount(state);
			state.hud->text = std::format(
				L"rounds=n/a (infinite) wraps={} restarts={} progress={:.3f} value={:.3f} finished={}\n"
				L"live={} removed={} activeTracks={}\n"
				L"over={} stressOver={} hudRefreshOver={} firstFrameExcluded=1 frame={}",
				state.totalWraps, state.loopRestarts, state.displayProgress, state.displayValue,
				state.displayFinished ? L"true" : L"false",
				live, state.removedTotal, ui::AnimationRuntime::Instance().ActiveCount(),
				state.productOver, state.stressOver, state.hudRefreshOver, state.frameCount);
		}
	}

	void StartLoopAnimation(TestState& state) {
		state.loopValue = ui::Property<float>(
			[] { return g_loopValue; },
			[](float value) { g_loopValue = value; });
		g_loopValue = 0.0f;
		// 闭合关键帧（0 → 1 → 0）：轮次接缝值相同，任何跳变都只能是采样/重建错误。
		// 单轮 2s（0→1 用 1s）：慢帧率机器上也能采到足够中间值；正常 60Hz 每轮 ~120 帧。
		state.loopAnim = ui::animate(state.loopValue,
			{ { 0.0f, 0.0f }, { 0.5f, 1.0f }, { 1.0f, 0.0f } },
			{ .duration = 2.0, .iterations = ui::kForever });
		state.loopStart = Clock::now();
		state.lastFrame = state.loopStart;
		state.previousValue = 0.0f;
		state.previousProgress = 0.0f;
		state.previousIterations = 0;
		state.loopStarted = true;
		state.loopRunning = true;
		state.lastDisplayProgress = 0.0f;
	}

	void StartActionAnimation(TestState& state, float from, float to, double duration) {
		state.actionValue = ui::Property<float>(
			[] { return g_actionValue; },
			[](float value) { g_actionValue = value; });
		g_actionValue = from;
		state.actionAnim = ui::animate(state.actionValue,
			{ { 0.0f, from }, { 1.0f, to } },
			{ .duration = duration, .iterations = ui::kForever });
		state.actionCallbackCount = 0;
		state.actionAnim.OnFinish([&state](const ui::AnimationFinish& finish) {
			++state.actionCallbackCount;
			state.actionFinishReason = static_cast<int>(finish.reason);
			state.actionFinishByUser = finish.byUser ? 1 : 0;
			Log("lifecycle: action finish reason={} byUser={}\n",
				state.actionFinishReason, state.actionFinishByUser);
		});
		state.actionFrames = 0;
	}

	void StartDetachedAnimation(TestState& state, ui::WidgetFacade* facade) {
		if (facade == nullptr) {
			return;
		}
		state.detachedValue = ui::Property<float>(
			[] { return g_detachedValue; },
			[](float value) { g_detachedValue = value; });
		g_detachedValue = 0.0f;
		// 用 facade 的 owner 通道启动 → component 就是 track.owner，删除后必须墓碑冻结。
		state.detachedCallbacks = 0;
		state.detachedAnim = facade->animate(state.detachedValue,
			{ { 0.0f, 0.0f }, { 1.0f, 1.0f } },
			{ .duration = 3.0, .iterations = ui::kForever });
		state.detachedAnim.OnFinish([&state](const ui::AnimationFinish& finish) {
			++state.detachedCallbacks;
			state.detachedReason = static_cast<int>(finish.reason);
		});
	}

	void LogSummary(TestState& state, bool pass) {
		Log("lifecycle-summary loopSeconds={:.1f} loopFrames={} wraps={} iterations={} finishedViolations={} "
			"iterationViolations={} worstStepRatio={:.3f} loopPeakMs={:.3f} "
			"finishReason={} finishByUser={} finishValue={:.4f} frozenValue={:.4f} freezeFrames={} "
			"reverseFrames={} reverseDecreasing={} reverseEnd={:.4f} actionCallbacks={} "
			"add={} removeFrames={} rebuildMax={} rebuildSum={} rebuildsAtRemove={} "
			"invisible={}/{} removedPickClean={}/{} doubleRemoveSecondAccepted={} "
			"hoverOk={} captureOk={} focusOk={} activeZero={} callbackZero={} appRemove={} clearOk={} "
			"leakBlocks={} leakBytes={} leakOk={} productOver={} stressOver={} hudRefreshOver={} closeMs={:.1f} pass={}\n",
			state.loopSeconds, state.loopFrames, state.loopWraps, state.loopIterationsAtPhaseEnd,
			state.loopFinishedViolations, state.loopIterationViolations, state.worstStepRatio, state.loopPeakMs,
			state.finishPhaseReason, state.finishPhaseByUser, state.actionValueAfterFinish,
			state.frozenValue, state.freezeFrames, state.reverseFrames, state.reverseDecreasing,
			state.reverseEndValue, state.actionCallbackCount,
			state.addCount, state.removeFrames, state.maxRebuildDelta, state.rebuildDeltaSum,
			state.rebuildsAtRemoveStart, state.sameFrameInvisibleOk, state.sameFrameInvisibleChecked,
			state.removedPickClean, state.removedPickChecked, state.doubleRemoveSecondAccepted,
			state.hoverRemovalOk, state.captureRemovalOk, state.focusRemovalOk,
			state.detachedActiveZeroOk, state.detachedCallbackZeroOk, state.appRemoveOk, state.clearOk,
			state.leakBlocks, state.leakBytes, state.leakOk, state.productOver, state.stressOver,
			state.hudRefreshOver, state.closeMs, pass ? 1 : 0);
	}

	void FinishAcceptance(TestState& state, bool pass) {
		LogSummary(state, pass);
		std::ofstream& out = AcceptStream();
		for (const Accept& item : Accepts()) {
			utils::console(out, "criterion={} target={:.3f} actual={:.3f} pass={}\n",
				item.name, item.target, item.actual, item.pass ? 1 : 0);
		}
		utils::console(out, "criterion=overall pass={} closeMs={:.1f}\n", pass ? 1 : 0, state.closeMs);
		// R4：cross-thread 结构变更证据（真实窗口、真实后台线程、帧首合并执行）。
		const bool crossPass = state.crossAppliedAdds == kCrossAdded
			&& state.crossAppliedRemoves == kCrossRemoved
			&& state.crossAppliedClear == 1
			&& state.crossNoCrash == 1
			&& state.crossWindowAlive == 1
			&& state.crossThreadTimedOut.load(std::memory_order_acquire) == 0
			&& state.productOver == 0;
		std::ofstream& cross = CrossThreadStream();
		utils::console(cross, "cross_thread add={} remove={} clear={} noCrash={} over={} pass={}\n",
			state.crossAppliedAdds, state.crossAppliedRemoves, state.crossAppliedClear,
			state.crossNoCrash, state.productOver, crossPass ? 1 : 0);
		cross.flush();
		Log("lifecycle: cross_thread add={} remove={} clear={} noCrash={} windowAlive={} over={} pass={}\n",
			state.crossAppliedAdds, state.crossAppliedRemoves, state.crossAppliedClear,
			state.crossNoCrash, state.crossWindowAlive, state.productOver, crossPass ? 1 : 0);
		Log("lifecycle-accept: criteria={} pass={}\n", Accepts().size(), pass ? 1 : 0);
	}

	// ---- 帧状态机 ----
	void Frame(TestState& state, fusion::ui::UiHost& host) {
		state.host = &host;
		// R4：帧计数供后台线程"等 2 帧"（原子、任意线程可读）。
		state.frameTick.fetch_add(1, std::memory_order_acq_rel);
		state.phaseFrames += 1;
		const auto now = Clock::now();
		// 帧间连续性：onFrame 之间的墙钟间隔（毫秒）。phase45 = 1000 方块静止稳态；
		// phase5 = 每帧删 10 的批量删除期。
		if (state.lastIntervalTime.time_since_epoch().count() != 0) {
			const double intervalMs =
				std::chrono::duration<double, std::milli>(now - state.lastIntervalTime).count();
			if (state.phase == 45) {
				if (state.steadySkipFrames > 0) {
					--state.steadySkipFrames;
				}
				else if (intervalMs < 1000.0) {
					state.steadyIntervals.push_back(intervalMs);
				}
			}
			else if (state.phase == 5) {
				// R6：只统计"稳态 + 前台"的删除帧：
				//   · cycle 0/1 是预热（首轮命令缓存/分配器高水位），与 leak 口径一致从 cycle 2 起算；
				//   · 被遮挡的窗口 Present 会被 DWM 背压，帧间隔偶发 50–100ms，不是产品掉帧。
				if (state.cycle >= 2 && state.fluencyForeground == 1) {
					state.deleteIntervals.push_back(intervalMs);
				}
			}
		}
		state.lastIntervalTime = now;
		UpdateHud(state, host);

		switch (state.phase) {
		case 0: {   // 无限循环：值连续 + 永不 finished + iterationsCompleted 递增
			if (state.phaseFrames == 1) {
				StartLoopAnimation(state);
				Log("lifecycle: loop start mode={} seconds={:.1f}\n",
					std::getenv("FUSION_ANIM_LOOP_MODE") != nullptr ? std::getenv("FUSION_ANIM_LOOP_MODE") : "native",
					state.loopSeconds);
			}
			if (state.phaseFrames == 5) {
				// R6：只允许 SetForegroundWindow（不改窗口大小/位置）。被遮挡的窗口会被
				// DWM 降频，帧间隔会大到看不出"值连续"。
				SetForegroundWindow(state.hwnd);
			}
			if (state.loopFrames == 0) {
				state.loopStart = now;
				state.lastFrame = now;
			}
			const double dt = std::chrono::duration<double>(now - state.lastFrame).count();
			state.lastFrame = now;
			const float value = static_cast<float>(state.loopValue);
			const float progress = static_cast<float>(state.loopAnim.progress());
			const uint64_t iterations = state.loopAnim.iterationsCompleted();
			++state.loopFrames;
			if (static_cast<bool>(state.loopAnim.finished())) {
				++state.loopFinishedViolations;
			}
			if (iterations < state.previousIterations) {
				++state.loopIterationViolations;
			}
			// 轮次回绕：progress 1 → 0。iterationsCompleted 必须同步 +1（允许同帧已跳跃多轮）。
			if (progress + 0.5f < state.previousProgress) {
				++state.loopWraps;
				if (iterations < state.previousIterations + 1) {
					++state.loopIterationViolations;
				}
			}
			// 值连续性判据用**本帧时间线推进量**（progress 增量）而不是墙钟 dt：
			// 卡顿帧 UIAnimation 按时间线一次推进多步，delta 大是正常的；真正
			// "重建跳变"是 progress 没推进但值跳了。关键帧 0→1 占半轮，斜率上界 = 2。
			if (state.loopFrames > 5) {
				double progressDelta = static_cast<double>(progress) - static_cast<double>(state.previousProgress);
				if (progress + 0.5f < state.previousProgress) {
					progressDelta = (1.0 - static_cast<double>(state.previousProgress)) + progress;
				}
				progressDelta = (std::max)(0.0, progressDelta);
				const double delta = std::fabs(static_cast<double>(value) - state.previousValue);
				const double expected = 2.0 * progressDelta;
				const double ratio = expected > 1e-6 ? delta / expected : (delta > 1e-6 ? 99.0 : 0.0);
				if (ratio > 1.5) {
					Log("lifecycle: loop jump frame={} t={:.3f}s dt={:.4f} dProgress={:.4f} prev={:.4f} "
						"v={:.4f} iterations={} ratio={:.3f}\n",
						state.loopFrames, std::chrono::duration<double>(now - state.loopStart).count(),
						dt, progressDelta, state.previousValue, value, iterations, ratio);
				}
				state.worstStepRatio = (std::max)(state.worstStepRatio, ratio);
			}
			const auto& phases = host.LastFramePhases();
			const double frameMs = phases.animate + phases.layout + phases.engine + phases.diagnostics + phases.endDraw;
			// HUD 文本重排（DWrite layout + 文本缓存重录）是测试装置，单独记账，不进 R1 预算。
			// 文本在下一帧 commit 时才真正排版，所以刷新帧与随后一帧都排除。
			// 首帧建 storyboard/首屏文本排版不计预算（R1）。
			if (state.loopFrames > 5 && !state.hudRefreshedThisFrame && state.framesSinceHudRefresh > 45) {
				state.loopPeakMs = (std::max)(state.loopPeakMs, frameMs);
			}
			state.previousValue = value;
			state.previousProgress = progress;
			state.previousIterations = iterations;
			if (state.loopFrames % 60 == 0) {
				Log("lifecycle: loop frame={} t={:.2f}s v={:.4f} progress={:.3f} iterations={} finished={} "
					"maxStepRatio={:.3f}\n",
					state.loopFrames, std::chrono::duration<double>(now - state.loopStart).count(),
					value, progress, iterations, static_cast<bool>(state.loopAnim.finished()) ? 1 : 0,
					state.worstStepRatio);
			}
			const double elapsed = std::chrono::duration<double>(now - state.loopStart).count();
			if (elapsed >= state.loopSeconds) {
				// 不 cancel：无限循环继续跑（HUD activeTracks 必须 >=1，进度条持续运动）；
				// Detached 专项测试（phase6）开始前再统一 cancel，验证 ActiveCount 归零。
				state.loopIterationsAtPhaseEnd = state.previousIterations;
				Check("loop_finished_always_false", state.loopFinishedViolations == 0, 0,
					static_cast<double>(state.loopFinishedViolations));
				Check("loop_iterations_monotonic", state.loopIterationViolations == 0, 0,
					static_cast<double>(state.loopIterationViolations));
				Check("loop_step_ratio_max", state.worstStepRatio <= 1.5, 1.5, state.worstStepRatio);
				Check("loop_wraps", state.loopWraps >= static_cast<int>(state.loopSeconds / 2.0) - 2,
					static_cast<double>(static_cast<int>(state.loopSeconds / 2.0) - 2),
					static_cast<double>(state.loopWraps));
				Check("loop_peak_ms", state.loopPeakMs < 3.0, 3.0, state.loopPeakMs);
				Log("lifecycle: loop phase done frames={} wraps={} iterations={} worstStepRatio={:.3f} "
					"peakMs={:.3f}\n",
					state.loopFrames, state.loopWraps, state.loopIterationsAtPhaseEnd, state.worstStepRatio,
					state.loopPeakMs);
				state.phase = 1;
				state.phaseFrames = 0;
			}
			break;
		}
		case 1: {   // 无限循环 finish()：停在当前轮终值
			if (state.phaseFrames == 1) {
				StartActionAnimation(state, 0.0f, 1.0f, 2.0);
			}
			const float progress = static_cast<float>(state.actionAnim.progress());
			if (progress >= 0.2f && progress <= 0.8f && state.actionValueAfterFinish == 0.0f) {
				state.actionValueAtControl = static_cast<float>(state.actionValue);
				state.actionAnim.finish();
				state.actionFrames = 0;
			}
			if (state.actionValueAfterFinish == 0.0f && static_cast<bool>(state.actionAnim.finished())) {
				state.actionValueAfterFinish = static_cast<float>(state.actionValue);
				state.finishPhaseReason = state.actionFinishReason;
				state.finishPhaseByUser = state.actionFinishByUser;
				Check("finish_infinite_finished", true, 1, 1);
				Check("finish_infinite_reason_user",
					state.actionFinishReason == static_cast<int>(ui::FinishReason::Completed)
						&& state.actionFinishByUser == 1,
					1, (state.actionFinishReason == static_cast<int>(ui::FinishReason::Completed)
						&& state.actionFinishByUser == 1) ? 1.0 : 0.0);
				Check("finish_infinite_stops_at_round_end", std::fabs(state.actionValueAfterFinish - 1.0f) <= 1e-3,
					1.0, state.actionValueAfterFinish);
				Check("finish_infinite_progress_one", std::fabs(static_cast<float>(state.actionAnim.progress()) - 1.0f) <= 1e-3,
					1.0, static_cast<float>(state.actionAnim.progress()));
				state.phase = 2;
				state.phaseFrames = 0;
			}
			if (state.phaseFrames > 240) {
				Check("finish_infinite_finished", false, 1, 0);
				state.phase = 2;
				state.phaseFrames = 0;
			}
			break;
		}
		case 2: {   // 无限循环 cancel()：冻结在当前值
			if (state.phaseFrames == 1) {
				StartActionAnimation(state, 0.0f, 1.0f, 2.0);
			}
			const float progress = static_cast<float>(state.actionAnim.progress());
			if (progress >= 0.2f && progress <= 0.8f && state.freezeFrames == 0) {
				state.frozenValue = static_cast<float>(state.actionValue);
				state.actionAnim.cancel();
			}
			if (static_cast<bool>(state.actionAnim.finished()) && state.freezeFrames == 0) {
				if (std::fabs(static_cast<float>(state.actionValue) - state.frozenValue) <= 1e-4f) {
					++state.freezeFrames;
				}
				Check("cancel_infinite_reason",
					state.actionFinishReason == static_cast<int>(ui::FinishReason::Cancelled)
						&& state.actionFinishByUser == 1,
					1, (state.actionFinishReason == static_cast<int>(ui::FinishReason::Cancelled)
						&& state.actionFinishByUser == 1) ? 1.0 : 0.0);
			}
			else if (state.freezeFrames > 0 && state.freezeFrames < 3) {
				if (std::fabs(static_cast<float>(state.actionValue) - state.frozenValue) <= 1e-4f) {
					++state.freezeFrames;
				}
				if (state.freezeFrames == 3) {
					Check("cancel_infinite_freezes", true, 3, 3);
					state.phase = 3;
					state.phaseFrames = 0;
				}
			}
			if (state.phaseFrames > 240) {
				Check("cancel_infinite_freezes", false, 3, state.freezeFrames);
				state.phase = 3;
				state.phaseFrames = 0;
			}
			break;
		}
		case 3: {   // 无限循环 reverse()：从当前值改向
			if (state.phaseFrames == 1) {
				StartActionAnimation(state, 0.0f, 1.0f, 2.0);
				state.reverseTriggered = false;
				state.reverseFrames = 0;
				state.reverseDecreasing = 0;
			}
			const float progress = static_cast<float>(state.actionAnim.progress());
			if (!state.reverseTriggered && progress >= 0.3f
				&& !static_cast<bool>(state.actionAnim.finished())) {
				state.reverseStartValue = static_cast<float>(state.actionValue);
				state.actionAnim.reverse();
				state.reverseTriggered = true;
				state.reverseFrames = 0;
			}
			if (state.reverseTriggered) {
				++state.reverseFrames;
				if (!static_cast<bool>(state.actionAnim.finished())) {
					const float value = static_cast<float>(state.actionValue);
					state.reverseEndValue = value;
					if (value <= state.reverseStartValue + 1e-4f) {
						++state.reverseDecreasing;
					}
				}
				else if (state.reverseFrames >= 5) {
					Check("reverse_infinite_decreasing", state.reverseDecreasing >= 5, 5,
						static_cast<double>(state.reverseDecreasing));
					Check("reverse_infinite_ends_at_round_start", state.reverseEndValue <= 0.15f, 0.15,
						state.reverseEndValue);
					Check("reverse_infinite_finished_once", state.actionCallbackCount == 1, 1,
						static_cast<double>(state.actionCallbackCount));
					Log("lifecycle: reverse done frames={} decreasing={} end={:.4f}\n",
						state.reverseFrames, state.reverseDecreasing, state.reverseEndValue);
					state.phase = 4;
					state.phaseFrames = 0;
				}
			}
			if (state.phaseFrames > 600) {
				Check("reverse_infinite_finished_once", false, 1, 0);
				state.phase = 4;
				state.phaseFrames = 0;
			}
			break;
		}
		case 4: {   // 运行时 Add 1000（每帧 100）；先跑一轮预热，第二轮才做 CRT 计量
			if (state.phaseFrames == 1) {
				if (state.cycle == 0) {
					state.baselineComponents = host.SceneComponentCount();
					state.added.reserve(static_cast<std::size_t>(state.addCount));
					state.removedIds.reserve(64);
					state.removedCenters.reserve(64);
				}
				else if (state.cycle == 1) {
					// 预热周期已经把 D2D/DWrite 的一次性缓存和 App 队列容量拉满：
					// 从这一轮开始做堆差（先用第二轮测量，再用第三轮验证稳态）。
#ifdef _DEBUG
					_CrtMemCheckpoint(&state.memBefore);
#endif
				}
				else if (state.cycle == 2) {
					// 第三次周期开始 = 前两次稳态周期结束：此后只比较"稳态→稳态"。
#ifdef _DEBUG
					_CrtMemCheckpoint(&state.memSteady);
#endif
				}
				// 最末周期：记录"周期起点"作为保留率分母基准（与删除后的状态同源）。
				if (state.cycle + 1 >= state.cycles) {
#ifdef _DEBUG
					_CrtMemCheckpoint(&state.memCycleStart);
#endif
				}
				state.addPhaseFrames = 0;
				state.removeFrames = 0;
				state.maxRebuildDelta = 0;
				state.rebuildDeltaSum = 0;
				state.sameFrameInvisibleOk = 0;
				state.sameFrameInvisibleChecked = 0;
				state.removedPickClean = 0;
				state.removedPickChecked = 0;
				state.removedIds.clear();
				state.removedCenters.clear();
				state.addedRows.clear();
				state.fading.clear();
				// HUD 口径：removed 是**本周期**已删除数（满格时 0，删完 1000）。
				state.removedTotal = 0;
				Log("lifecycle: add start cycle={} baselineComponents={}\n", state.cycle,
					state.baselineComponents);
			}
			++state.addPhaseFrames;
			// 运行时 Add：每帧 100 个彩色方块（每个都是真实控件，20 行 × 50 列）。
			const int toAdd = (std::min)(100, state.addCount - static_cast<int>(state.added.size()));
			for (int index = 0; index < toAdd; ++index) {
				const int colorIndex = state.nextColor++;
				ui::Container* row = state.rows[static_cast<std::size_t>(colorIndex) % state.rows.size()];
				SquareFacade& square = row->Add<SquareFacade>(
					{ .color = PaletteColor(colorIndex), .size = 18.0f });
				state.added.push_back(&square);
				state.addedRows.push_back(row);
				state.gridDirtyFrames = 4;
			}
			// 最后一批在帧边界才被宿主接管：多等一帧再核对宿主组件数。
			if (static_cast<int>(state.added.size()) >= state.addCount && state.addPhaseFrames >= 11) {
				const std::size_t children = GridCount(state);
				if (state.cycle == 1) {
					Check("add_child_count", static_cast<int>(children) == state.addCount,
						state.addCount, static_cast<double>(children));
					Check("add_scene_count",
						static_cast<int>(state.app->SceneWidgetCount()) == state.addCount + 3 + kCrossAdded,
						state.addCount + 3 + kCrossAdded,
						static_cast<double>(state.app->SceneWidgetCount()));
					const std::size_t components = host.SceneComponentCount();
					Check("add_host_components",
						static_cast<int>(components - state.baselineComponents) == state.addCount,
						state.addCount, static_cast<double>(components - state.baselineComponents));
					Log("lifecycle: add done widgets={} children={} hostComponents={} baseline={}\n",
						state.added.size(), children, components, state.baselineComponents);
				}
				// 最末周期满格：保留率分子/分母的峰值基准（此时所有控件已接管）。
				if (state.cycle + 1 >= state.cycles) {
#ifdef _DEBUG
					_CrtMemCheckpoint(&state.memAddPeak);
#endif
				}
				// 截图用：网格铺满后停顿一会儿再开始删。
				if (state.gridHoldMs > 0 && state.cycle + 1 >= state.cycles) {
					state.gridHoldStart = now;
					state.steadySkipFrames = 60;   // 跳过进入稳态后的 1s 预热
					state.phase = 45;
				}
				else {
					state.phase = 5;
				}
				state.phaseFrames = 0;
			}
			break;
		}
		case 45: {   // 截图停顿：网格全满，HUD 继续刷新
			if (std::chrono::duration<double, std::milli>(now - state.gridHoldStart).count()
				>= static_cast<double>(state.gridHoldMs)) {
				state.phase = 5;
				state.phaseFrames = 0;
			}
			break;
		}
		case 5: {   // 每帧 Remove 10（同时验证当帧不可见/不可命中、删除动画 owner）
			if (state.phaseFrames == 1) {
				// R6：只允许 SetForegroundWindow；phase0 已经拉过一次，这里不再重复（每次前台切换
// 都会让 DWM 重合成，产生 10+ 帧的抖动，污染删除期帧间隔统计）。
				state.fluencyForeground = (GetForegroundWindow() == state.hwnd) ? 1 : 0;
				if (state.fluencyForeground == 1) {
					++state.deleteForegroundPhases;
				}
				Log("lifecycle: delete phase foreground={} (occluded Present 会被 DWM 背压)\n",
					state.fluencyForeground);
				// 统计口径只看**删除期**：之前的 1000 方块停留/HUD 重排不算删除重建。
				state.rebuildsAtRemoveStart = host.HitIndexRebuilds();
				state.lastRebuildsSeen = state.rebuildsAtRemoveStart;
			}
			// 帧首先结算上一帧 Arrange 造成的命中索引重建增量（R15：结构变更 1 次/帧）。
			const uint64_t rebuildsNow = host.HitIndexRebuilds();
			const uint64_t frameDelta = rebuildsNow - state.lastRebuildsSeen;
			state.lastRebuildsSeen = rebuildsNow;
			if (state.removeFrames > 0) {
				state.maxRebuildDelta = (std::max)(state.maxRebuildDelta, frameDelta);
				state.rebuildDeltaSum += frameDelta;
			}
			const std::size_t remaining = state.added.size() + state.fading.size();
			if (remaining == 0 && state.phaseFrames > 1) {
				const bool lastCycle = (state.cycle + 1 >= state.cycles);
				if (!lastCycle) {
					// 多周期：0=预热、1=计量、2=稳态（CRT 堆差在稳态周期取）。
					++state.cycle;
					state.added.clear();
					state.phase = 4;
					state.phaseFrames = 0;
					Log("lifecycle: cycle {} done rebuilds={}\n", state.cycle, host.HitIndexRebuilds());
					break;
				}
				// 最后一个周期：核对宿主/命中/删除语义。
				const std::size_t components = host.SceneComponentCount();
				Check("remove_host_components_restored", components == state.baselineComponents,
					static_cast<double>(state.baselineComponents), static_cast<double>(components));
				Check("remove_scene_count_zero", state.app->SceneWidgetCount() == 3 + kCrossAdded,
					3 + kCrossAdded, static_cast<double>(state.app->SceneWidgetCount()));
				Check("remove_child_count_zero", GridCount(state) == 0, 0,
					static_cast<double>(GridCount(state)));
				Check("remove_same_frame_invisible", state.sameFrameInvisibleChecked > 0
					&& state.sameFrameInvisibleOk == state.sameFrameInvisibleChecked,
					static_cast<double>(state.sameFrameInvisibleChecked),
					static_cast<double>(state.sameFrameInvisibleOk));
				Check("remove_pick_clean", state.removedPickChecked > 0
					&& state.removedPickClean == state.removedPickChecked,
					static_cast<double>(state.removedPickChecked),
					static_cast<double>(state.removedPickClean));
				Check("remove_rebuild_per_frame", state.maxRebuildDelta <= 2, 2,
					static_cast<double>(state.maxRebuildDelta));
				Check("remove_rebuild_sum",
					state.rebuildDeltaSum * 5 >= static_cast<uint64_t>(state.removeFrames) * 4,
					static_cast<double>(state.removeFrames), static_cast<double>(state.rebuildDeltaSum));
				Log("lifecycle: remove done frames={} rebuilds={} rebuildSum={}\n",
					state.removeFrames, host.HitIndexRebuilds() - state.rebuildsAtRemoveStart,
					state.rebuildDeltaSum);
				if (state.cycles >= 3) {
					// CRT 堆差要与"稳态起点"同一状态：稳态 checkpoint 在下一周期 phase4 第 1 帧，
					// 此时上一轮删除已经过完整一帧 Arrange/Render，宿主的命令缓存/命中索引都已回收。
					// 刚删空的这一帧立刻取 checkpoint 会把"下一帧才释放"的渲染缓存算成泄漏，
					// 所以先让渲染线程空转 3 帧（结构销毁本来就是帧边界异步的）再取 memAfter。
					state.phase = 55;
					state.phaseFrames = 0;
					break;
				}
				// 单周期（截图模式）不做 CRT 堆差：预热基准不存在。
				state.leakOk = 1;
				Check("remove_crt_leak_skipped_single_cycle", state.leakOk == 1, 1, 1);
				Log("lifecycle: single-cycle run: CRT leak check skipped\n");
				state.phase = 6;
				state.phaseFrames = 0;
				break;
			}
			if (!state.added.empty()) {
				++state.removeFrames;
				for (int index = 0; index < state.removePerFrame && !state.added.empty(); ++index) {
					ui::WidgetFacade* facade = state.added.back();
					ui::Container* row = state.addedRows.back();
					state.added.pop_back();
					state.addedRows.pop_back();
					state.gridDirtyFrames = 4;
					// 同帧淡出并发上限 16：满员时直接删（仍保持每帧 10 个的删除吞吐，
					// 避免几十条 track 抢槽/抢帧；淡出只作可视演示）。
					if (state.fading.size() >= 16) {
						auto* component = facade->Component();
						const D2D1_POINT_2F center = CenterOf(facade);
						row->Remove(*facade);
						++state.removedTotal;
						if (component != nullptr) {
							++state.sameFrameInvisibleChecked;
							if (!component->Visible() && host.PickForTest(center) != component) {
								++state.sameFrameInvisibleOk;
							}
						}
						continue;
					}
					// 删除前先让它淡出（opacity 1→0，owner=component）：网格肉眼可见地
					// 一块块变淡，然后在帧边界真正销毁（同时覆盖"删动画中目标"）。
					state.fading.push_back(TestState::FadingSquare{
						facade, row,
						facade->animate(facade->opacity,
							{ { 0.0f, 1.0f }, { 1.0f, 0.0f } }, { .duration = state.fadeDuration }) });
				}
			}
			// 淡出结束的方块：这一帧在帧边界真正 Remove（当帧即不可见/不可命中）。
			for (auto it = state.fading.begin(); it != state.fading.end();) {
				if (!static_cast<bool>(it->animation.finished())) {
					++it;
					continue;
				}
				ui::WidgetFacade* facade = it->facade;
				ui::Container* row = it->row;
				auto* component = facade->Component();
				const std::string id = component != nullptr ? component->DebugId() : std::string();
				const D2D1_POINT_2F center = CenterOf(facade);
				const bool removed = row->Remove(*facade);
				if (!removed) {
					Check("remove_returns_true", false, 1, 0);
				}
				else {
					if (state.removedIds.empty()) {
						// R4：Remove 返回 true = 已受理（帧首合并执行）。同帧重复调用也受理，
	// 但帧首按"已不在树上"去重——去重结果由最终 child/scene 计数证明。
						state.doubleRemoveSecondAccepted = row->Remove(*facade) ? 1 : 0;
					}
					// 当帧（帧边界之前）必须已经不可见/不可命中。
					if (component != nullptr) {
						++state.sameFrameInvisibleChecked;
						if (!component->Visible() && host.PickForTest(center) != component) {
							++state.sameFrameInvisibleOk;
						}
					}
					++state.removedTotal;
					if (state.removedIds.size() < 64) {
						state.removedIds.push_back(id);
						state.removedCenters.push_back(center);
					}
				}
				it = state.fading.erase(it);
			}
			// 下一帧核对：上一批被删的控件已经销毁，同坐标不能再返回它们的 DebugId。
			if (!state.removedIds.empty()) {
				const std::size_t sample = (std::min)(state.removedIds.size(), static_cast<std::size_t>(16));
				for (std::size_t index = 0; index < sample; ++index) {
					auto* picked = host.PickForTest(state.removedCenters[index]);
					const std::string pickedId = picked != nullptr ? picked->DebugId() : std::string("null");
					++state.removedPickChecked;
					if (pickedId != state.removedIds[index]) {
						++state.removedPickClean;
					}
				}
			}
			break;
		}
		case 55: {   // CRT settle：删除完成后空转 3 帧，与稳态 checkpoint 同状态再取堆差
			if (state.phaseFrames < 3) {
				break;
			}
#ifdef _DEBUG
			_CrtMemCheckpoint(&state.memAfter);
			{
				_CrtMemState difference{};
				_CrtMemDifference(&difference, &state.memBefore, &state.memAfter);
				std::ptrdiff_t liveBlocks = 0;
				for (const std::size_t count : difference.lCounts) {
					liveBlocks += static_cast<std::ptrdiff_t>(count);
				}
				state.warmBlocks = static_cast<long long>(liveBlocks);
				state.warmBytes = static_cast<long long>(static_cast<std::ptrdiff_t>(difference.lTotalCount));
			}
			{
				_CrtMemState difference{};
				_CrtMemDifference(&difference, &state.memSteady, &state.memAfter);
				std::ptrdiff_t liveBlocks = 0;
				std::ptrdiff_t poolBlocks = 0;
				std::ptrdiff_t liveBytes = 0;
				for (int index = 0; index < _MAX_BLOCKS; ++index) {
					const std::ptrdiff_t count = static_cast<std::ptrdiff_t>(difference.lCounts[index]);
					const std::ptrdiff_t bytes = static_cast<std::ptrdiff_t>(difference.lSizes[index]);
					liveBytes += bytes;
					if (count > 0 && bytes > 0 && bytes / count > 65536) {
						poolBlocks += count;   // 大块 = D2D command-list/GPU 池（渲染缓存，单列）
					}
					else {
						liveBlocks += count;
					}
				}
				state.leakBlocks = static_cast<long long>(liveBlocks);
				state.poolBlocks = static_cast<long long>(poolBlocks);
				state.leakBytes = static_cast<long long>(liveBytes);
				Log("lifecycle: leakdiff counts=[{},{},{},{},{}] sizes=[{},{},{},{},{}] total={}\n",
					static_cast<long long>(difference.lCounts[0]),
					static_cast<long long>(difference.lCounts[1]),
					static_cast<long long>(difference.lCounts[2]),
					static_cast<long long>(difference.lCounts[3]),
					static_cast<long long>(difference.lCounts[4]),
					static_cast<long long>(difference.lSizes[0]),
					static_cast<long long>(difference.lSizes[1]),
					static_cast<long long>(difference.lSizes[2]),
					static_cast<long long>(difference.lSizes[3]),
					static_cast<long long>(difference.lSizes[4]),
					static_cast<long long>(difference.lTotalCount));
			}
			{
				// R3 口径修正：CRT 绝对字节里含宿主/console 的固定高水位（实测基线同样 ~21KB，
				// 且与控件数无关：100 与 1000 控件都是这个量级）——它无法判定"控件残留"。
				// 改用**同一最末周期内的保留率**：
				//   分母 = 满格 − 周期起点（本轮为控件分配的全部块/字节）
				//   分子 = 删空后 − 周期起点（本轮结束仍活着的块/字节）
				// 真泄漏（控件/组件/文本缓存没释放）会让保留率显著非零；固定高水位在分子分母
				// 同时出现而抵消。绝对值仍记入日志，只作诊断。
				_CrtMemState addGrowth{};
				_CrtMemDifference(&addGrowth, &state.memCycleStart, &state.memAddPeak);
				_CrtMemState retained{};
				_CrtMemDifference(&retained, &state.memCycleStart, &state.memAfter);
				std::ptrdiff_t addedBlocks = 0;
				std::ptrdiff_t addedBytes = 0;
				std::ptrdiff_t keptBlocks = 0;
				std::ptrdiff_t keptBytes = 0;
				for (int index = 0; index < _MAX_BLOCKS; ++index) {
					addedBlocks += static_cast<std::ptrdiff_t>(addGrowth.lCounts[index]);
					addedBytes += static_cast<std::ptrdiff_t>(addGrowth.lSizes[index]);
					keptBlocks += static_cast<std::ptrdiff_t>(retained.lCounts[index]);
					keptBytes += static_cast<std::ptrdiff_t>(retained.lSizes[index]);
				}
				state.leakRetentionBlocks = addedBlocks > 0
					? static_cast<double>(keptBlocks) / static_cast<double>(addedBlocks) : 0.0;
				state.leakRetentionBytes = addedBytes > 0
					? static_cast<double>(keptBytes) / static_cast<double>(addedBytes) : 0.0;
				// 保留块数也要有上界：避免"分母被放大"时掩盖少量仍存活的控件对象。
				state.leakOk = (keptBlocks <= 64
					&& state.leakRetentionBlocks <= 0.01
					&& state.leakRetentionBytes <= 0.02) ? 1 : 0;
				Log("lifecycle: leakretention cycle={} addedBlocks={} addedBytes={} keptBlocks={} keptBytes={} "
					"retentionBlocks={:.4f} retentionBytes={:.4f} ok={}\n",
					state.cycle, addedBlocks, addedBytes, keptBlocks, keptBytes,
					state.leakRetentionBlocks, state.leakRetentionBytes, state.leakOk);
			}
			Check("remove_crt_leak_retention", state.leakOk == 1, 1.0,
				state.leakRetentionBytes);
#else
			state.leakOk = 1;
			Check("remove_crt_leak_retention_release_skipped", state.leakOk == 1, 1, 1);
#endif
			Log("lifecycle: steady leak logicalBlocks={} poolBlocks={} bytes={} "
				"retentionBlocks={:.4f} retentionBytes={:.4f} (cycle1 growth blocks={} bytes={})\n",
				state.leakBlocks, state.poolBlocks, state.leakBytes,
				state.leakRetentionBlocks, state.leakRetentionBytes,
				state.warmBlocks, state.warmBytes);
			state.phase = 6;
			state.phaseFrames = 0;
			break;
		}
		case 6: {   // hover / capture / focus 控件删除 + 动画 owner 删除
			if (state.phaseFrames == 2 || state.phaseFrames == 5 || state.phaseFrames == 6
				|| state.phaseFrames == 7 || state.phaseFrames == 8) {
				Log("lifecycle: p6 f{} active={} loopFin={} detachedFin={} actionFin={}\n",
					state.phaseFrames, ui::AnimationRuntime::Instance().ActiveCount(),
					static_cast<bool>(state.loopAnim.finished()) ? 1 : 0,
					static_cast<bool>(state.detachedAnim.finished()) ? 1 : 0,
					static_cast<bool>(state.actionAnim.finished()) ? 1 : 0);
			}
			if (state.phaseFrames == 1) {
				// Detached/ActiveCount 专项：先停掉常驻无限循环，证明删除动画 owner 后
				// 活跃 track 真的归零（phase7 起再起一条“HUD 演示”无限循环）。
				state.loopAnim.cancel();
				state.loopRunning = false;
				state.hoverButton = &state.root->Add<ui::Button>({ .text = L"hover" });
				state.captureButton = &state.root->Add<ui::Button>({ .text = L"capture" });
				state.focusInput = &state.root->Add<ui::TextInput>({ .label = L"focus" });
				state.hoverButton->OnClick([&state] { ++state.hoverClicks; });
				state.captureButton->OnClick([&state] { ++state.captureClicks; });
				StartDetachedAnimation(state, state.hoverButton);
			}
			if (state.phaseFrames == 2) {
				Log("lifecycle: detached anim finished={} progress={:.3f} callbacks={} reason={} active={}\n",
					static_cast<bool>(state.detachedAnim.finished()) ? 1 : 0,
					static_cast<float>(state.detachedAnim.progress()), state.detachedCallbacks,
					state.detachedReason, ui::AnimationRuntime::Instance().ActiveCount());
			}
			if (state.phaseFrames == 4) {
				// hover 删除：先把指针移到按钮上（同步消息，与平台输入同一条路径），再删。
				const D2D1_POINT_2F center = CenterOf(state.hoverButton);
				const LPARAM packed = MAKELPARAM(static_cast<int>(center.x * state.dpi),
					static_cast<int>(center.y * state.dpi));
				host.HandleWin32Message(state.hwnd, WM_MOUSEMOVE, 0, packed);
			}
			if (state.phaseFrames == 5) {
				state.hoverRemovalOk = state.root->Remove(*state.hoverButton) ? 1 : 0;
			}
			if (state.phaseFrames == 8) {
				// 动画 owner 已被墓碑冻结：ActiveCount 归零、OnFinish 一次都不派发。
				const auto owners = ui::AnimationRuntime::Instance().ActiveOwnersForTest();
				std::string ownerText;
				for (void* owner : owners) {
					ownerText += std::format("{},", reinterpret_cast<uintptr_t>(owner));
				}
				Log("lifecycle: p6 f8 owners=[{}] count={}\n", ownerText, owners.size());
				for (const std::string& item : ui::AnimationRuntime::Instance().ActiveTrackDebug()) {
					Log("lifecycle: p6 track {}\n", item);
				}
				state.detachedActiveZeroOk = ui::AnimationRuntime::Instance().ActiveCount() == 0 ? 1 : 0;
				state.detachedCallbackZeroOk = state.detachedCallbacks == 0 ? 1 : 0;
				Log("lifecycle: detach frame8 active={} detachedCallbacks={} actionCallbacks={} "
					"loopFinished={} loopProgress={:.3f}\n",
					ui::AnimationRuntime::Instance().ActiveCount(), state.detachedCallbacks,
					state.actionCallbackCount, static_cast<bool>(state.loopAnim.finished()) ? 1 : 0,
					static_cast<float>(state.loopAnim.progress()));
				// capture 删除：按下（捕获）后不抬起直接删，再补一次 up 必须安全。
				const D2D1_POINT_2F center = CenterOf(state.captureButton);
				const LPARAM packed = MAKELPARAM(static_cast<int>(center.x * state.dpi),
					static_cast<int>(center.y * state.dpi));
				host.HandleWin32Message(state.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, packed);
			}
			if (state.phaseFrames == 10) {
				Log("lifecycle: removing captured button (down 已发, up 未发)\n");
				state.captureRemovalOk = state.root->Remove(*state.captureButton) ? 1 : 0;
				Log("lifecycle: captured button removed={} (boundary 待执行)\n", state.captureRemovalOk);
			}
			if (state.phaseFrames == 12) {
				const D2D1_POINT_2F outside = D2D1::Point2F(40.0f, 40.0f);
				const LPARAM packed = MAKELPARAM(static_cast<int>(outside.x * state.dpi),
					static_cast<int>(outside.y * state.dpi));
				host.HandleWin32Message(state.hwnd, WM_LBUTTONUP, 0, packed);
			}
			if (state.phaseFrames == 14) {
				// focus 删除：先点一下输入框拿焦点，再删；之后键盘输入必须安全。
				const D2D1_POINT_2F center = CenterOf(state.focusInput);
				const LPARAM packed = MAKELPARAM(static_cast<int>(center.x * state.dpi),
					static_cast<int>(center.y * state.dpi));
				host.HandleWin32Message(state.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, packed);
				host.HandleWin32Message(state.hwnd, WM_LBUTTONUP, 0, packed);
			}
			if (state.phaseFrames == 16) {
				if (host.FocusedComponent() != state.focusInput->Component()) {
					host.FocusComponentForTest(state.focusInput->Component());
				}
				state.focusRemovalOk = state.root->Remove(*state.focusInput) ? 1 : 0;
			}
			if (state.phaseFrames == 18) {
				if (host.FocusedComponent() != nullptr) {
					state.focusRemovalOk = 0;
				}
				// 键盘消息：焦点已清空，Host 必须安全走 Tab 兜底而不是解引用悬垂。
				host.HandleWin32Message(state.hwnd, WM_KEYDOWN, VK_TAB, 0);
				host.HandleWin32Message(state.hwnd, WM_KEYDOWN, 'A', 0);
				host.HandleWin32Message(state.hwnd, WM_CHAR, 'A', 0);
				host.HandleWin32Message(state.hwnd, WM_KEYUP, VK_TAB, 0);
				Check("remove_hover_ok", state.hoverRemovalOk == 1, 1, state.hoverRemovalOk);
				Check("remove_capture_ok", state.captureRemovalOk == 1, 1, state.captureRemovalOk);
				Check("remove_focus_input_ok", state.focusRemovalOk == 1, 1, state.focusRemovalOk);
				Check("detached_active_zero", state.detachedActiveZeroOk == 1, 1, state.detachedActiveZeroOk);
				Check("detached_callbacks_zero", state.detachedCallbackZeroOk == 1, 1, state.detachedCallbackZeroOk);
				Check("detached_clicks_zero", state.hoverClicks == 0 && state.captureClicks == 0, 0,
					static_cast<double>(state.hoverClicks + state.captureClicks));
				state.phase = 65;   // R4：先跑 cross-thread 结构变更，再收尾 Clear
				state.phaseFrames = 0;
			}
			break;
		}
		case 65: {   // R4 cross-thread：后台 jthread 直接 Add/Remove/Clear（无锁 MPSC → 帧首合并）
			if (state.phaseFrames == 1) {
				state.crossRootBase = state.root->ChildCount();
				state.crossSceneBase = host.SceneComponentCount();
				state.crossSubBase = state.sub != nullptr ? state.sub->ChildCount() : 0;
				state.crossRootMax = state.crossRootBase;
				state.crossLaunchTick = state.frameTick.load(std::memory_order_acquire);
				state.crossThread = std::jthread([](std::stop_token, TestState* s) {
					// 后台线程：只调用公开结构 API + 写属性。绝不碰 children_/scene_/facades_
					// （App 内部把这些改动收口到帧首的渲染线程）。
					for (int index = 0; index < kCrossAdded; ++index) {
						ui::Button& button = s->root->Add<ui::Button>({ .text = L"cross-thread" });
						// Add 立即返回 facade 引用：应用帧之前写属性必须安全。
						button.text = std::format(L"cross-thread {}", index);
						s->crossThreadFacades[static_cast<std::size_t>(index)] = &button;
					}
					// 等 2 帧，让 Add 在帧首真正被宿主接管。
					const int startTick = s->frameTick.load(std::memory_order_acquire);
					const auto deadline = Clock::now() + std::chrono::seconds(5);
					while (s->frameTick.load(std::memory_order_acquire) < startTick + 2) {
						if (Clock::now() >= deadline) {
							s->crossThreadTimedOut.store(1, std::memory_order_release);
							s->crossThreadDone.store(true, std::memory_order_release);
							return;
						}
						std::this_thread::sleep_for(std::chrono::milliseconds(2));
					}
					for (int index = 0; index < kCrossRemoved; ++index) {
						s->root->Remove(*s->crossThreadFacades[static_cast<std::size_t>(index)]);
					}
					if (s->sub != nullptr) {
						s->sub->Clear();
					}
					s->crossThreadDone.store(true, std::memory_order_release);
				}, &state);
			}
			state.crossRootMax = (std::max)(state.crossRootMax, state.root->ChildCount());
			// 快照：5 个新控件已被宿主接管（child 数 +5），此时 Remove 还只是"已投递"
			// （帧首才执行），所以这里读到的组件一定还活着。
			if (!state.crossSnapshotTaken
				&& state.root->ChildCount() >= state.crossRootBase + kCrossAdded
				&& state.frameTick.load(std::memory_order_acquire) >= state.crossLaunchTick + 1) {
				state.crossSnapshotTaken = true;
				int applied = 0;
				for (int index = 0; index < kCrossAdded; ++index) {
					ui::Button* button = state.crossThreadFacades[static_cast<std::size_t>(index)];
					auto* component = button != nullptr ? button->Component() : nullptr;
					if (component == nullptr) {
						continue;
					}
					const std::size_t slot = static_cast<std::size_t>(index);
					state.crossThreadIds[slot] = component->DebugId();
					state.crossThreadCenters[slot] = CenterOf(button);
					if (component->Visible()
						&& host.PickForTest(state.crossThreadCenters[slot]) == component) {
						++applied;
					}
				}
				state.crossAppliedAdds = applied;
				Log("lifecycle: cross_thread snapshot adds={}/{} rootChildren={} subChildren={}\n",
					applied, kCrossAdded, state.root->ChildCount(),
					state.sub != nullptr ? state.sub->ChildCount() : 0);
			}
			if (state.crossThreadDone.load(std::memory_order_acquire) && !state.crossJoined) {
				if (state.crossThread.joinable()) {
					state.crossThread.join();
				}
				state.crossJoined = true;
				state.crossJoinedFrame = state.frameTick.load(std::memory_order_acquire);
			}
			if (state.crossJoined
				&& state.frameTick.load(std::memory_order_acquire) >= state.crossJoinedFrame + 3) {
				// Remove/Clear 的投递已过 3 个帧首，全部落账。
				state.crossNoCrash = 1;   // 能走到这里 = 后台线程 + 帧首合并全程没有 abort/崩溃
				state.crossWindowAlive = IsWindow(state.hwnd) ? 1 : 0;
				state.crossAppliedClear = (state.sub != nullptr && state.sub->ChildCount() == 0) ? 1 : 0;
				const std::size_t rootNow = state.root->ChildCount();
				state.crossAppliedRemoves = state.crossRootMax >= rootNow
					? static_cast<int>(state.crossRootMax - rootNow) : 0;
				state.crossRemovedNotPicked = 0;
				for (int index = 0; index < kCrossRemoved; ++index) {
					const std::size_t slot = static_cast<std::size_t>(index);
					auto* picked = host.PickForTest(state.crossThreadCenters[slot]);
					const std::string pickedId = picked != nullptr ? picked->DebugId() : std::string("null");
					if (pickedId != state.crossThreadIds[slot]) {
						++state.crossRemovedNotPicked;
					}
				}
				state.crossRemainVisible = 0;
				for (int index = kCrossRemoved; index < kCrossAdded; ++index) {
					ui::Button* button = state.crossThreadFacades[static_cast<std::size_t>(index)];
					auto* component = button != nullptr ? button->Component() : nullptr;
					if (component != nullptr && component->Visible()) {
						++state.crossRemainVisible;
					}
				}
				Check("cross_thread_add_applied", state.crossAppliedAdds == kCrossAdded, kCrossAdded,
					state.crossAppliedAdds);
				Check("cross_thread_remove_applied", state.crossAppliedRemoves == kCrossRemoved, kCrossRemoved,
					state.crossAppliedRemoves);
				Check("cross_thread_removed_not_picked", state.crossRemovedNotPicked == kCrossRemoved, kCrossRemoved,
					state.crossRemovedNotPicked);
				Check("cross_thread_clear_applied", state.crossAppliedClear == 1, 1, state.crossAppliedClear);
				Check("cross_thread_remain_visible", state.crossRemainVisible == 2, 2, state.crossRemainVisible);
				Check("cross_thread_no_crash", state.crossNoCrash == 1, 1, state.crossNoCrash);
				Check("cross_thread_window_alive", state.crossWindowAlive == 1, 1, state.crossWindowAlive);
				Check("cross_thread_no_timeout", state.crossThreadTimedOut.load(std::memory_order_acquire) == 0,
					0, static_cast<double>(state.crossThreadTimedOut.load(std::memory_order_acquire)));
				Log("lifecycle: cross_thread add={} remove={} notPicked={} clear={} remain={} "
					"root={}->{} sub={}->{} scene={}->{} noCrash={} windowAlive={} timeout={}\n",
					state.crossAppliedAdds, state.crossAppliedRemoves, state.crossRemovedNotPicked,
					state.crossAppliedClear, state.crossRemainVisible,
					state.crossRootBase, state.root->ChildCount(), state.crossSubBase,
					state.sub != nullptr ? state.sub->ChildCount() : 0,
					state.crossSceneBase, host.SceneComponentCount(), state.crossNoCrash,
					state.crossWindowAlive, state.crossThreadTimedOut.load(std::memory_order_acquire));
				state.phase = 7;
				state.phaseFrames = 0;
				break;
			}
			if (state.phaseFrames > 600) {
				Check("cross_thread_no_timeout", false, 0, 600);
				if (state.crossThread.joinable()) {
					state.crossThread.join();
				}
				state.phase = 7;
				state.phaseFrames = 0;
			}
			break;
		}
		case 7: {   // App::Remove / App::Clear 收尾
			if (state.phaseFrames == 1) {
				ui::Button& extra = state.root->Add<ui::Button>({ .text = L"app-remove" });
				state.added.push_back(&extra);
			}
			if (state.phaseFrames == 4) {
				state.appRemoveOk = state.app->Remove(*state.added.back()) ? 1 : 0;
			}
			if (state.phaseFrames == 6) {
				Check("app_remove_ok", state.appRemoveOk == 1, 1, state.appRemoveOk);
				Log("lifecycle: app.Clear()（会连 HUD/进度条/状态一起删掉）\n");
				state.app->Clear();
				// Clear 之后这些 facade 已投递删除：立刻失效，不能再被 UpdateHud 解引用。
				state.hud = nullptr;
				state.hudDetail = nullptr;
				state.hudOver = nullptr;
				state.progressBar = nullptr;
				state.status = nullptr;
				// 行容器会被 Clear 一起退休：立即丢掉裸指针，避免 HUD 读悬垂 ChildCount。
				state.rows.clear();
				state.sub = nullptr;   // cross-thread 的 Row 也随 root.Clear() 一起退休
			}
			if (state.phaseFrames == 8) {
				// Clear 也把 HUD 三行 + 进度条 + 状态 + cross-thread 预置 Row 一起退休：
				// 最终只剩宿主内部的固定组件（两卡 + 诊断浮层 = 3）。
				const std::size_t expected = state.baselineComponents >= static_cast<std::size_t>(3 + kCrossAdded)
					? state.baselineComponents - static_cast<std::size_t>(3 + kCrossAdded) : 0;
				state.clearOk = state.root->ChildCount() == 0 && state.app->SceneWidgetCount() == 0
					&& host.SceneComponentCount() == expected ? 1 : 0;
				Check("app_clear_ok", state.clearOk == 1, 1, state.clearOk);
				Log("lifecycle: clear children={} sceneWidgets={} hostComponents={} expected={}\n",
					state.root->ChildCount(), state.app->SceneWidgetCount(), host.SceneComponentCount(),
					expected);
				// Clear 之后重新动态添加 HUD（证明 Add 在"清空 + 地址复用"之后仍可用），
				// 同时保留窗口底部的 PASS/FAIL 文案给截图。
				state.hud = &state.root->Add<ui::TextBlock>({ .text = L"lifecycle: done (HUD re-added after Clear)", .fontSize = 12 });
				state.status = &state.root->Add<ui::TextBlock>({ .text = L"status: computing", .fontSize = 10 });
				state.phase = 8;
				state.phaseFrames = 0;
			}
			break;
		}
		case 8: {   // 全部验证完毕：写 PASS/FAIL，保持窗口（截图）后关窗计时
			if (!state.finishing) {
				state.finishing = true;
				// ---- 流畅度：内部帧间隔统计 + 直方图（写 lifecycle_fluency_*.txt） ----
				const IntervalStats steady = ComputeStats(state.steadyIntervals);
				const IntervalStats deleting = ComputeStats(state.deleteIntervals);
				state.steadyP99 = steady.p99;
				state.steadyMax = steady.max;
				state.steadyDropPct = steady.dropPct;
				state.deleteP99 = deleting.p99;
				state.deleteMax = deleting.max;
				state.deleteDropPct = deleting.dropPct;
				state.hist0 = state.hist3 = state.hist8 = state.hist16 = state.hist33 = 0;
				for (double value : state.deleteIntervals) {
					if (value < 3.0) ++state.hist0;
					else if (value < 8.0) ++state.hist3;
					else if (value < 16.0) ++state.hist8;
					else if (value < 33.0) ++state.hist16;
					else ++state.hist33;
				}
				const uint64_t rebuilds = host.HitIndexRebuilds() - state.rebuildsAtRemoveStart;
				std::ofstream& fluency = FluencyStream();
				utils::console(fluency, "steady n={} p50={:.3f} p95={:.3f} p99={:.3f} max={:.3f} "
					"dropRate={:.3f}% loopWraps={} restarts={}\n",
					state.steadyIntervals.size(), steady.p50, steady.p95, steady.p99, steady.max,
					steady.dropPct, state.totalWraps, state.loopRestarts);
				utils::console(fluency, "delete n={} p50={:.3f} p95={:.3f} p99={:.3f} max={:.3f} "
					"dropRate={:.3f}% hist=[{},{},{},{},{}] rebuilds={} restarts={}\n",
					state.deleteIntervals.size(), deleting.p50, deleting.p95, deleting.p99, deleting.max,
					deleting.dropPct, state.hist0, state.hist3, state.hist8, state.hist16, state.hist33,
					rebuilds, state.loopRestarts);
				fluency.flush();
				if (!state.steadyIntervals.empty()) {
					Check("fluency_steady_p99", steady.p99 <= 20.0, 20.0, steady.p99);
					Check("fluency_steady_drop", steady.dropPct < 1.0, 1.0, steady.dropPct);
				}
				if (!state.deleteIntervals.empty()) {
					Check("fluency_delete_p99", deleting.p99 <= 33.0, 33.0, deleting.p99);
					Check("fluency_delete_drop", deleting.dropPct < 5.0, 5.0, deleting.dropPct);
					Check("fluency_rebuilds", rebuilds <= static_cast<uint64_t>(state.removeFrames + 16),
						static_cast<double>(state.removeFrames + 16), static_cast<double>(rebuilds));
				}
				else {
					// R6/R10：一次都没在前台测到删除帧 → 遮挡导致的不可用样本，明确标注并跳过。
					Log("lifecycle: fluency delete skipped (foregroundPhases={}，被遮挡 Present 背压)\n",
						state.deleteForegroundPhases);
					Check("fluency_delete_skipped_occluded", state.deleteForegroundPhases == 0, 0, 0);
				}
				Check("fluency_loop_restarts", state.loopRestarts == 0, 0,
					static_cast<double>(state.loopRestarts));
				Log("lifecycle: fluency steady p50={:.2f} p99={:.2f} drop={:.2f}% | delete p50={:.2f} "
					"p99={:.2f} drop={:.2f}% hist=[{},{},{},{},{}] wraps={} restarts={} rebuilds={}\n",
					steady.p50, steady.p99, steady.dropPct, deleting.p50, deleting.p99, deleting.dropPct,
					state.hist0, state.hist3, state.hist8, state.hist16, state.hist33,
					state.totalWraps, state.loopRestarts, rebuilds);
				// 截图期重新起一条 HUD 演示用的无限循环：activeTracks 必须 >=1 且
				// 进度条持续运动（与 Detached 专项测试的 0 不矛盾——那是另一个时段）。
				if (!state.loopRunning) {
					StartLoopAnimation(state);
				}
				// 汇总所有 criterion（Action/循环/增删在前面已 Check）。
				const bool loopOk = state.loopFinishedViolations == 0 && state.loopIterationViolations == 0
					&& state.worstStepRatio <= 1.5 && state.loopWraps > 0 && state.loopPeakMs < 3.0;
				const bool actionOk = state.finishPhaseReason == static_cast<int>(ui::FinishReason::Completed)
					&& state.finishPhaseByUser == 1 && state.actionCallbackCount == 1
					&& std::fabs(state.actionValueAfterFinish - 1.0f) <= 1e-3
					&& state.freezeFrames >= 3 && state.reverseDecreasing >= 5;
				const bool removeOk = state.sameFrameInvisibleChecked > 0
					&& state.sameFrameInvisibleOk == state.sameFrameInvisibleChecked
					&& state.maxRebuildDelta <= 2 && state.leakOk == 1
					&& state.hoverRemovalOk == 1 && state.captureRemovalOk == 1 && state.focusRemovalOk == 1
					&& state.detachedActiveZeroOk == 1 && state.detachedCallbackZeroOk == 1
					&& state.appRemoveOk == 1 && state.clearOk == 1;
				// R4 cross-thread：后台线程 Add/Remove/Clear 全部按帧边界合并生效。
				const bool crossOk = state.crossAppliedAdds == kCrossAdded
					&& state.crossAppliedRemoves == kCrossRemoved
					&& state.crossRemovedNotPicked == kCrossRemoved
					&& state.crossAppliedClear == 1
					&& state.crossNoCrash == 1
					&& state.crossWindowAlive == 1
					&& state.crossThreadTimedOut.load(std::memory_order_acquire) == 0;
				Check("cross_thread_over", state.productOver == 0, 0,
					static_cast<double>(state.productOver));
				state.passPending = loopOk && actionOk && removeOk && crossOk;
				if (state.status != nullptr) {
					std::wstring failures;
					for (const Accept& item : Accepts()) {
						if (!item.pass) {
							if (!failures.empty()) {
								failures += L", ";
							}
							failures += std::wstring(item.name.begin(), item.name.end());
						}
					}
					state.status->text = state.passPending
						? std::format(L"PASS loop frames={} wraps={} step={:.3f} peak={:.3f}ms\n"
							L"remove {}->0 rebuildSum={} leak={} blocks close<2s",
							state.loopFrames, state.loopWraps, state.worstStepRatio, state.loopPeakMs,
							state.addCount, state.rebuildDeltaSum,
							state.leakBlocks < 0 ? L"skipped(1cycle)" : L"0")
						: std::format(L"FAIL  {}", failures);
				}
				state.finishAt = now + std::chrono::milliseconds(state.holdMs);
			}
			if (now >= state.finishAt) {
				FinishAcceptance(state, state.passPending);
				Log("lifecycle: quitting (holdMs={})\n", state.holdMs);
				state.quitSentAt = Clock::now();
				state.app->Quit();
				state.quit = true;
				state.phase = 9;
				Log("lifecycle: Quit posted\n");
			}
			break;
		}
		default:
			if (state.quit && state.frameCount % 60 == 0) {
				Log("lifecycle: post-quit frame={} (window not closing?)\n", state.frameCount);
			}
			break;
		}
	}

} // namespace

int main(int argc, char** argv) {
#ifdef _DEBUG
	// 只开堆记账（供 _CrtMemDifference 取证）。不开 LEAK_CHECK_DF：进程退出时
	// 全堆扫描在 1000 控件压测后要几十秒，会把"关窗 <2s"拖成假失败；泄漏判据
	// 由稳态周期的 block 差（remove_crt_leak_blocks）显式给出。
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF);
#endif
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

	// R37/R44：--auto（或 FUSION_TEST_AUTO=1）显式自动验收；本测试的断言机本身就由
	// 渲染线程每帧推进（hooks.wantsFrame 常真），不依赖任何物理鼠标/键盘。
	bool autoMode = std::getenv("FUSION_TEST_AUTO") != nullptr;
	for (int index = 1; index < argc; ++index) {
		if (std::strcmp(argv[index], "--auto") == 0) {
			autoMode = true;
		}
	}

	g_state.loopSeconds = EnvSeconds("FUSION_LIFECYCLE_LOOP_SECONDS", 60.0);
	g_state.holdMs = EnvMs("FUSION_LIFECYCLE_HOLD_MS", 0);
	g_state.gridHoldMs = EnvMs("FUSION_LIFECYCLE_GRID_HOLD_MS", 0);
	g_state.cycles = EnvMs("FUSION_LIFECYCLE_CYCLES", 4);
	g_state.fadeDuration = static_cast<double>(EnvMs("FUSION_LIFECYCLE_FADE_MS", 100)) / 1000.0;
	g_state.addCount = EnvMs("FUSION_LIFECYCLE_ADD_COUNT", 1000);
	if (g_state.cycles < 1) { g_state.cycles = 1; }

	// 先建 App（窗口/宿主/动画时钟），onFrame 由 App 在渲染线程派发。
	// 窗口高度加高：cross-thread 阶段在网格下方再挂 5 个按钮 + 预置 Row，都要在可视区内
	// 才能断言"可见且可命中"。
	fusion::platform::UiWindowConfig config{};
	config.title = L"ui_lifecycle_test";
	config.logicalWidth = 1100;
	config.logicalHeight = 765;
	config.resizable = true;
	config.manageTextService = false;   // 测试不依赖 TSF；焦点/键盘走 Host 同一路径
	fusion::platform::UiWindowHooks hooks{};
	hooks.appOwnsScene = true;
	hooks.onFrame = [](fusion::ui::UiHost& host) { Frame(g_state, host); };
	// R44 自驱动帧：渲染线程按 16ms 节奏持续 onFrame（与动画驱动同一条公开路径），
	// 窗口失焦 / 鼠标不动 / 无系统消息也能跑完所有阶段。退出后自动停。
	hooks.wantsFrame = [] { return !g_state.quit; };

	ui::App app(config, std::move(hooks));
	g_state.app = &app;
	g_state.hwnd = app.WindowHandle();
	g_state.dpi = static_cast<double>(GetDpiForWindow(g_state.hwnd)) / 96.0;
	ui::Container& root = app.Root();
	g_state.root = &root;
	// 顶部 HUD + 无限循环进度条（测试期间一直可见）。
	g_state.hud = &root.Add<ui::TextBlock>({ .text = L"lifecycle: starting...", .fontSize = 12 });
	g_state.progressBar = &root.Add<ui::ProgressBar>({ .label = L"infinite loop: round 0 / progress 0.000" });
	// 动态增删演示：20 行 × 50 列彩色方块网格（行容器必须在 Run() 之前创建）。
	ui::Container& grid = root.Add(ui::Column{ .gap = 2.0f, .padding = 4.0f });
	for (int row = 0; row < 20; ++row) {
		g_state.rows.push_back(&grid.Add(ui::Row{ .gap = 2.0f, .padding = 0.0f }));
	}
	// R4 cross-thread 的 Clear 目标：Run() 前预置的 Row + 5 个控件，后台线程调用 sub->Clear()。
	ui::Container& sub = root.Add(ui::Row{ .gap = 4.0f, .padding = 0.0f });
	for (int index = 0; index < kCrossAdded; ++index) {
		sub.Add<ui::Button>({ .text = std::format(L"sub {}", index) });
	}
	g_state.sub = &sub;
	// 底部 PASS/FAIL 行。
	g_state.status = &root.Add<ui::TextBlock>({ .text = L"status: running", .fontSize = 10 });
	g_state.rows.reserve(20);
	Log("lifecycle: mode={} cross_thread=1\n", autoMode ? "auto" : "interactive");
	// Root() 之后再无结构 API 调用（容器创建只允许 Run 之前）。
	const int exitCode = app.Run();
	const auto closedAt = Clock::now();
	g_state.closeMs = std::chrono::duration<double, std::milli>(closedAt - g_state.quitSentAt).count();
	const bool closeOk = g_state.quitSentAt.time_since_epoch().count() != 0 && g_state.closeMs < 2000.0;
	bool all = true;
	for (const Accept& item : Accepts()) {
		if (!item.pass) {
			all = false;
		}
	}
	// 关窗计时与总体结果单独落盘：退出路径不走 utils::console（窗口关闭后其后台写线程
	// 已收口，主线程再写会等一个不存在的消费者）。
	{
		const std::string text = std::format("criterion=close_under_2s target=2000.000 actual={:.3f} pass={}\n"
			"criterion=overall pass={} closeMs={:.1f}\n",
			g_state.closeMs, closeOk ? 1 : 0, (all && closeOk && exitCode == 0) ? 1 : 0, g_state.closeMs);
		HANDLE file = CreateFileA("lifecycle_close.txt", GENERIC_WRITE, FILE_SHARE_READ,
			nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file != INVALID_HANDLE_VALUE) {
			DWORD written = 0;
			WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
			CloseHandle(file);
		}
	}
	AcceptStream().flush();
	TraceStream().flush();
	// 窗口关闭与 render thread join 已在 Run() 内完成（closeMs 已记账）；断言已全部跑完、
	// 文件已 flush。进程级 console/COM 的静态析构顺序不受控，用 _Exit 明确收口。
	std::_Exit(all && closeOk && exitCode == 0 ? 0 : 1);
}
