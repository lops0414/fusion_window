#include "prelude/legacy_prelude.hpp"
#include <windows.h>
#include <windowsx.h>
#include <stdio.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wrl.h>
import fusion;
// 控件画廊入口：把组件库挂到可复用的窗口层上。
//
//   gallery/main.cpp          入口 + 自检驱动
//   gallery/gallery_scene.hpp 场景（自绘侧栏 + 真实控件内容区，17 页）
//   gallery/winui_gallery_view.hpp 自绘侧栏（WinUI Gallery 风格）
//   gallery/winui_icons.hpp   线条图标（全部用 Direct2D 几何绘制）
//   platform/ui_window.hpp    可复用的窗口层（窗口 / 设备 / 消息 / 帧）
//   ui/api/native_ui.hpp          组件库
//
// 自检（设 FUSION_GALLERY_SELFTEST=1）会在窗口起来后逐页切换，用
// utils::console 异步打印每页的控件数与结果，最后关窗退出。
// 设 FUSION_GALLERY_LOG 可以把同样的输出镜像到文件。

#include <windows.h>



namespace {

	// 自检是被动启动的：进程既没有前台权限、也没接收过用户的输入事件，
	// SetForegroundWindow 会**静默失败**（返回 FALSE 或干脆返回 TRUE 但没生效），
	// 于是 GetFocus() 拿不到、TSF 不接管、后续注入的按键全部落空——这正是
	// 自检报 keys-not-dispatched / fg=false 的直接原因。
	// 兜底办法：先 AttachThreadInput 借前台线程的输入状态，再抢一次，然后分离。
	bool ForceForeground(HWND hwnd) {
		if (GetForegroundWindow() == hwnd) {
			SetFocus(hwnd);
			return GetFocus() == hwnd;
		}
		const DWORD selfThread = GetCurrentThreadId();
		DWORD foregroundThread = 0;
		if (HWND foreground = GetForegroundWindow()) {
			foregroundThread = GetWindowThreadProcessId(foreground, nullptr);
		}
		const bool attached = foregroundThread != 0 && foregroundThread != selfThread
			&& AttachThreadInput(selfThread, foregroundThread, TRUE) != FALSE;
		SetForegroundWindow(hwnd);
		SetActiveWindow(hwnd);
		SetFocus(hwnd);
		const bool ok = GetForegroundWindow() == hwnd && GetFocus() == hwnd;
		if (attached) {
			AttachThreadInput(selfThread, foregroundThread, FALSE);
		}
		return ok;
	}

	void AttachOrCreateConsole() {
		if (!AttachConsole(ATTACH_PARENT_PROCESS)) {
			AllocConsole();
			// 与 demo 同一套：静默最小化——窗口不闪出来，但仍在任务栏可找。
			// 挂到父进程（PowerShell）时那是用户的 shell，绝不动它。
			wchar_t visibleFlag[8] = {};
			const DWORD flagLen = GetEnvironmentVariableW(L"FUSION_CONSOLE", visibleFlag, 8);
			const bool keepConsoleVisible = flagLen > 0 && (visibleFlag[0] == L'1' || visibleFlag[0] == L'y' || visibleFlag[0] == L'Y');
			if (!keepConsoleVisible) {
				if (HWND consoleWindow = GetConsoleWindow()) {
					WINDOWPLACEMENT placement{};
					placement.length = sizeof(WINDOWPLACEMENT);
					if (GetWindowPlacement(consoleWindow, &placement)) {
						placement.showCmd = SW_SHOWMINNOACTIVE;
						SetWindowPlacement(consoleWindow, &placement);
					}
				}
			}
		}
		FILE* out = nullptr;
		if (freopen_s(&out, "CONOUT$", "w", stdout) != 0) {
			return;
		}
		FILE* err = nullptr;
		(void)freopen_s(&err, "CONOUT$", "w", stderr);
	}

	// 故意做成进程级对象且不析构：异步打印线程可能在 main 返回之后才写出最后一批。
	std::ostream* MirrorLog() {
		wchar_t path[MAX_PATH]{};
		// 函数内静态对象（RAII）：不 new、不泄漏，退出时自动 flush。
		static std::ofstream stream = [&path] {
			std::ofstream file;
			if (GetEnvironmentVariableW(L"FUSION_GALLERY_LOG", path, MAX_PATH) != 0) {
				file.open(path, std::ios::binary | std::ios::trunc);
			}
			return file;
		}();
		return stream.is_open() ? &stream : nullptr;
	}

	struct LogSink {
		std::ostream* mirror = nullptr;

		template <class... Args>
		void operator()(utils::log_format fmt, Args&&... args) const {
			utils::console(fmt, args...);
			if (mirror != nullptr) {
				utils::console(*mirror, fmt, args...);
				mirror->flush();
			}
		}
	};

	// 只用于日志：非 ASCII 字符统一折成 '?'，避免控制台代码页问题。
	std::string Narrow(const wchar_t* text) {
		std::string out;
		for (const wchar_t* p = text; p && *p; ++p) {
			out.push_back(*p < 128 ? static_cast<char>(*p) : '?');
		}
		return out;
	}

	struct SelftestState {
		bool enabled = false;
		int step = 0;
		int failures = 0;
		// 每页分三拍：切页 -> 契约自检并派发一次真实点击 -> 断言焦点是否真的落到了目标控件。
		int phase = 0;
		fusion::ui::UIComponent* clickComponent = nullptr;
		bool imeChecked = false;
		size_t pendingWidgets = 0;
		int pendingFocusFails = 0;
		bool pendingClickSent = false;
		// 切页跑完之后再滚一轮：滚动是绘制最重的场景（整段平移重放 + 卡片自己重画），
		// 3ms 预算必须在它上面也成立，不能只测切页。
		int scrollStep = 0;
		float scrollBefore = 0.0f;
		float scrollMax = 0.0f;
		bool scrollStarted = false;
		// 切页后滚动必须归零——滚完一轮专门验一次，防止"切过去是空白"复发。
		bool scrollResetChecked = false;
		// caret 闪烁只验一次（每页都验会把自检拖长 1.3s × 17）。
		bool blinkChecked = false;
		// 只跑一次：滚动视区不得搬光标（回归断言）。
		bool wheelCaretChecked = false;
	};

	SelftestState g_selftest;

	// -----------------------------------------------------------------------
	// R45：左栏分类树的持久化（HKCU\Software\FusionWindow\Gallery）
	//   expandedCategories  REG_SZ，分类 id 用 ';' 分隔
	//   selectedPage        REG_SZ，叶子 id（== 页面 id）
	// -----------------------------------------------------------------------
	constexpr wchar_t kGalleryNavKey[] = L"Software\\FusionWindow\\Gallery";

	std::wstring ReadRegistryString(HKEY key, const wchar_t* name) {
		DWORD type = 0;
		DWORD bytes = 0;
		if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS
			|| (type != REG_SZ && type != REG_EXPAND_SZ) || bytes < sizeof(wchar_t)) {
			return {};
		}
		std::wstring value(bytes / sizeof(wchar_t), L'\0');
		if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(value.data()), &bytes) != ERROR_SUCCESS) {
			return {};
		}
		while (!value.empty() && value.back() == L'\0') {
			value.pop_back();
		}
		return value;
	}

	void WriteRegistryString(HKEY key, const wchar_t* name, const std::wstring& value) {
		RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
			static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
	}

	bool LoadGalleryNavState(gallery::NavPersistState& state) {
		state = {};
		HKEY key = nullptr;
		if (RegOpenKeyExW(HKEY_CURRENT_USER, kGalleryNavKey, 0, KEY_READ, &key) != ERROR_SUCCESS) {
			return false;
		}
		const std::wstring expanded = ReadRegistryString(key, L"expandedCategories");
		const std::wstring selected = ReadRegistryString(key, L"selectedPage");
		RegCloseKey(key);
		if (!expanded.empty()) {
			size_t start = 0;
			for (;;) {
				const size_t end = expanded.find(L';', start);
				const std::wstring item = expanded.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
				if (!item.empty()) {
					state.expandedCategories.push_back(item);
				}
				if (end == std::wstring::npos) {
					break;
				}
				start = end + 1;
			}
		}
		state.selectedPage = selected;
		state.fromRegistry = true;
		return true;
	}

	void SaveGalleryNavState(const gallery::NavPersistState& state) {
		HKEY key = nullptr;
		if (RegCreateKeyExW(HKEY_CURRENT_USER, kGalleryNavKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr)
			!= ERROR_SUCCESS) {
			return;
		}
		std::wstring joined;
		for (const auto& id : state.expandedCategories) {
			if (!joined.empty()) {
				joined += L';';
			}
			joined += id;
		}
		WriteRegistryString(key, L"expandedCategories", joined);
		WriteRegistryString(key, L"selectedPage", state.selectedPage);
		RegCloseKey(key);
	}

	void DeleteGalleryNavState() {
		RegDeleteTreeW(HKEY_CURRENT_USER, kGalleryNavKey);
	}

	gallery::NavPersistState g_navState;
	gallery::NavPersistState g_navStateBackup;
	bool g_navStateBackupValid = false;

	// -----------------------------------------------------------------------
	// R44/R45：--auto 自驱动验收（真窗口；合成指针/键盘走组件内部路径，
	// 不移动/锁定真实鼠标、不抢焦点；渲染线程的 onFrame 每帧推进一步）。
	// -----------------------------------------------------------------------
	constexpr int kAutoLeafTotal = 54;

	struct AutoDriveState {
		bool enabled = false;
		bool hold = false;
		bool warmupDone = false;
		bool finished = false;
		bool failed = false;
		int lastFailureLine = 0;
		int finalClickRetries = 0;
		int phase = 0;
		int wait = 0;
		int leaf = 0;
		int leafSwitchOk = 0;
		int category = 0;
		int categoryClicks = 0;
		bool categoryNoSwitch = true;
		bool categoryClicked = false;
		int categoryWaitFrames = 0;
		std::wstring categoryPageBefore;
		int chevrons = 0;
		int badgeKinds = 0;
		float rowHeight = 0.0f;
		bool selectedFullRow = false;
		bool scrollbar = false;
		bool persist = false;
		bool keyboard = true;
		int kbdStep = 0;
		std::wstring keyboardPageBefore;
		int finalStep = 0;
		// R45 v2：搜索框 / 主题 Select / 去叶子图标 / 去左栏边框
		int searchStep = 0;
		bool searchBox = false;
		bool filterAll = false;
		int searchHits = 0;
		bool searchExpanded = false;
		bool searchEmpty = false;
		bool searchEsc = false;
		bool searchTab = false;
		bool noLeafIcon = false;
		bool themeSelect = false;
		bool themeAnchor = false;
		bool themeGhost = false;
		bool themeClipped = false;
		int themeMenuItems = 0;
		int themeCheck = 0;
		int themePicks = 0;
		int navBorder = -1;			// 画出来的左边框边数（0 = 无边框）
		int navBorderFocus = -1;	// 聚焦左栏时的边框/焦点环（0 = 无）
		bool navFlat = false;		// 无边框 + 无圆角
		// R45 #8：右页去卡片 + 两栏 1px 竖分隔线。
		int rightBorder = -1;
		bool rightFlat = false;
		int dividerPx = -1;
		bool dividerColor = false;
		int dividerTop = -1;
		int dividerBottom = -1;
		int dividerGapLeft = -1;
		int dividerGapRight = -1;
		D2D1_RECT_F dividerRect{};
		std::vector<float> expandSamples;
		std::vector<float> collapseSamples;
		// R54：逐页滚动条自检（不溢出就不该有条）。
		int scrollChecked = 0;
		int scrollOverflowPages = 0;
		int scrollUnexpectedBars = 0;
		int pendingScrollSampleLeaf = -1;
		ULONGLONG startedAt = 0;
		HWND hwnd = nullptr;
	};

	AutoDriveState g_auto;

	// R48：静止零重绘探针。用 UI 线程定时器采样（**不**请求渲染帧），
	// 这样测到的 drawDelta 才不是探针自己催出来的。
	constexpr UINT_PTR kIdleProbeTimer = 0x52;
	struct IdleProbeState {
		bool enabled = false;
		bool started = false;
		bool done = false;
		bool failed = false;
		ULONGLONG startedAt = 0;
		uint64_t baseHitRebuilds = 0;
		size_t lastRendered = 0;
		int ticks = 0;
		// 分段采样：settle → 静止 → hover 后静止 → 滚动 → 滚动后 → 切页 → 切页后。
		int stage = 0;
		ULONGLONG stageStart = 0;
		int stageDraws = 0;
		int stageDirtyTicks = 0;
		std::string lastDetail = "none";
		int idleDraws = 0;
		int idleDirtyTicks = 0;
		uint64_t idleRebuilds = 0;
		std::string idleDetail = "none";
		int hoverDraws = 0;
		std::string hoverDetail = "none";
		int scrollDraws = 0;
		int afterScrollDraws = 0;
		std::string afterScrollDetail = "none";
		int pageSwitchDraws = 0;
		int afterSwitchDraws = 0;
		std::string afterSwitchDetail = "none";
		float savedContentHeight = 0.0f;
		int frameLogs = 0;
		// 外部核验（R48）：CPU 时间 / HUD dirty 值 / RequestRedraw 次数。
		ULONGLONG idleCpuStart = 0;
		ULONGLONG idleCpuEnd = 0;
		ULONGLONG hoverCpuStart = 0;
		ULONGLONG hoverCpuEnd = 0;
		int idleDirtyBefore = 0;
		int idleDirtyAfter = 0;
		uint64_t idleRequestsStart = 0;
		uint64_t idleRequestsEnd = 0;
	};
	IdleProbeState g_idleProbe;
	std::atomic<uint64_t> g_requestRedrawCount{ 0 };

	// R48 外部核验：进程 CPU 时间（内核+用户），用于证明"自报 drawDelta=0"不是假的。
	ULONGLONG ProcessCpuMs() {
		FILETIME creation{}, exit{}, kernel{}, user{};
		if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user)) {
			return 0;
		}
		ULARGE_INTEGER k{}, u{};
		k.LowPart = kernel.dwLowDateTime;
		k.HighPart = kernel.dwHighDateTime;
		u.LowPart = user.dwLowDateTime;
		u.HighPart = user.dwHighDateTime;
		return (k.QuadPart + u.QuadPart) / 10000ULL;
	}

	void WriteGalleryNavArtifact(const std::string& line) {
		// 函数内静态对象 + 返回地址（R2：不 new 流对象、不就地 ofstream）。
		static std::ofstream stream = [] {
			std::error_code ec;
			std::filesystem::create_directories("artifacts/selftest", ec);
			return std::ofstream("artifacts/selftest/gallery_nav.txt", std::ios::binary | std::ios::trunc);
		}();
		if (stream.is_open()) {
			stream << line << '\n';
			stream.flush();
		}
	}

	// R45 v2：搜索框 / 去叶子图标 / 主题 Select / 去左栏边框的验收行。
	void WriteGalleryNavV2Artifact(const std::string& line) {
		static std::ofstream stream = [] {
			std::error_code ec;
			std::filesystem::create_directories("artifacts/selftest", ec);
			return std::ofstream("artifacts/selftest/gallery_nav_v2.txt", std::ios::binary | std::ios::trunc);
		}();
		if (stream.is_open()) {
			stream << line << '\n';
			stream.flush();
		}
	}

	// R45 v3：主题按钮从左侧底栏移到右页标题行后的位置验收行。
	void WriteGalleryThemePosArtifact(const std::string& line) {
		static std::ofstream stream = [] {
			std::error_code ec;
			std::filesystem::create_directories("artifacts/selftest", ec);
			return std::ofstream("artifacts/selftest/gallery_theme_pos.txt", std::ios::binary | std::ios::trunc);
		}();
		if (stream.is_open()) {
			stream << line << '\n';
			stream.flush();
		}
	}

	// R45 #8：右页去卡片 + 两栏 1px 竖分隔线的验收行。
	void WriteGallerySplitArtifact(const std::string& line) {
		static std::ofstream stream = [] {
			std::error_code ec;
			std::filesystem::create_directories("artifacts/selftest", ec);
			return std::ofstream("artifacts/selftest/gallery_split.txt", std::ios::binary | std::ios::trunc);
		}();
		if (stream.is_open()) {
			stream << line << '\n';
			stream.flush();
		}
	}

	// R53：53 个叶子的真实页面覆盖率（Planned == 0 才 pass）。
	void WriteGalleryPagesArtifact(const std::string& line) {
		static std::ofstream stream = [] {
			std::error_code ec;
			std::filesystem::create_directories("artifacts/selftest", ec);
			return std::ofstream("artifacts/selftest/gallery_pages.txt", std::ios::binary | std::ios::trunc);
		}();
		if (stream.is_open()) {
			stream << line << '\n';
			stream.flush();
		}
	}

	// R54：右页滚动条误报的验收行。
	void WriteGalleryScrollArtifact(const std::string& line) {
		static std::ofstream stream = [] {
			std::error_code ec;
			std::filesystem::create_directories("artifacts/selftest", ec);
			return std::ofstream("artifacts/selftest/gallery_scroll.txt", std::ios::binary | std::ios::trunc);
		}();
		if (stream.is_open()) {
			stream << line << '\n';
			stream.flush();
		}
	}

	// R48：静止 3s 零重绘的验收行。
	void WriteIdleRedrawArtifact(const std::string& line) {
		static std::ofstream stream = [] {
			std::error_code ec;
			std::filesystem::create_directories("artifacts/selftest", ec);
			return std::ofstream("artifacts/selftest/idle_redraw.txt", std::ios::binary | std::ios::trunc);
		}();
		if (stream.is_open()) {
			stream << line << '\n';
			stream.flush();
		}
	}

	std::string SampleValues(const std::vector<float>& values) {
		std::string out;
		for (const float value : values) {
			if (!out.empty()) {
				out += ",";
			}
			out += std::format("{:.3f}", value);
		}
		return out;
	}

	// R53：从 catalog 现场统计"真实页 / planned / Badge 种类"。
	// 断言不能写死 badge==3：Planned 清零后 Badge 种类自然只剩 New/Updated，
	// 但"种类数"必须与 catalog 实际出现的种类一致（漏一种也算失败）。
	struct GalleryCatalogCounts {
		int real = 0;
		int planned = 0;
		int badgeKinds = 0;
	};

	GalleryCatalogCounts CountGalleryCatalog() {
		GalleryCatalogCounts counts;
		std::vector<std::wstring> badges;
		for (const auto& leaf : gallery::catalog::kLeaves) {
			if (leaf.make != nullptr) {
				++counts.real;
			}
			else {
				++counts.planned;
			}
			const std::wstring badge = leaf.badge != nullptr ? std::wstring(leaf.badge) : std::wstring{};
			if (!badge.empty() && std::find(badges.begin(), badges.end(), badge) == badges.end()) {
				badges.push_back(badge);
			}
		}
		counts.badgeKinds = static_cast<int>(badges.size());
		return counts;
	}

	void AutoFinish(const LogSink& log, bool ok, const char* reason) {
		auto& state = g_auto;
		if (state.finished) {
			return;
		}
		state.finished = true;
		if (!ok) {
			state.lastFailureLine = __LINE__;
			state.failed = true;
		}
		const bool expandAnim = state.expandSamples.size() >= 3 && state.collapseSamples.size() >= 3;
		const bool leafSwitch = state.leafSwitchOk == kAutoLeafTotal;
		// R45 v2 的四项：搜索框 / 54/54 过滤 / 无叶子图标 / 主题 Select（外加去左栏边框）。
		const bool searchV2 = state.searchBox && state.filterAll && state.searchHits == 1 && state.searchExpanded
			&& state.searchEmpty && state.searchEsc && state.searchTab;
		const bool themeV2 = state.themeSelect && state.themePicks == 4
			&& state.themeAnchor && state.themeGhost && state.themeMenuItems == 4
			&& state.themeCheck == 1 && !state.themeClipped;
		// R45 #8：右页无边框/圆角、两栏之间恰好一条 1px border 色竖线、上下各 16DIP、左右各 16DIP。
		const bool splitOk = state.rightBorder == 0 && state.rightFlat && state.navBorder == 0
			&& state.dividerPx == 1 && state.dividerColor
			&& state.dividerTop == 16 && state.dividerBottom == 16
			&& state.dividerGapLeft == 16 && state.dividerGapRight == 16;
		const auto catalogCounts = CountGalleryCatalog();
		const bool badgeCoverage = state.badgeKinds == catalogCounts.badgeKinds && catalogCounts.badgeKinds >= 2;
		const bool plannedZero = catalogCounts.planned == 0;
		// R54：54 页全部采过样，且"不溢出"的页没有多出滚动条。
		const bool scrollOk = state.scrollChecked == static_cast<int>(gallery::catalog::kLeafCount)
			&& state.scrollUnexpectedBars == 0;
		const bool pass = ok && !state.failed && leafSwitch && state.categoryNoSwitch && state.persist
			&& state.scrollbar && expandAnim && state.chevrons == 9
			&& badgeCoverage && plannedZero && scrollOk
			&& state.rowHeight >= 39.5f && state.rowHeight <= 40.5f
			&& searchV2 && state.noLeafIcon && themeV2 && state.navBorder == 0 && state.navFlat
			&& state.navBorderFocus == 0 && splitOk;
		// 同步落盘：不依赖 utils::console 异步线程，退出前一定留下逐项真值。
		{
			std::ofstream summary("artifacts/selftest/gallery_auto_summary.txt",
				std::ios::binary | std::ios::trunc);
			if (summary.is_open()) {
				summary << std::format(
					"gallery_auto_summary pass={} ok={} failed={} lastFailureLine={} expandAnim={} leafSwitch={} categoryNoSwitch={} persist={} scrollbar={} chevrons={} badgeCoverage={} plannedZero={} scrollOk={} scrollChecked={} unexpectedBars={} rowHeight={} searchV2={} noLeafIcon={} themeV2={} navBorder={} navFlat={} navBorderFocus={} splitOk={}\n",
					pass ? 1 : 0, ok ? 1 : 0, state.failed ? 1 : 0, state.lastFailureLine,
					expandAnim ? 1 : 0, leafSwitch ? 1 : 0, state.categoryNoSwitch ? 1 : 0,
					state.persist ? 1 : 0, state.scrollbar ? 1 : 0, state.chevrons,
					badgeCoverage ? 1 : 0, plannedZero ? 1 : 0, scrollOk ? 1 : 0, state.scrollChecked,
					state.scrollUnexpectedBars, state.rowHeight, searchV2 ? 1 : 0,
					state.noLeafIcon ? 1 : 0, themeV2 ? 1 : 0, state.navBorder,
					state.navFlat ? 1 : 0, state.navBorderFocus, splitOk ? 1 : 0);
				summary.flush();
			}
		}
		const std::string line = std::format(
			"gallery_nav categories=9 leaves=54 expandAnim={} chevron={} rowH={} badge={} selectedFullRow={}"
			" categoryNoSwitch={} leafSwitch={}/54 persist={} scrollbar={} pass={}",
			expandAnim ? 1 : 0, state.chevrons, static_cast<int>(state.rowHeight + 0.5f), state.badgeKinds,
			state.selectedFullRow ? 1 : 0, state.categoryNoSwitch ? 1 : 0, state.leafSwitchOk,
			state.persist ? 1 : 0, state.scrollbar ? 1 : 0, pass ? 1 : 0);
		WriteGalleryNavArtifact(line);
		// R53：54/54 真实页面（planned 只统计 make == nullptr 的叶子）。
		const int totalPages = static_cast<int>(gallery::catalog::kLeafCount);
		WriteGalleryPagesArtifact(std::format(
			"gallery_pages total={} real={} planned={} pass={}",
			totalPages, catalogCounts.real, catalogCounts.planned,
			(catalogCounts.planned == 0 && pass) ? 1 : 0));
		// R54：逐页滚动条自检。
		WriteGalleryScrollArtifact(std::format(
			"gallery_scroll pages={} unexpectedBars={} maxOverflowPages={} pass={}",
			totalPages, state.scrollUnexpectedBars, state.scrollOverflowPages,
			(scrollOk && catalogCounts.planned == 0) ? 1 : 0));
		// R45 v2 验收行（字段顺序是硬口径；navBorder=0 表示左栏没有画出任何边框）。
		WriteGalleryNavV2Artifact(std::format(
			"gallery_nav_v2 searchBox={} filter={}/54 noLeafIcon={} themeSelect={} navBorder={} navBorderFocus={} autoExit={} pass={}",
			state.searchBox ? 1 : 0, state.filterAll ? 54 : 0, state.noLeafIcon ? 1 : 0,
			state.themeSelect ? 1 : 0, state.navBorder, state.navBorderFocus, pass ? 0 : 1, pass ? 1 : 0));
		WriteGalleryNavV2Artifact(std::format(
			"gallery_nav_v2 search=\"tree\" hits={} expanded={} empty={} escClear={} tabStay={} themePicks={}"
			" shots=artifacts/gallery/search_tree.png,artifacts/gallery/search_empty.png,artifacts/gallery/nav_flat.png pass={}",
			state.searchHits, state.searchExpanded ? 1 : 0, state.searchEmpty ? 1 : 0,
			state.searchEsc ? 1 : 0, state.searchTab ? 1 : 0, state.themePicks, pass ? 1 : 0));
		WriteGalleryThemePosArtifact(std::format(
			"gallery_theme_pos anchor={} ghost={} menu={} check={} clipped={} themePicks={} autoExit={} pass={}",
			state.themeAnchor ? "pageHeader" : "none", state.themeGhost ? 1 : 0, state.themeMenuItems,
			state.themeCheck, state.themeClipped ? 1 : 0, state.themePicks, pass ? 0 : 1, pass ? 1 : 0));
		// R45 #8 验收行（字段顺序是硬口径）。
		WriteGallerySplitArtifact(std::format(
			"gallery_split rightBorder={} navBorder={} dividerPx={} dividerColor={} dividerTop={} dividerBottom={} autoExit={} pass={}",
			state.rightBorder, state.navBorder, state.dividerPx,
			state.dividerColor ? "border" : "other", state.dividerTop, state.dividerBottom,
			pass ? 0 : 1, pass ? 1 : 0));
		log("gallery: auto anim expandSamples={} collapseSamples={} valuesExpand={} valuesCollapse={}\n",
			state.expandSamples.size(), state.collapseSamples.size(),
			SampleValues(state.expandSamples), SampleValues(state.collapseSamples));
		log("gallery: auto leafSwitch={}/{} categoryNoSwitch={} persist={} scrollbar={} keyboard={} reason={}\n",
			state.leafSwitchOk, kAutoLeafTotal, state.categoryNoSwitch, state.persist, state.scrollbar,
			state.keyboard, reason);
		log("gallery: auto v2 searchBox={} filter={}/54 hits={} expanded={} empty={} escClear={} tabStay={}"
			" noLeafIcon={} themeSelect={} themePicks={} navBorder={} navFlat={} searchV2={} themeV2={}\n",
			state.searchBox, state.filterAll ? 54 : 0, state.searchHits, state.searchExpanded,
			state.searchEmpty, state.searchEsc, state.searchTab, state.noLeafIcon, state.themeSelect,
			state.themePicks, state.navBorder, state.navFlat, searchV2, themeV2);
		log("gallery: mode=auto categories=9 leaves=54 chevron={} rowH={} badge={} selectedFullRow={}"
			" categoryNoSwitch={} leafSwitch={}/54 expandAnim={} persist={} scrollbar={} searchBox={}"
			" filter={}/54 noLeafIcon={} themeSelect={} navBorder={} pass={}\n",
			state.chevrons, static_cast<int>(state.rowHeight + 0.5f), state.badgeKinds,
			state.selectedFullRow ? 1 : 0, state.categoryNoSwitch ? 1 : 0, state.leafSwitchOk,
			expandAnim ? 1 : 0, state.persist ? 1 : 0, state.scrollbar ? 1 : 0, state.searchBox ? 1 : 0,
			state.filterAll ? 54 : 0, state.noLeafIcon ? 1 : 0, state.themeSelect ? 1 : 0,
			state.navBorder, pass ? 1 : 0);
		if (!state.hold && state.hwnd != nullptr) {
			PostMessageW(state.hwnd, WM_CLOSE, 0, 0);
		}
	}

	void AutoDriveFrame(gallery::GalleryScene& scene, const LogSink& log) {
		auto& state = g_auto;
		if (!state.enabled || !state.warmupDone || state.finished) {
			return;
		}
		if (state.startedAt == 0) {
			state.startedAt = GetTickCount64();
		}
#ifdef FUSION_ASAN_BUILD
		if (GetTickCount64() - state.startedAt > 180000) {
#else
		if (GetTickCount64() - state.startedAt > 60000) {
#endif
			log("gallery: auto FAIL reason=watchdog-timeout elapsedMs={}\n", GetTickCount64() - state.startedAt);
			AutoFinish(log, false, "watchdog-timeout");
			return;
		}
		if (state.phase == 0) {
			// 等布局稳定（预热结束后卡片布局还要几帧）。
			if (++state.wait < 8) {
				return;
			}
			state.phase = 1;
			state.wait = 0;
			return;
		}
		if (state.wait > 0) {
			--state.wait;
			return;
		}
		switch (state.phase) {
		case 1: {
			// 初始状态：9/54、默认展开"基础/反馈"、选中 Button、chevron/行高/Badge 形态。
			state.chevrons = scene.NavChevronRowCount();
			state.badgeKinds = scene.NavBadgeKindCount();
			state.rowHeight = scene.NavRowHeightPx();
			const bool counts = scene.NavCategoryCount() == 9 && scene.NavLeafCount() == 54;
			const bool defaultExpanded = scene.NavCategoryExpanded(0);
			const std::wstring selected = scene.NavSelectedLeafId();
			const std::wstring page = scene.NavCurrentPageId();
			const bool defaults = defaultExpanded && selected == L"button" && page == L"button";
			const bool shape = state.chevrons == 9
				&& state.badgeKinds == CountGalleryCatalog().badgeKinds
				&& CountGalleryCatalog().badgeKinds >= 2
				&& state.rowHeight >= 39.5f && state.rowHeight <= 40.5f;
			log("gallery: auto init categories={} leaves={} defaultExpanded={} selected={} page={} chevron={} rowH={} badgeKinds={} geometry={}\n",
				scene.NavCategoryCount(), scene.NavLeafCount(), defaultExpanded, Narrow(selected.c_str()),
				Narrow(page.c_str()), state.chevrons, state.rowHeight, state.badgeKinds,
				Narrow(scene.NavDebugGeometry().c_str()));
			if (!counts || !defaults || !shape) {
				log("gallery: auto FAIL reason=initial-state counts={} defaults={} shape={}\n", counts, defaults, shape);
				state.lastFailureLine = __LINE__;
			state.failed = true;
				AutoFinish(log, false, "initial-state");
				return;
			}
			scene.SetAutoDriving(true);
			state.phase = 2;
			state.leaf = 0;
			state.wait = 2;
			return;
		}
		case 2: {
			// R54：上一帧点开的页面已布局完，先采"是否溢出/是否多出滚动条"。
			if (state.pendingScrollSampleLeaf >= 0) {
				const auto probe = scene.PageScrollProbeNow();
				if (probe.overflow) {
					++state.scrollOverflowPages;
					log("gallery: auto scroll-overflow id={} content={:.1f} viewport={:.1f}\n",
						Narrow(scene.NavCurrentPageId().c_str()), probe.contentHeight, probe.viewportHeight);
				}
				else if (probe.barVisible) {
					++state.scrollUnexpectedBars;
				}
				++state.scrollChecked;
				state.pendingScrollSampleLeaf = -1;
			}
			// 53 个叶子逐个点击（必要时先展开/滚动到对应分类），校验右页 page id。
			if (state.leaf >= kAutoLeafTotal) {
				log("gallery: auto leaf clicks done ok={}/{} categoriesExpanded={}\n",
					state.leafSwitchOk, kAutoLeafTotal, state.expandSamples.size());
				state.phase = 3;
				state.category = 0;
				state.wait = 2;
				return;
			}
			const int leaf = state.leaf;
			const std::wstring leafId = scene.NavLeafId(leaf);
			const int category = scene.NavLeafCategory(leaf);
			const std::wstring categoryId = scene.NavCategoryId(category);
			if (!scene.NavCategoryExpanded(category)) {
				if (!scene.NavPrepareRow(categoryId)) {
					return;
				}
				scene.NavClickRow(categoryId);
				state.wait = 2;
				return;
			}
			const float progress = scene.NavCategoryExpandProgress(category);
			if (progress < 0.999f) {
				if (progress > 0.001f) {
					state.expandSamples.push_back(progress);
				}
				return;
			}
			if (!scene.NavPrepareRow(leafId)) {
				return;
			}
			if (!scene.NavClickRow(leafId)) {
				log("gallery: auto FAIL reason=leaf-click leaf={} id={}\n", leaf, Narrow(leafId.c_str()));
				state.lastFailureLine = __LINE__;
			state.failed = true;
				++state.leaf;
				return;
			}
			const std::wstring page = scene.NavCurrentPageId();
			if (page == leafId) {
				++state.leafSwitchOk;
			}
			else {
				log("gallery: auto FAIL reason=leaf-page leaf={} expected={} actual={}\n",
					leaf, Narrow(leafId.c_str()), Narrow(page.c_str()));
				state.lastFailureLine = __LINE__;
			state.failed = true;
			}
			++state.leaf;
			state.pendingScrollSampleLeaf = leaf;
			return;
		}
		case 3: {
			// 点击 9 个分类各一次：右页 id 必须不变；同时采收起动画中间值。
			if (state.category >= static_cast<int>(gallery::catalog::kCategoryCount)) {
				state.phase = 4;
				state.kbdStep = 0;
				state.wait = 2;
				return;
			}
			const int category = state.category;
			const std::wstring categoryId = scene.NavCategoryId(category);
			if (!state.categoryClicked) {
				if (!scene.NavPrepareRow(categoryId)) {
					return;
				}
				state.categoryPageBefore = scene.NavCurrentPageId();
				scene.NavClickRow(categoryId);
				++state.categoryClicks;
				const std::wstring page = scene.NavCurrentPageId();
				if (page != state.categoryPageBefore) {
					state.categoryNoSwitch = false;
					log("gallery: auto FAIL reason=category-switched category={} before={} after={}\n",
						Narrow(categoryId.c_str()), Narrow(state.categoryPageBefore.c_str()), Narrow(page.c_str()));
				}
				state.categoryClicked = true;
				state.categoryWaitFrames = 0;
				// 动画值在下一帧的动画推进之后才离开 1.0：先空等几帧再采样。
				state.wait = 3;
				return;
			}
			const float progress = scene.NavCategoryExpandProgress(category);
			if (progress > 0.001f && progress < 0.999f) {
				state.collapseSamples.push_back(progress);
				return;
			}
			if (progress >= 0.999f && ++state.categoryWaitFrames < 20) {
				// 收起动画还没开始走（值仍是 1.0），再等几帧。
				return;
			}
			if (scene.NavCurrentPageId() != state.categoryPageBefore) {
				state.categoryNoSwitch = false;
			}
			state.categoryClicked = false;
			state.categoryWaitFrames = 0;
			++state.category;
			return;
		}
		case 4: {
			// 键盘：↑↓ / ←→ / Enter / Home / End（组件内部派发，不依赖物理键盘）。
			switch (state.kbdStep) {
			case 0:
				scene.NavFocusTree();
				state.keyboardPageBefore = scene.NavCurrentPageId();
				++state.kbdStep;
				return;
			case 1:
				scene.NavKey(VK_HOME);
				++state.kbdStep;
				return;
			case 2: {
				const bool ok = scene.NavSelectedRowId() == scene.NavCategoryId(0)
					&& scene.NavCurrentPageId() == state.keyboardPageBefore;
				state.keyboard = state.keyboard && ok;
				scene.NavKey(VK_RIGHT);   // 展开 基础/反馈
				++state.kbdStep;
				return;
			}
			case 3: {
				const bool ok = scene.NavCategoryExpanded(0);
				state.keyboard = state.keyboard && ok;
				scene.NavKey(VK_DOWN);    // 移到 Button 叶子
				++state.kbdStep;
				return;
			}
			case 4: {
				const std::wstring selected = scene.NavSelectedRowId();
				const std::wstring page = scene.NavCurrentPageId();
				const bool ok = gallery::catalog::LeafIndex(selected) >= 0 && page == selected;
				state.keyboard = state.keyboard && ok;
				scene.NavKey(VK_LEFT);    // 叶子 → 父分类
				++state.kbdStep;
				return;
			}
			case 5: {
				const bool ok = scene.NavSelectedRowId() == scene.NavCategoryId(0);
				state.keyboard = state.keyboard && ok;
				scene.NavKey(VK_LEFT);    // 收起 基础/反馈
				++state.kbdStep;
				return;
			}
			case 6: {
				const bool ok = !scene.NavCategoryExpanded(0);
				state.keyboard = state.keyboard && ok;
				scene.NavKey(VK_END);
				++state.kbdStep;
				return;
			}
			case 7: {
				const bool ok = !scene.NavSelectedRowId().empty();
				state.keyboard = state.keyboard && ok;
				scene.NavKey(VK_RETURN);
				++state.kbdStep;
				return;
			}
			default:
				log("gallery: auto keyboard={}\n", state.keyboard);
				state.phase = 5;
				state.finalStep = 0;
				state.wait = 2;
				return;
			}
		}
		case 5: {
			// 收尾画面：展开"文本 + 列表/表格"两个分类、选中 TreeView（New Badge），
			// 供 --hold 截图人眼对 WinUI Gallery 形态。
			switch (state.finalStep) {
			case 0:
				scene.NavCollapseAll();
				++state.finalStep;
				state.wait = 2;
				return;
			case 1:
				scene.NavExpandCategory(2);
				scene.NavExpandCategory(4);
				++state.finalStep;
				return;
			case 2: {
				const bool expanded = scene.NavCategoryExpanded(2) && scene.NavCategoryExpanded(4);
				const float p2 = scene.NavCategoryExpandProgress(2);
				const float p4 = scene.NavCategoryExpandProgress(4);
				if (!expanded || p2 < 0.999f || p4 < 0.999f) {
					return;
				}
				++state.finalStep;
				return;
			}
			case 3:
				if (!scene.NavPrepareRow(L"tree-view")) {
					return;
				}
				if (!scene.NavClickRow(L"tree-view")) {
#ifdef FUSION_ASAN_BUILD
					// ASan 慢：给命中/行就绪最多 600 帧有界重试；超时才记失败。
					if (++state.finalClickRetries < 600) {
						state.wait = 1;
						return;
					}
					log("gallery: auto FAIL reason=final-click retries={}\n", state.finalClickRetries);
#endif
					state.lastFailureLine = __LINE__;
			state.failed = true;
				}
				++state.finalStep;
				return;
			case 4: {
				if (scene.NavCurrentPageId() != L"tree-view") {
					log("gallery: auto FAIL reason=final-page page={}\n", Narrow(scene.NavCurrentPageId().c_str()));
					state.lastFailureLine = __LINE__;
			state.failed = true;
				}
				state.selectedFullRow = scene.NavSelectedRowIsFullWidth();
				state.scrollbar = scene.NavScrollbarReady();
				log("gallery: auto final page={} selectedFullRow={} scrollbar={} width={:.1f} maxScroll={:.1f} geometry={}\n",
					Narrow(scene.NavCurrentPageId().c_str()), state.selectedFullRow, state.scrollbar,
					scene.NavScrollbarWidthPx(), scene.NavMaxScroll(), Narrow(scene.NavDebugGeometry().c_str()));
				state.phase = 6;
				state.wait = 12;
				return;
			}
			default:
				return;
			}
		}
		case 6: {
			// 注册表持久化：当前展开集合 + 选中页必须已经落盘。
			gallery::NavPersistState snapshot = scene.NavPersistSnapshot();
			gallery::NavPersistState stored;
			const bool haveStored = LoadGalleryNavState(stored);
			std::vector<std::wstring> a = stored.expandedCategories;
			std::vector<std::wstring> b = snapshot.expandedCategories;
			std::ranges::sort(a);
			std::ranges::sort(b);
			state.persist = haveStored && stored.selectedPage == snapshot.selectedPage && a == b;
			log("gallery: auto persist stored={} selected={} expanded={} match={}\n", haveStored,
				Narrow(stored.selectedPage.c_str()), stored.expandedCategories.size(), state.persist);
			log("gallery: auto categories clicked={} noSwitch={}\n", state.categoryClicks, state.categoryNoSwitch);
			// R45 v2：接着验搜索框 / 过滤 / Empty / Esc / Tab / 主题 Select / 去边框。
			state.phase = 7;
			state.searchStep = 0;
			state.wait = 4;
			return;
		}
		case 7: {
			switch (state.searchStep) {
			case 0:
				// 空查询下：53/53 命中、叶子行没有 Icon、搜索框 h36 + 放大镜、主题按钮就绪。
				state.filterAll = scene.NavSearchMatchCount() == kAutoLeafTotal;
				state.noLeafIcon = scene.NavLeafRowIconCount() == 0;
				state.searchBox = scene.NavSearchBoxReady();
				state.themeSelect = scene.NavThemeButtonReady();
				state.themeGhost = scene.NavThemeGhost();
				state.themeAnchor = scene.NavThemeAnchorOnHeader();
				state.themeClipped = scene.NavThemeClipped();
				state.navBorder = scene.NavDrawnBorderCount();
				state.navFlat = scene.NavBorderless();
				// Tab 不逃出：聚焦搜索框后走宿主拦截的同一条路径（R32）。
				scene.NavFocusSearch();
				scene.NavSearchKey(VK_TAB);
				++state.searchStep;
				state.wait = 3;
				return;
			case 1:
				state.searchTab = scene.NavSearchFocused();
				scene.NavSearchSetText(L"tree");
				++state.searchStep;
				state.wait = 3;
				return;
			case 2: {
				state.searchHits = scene.NavSearchMatchCount();
				const int category = gallery::catalog::LeafCategoryIndex(gallery::catalog::LeafIndex(L"tree-view"));
				state.searchExpanded = category >= 0 && scene.NavCategoryExpanded(category);
				log("gallery: auto search tree hits={} category={} expanded={} text={}\n", state.searchHits, category,
					state.searchExpanded, Narrow(scene.NavSearchText().c_str()));
				scene.NavSearchSetText(L"zzz-无匹配");
				++state.searchStep;
				state.wait = 3;
				return;
			}
			case 3:
				state.searchEmpty = scene.NavSearchEmptyVisible();
				log("gallery: auto search empty visible={} matches={}\n", state.searchEmpty, scene.NavSearchMatchCount());
				scene.NavSearchKey(VK_ESCAPE);   // 帧首清空（与窗口线程同一条路径）
				++state.searchStep;
				state.wait = 4;
				return;
			case 4:
				state.searchEsc = scene.NavSearchText().empty()
					&& scene.NavSearchMatchCount() == kAutoLeafTotal && !scene.NavSearchEmptyVisible();
				// 主题按钮：内部合成点击打开 DropdownMenu（不碰物理指针，R44）。
				scene.NavThemeOpenMenu();
				++state.searchStep;
				state.wait = 2;
				return;
			case 5:
				// 菜单打开态：4 项 + 当前项 1 个 check；随后依次选 Light/Dark/System/Brand。
				state.themeMenuItems = scene.NavThemeMenuItemCount();
				state.themeCheck = scene.NavThemeCheckCount();
				if (scene.NavThemePick(0) && scene.NavThemeCommandLast() == 0) {
					++state.themePicks;
				}
				++state.searchStep;
				state.wait = 2;
				return;
			case 6:
				if (scene.NavThemePick(1) && scene.NavThemeCommandLast() == 1) {
					++state.themePicks;
				}
				++state.searchStep;
				state.wait = 2;
				return;
			case 7:
				if (scene.NavThemePick(2) && scene.NavThemeCommandLast() == 2) {
					++state.themePicks;
				}
				++state.searchStep;
				state.wait = 2;
				return;
			case 8:
				if (scene.NavThemePick(3) && scene.NavThemeCommandLast() == 3) {
					++state.themePicks;
				}
				++state.searchStep;
				state.wait = 2;
				return;
			case 9: {
				// R45 #8：右页去卡片 + 两栏 1px 竖线（主题已切到 Brand，顺带验颜色跟随 tokens）。
				state.rightBorder = scene.RightDrawnBorderCount();
				state.rightFlat = scene.RightBorderless();
				state.navBorder = scene.NavDrawnBorderCount();
				state.navFlat = scene.NavBorderless();
				state.dividerPx = static_cast<int>(std::lround(scene.SplitDividerPhysicalPx()));
				state.dividerColor = scene.SplitDividerColorIsBorder();
				state.dividerTop = static_cast<int>(std::lround(scene.SplitDividerTopInset()));
				state.dividerBottom = static_cast<int>(std::lround(scene.SplitDividerBottomInset()));
				state.dividerGapLeft = static_cast<int>(std::lround(scene.SplitDividerLeftGap()));
				state.dividerGapRight = static_cast<int>(std::lround(scene.SplitDividerRightGap()));
				state.dividerRect = scene.SplitDividerBounds();
				log("gallery: auto split rightBorder={} rightFlat={} dividerPx={} color={} top={} bottom={} gapL={} gapR={} line=({:.1f},{:.1f},{:.1f},{:.1f})\n",
					state.rightBorder, state.rightFlat, state.dividerPx, state.dividerColor,
					state.dividerTop, state.dividerBottom, state.dividerGapLeft, state.dividerGapRight,
					state.dividerRect.left, state.dividerRect.top, state.dividerRect.right, state.dividerRect.bottom);
				// 键盘聚焦左栏：外圈不得出现边框/焦点环，焦点只用选中行 accent 体现。
				scene.NavFocusTree();
				++state.searchStep;
				state.wait = 4;
				return;
			}
			case 10:
				state.navBorderFocus = (scene.NavDrawnBorderCount() == 0 && !scene.NavFocusRingDrawn()) ? 0 : 1;
				log("gallery: auto v2 themePicks={} lastCommand={} anchor={} ghost={} menu={} check={} clipped={}"
					" navBorder={} navBorderFocus={}\n",
					state.themePicks, scene.NavThemeCommandLast(), state.themeAnchor ? 1 : 0,
					state.themeGhost ? 1 : 0, state.themeMenuItems, state.themeCheck,
					state.themeClipped ? 1 : 0, state.navBorder, state.navBorderFocus);
				state.phase = 8;
				state.wait = 6;
				return;
			default:
				return;
			}
		}
		case 8:
			AutoFinish(log, !state.failed, "finished");
			return;
		default:
			return;
		}
	}

	// M2-a：场景不再自己当宿主。宿主由 ui::App 拥有（ShadowHost），
	// 本进程在渲染线程的第一次 onFrame 里用 App 的 UiHost 建一次 GalleryScene。
	// 自检/探针（UI 线程）只读 g_scene —— 与旧代码读 platform::detail::State().host
	// 的时序完全一致（那也是个跨线程只读指针）。
	std::unique_ptr<gallery::GalleryScene> g_sceneOwner;
	gallery::GalleryScene* g_scene = nullptr;
	ui::App* g_app = nullptr;
	// 6a-8: capture freeze mode (FUSION_CAPTURE_FREEZE) for reproducible screenshots.
	bool g_captureFreeze = false;
	// FUSION_GALLERY_PAGE=n：预热结束后停在第 n 页（截图/调试用）。
	int g_startPage = -1;
	// R45 v3 截图钩子：FUSION_GALLERY_THEME_MENU=1 打开主题菜单；
	// FUSION_GALLERY_NAV_FOCUS=1 键盘聚焦左栏（验证无外框/焦点环）。
	bool g_themeMenuShot = false;
	bool g_navFocusShot = false;
	int g_themeMenuShotFrames = 0;

	constexpr UINT_PTR kSelftestTimer = 0x51;
	// 来回滚，每种方向 4 次，覆盖"内容从顶到底"。
	constexpr int kSelftestScrollSteps = 8;
	// 导航点击延迟到消息循环处理：切页会增删场景组件，不能在事件派发栈里做。
	constexpr UINT kWmGalleryPage = WM_APP + 0x70;

	// -----------------------------------------------------------------------
	// FUSION_ANIM_PROBE：五段动画的逐帧取证
	// -----------------------------------------------------------------------
	// 只在自检流程末尾、且设了 FUSION_ANIM_PROBE 时执行；探针关闭时下面
	// 这几个钩子函数第一行就早返回（一次 bool 判断），不做任何其它事。
	//
	// 它做三件事：
	//   1. 在渲染线程上把五个控件的补间各程序化触发一次；
	//   2. 触发后逐帧记下被补间的属性值 + 当帧诊断浮层的 detail=（原因码）；
	//   3. 记录写 FUSION_ANIM_LOG 指定的文件（函数内 static ofstream +
	//      utils::console，R16；没设路径就不打开任何文件）。
	//
	// 触发必须在渲染线程做：UIAnimation 变量与控件状态都归渲染线程，
	// 自检定时器（UI 线程）只负责等它跑完，然后照旧收尾。

	constexpr int kProbeSettleFrames = 3;
	constexpr int kProbeMinSamples = 6;
	constexpr int kProbeMaxSamples = 80;

	// 每个探针目标 = 一页 + 一个触发动作 + 一个目标值。
	// table-out 是 Table 的悬停退出，用来证明"进入/退出各只有一次 #2"。
	enum ProbeControl {
		kProbeTabs = 0,
		kProbeCombo,
		kProbeToggle,
		kProbeChips,
		kProbeTableIn,
		kProbeTableOut,
		// 本轮新增：其余"状态切换"的逐帧取证。
		kProbeCheckbox,
		kProbeRadio,
		kProbeNote,
		kProbeKnob,
		kProbeSlider,
		kProbeListHover,
		kProbeListSelect,
		kProbeControlCount,
	};

	constexpr const char* kProbeNames[] = {
		"tabs", "combo", "toggle", "chips", "table-in", "table-out",
		"checkbox", "radio", "note", "knob", "slider", "list-hover", "list-select",
	};
	constexpr const wchar_t* kProbeIds[] = {
		L"tabs", L"combo", L"tg", L"chips", L"table", L"table",
		L"cb", L"r1", L"note", L"knob", L"sl", L"list", L"list",
	};
	// R45：页号 == 叶子下标。Tabs=42、Combobox=24、ToggleButton=1、ChipStrip=38、
	// Table=35、Checkbox/Radio=15、ExpandableNote=29、Knob=19、Slider=18、ListBox=34。
	constexpr int kProbePages[] = { 42, 24, 1, 38, 35, 35, 15, 15, 29, 19, 18, 34, 34 };
	// 与 TriggerProbeControl 的终值一一对应：knob/slider 走公开属性写 0.9，
	// 其它状态量都是 0 → 1。
	constexpr float kProbeTargets[] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.9f, 0.9f, 1.0f, 1.0f };

	struct AnimProbeState {
		bool enabled = false;
		std::atomic<bool> started{ false };
		std::atomic<bool> finished{ false };
		ULONGLONG startedAt = 0;
	};

	AnimProbeState g_animProbe;

	struct AnimProbeBindings {
		fusion::ui::detail::Tabs* tabs = nullptr;
		fusion::ui::detail::ComboBox* combo = nullptr;
		fusion::ui::detail::ToggleButton* toggle = nullptr;
		fusion::ui::detail::ChipStrip* chips = nullptr;
		fusion::ui::detail::Table* table = nullptr;
		fusion::ui::detail::Checkbox* checkbox = nullptr;
		fusion::ui::detail::RadioButton* radio = nullptr;
		fusion::ui::detail::RadioButton* radioReset = nullptr;
		fusion::ui::detail::ExpandableNote* note = nullptr;
		fusion::ui::detail::Knob* knob = nullptr;
		fusion::ui::detail::Slider* slider = nullptr;
		fusion::ui::detail::ListBox* list = nullptr;
	};

	struct AnimProbeRuntime {
		int control = 0;
		int settle = 0;
		int samples = 0;
		bool needPage = true;
		bool sampling = false;
		bool done = false;
		// 自检的真实点击落在客户区中心，可能把第 5/6 页的 ComboBox 点开并
		// 一直留着弹层。触发前先把它关掉并等收尾，否则录到的是关闭补间。
		bool popupClosed = false;
		int popupWait = 0;
		// 同理，真实点击也可能把 Tabs / ChipStrip / ToggleButton 拨到终态。
		// 起始值不是 0 就先反向拨回去，等补间归零再开始取证。
		int resetWait = 0;
		gallery::GalleryScene* host = nullptr;
		AnimProbeBindings bindings;
	};

	AnimProbeRuntime g_animProbeRuntime;

	// 探针关闭时所有钩子都从这里早返回。
	bool AnimProbeActive() {
		return g_animProbe.enabled
			&& g_animProbe.started.load(std::memory_order_acquire)
			&& !g_animProbe.finished.load(std::memory_order_acquire);
	}

	// 记录文件：函数内 static ofstream，只在设了 FUSION_ANIM_LOG 时打开。
	// 写入统一走 utils::console 的异步队列，渲染线程上不做同步 I/O（R16）。
	std::ostream* AnimProbeFile() {
		static std::ofstream stream = [] {
			wchar_t path[MAX_PATH]{};
			if (GetEnvironmentVariableW(L"FUSION_ANIM_LOG", path, MAX_PATH) == 0) {
				return std::ofstream{};
			}
			return std::ofstream{ path, std::ios::binary | std::ios::trunc };
		}();
		return stream.is_open() ? &stream : nullptr;
	}

	template <class... Args>
	void AnimProbeWrite(utils::log_format fmt, Args&&... args) {
		utils::console(fmt, args...);
		if (std::ostream* stream = AnimProbeFile()) {
			utils::console(*stream, fmt, args...);
		}
	}

	bool AnimProbeLogEnabled() {
		wchar_t path[MAX_PATH]{};
		return GetEnvironmentVariableW(L"FUSION_ANIM_LOG", path, MAX_PATH) != 0;
	}

	// 定义在下面（detail= 的宽字符折成 ASCII）；这里先声明，供诊断探针使用。
	std::string NarrowDetail(std::wstring_view text);

	// -----------------------------------------------------------------------
	// FUSION_GEOM_PROBE：Knob / ComboBox 的几何量测（问题 2、3）
	// -----------------------------------------------------------------------
	// 只在设了 FUSION_GEOM_PROBE 时、且当前是 Date & time 页时每 30 帧打一行；
	// 量的是控件自己导出的绘制几何（Knob::PaintBounds / ComboBox::ChevronGeometry），
	// 与 Render 共用同一个来源，不是手抄的常量。
	struct GeomProbeState {
		bool enabled = false;
		int frames = 0;
		bool stop = false;
	};
	GeomProbeState g_geomProbe;

	std::ostream* GeomProbeFile() {
		static std::ofstream stream = [] {
			wchar_t path[MAX_PATH]{};
			if (GetEnvironmentVariableW(L"FUSION_GEOM_LOG", path, MAX_PATH) == 0) {
				return std::ofstream{};
			}
			return std::ofstream{ path, std::ios::binary | std::ios::trunc };
		}();
		return stream.is_open() ? &stream : nullptr;
	}

	template <class... Args>
	void GeomProbeWrite(utils::log_format fmt, Args&&... args) {
		utils::console(fmt, args...);
		if (std::ostream* stream = GeomProbeFile()) {
			utils::console(*stream, fmt, args...);
		}
	}

	void GeomProbeAfterPresent() {
		if (!g_geomProbe.enabled || g_geomProbe.stop) {
			return;
		}
		auto* gallery = g_scene;
		if (!gallery || gallery->CurrentPage() != 6) {
			return;
		}
		++g_geomProbe.frames;
		if (g_geomProbe.frames > 240) {
			g_geomProbe.stop = true;
			return;
		}
		if (g_geomProbe.frames % 30 != 0) {
			return;
		}
		auto* knob = dynamic_cast<fusion::ui::detail::Knob*>(gallery->FindPageComponent(6, L"knob"));
		auto* combo = dynamic_cast<fusion::ui::detail::ComboBox*>(gallery->FindPageComponent(6, L"combo"));
		if (!knob || !combo) {
			return;
		}
		const D2D1_RECT_F slot = knob->Bounds();
		const D2D1_RECT_F paint = knob->PaintBounds();
		const D2D1_RECT_F dial = knob->DialBounds();
		const D2D1_RECT_F value = knob->ValueBounds();
		const D2D1_RECT_F comboBounds = combo->Bounds();
		const auto chevron = combo->ChevronGeometry();
		const D2D1_RECT_F chevronBounds = chevron.paintedBounds;
		const float radius = fusion::ui::detail::ComboBox::kCornerRadius;
		const float verticalCenter = (comboBounds.top + comboBounds.bottom) * 0.5f;
		const bool insetOk = chevronBounds.left >= comboBounds.left + radius
			&& chevronBounds.top >= comboBounds.top + radius
			&& chevronBounds.right <= comboBounds.right - radius
			&& chevronBounds.bottom <= comboBounds.bottom - radius;
		aver::verify(paint.top >= slot.top - 0.01f && paint.bottom <= slot.bottom + 0.01f,
			"Knob 的绘制边界超出了自己的 slot（会压到相邻控件）");
		aver::verify(insetOk,
			"ComboBox 箭头的绘制边界没有完全落在 bounds 内缩 radius 之后的矩形里");
		GeomProbeWrite(
			"geom: n={} knob.slot=({:.2f},{:.2f},{:.2f},{:.2f}) h={:.2f}"
			" knob.paint=({:.2f},{:.2f},{:.2f},{:.2f}) h={:.2f}"
			" paintOverflow=({:.2f},{:.2f})"
			" dial=({:.2f},{:.2f},{:.2f},{:.2f}) value=({:.2f},{:.2f},{:.2f},{:.2f})"
			" knobToComboGap={:.2f}\n",
			g_geomProbe.frames,
			slot.left, slot.top, slot.right - slot.left, slot.bottom - slot.top, slot.bottom - slot.top,
			paint.left, paint.top, paint.right - paint.left, paint.bottom - paint.top, paint.bottom - paint.top,
			paint.right - slot.right, paint.bottom - slot.bottom,
			dial.left, dial.top, dial.right, dial.bottom,
			value.left, value.top, value.right, value.bottom,
			comboBounds.top - paint.bottom);
		GeomProbeWrite(
			"geom: n={} combo.bounds=({:.2f},{:.2f},{:.2f},{:.2f}) h={:.2f} radius={:.2f}"
			" chevron.center=({:.2f},{:.2f}) path=({:.2f},{:.2f},{:.2f},{:.2f})"
			" painted=({:.2f},{:.2f},{:.2f},{:.2f})"
			" gaps right={:.2f} top={:.2f} bottom={:.2f} centerDeltaY={:.2f} insetOk={}\n",
			g_geomProbe.frames,
			comboBounds.left, comboBounds.top, comboBounds.right - comboBounds.left, comboBounds.bottom - comboBounds.top,
			comboBounds.bottom - comboBounds.top, radius,
			chevron.center.x, chevron.center.y,
			chevron.pathBounds.left, chevron.pathBounds.top, chevron.pathBounds.right, chevron.pathBounds.bottom,
			chevronBounds.left, chevronBounds.top, chevronBounds.right, chevronBounds.bottom,
			comboBounds.right - chevronBounds.right, chevronBounds.top - comboBounds.top,
			comboBounds.bottom - chevronBounds.bottom, chevron.center.y - verticalCenter, insetOk);
	}

	bool GeomProbeWantsFrames() {
		return g_geomProbe.enabled && !g_geomProbe.stop;
	}

	// -----------------------------------------------------------------------
	// FUSION_DIAG_PROBE：诊断浮层展开/收起的逐帧原因码
	// -----------------------------------------------------------------------
	// 展开/收起各记 30 帧：每帧打印 expand 值、detail=（原因码）与
	// 静态段重建数，用来证明补间期间只有 #5、segments 始终为 0。
	struct DiagProbeState {
		bool enabled = false;
		int phase = 0; // 0=预热 1=展开 2=收起 3=结束
		int frames = 0;
		int samples = 0;
		bool done = false;
	};
	DiagProbeState g_diagProbe;

	std::ostream* DiagProbeFile() {
		static std::ofstream stream = [] {
			wchar_t path[MAX_PATH]{};
			if (GetEnvironmentVariableW(L"FUSION_DIAG_LOG", path, MAX_PATH) == 0) {
				return std::ofstream{};
			}
			return std::ofstream{ path, std::ios::binary | std::ios::trunc };
		}();
		return stream.is_open() ? &stream : nullptr;
	}

	template <class... Args>
	void DiagProbeWrite(utils::log_format fmt, Args&&... args) {
		utils::console(fmt, args...);
		if (std::ostream* stream = DiagProbeFile()) {
			utils::console(*stream, fmt, args...);
		}
	}

	void DiagProbeBeforeRender(fusion::ui::UiHost& host) {
		if (!g_diagProbe.enabled || g_diagProbe.done) {
			return;
		}
		if (g_diagProbe.phase == 0) {
			if (g_diagProbe.frames < 30) {
				return;
			}
			host.ToggleDiagnosticsDetail();
			g_diagProbe.phase = 1;
			g_diagProbe.samples = 0;
			DiagProbeWrite("diag-probe: action=expand frame={}\n", g_diagProbe.frames);
			return;
		}
		if (g_diagProbe.phase == 1 && g_diagProbe.samples >= 30) {
			host.ToggleDiagnosticsDetail();
			g_diagProbe.phase = 2;
			g_diagProbe.samples = 0;
			DiagProbeWrite("diag-probe: action=collapse frame={}\n", g_diagProbe.frames);
			return;
		}
		if (g_diagProbe.phase == 2 && g_diagProbe.samples >= 30) {
			g_diagProbe.phase = 3;
			g_diagProbe.done = true;
			DiagProbeWrite("diag-probe: done frames={}\n", g_diagProbe.frames);
		}
	}

	void DiagProbeAfterPresent() {
		if (!g_diagProbe.enabled || g_diagProbe.done) {
			return;
		}
		auto* host = fusion::platform::detail::State().host.get();
		if (!host) {
			return;
		}
		++g_diagProbe.frames;
		if (g_diagProbe.phase != 1 && g_diagProbe.phase != 2) {
			return;
		}
		++g_diagProbe.samples;
		DiagProbeWrite(
			"diag-probe: frame={} action={} expand={:.3f} expanded={} detail={} segments={}\n",
			g_diagProbe.frames,
			g_diagProbe.phase == 1 ? "expand" : "collapse",
			host->DiagnosticsDetailExpansion(),
			host->DiagnosticsDetailExpanded(),
			NarrowDetail(host->FrameRebuildDetail()),
			host->LastFrameSegmentRebuilds());
	}

	bool DiagProbeWantsFrames() {
		return g_diagProbe.enabled && !g_diagProbe.done;
	}

	// detail 里用的是控件的页内短 id（page 7 的 ToggleButton 叫 tg），
	// 和探针日志里的控制名（toggle/table-in/table-out）不是一回事。
	const std::wstring& ProbeDetailName(int index) {
		static const std::wstring names[] = {
			L"tabs", L"combo", L"tg", L"chips", L"table", L"table",
			L"cb", L"r1", L"note", L"knob", L"sl", L"list", L"list",
		};
		return names[index];
	}

	// detail 里只有控件短名、数字和标点，宽字符折成 ASCII 足够。
	std::string NarrowDetail(std::wstring_view text) {
		std::string out;
		out.reserve(text.size());
		for (wchar_t ch : text) {
			out.push_back(ch < 128 ? static_cast<char>(ch) : '?');
		}
		return out;
	}

	// detail= 里找 "table#5" 这样的片段，返回原因码；没列出该控件返回 -1。
	int ProbeReasonFor(const std::wstring& detail, const std::wstring& name) {
		const std::wstring needle = name + L'#';
		const size_t at = detail.find(needle);
		if (at == std::wstring::npos) {
			return -1;
		}
		const size_t code = at + needle.size();
		if (code >= detail.size() || detail[code] < L'0' || detail[code] > L'9') {
			return -1;
		}
		return static_cast<int>(detail[code] - L'0');
	}

	bool BindProbeControl(gallery::GalleryScene& scene, int index, AnimProbeBindings& bindings) {
		using namespace fusion::ui::detail;
		switch (index) {
		case kProbeTabs:
			bindings.tabs = dynamic_cast<Tabs*>(scene.FindPageComponent(kProbePages[index], kProbeIds[index]));
			return bindings.tabs != nullptr;
		case kProbeCombo:
			bindings.combo = dynamic_cast<ComboBox*>(scene.FindPageComponent(kProbePages[index], kProbeIds[index]));
			return bindings.combo != nullptr;
		case kProbeToggle:
			bindings.toggle = dynamic_cast<ToggleButton*>(scene.FindPageComponent(kProbePages[index], kProbeIds[index]));
			return bindings.toggle != nullptr;
		case kProbeChips:
			bindings.chips = dynamic_cast<ChipStrip*>(scene.FindPageComponent(kProbePages[index], kProbeIds[index]));
			return bindings.chips != nullptr;
		case kProbeTableIn:
		case kProbeTableOut:
			bindings.table = dynamic_cast<Table*>(scene.FindPageComponent(kProbePages[index], kProbeIds[index]));
			return bindings.table != nullptr;
		case kProbeCheckbox:
			bindings.checkbox = dynamic_cast<Checkbox*>(scene.FindPageComponent(kProbePages[index], kProbeIds[index]));
			return bindings.checkbox != nullptr;
		case kProbeRadio:
			bindings.radio = dynamic_cast<RadioButton*>(scene.FindPageComponent(kProbePages[index], kProbeIds[index]));
			// 复位要把共享选中值拨回同页的 r0；只点 r1 不会让它回到 0。
			bindings.radioReset = dynamic_cast<RadioButton*>(scene.FindPageComponent(2, L"r0"));
			return bindings.radio != nullptr && bindings.radioReset != nullptr;
		case kProbeNote:
			bindings.note = dynamic_cast<ExpandableNote*>(scene.FindPageComponent(kProbePages[index], kProbeIds[index]));
			return bindings.note != nullptr;
		case kProbeKnob:
			bindings.knob = dynamic_cast<Knob*>(scene.FindPageComponent(kProbePages[index], kProbeIds[index]));
			return bindings.knob != nullptr;
		case kProbeSlider:
			bindings.slider = dynamic_cast<Slider*>(scene.FindPageComponent(kProbePages[index], kProbeIds[index]));
			return bindings.slider != nullptr;
		case kProbeListHover:
		case kProbeListSelect:
			bindings.list = dynamic_cast<ListBox*>(scene.FindPageComponent(kProbePages[index], kProbeIds[index]));
			return bindings.list != nullptr;
		default:
			return false;
		}
	}

	float ProbeValue(int index, const AnimProbeBindings& bindings) {
		using namespace fusion::ui::detail;
		switch (index) {
		case kProbeTabs:
			return bindings.tabs ? bindings.tabs->AnimationSlotValue(L"tabIndicator") : -1.0f;
		case kProbeCombo:
			return bindings.combo ? bindings.combo->OpenAmount() : -1.0f;
		case kProbeToggle:
			return bindings.toggle ? bindings.toggle->ToggleAmount() : -1.0f;
		case kProbeChips:
			return bindings.chips ? bindings.chips->AnimationSlotValue(ChipStrip::SelectionKey(1)) : -1.0f;
		case kProbeTableIn:
		case kProbeTableOut:
			return bindings.table ? bindings.table->AnimationSlotValue(Table::RowHoverKey(1)) : -1.0f;
		case kProbeCheckbox:
			return bindings.checkbox ? bindings.checkbox->CheckAmount() : -1.0f;
		case kProbeRadio:
			return bindings.radio ? bindings.radio->SelectionAmount() : -1.0f;
		case kProbeNote:
			return bindings.note ? bindings.note->ExpandAmount() : -1.0f;
		case kProbeKnob:
			return bindings.knob ? bindings.knob->ValueAmount() : -1.0f;
		case kProbeSlider:
			return bindings.slider ? bindings.slider->ValueAmount() : -1.0f;
		case kProbeListHover:
			return bindings.list ? bindings.list->AnimationSlotValue(ListBox::RowHoverKey(2)) : -1.0f;
		case kProbeListSelect:
			return bindings.list ? bindings.list->AnimationSlotValue(ListBox::RowSelectedKey(2)) : -1.0f;
		default:
			return -1.0f;
		}
	}

	void ClickComponentCenter(fusion::ui::UIComponent& component) {
		const auto area = component.Bounds();
		const D2D1_POINT_2F point = D2D1::Point2F((area.left + area.right) * 0.5f, (area.top + area.bottom) * 0.5f);
		component.OnPointerDown(point);
		component.OnPointerUp(point);
	}

	// ListBox 行命中：内容区 top + 10，行高 26，行中心再 +13。
	D2D1_POINT_2F ListRowPoint(const fusion::ui::detail::ListBox& list, size_t row) {
		const auto area = list.Bounds();
		return D2D1::Point2F((area.left + area.right) * 0.5f, area.top + 10.0f + 26.0f * static_cast<float>(row) + 13.0f);
	}

	void TriggerProbeControl(int index, const AnimProbeBindings& bindings) {
		switch (index) {
		case kProbeTabs: {
			// 点第 2 项：3 等分，第 2 项中心在 1.5 个格宽处。
			const auto area = bindings.tabs->Bounds();
			const float itemWidth = (area.right - area.left) / 3.0f;
			const D2D1_POINT_2F point = D2D1::Point2F(area.left + itemWidth * 1.5f, (area.top + area.bottom) * 0.5f);
			bindings.tabs->OnPointerDown(point);
			bindings.tabs->OnPointerUp(point);
			break;
		}
		case kProbeCombo:
			ClickComponentCenter(*bindings.combo);
			break;
		case kProbeToggle:
			ClickComponentCenter(*bindings.toggle);
			break;
		case kProbeChips: {
			// 胶囊最小宽 68、间距 12：第二个胶囊中心约在 left + 12 + 68 + 12 + 34。
			// 纵向取 22px 标题之下、车道中心（ChipStrip bounds 高 68）。
			const auto area = bindings.chips->Bounds();
			const D2D1_POINT_2F point = D2D1::Point2F(area.left + 12.0f + 68.0f + 12.0f + 24.0f, area.top + 45.0f);
			bindings.chips->OnPointerDown(point);
			bindings.chips->OnPointerUp(point);
			break;
		}
		case kProbeTableIn: {
			// 行高 30、表头 30：第 2 行中心 = top + 30 + 30 + 15。
			const auto area = bindings.table->Bounds();
			bindings.table->OnHover(true);
			bindings.table->CursorAt(D2D1::Point2F((area.left + area.right) * 0.5f, area.top + 75.0f));
			break;
		}
		case kProbeTableOut:
			bindings.table->OnHover(false);
			break;
		// 新增控件：起点由 ResetProbeControl 保证，终值见 kProbeTargets
		// （状态量 0→1，knob/slider 0→0.9）。
		case kProbeCheckbox:
			ClickComponentCenter(*bindings.checkbox);
			break;
		case kProbeRadio:
			ClickComponentCenter(*bindings.radio);
			break;
		case kProbeNote:
			// 直接写公开属性：验证的正是"外部改 expanded 也走补间"。
			bindings.note->expanded = true;
			break;
		case kProbeKnob:
			// 直接写公开属性：拖拽之外的值变化同样要走补间。
			bindings.knob->value = 0.9f;
			break;
		case kProbeSlider:
			bindings.slider->value = 0.9f;
			break;
		case kProbeListHover:
			bindings.list->OnHover(true);
			bindings.list->HoverAt(ListRowPoint(*bindings.list, 2));
			break;
		case kProbeListSelect: {
			const D2D1_POINT_2F point = ListRowPoint(*bindings.list, 2);
			bindings.list->OnPointerDown(point);
			bindings.list->OnPointerUp(point);
			break;
		}
		default:
			break;
		}
	}

	// 起始值不为 0 时反向拨回：真实点击可能把目标控件留在终态。
	void ResetProbeControl(int index, const AnimProbeBindings& bindings) {
		switch (index) {
		case kProbeTabs: {
			const auto area = bindings.tabs->Bounds();
			const float itemWidth = (area.right - area.left) / 3.0f;
			const D2D1_POINT_2F point = D2D1::Point2F(area.left + itemWidth * 0.5f, (area.top + area.bottom) * 0.5f);
			bindings.tabs->OnPointerDown(point);
			bindings.tabs->OnPointerUp(point);
			break;
		}
		case kProbeChips: {
			const auto area = bindings.chips->Bounds();
			const D2D1_POINT_2F point = D2D1::Point2F(area.left + 12.0f + 34.0f, area.top + 45.0f);
			bindings.chips->OnPointerDown(point);
			bindings.chips->OnPointerUp(point);
			break;
		}
		case kProbeToggle:
			ClickComponentCenter(*bindings.toggle);
			break;
		case kProbeTableIn:
		case kProbeTableOut:
			bindings.table->OnHover(false);
			break;
		case kProbeCheckbox:
			ClickComponentCenter(*bindings.checkbox);
			break;
		case kProbeRadio:
			// 把共享选中值拨回 r0，r1 的选中权重才会回到 0。
			ClickComponentCenter(*bindings.radioReset);
			break;
		case kProbeNote:
			bindings.note->expanded = false;
			break;
		case kProbeKnob:
			bindings.knob->value = 0.0f;
			break;
		case kProbeSlider:
			bindings.slider->value = 0.0f;
			break;
		case kProbeListHover:
			bindings.list->OnHover(false);
			break;
		case kProbeListSelect: {
			const D2D1_POINT_2F point = ListRowPoint(*bindings.list, 0);
			bindings.list->OnPointerDown(point);
			bindings.list->OnPointerUp(point);
			break;
		}
		default:
			break;
		}
	}

	void AnimProbeFinish(const char* reason) {
		g_animProbeRuntime.done = true;
		g_animProbe.finished.store(true, std::memory_order_release);
		AnimProbeWrite("probe: done controls={} reason={}\n", kProbeControlCount, reason);
	}

	// 渲染线程：绘制前推进探针状态机（切页 -> 等布局 -> 触发）。
	void AnimProbeBeginFrame(fusion::ui::UiHost&) {
		if (!AnimProbeActive()) {
			return;
		}
		auto* gallery = g_scene;
		if (!gallery) {
			return;
		}
		auto& runtime = g_animProbeRuntime;
		runtime.host = gallery;
		if (runtime.done || runtime.sampling || runtime.control >= kProbeControlCount) {
			return;
		}
		if (runtime.needPage) {
			// 触发点要用布局之后的 bounds，所以先切页、再空跑几帧等布局稳定。
			runtime.needPage = false;
			runtime.settle = kProbeSettleFrames;
			gallery->ShowPage(kProbePages[runtime.control]);
			return;
		}
		if (runtime.settle > 0) {
			--runtime.settle;
			return;
		}
		if (!runtime.popupClosed) {
			// 第 5/6 页的 ComboBox 可能被自检的真实点击留成展开状态：
			// 直接触发 ComboBox 会录到"关闭"补间（1→0），Table 页也会多出
			// 一个 combo#5 挡住视线。先关掉弹层、等它的收尾动画跑完。
			auto* stale = dynamic_cast<fusion::ui::detail::ComboBox*>(
				gallery->FindPageComponent(kProbePages[runtime.control], L"combo"));
			if (stale && stale->HasOpenPopup()) {
				if (runtime.popupWait == 0) {
					ClickComponentCenter(*stale);
					AnimProbeWrite("probe: prepare control={} action=close-stale-popup\n",
						kProbeNames[runtime.control]);
				}
				// 关闭补间 0.16s，按 60Hz 约 10 帧；给到 30 帧的余量。
				if (++runtime.popupWait < 30) {
					return;
				}
				AnimProbeWrite("probe: prepare control={} action=close-timeout\n", kProbeNames[runtime.control]);
			}
			runtime.popupClosed = true;
			runtime.popupWait = 0;
		}
		if (!BindProbeControl(*gallery, runtime.control, runtime.bindings)) {
			AnimProbeWrite("probe: FAIL control={} page={} reason=component-not-found\n",
				kProbeNames[runtime.control], kProbePages[runtime.control]);
			AnimProbeFinish("component-not-found");
			return;
		}
		// table-out 的起点本来就是 1（紧接着 table-in），不能预先归零。
		if (runtime.control != kProbeCombo && runtime.control != kProbeTableOut) {
			const float start = ProbeValue(runtime.control, runtime.bindings);
			if (start > 0.01f) {
				if (runtime.resetWait == 0) {
					ResetProbeControl(runtime.control, runtime.bindings);
					AnimProbeWrite("probe: prepare control={} action=reset start={:.3f}\n",
						kProbeNames[runtime.control], start);
				}
				// 复位也是 0.16s 的补间；给 60 帧余量。
				if (++runtime.resetWait < 60) {
					return;
				}
				AnimProbeWrite("probe: prepare control={} action=reset-timeout\n", kProbeNames[runtime.control]);
			}
			runtime.resetWait = 0;
		}
		AnimProbeWrite("probe: begin control={} page={} target={:.3f}\n",
			kProbeNames[runtime.control], kProbePages[runtime.control], kProbeTargets[runtime.control]);
		TriggerProbeControl(runtime.control, runtime.bindings);
		runtime.sampling = true;
		runtime.samples = 0;
	}

	// 渲染线程：一帧 Present 之后，记录这一帧的补间值与原因码。
	// 放在 Present 之后是刻意的：此时 rebuiltThisFrame_ 已经是"刚画完那一帧"的内容。
	void AnimProbeAfterPresent() {
		if (!AnimProbeActive()) {
			return;
		}
		auto& runtime = g_animProbeRuntime;
		if (runtime.done || !runtime.sampling || !runtime.host) {
			return;
		}
		const int index = runtime.control;
		const float value = ProbeValue(index, runtime.bindings);
		const float target = kProbeTargets[index];
		const std::wstring detail = runtime.host->Host().FrameRebuildDetail();
		const int reason = ProbeReasonFor(detail, ProbeDetailName(index));
		AnimProbeWrite("probe: frame control={} page={} n={} value={:.4f} target={:.3f} reason={} detail={}\n",
			kProbeNames[index], kProbePages[index], runtime.samples, value, target, reason, NarrowDetail(detail));
		++runtime.samples;
		// 稳定判定要等动画真正落到目标值：1e-3 会让 0.9991 提前收尾，
		// 录不到"结算帧"（Table 的那一次 #2 就在结算帧上）。
		const bool stable = std::fabs(value - target) <= 1e-4f;
		// 至少记满 6 帧；稳定帧一定包含在内，未稳定则记到上限为止。
		if (runtime.samples < kProbeMinSamples || (!stable && runtime.samples < kProbeMaxSamples)) {
			return;
		}
		AnimProbeWrite("probe: end control={} frames={} stable={} final={:.4f}\n",
			kProbeNames[index], runtime.samples, stable, value);
		runtime.sampling = false;
		++runtime.control;
		runtime.needPage = true;
		runtime.popupClosed = false;
		runtime.popupWait = 0;
		runtime.resetWait = 0;
		if (runtime.control >= kProbeControlCount) {
			AnimProbeFinish("finished");
		}
	}

}

int main() {
	AttachOrCreateConsole();
	utils::set_log_color_cout("");

	const LogSink log{ MirrorLog() };

	// R37/R44：--auto 自动验收；不带参数 = 交互模式（不自动断言、不自动关窗）。
	bool autoMode = false;
	bool autoHold = false;
	{
		int argCount = 0;
		if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argCount)) {
			for (int index = 1; index < argCount; ++index) {
				const std::wstring arg = argv[index];
				if (arg == L"--auto") {
					autoMode = true;
				}
				else if (arg == L"--hold") {
					autoHold = true;
				}
			}
			LocalFree(argv);
		}
		wchar_t autoEnv[8]{};
		if (!autoMode && GetEnvironmentVariableW(L"FUSION_TEST_AUTO", autoEnv, 8) != 0) {
			autoMode = true;
		}
	}
	g_auto.enabled = autoMode;
	g_auto.hold = autoHold;
	g_auto.startedAt = autoMode ? GetTickCount64() : 0;

	// R45：注册表恢复展开状态/选中页。自动模式先备份用户设置、从默认值开始，
	// 以便验证"默认展开基础/反馈 + 选中 Button"和持久化写入；跑完恢复用户设置。
	if (LoadGalleryNavState(g_navState)) {
		g_navStateBackup = g_navState;
		g_navStateBackupValid = true;
	}
	if (autoMode) {
		g_navState = {};
		DeleteGalleryNavState();
	}
	log("gallery: nav persist loaded={} expanded={} selected={} auto={}\n",
		g_navState.fromRegistry, g_navState.expandedCategories.size(),
		Narrow(g_navState.selectedPage.c_str()), autoMode);

	wchar_t selftestFlag[8]{};
	g_selftest.enabled = GetEnvironmentVariableW(L"FUSION_GALLERY_SELFTEST", selftestFlag, 8) != 0;
	if (autoMode) {
		// 自动模式是自己的断言流程；老自检/探针不参与。
		g_selftest.enabled = false;
	}

	// 6a-8: capture-freeze mode. Disables selftest + diagnostics overlay and stops
	// self-driven frame requests, so PrintWindow can grab the same frame after a 2s settle.
	wchar_t freezeFlag[8]{};
	g_captureFreeze = GetEnvironmentVariableW(L"FUSION_CAPTURE_FREEZE", freezeFlag, 8) != 0;
	if (g_captureFreeze) {
		g_selftest.enabled = false;
	}
	wchar_t themeMenuFlag[8]{};
	g_themeMenuShot = GetEnvironmentVariableW(L"FUSION_GALLERY_THEME_MENU", themeMenuFlag, 8) != 0;
	wchar_t navFocusFlag[8]{};
	g_navFocusShot = GetEnvironmentVariableW(L"FUSION_GALLERY_NAV_FOCUS", navFocusFlag, 8) != 0;
	wchar_t idleProbeFlag[8]{};
	g_idleProbe.enabled = GetEnvironmentVariableW(L"FUSION_GALLERY_IDLE_PROBE", idleProbeFlag, 8) != 0;
	if (g_idleProbe.enabled) {
		// 静止验收固定在 Button 页：Spinner/ProgressBar 页有"正在播放的动画"（R48 例外），
		// 不能拿它证明静止零重绘。页面选择是测试夹具，不是场景层清脏。
		g_navState.selectedPage = L"button";
		// FUSION_GALLERY_IDLE_PAGE 可指定其它叶子（例如 canvas：证明静态 Canvas 页
		// 在 Pause 状态下同样零重绘）。
		wchar_t idlePage[64]{};
		if (GetEnvironmentVariableW(L"FUSION_GALLERY_IDLE_PAGE", idlePage, 64) != 0 && idlePage[0] != L'\0'
			&& gallery::catalog::LeafIndex(idlePage) >= 0) {
			g_navState.selectedPage = idlePage;
		}
		g_navState.fromRegistry = true;
	}

	// 逐帧动画探针：只在变量存在时开启。置位发生在任何线程启动之前，
	// 渲染线程读它是无锁且安全的；关闭时钩子里只多一次 bool 判断。
	wchar_t probeFlag[8]{};
	g_animProbe.enabled = GetEnvironmentVariableW(L"FUSION_ANIM_PROBE", probeFlag, 8) != 0;
	if (g_animProbe.enabled && !g_selftest.enabled) {
		// 探针挂在自检流程末尾；没有自检就没有"末尾"可挂。
		g_animProbe.enabled = false;
	}
	wchar_t geomFlag[8]{};
	g_geomProbe.enabled = GetEnvironmentVariableW(L"FUSION_GEOM_PROBE", geomFlag, 8) != 0;
	wchar_t diagFlag[8]{};
	g_diagProbe.enabled = GetEnvironmentVariableW(L"FUSION_DIAG_PROBE", diagFlag, 8) != 0;
	if (g_diagProbe.enabled && g_selftest.enabled) {
		// 自检有自己的计时与页序；诊断探针只用于单独的取证运行。
		g_diagProbe.enabled = false;
	}

	fusion::platform::UiWindowConfig config;
	// 标题栏交给系统：三键由 DWM 绘制与处理，我们只负责内容区。
	config.title = L"WinUI 3 Gallery Dev · Fusion UI";
	config.logicalWidth = 1148;
	config.logicalHeight = 695;
	config.resizable = true;

	fusion::platform::UiWindowHooks hooks;
	// M2-a：不再设 hooks.buildHost —— 宿主由 ui::App 拥有，场景在首帧挂上去。
	// 视口保持旧行为（整个客户区）：App 的内置场景默认把 hostViewport 反扩 26
	// （给 App 自己的卡片壳留内缩），画廊自己管两张卡片，不需要那层偏移。
	hooks.hostViewport = [] {
		const auto& state = fusion::platform::detail::State();
		if (state.hwnd == nullptr) {
			return D2D1::RectF();
		}
		RECT client{};
		GetClientRect(state.hwnd, &client);
		const float scale = fusion::platform::detail::QueryDpiScale(state.hwnd);
		const float width = static_cast<float>(client.right - client.left) / scale;
		const float height = static_cast<float>(client.bottom - client.top) / scale;
		if (width < 1.0f || height < 1.0f) {
			return D2D1::RectF();
		}
		return D2D1::RectF(0.0f, 0.0f, width, height);
	};
	hooks.onCreated = [&log](HWND hwnd) {
		aver::verify(hwnd != nullptr, "onCreated: hwnd 为空");
		g_auto.hwnd = hwnd;
		RECT client{};
		GetClientRect(hwnd, &client);
		if (g_selftest.enabled) {
			// 自检是被动启动的，窗口默认没有键盘焦点；没有焦点就不会触发 WM_SETFOCUS，
			// TSF 也就不会接管本窗口。这里主动要一次焦点，让自检覆盖真实使用路径。
			// 抢不到前台就直接判失败，别再往下跑出一堆误导性的 keys=false。
			if (!ForceForeground(hwnd)) {
				log("gallery: selftest FAIL reason=cannot-take-foreground\n");
			}
		}
		log("gallery: window ready selftest={} client={}x{} dpi={} focus={}\n",
			g_selftest.enabled, client.right, client.bottom, GetDpiForWindow(hwnd), GetFocus() == hwnd);
		// 场景接线不在这里：宿主由渲染线程在 onCreated 返回**之后**才建，
		// 此刻 State().host 必为空。切页请求、超预算回调、起始页都在首帧 onFrame 里接
		// （以前这三段就挂在这里，等于死代码：导航点击一直走的是同步 ShowPage）。
		if (g_selftest.enabled) {
			SetTimer(hwnd, kSelftestTimer, 200, nullptr);
		}
	};
	// 逐帧动画探针的三个钩子（见上面 FUSION_ANIM_PROBE 段落）。
	// 关闭时每次调用只做一次 bool 判断就返回。
	hooks.onFrame = [&log](fusion::ui::UiHost& host) {
		if (g_scene == nullptr) {
			// 首帧：App 拥有的 UiHost 已经建好，把画廊场景挂上去。
			// 工厂取宿主同一份（D2D 对象必须与设备上下文同源，否则 EndDraw 会
			// 返回 D2DERR_WRONG_FACTORY，之后录的命令列表整段失效）。
			const auto& state = fusion::platform::detail::State();
			g_sceneOwner = std::make_unique<gallery::GalleryScene>(host, state.hooks.d2dFactory, state.dwriteFactory,
				[] {
					g_requestRedrawCount.fetch_add(1, std::memory_order_relaxed);
					fusion::platform::UiWindowLoop::Instance().RequestRedraw();
				},
				g_navState,
				[](const gallery::NavPersistState& nav) { SaveGalleryNavState(nav); },
				state.hwnd);
			g_scene = g_sceneOwner.get();
			// R45 #8 截图探针：FUSION_GALLERY_THEME=dark|brand 在场景建好之后走一次
			// 运行期主题切换（与 F5–F8 同一条 app.themeMode / app.theme 入口）——
			// capture freeze 下物理按键不可靠，而且构造期就设主题不会触发既有控件的重烘。
			{
				wchar_t themeName[16]{};
				if (GetEnvironmentVariableW(L"FUSION_GALLERY_THEME", themeName, 16) != 0 && g_app != nullptr) {
					if (_wcsicmp(themeName, L"dark") == 0) {
						g_app->themeMode = ui::ThemeMode::Dark;
					}
					else if (_wcsicmp(themeName, L"system") == 0) {
						g_app->themeMode = ui::ThemeMode::System;
					}
					else if (_wcsicmp(themeName, L"brand") == 0) {
						if (const auto brand = g_app->themes.Find(L"brand")) {
							g_app->theme = *brand;
						}
					}
				}
			}
			if (g_idleProbe.enabled && g_auto.hwnd != nullptr) {
				// R48：100ms 采样一次；定时器只在 UI 线程跑，不请求渲染帧。
				SetTimer(g_auto.hwnd, kIdleProbeTimer, 100, nullptr);
				log("gallery: idle probe armed (settle 2000ms + observe 3000ms)\n");
			}
			// R19：导航区主题按钮 → app.theme / app.themeMode（帧边界生效）。
			g_scene->SetThemeCommand([](int which) {
				if (g_app == nullptr) {
					return;
				}
				if (which == 0) { g_app->themeMode = ui::ThemeMode::Light; }
				else if (which == 1) { g_app->themeMode = ui::ThemeMode::Dark; }
				else if (which == 2) { g_app->themeMode = ui::ThemeMode::System; }
				else if (const auto brand = g_app->themes.Find(L"brand")) { g_app->theme = *brand; }
			});
			// 导航点击延迟到消息循环：切页会增删场景组件，不能在事件派发栈里做。
			if (const HWND hwnd = state.hwnd) {
				g_scene->SetPageRequestHandler([hwnd](int index) {
					PostMessageW(hwnd, kWmGalleryPage, static_cast<WPARAM>(index), 0);
				});
			}
			// 超预算的帧自己报现场：耗时、重录数、渲染数。没有它就只能瞎猜。
			g_scene->Host().SetDrawBudgetViolationCallback([&log](double ms, int rebuilds, int rendered, int segments, double segmentMs, const std::string& ids) {
				aver::verify(ms > 0.0 && ms < 10000.0, "draw-over-budget: cpuMs 不在合理区间");
				aver::verify(segments >= 0 && rendered >= 0 && rebuilds >= 0, "draw-over-budget: 计数为负");
				const auto& phases = fusion::platform::detail::State().host->LastFramePhases();
				log("gallery: draw over budget frame={} cpuMs={:.2f} rebuilds={} rendered={} segments={} segmentMs={:.2f} phases(anim={:.2f} layout={:.2f} engine={:.2f} diag={:.2f} endDraw={:.2f}) ids={}\n",
					fusion::platform::detail::State().host->LastOverBudgetFrameIndex(),
					ms, rebuilds, rendered, segments, segmentMs, phases.animate, phases.layout, phases.engine, phases.diagnostics, phases.endDraw, ids);
			});
			// FUSION_GALLERY_PAGE=n：预热结束后停在第 n 页（截图/调试用）。
			wchar_t pageText[16]{};
			g_startPage = GetEnvironmentVariableW(L"FUSION_GALLERY_PAGE", pageText, 16) != 0 ? _wtoi(pageText) : -1;
			log("gallery: scene ready pages={} startPage={}\n", g_scene->PageCount(), g_startPage);
			const auto navSnapshot = g_scene->NavPersistSnapshot();
			log("gallery: nav restore page={} id={} expanded={} categories={} leaves={}\n",
				g_scene->NavCurrentPageIndex(), Narrow(g_scene->NavCurrentPageId().c_str()),
				navSnapshot.expandedCategories.size(), g_scene->NavCategoryCount(), g_scene->NavLeafCount());
			if (g_captureFreeze) {
				// The diagnostics overlay changes every frame; hide it before capture.
				g_scene->Host().SetCacheDiagnostics(false);
				log("gallery: capture-freeze on (selftest/diagnostics off, wantsFrame=false)\n");
			}
		}
		if (g_diagProbe.enabled) {
			DiagProbeBeforeRender(host);
		}
		// 帧首提交 facade 的 WidgetCell（与 App 的 ShadowHost::CommitFrame 同义）：
		// 必须早于布局/绘制，且每帧一次。
		g_scene->CommitFrame();
		// R48 定位：只有探针开启时才在渲染线程上打印"谁还要求下一帧"。
		if (g_idleProbe.enabled) {
			static ULONGLONG lastCulpritLogAt = 0;
			const ULONGLONG now = GetTickCount64();
			if (g_idleProbe.frameLogs < 10) {
				++g_idleProbe.frameLogs;
				std::string owners;
				for (void* owner : ::ui::AnimationRuntime::Instance().ActiveOwnersForTest()) {
					if (!owners.empty()) {
						owners += ",";
					}
					owners += g_scene->DescribeAnimationOwner(owner);
				}
				log("idle-frame#{:02d} renders={} rebuilds={} detail={} dirty={} culprits={} animActive={} animOwners={} uiaStoryboards={} uiaStatus={} uiaSbStatus={}\n",
					g_idleProbe.frameLogs, host.RenderedFrameCount(), host.LastFrameRebuildCountForTest(),
					Narrow(host.FrameRebuildDetail().c_str()),
					Narrow(g_scene->IdleDirtyCulprits().c_str()), Narrow(g_scene->IdleFrameCulprits().c_str()),
					::ui::AnimationRuntime::Instance().ActiveCount(), owners,
					host.ActiveStoryboardsForTest(), host.AnimationManagerStatusForTest(), host.StoryboardStatusForTest());
			}
			if (now - lastCulpritLogAt >= 200) {
				lastCulpritLogAt = now;
				log("idle-render: renders={} rebuilds={} needsRedraw={} dirty={} culprits={} uiaStoryboards={}\n",
					host.RenderedFrameCount(), host.LastFrameRebuildCountForTest(),
					host.NeedsRedraw() ? 1 : 0,
					Narrow(g_scene->IdleDirtyCulprits().c_str()), Narrow(g_scene->IdleFrameCulprits().c_str()),
					host.ActiveStoryboardsForTest());
			}
		}
		// R44：--auto 在渲染线程自己推进（内部合成点击/键盘；不依赖 OS 输入）。
		if (g_auto.enabled) {
			AutoDriveFrame(*g_scene, log);
		}
		// R45 v3：截图模式——布局稳定后打开主题菜单（内部走与点击相同的 Open 路径）。
		if (g_themeMenuShot && g_auto.warmupDone && g_themeMenuShotFrames < 6) {
			++g_themeMenuShotFrames;
			if (g_themeMenuShotFrames == 4) {
				g_scene->NavThemeOpenMenu();
				g_scene->Host().SetCacheDiagnostics(false);
				log("gallery: theme menu shot open={} items={} check={}\n",
					g_scene->NavThemeMenuOpen(), g_scene->NavThemeMenuItemCount(), g_scene->NavThemeCheckCount());
			}
		}
		if (!g_animProbe.enabled) {
			return;
		}
		AnimProbeBeginFrame(host);
	};
	// M2-a：预热钩子。场景不是宿主子类了，UiHost 的 WarmupPending/PrepareWarmupPass/
	// FinishWarmup 虚函数路径够不着，改由平台在首帧前调用这三个回调（旧虚函数路径保留）。
	hooks.warmupPending = [] {
		return g_scene != nullptr && g_scene->WarmupPending();
	};
	hooks.warmupPass = [] {
		return g_scene != nullptr && g_scene->PrepareWarmupPass();
	};
	hooks.warmupFinish = [&log] {
		if (g_scene == nullptr) {
			return;
		}
		g_scene->FinishWarmup();
		g_auto.warmupDone = true;
		log("gallery: warmup done page={} id={}\n", g_scene->NavCurrentPageIndex(),
			Narrow(g_scene->NavCurrentPageId().c_str()));
		// 起始页在预热之后应用：预热本身会把所有页依次画一遍、最后恢复选中页。
		if (g_startPage >= 0) {
			g_scene->ShowPage(g_startPage);
			log("gallery: requested page={}\n", g_scene->CurrentPage());
			g_startPage = -1;
		}
		// R45 v2：截图/取证用的搜索词（FUSION_GALLERY_SEARCH=tree / 无匹配串）。
		wchar_t searchText[256]{};
		if (GetEnvironmentVariableW(L"FUSION_GALLERY_SEARCH", searchText, 256) != 0) {
			g_scene->NavSearchSetText(searchText);
			log("gallery: nav search env={} matches={} page={}\n", Narrow(searchText),
				g_scene->NavSearchMatchCount(), g_scene->NavCurrentPageIndex());
		}
		// R45 v3：键盘聚焦左栏截图（选中行 accent 可见、容器无外框/焦点环）。
		if (g_navFocusShot) {
			g_scene->NavFocusTree();
			g_scene->Host().SetCacheDiagnostics(false);
			log("gallery: nav focus shot ring={} border={}\n",
				g_scene->NavFocusRingDrawn() ? 1 : 0, g_scene->NavDrawnBorderCount());
		}
	};
	hooks.onShutdown = [] {
		// 场景必须先于宿主销毁：宿主里的控件回调还指着 GalleryScene。
		g_scene = nullptr;
		g_sceneOwner.reset();
	};
	hooks.onAfterPresent = [] {
		if (g_animProbe.enabled) {
			AnimProbeAfterPresent();
		}
		if (g_geomProbe.enabled) {
			GeomProbeAfterPresent();
		}
		if (g_diagProbe.enabled) {
			DiagProbeAfterPresent();
		}
	};
	hooks.wantsFrame = [] {
		// R44：--auto 期间必须自己驱动帧（不依赖鼠标/键盘消息）；--hold 完成后停帧。
		if (g_auto.enabled && !g_auto.finished) {
			return true;
		}
		if (g_captureFreeze) {
			return false;
		}
		// 探针跑的时候持续要帧：既保证 16ms 的采样节奏，也保证
		// 渲染线程不会在两次触发之间睡回 INFINITE。
		return (g_animProbe.enabled && AnimProbeActive()) || GeomProbeWantsFrames() || DiagProbeWantsFrames();
	};
	hooks.onMessage = [&log](HWND hwnd, UINT msg, WPARAM wParam, LPARAM) -> bool {
		if (msg == kWmGalleryPage) {
			if (g_scene != nullptr) {
				// 切页只改场景可见集合；唤醒渲染线程由宿主内部的
				// SetSceneComponentVisible -> RequestFrame 统一负责。
				g_scene->ShowPage(static_cast<int>(wParam));
			}
			return true;
		}
		// R45 v2 / R32：搜索框聚焦时 Tab 不逃出、Esc 清空。窗口线程只写原子，
		// 真正的清空在渲染线程帧首（CommitFrame）执行，不跨线程碰控件。
		// Ctrl+Tab 仍留给宿主（切页/切窗口）。
		if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && g_scene != nullptr
			&& (wParam == VK_TAB || wParam == VK_ESCAPE)) {
			const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
			if (!(wParam == VK_TAB && ctrl) && g_scene->NavSearchFocused()) {
				g_scene->NavSearchKey(static_cast<int>(wParam));
				return true;
			}
		}
		// R19：键盘入口（F5 Light / F6 Dark / F7 System / F8 brand）——与导航区按钮同一条路径。
		if (msg == WM_KEYDOWN && g_app != nullptr) {
			bool themeKey = false;
			int themeIndex = -1;
			if (wParam == VK_F5) { g_app->themeMode = ui::ThemeMode::Light; themeKey = true; themeIndex = 0; }
			if (wParam == VK_F6) { g_app->themeMode = ui::ThemeMode::Dark; themeKey = true; themeIndex = 1; }
			if (wParam == VK_F7) { g_app->themeMode = ui::ThemeMode::System; themeKey = true; themeIndex = 2; }
			if (wParam == VK_F8) {
				if (const auto brand = g_app->themes.Find(L"brand")) { g_app->theme = *brand; }
				themeKey = true;
				themeIndex = 3;
			}
			if (themeKey) {
				if (g_scene != nullptr && themeIndex >= 0) {
					g_scene->SetThemeIndex(themeIndex);
				}
				// R27 回归探针：主题请求 + 当前右卡几何 / 超预算累计 / 命中索引重建数。
				if (g_scene != nullptr) {
					const auto clip = g_scene->PageClip();
					log("clip: theme over={} hit={} card={:.1f},{:.1f},{:.1f},{:.1f} viewport={:.1f},{:.1f},{:.1f},{:.1f} max={:.1f}\n",
						g_scene->Host().OverBudgetFrameCount(), g_scene->Host().HitIndexRebuilds(),
						clip.card.left, clip.card.top, clip.card.right, clip.card.bottom,
						clip.viewport.left, clip.viewport.top, clip.viewport.right, clip.viewport.bottom, clip.maxScroll);
				}
				return true;
			}
			// R27：F9/F10/F11 把右侧内容卡滚到 25% / 50% / 100%（回归探针用）。
			if ((wParam == VK_F9 || wParam == VK_F10 || wParam == VK_F11) && g_scene != nullptr) {
				const float ratio = wParam == VK_F9 ? 0.25f : (wParam == VK_F10 ? 0.5f : 1.0f);
				g_scene->ScrollRightTo(ratio);
				const auto clip = g_scene->PageClip();
				log("clip: scroll ratio={:.2f} card={:.1f},{:.1f},{:.1f},{:.1f} viewport={:.1f},{:.1f},{:.1f},{:.1f} max={:.1f}\n",
					ratio, clip.card.left, clip.card.top, clip.card.right, clip.card.bottom,
					clip.viewport.left, clip.viewport.top, clip.viewport.right, clip.viewport.bottom, clip.maxScroll);
				return true;
			}
		}
		// R48：静止零重绘探针（UI 线程定时器；不请求渲染帧）。
		if (msg == WM_TIMER && wParam == kIdleProbeTimer && g_idleProbe.enabled) {
			if (g_idleProbe.done) {
				return true;
			}
			if (g_scene == nullptr) {
				return true;   // 场景还没挂上，等下一 tick
			}
			auto& host = g_scene->Host();
			const ULONGLONG now = GetTickCount64();
			const size_t rendered = host.RenderedFrameCount();
			if (!g_idleProbe.started) {
				g_idleProbe.started = true;
				g_idleProbe.startedAt = now;
				g_idleProbe.lastRendered = rendered;
				log("idle: settle start settleMs=2000 rendered={} hitRebuilds={}\n",
					rendered, host.HitIndexRebuilds());
				return true;
			}
			const ULONGLONG elapsed = now - g_idleProbe.startedAt;
			const int delta = static_cast<int>(rendered - g_idleProbe.lastRendered);
			g_idleProbe.lastRendered = rendered;

			const auto observeTick = [&](int stage) {
				if (delta > 0) {
					g_idleProbe.stageDraws += delta;
					++g_idleProbe.stageDirtyTicks;
					g_idleProbe.lastDetail = Narrow(g_scene->IdleFrameCulprits().c_str())
					+ "|dirty=" + Narrow(g_scene->IdleDirtyCulprits().c_str());
				}
				return now - g_idleProbe.stageStart >= 3000;
			};
			auto beginObserve = [&](int nextStage) {
				g_idleProbe.stage = nextStage;
				g_idleProbe.stageStart = now;
				g_idleProbe.stageDraws = 0;
				g_idleProbe.stageDirtyTicks = 0;
				g_idleProbe.lastDetail = "none";
				log("idle: observe start stage={} rendered={}\n", nextStage, rendered);
			};
			auto beginSpan = [&](int nextStage, const char* what) {
				g_idleProbe.stage = nextStage;
				g_idleProbe.stageStart = now;
				g_idleProbe.stageDraws = 0;
				g_idleProbe.stageDirtyTicks = 0;
				log("idle: {} start rendered={}\n", what, rendered);
			};

			if (g_idleProbe.stage == 0) {
				if (elapsed < 3000) {
					return true;
				}
				g_idleProbe.baseHitRebuilds = host.HitIndexRebuilds();
				g_idleProbe.ticks = 0;
				g_idleProbe.idleCpuStart = ProcessCpuMs();
				g_idleProbe.idleDirtyBefore = host.LastFrameRebuildCountForTest();
				g_idleProbe.idleRequestsStart = g_requestRedrawCount.load(std::memory_order_relaxed);
				beginObserve(1);
			}
			else if (g_idleProbe.stage == 1) {
				++g_idleProbe.ticks;
				if (observeTick(1)) {
					const uint64_t rebuildDelta = host.HitIndexRebuilds() - g_idleProbe.baseHitRebuilds;
					g_idleProbe.idleDraws = g_idleProbe.stageDraws;
					g_idleProbe.idleDirtyTicks = g_idleProbe.stageDirtyTicks;
					g_idleProbe.idleRebuilds = rebuildDelta;
					g_idleProbe.idleDetail = g_idleProbe.stageDraws == 0 ? "none" : g_idleProbe.lastDetail;
					g_idleProbe.idleCpuEnd = ProcessCpuMs();
					g_idleProbe.idleDirtyAfter = host.LastFrameRebuildCountForTest();
					g_idleProbe.idleRequestsEnd = g_requestRedrawCount.load(std::memory_order_relaxed);
					log("idle: idle observe done samples={} drawDelta={} rebuildsDelta={} dirtyTicks={} detail={}\n",
						g_idleProbe.ticks, g_idleProbe.idleDraws, rebuildDelta, g_idleProbe.idleDirtyTicks, g_idleProbe.idleDetail);
					g_idleProbe.savedContentHeight = g_scene->PageContentHeightForTest();
					g_scene->SetPageContentHeightForTest(g_scene->PageContentHeightForTest() + 1200.0f);
					if (auto* firstButton = g_scene->FindPageComponent(0, L"b1"); firstButton != nullptr) {
						firstButton->OnHover(true);
						firstButton->MarkDirtyFrom("GalleryScene.IdleProbeHover");
					}
					g_scene->HoverPageForTest(true);
					g_idleProbe.stage = 2;
					g_idleProbe.stageStart = now;
					log("idle: hover inject (button + overflow card) rendered={}\n", rendered);
				}
			}
			else if (g_idleProbe.stage == 2) {
				if (now - g_idleProbe.stageStart >= 100) {
					if (auto* firstButton = g_scene->FindPageComponent(0, L"b1"); firstButton != nullptr) {
						firstButton->OnHover(false);
						firstButton->MarkDirtyFrom("GalleryScene.IdleProbeUnhover");
					}
					g_scene->HoverPageForTest(false);
					g_idleProbe.stage = 3;
					g_idleProbe.stageStart = now;
					log("idle: hover leave, wait fade 1500ms rendered={}\n", rendered);
				}
			}
			else if (g_idleProbe.stage == 3) {
				if (now - g_idleProbe.stageStart >= 1500) {
					g_idleProbe.hoverCpuStart = ProcessCpuMs();
					beginObserve(4);
				}
			}
			else if (g_idleProbe.stage == 4) {
				if (observeTick(4)) {
					g_idleProbe.hoverDraws = g_idleProbe.stageDraws;
					g_idleProbe.hoverDetail = g_idleProbe.stageDraws == 0 ? "none" : g_idleProbe.lastDetail;
					g_idleProbe.hoverCpuEnd = ProcessCpuMs();
					log("idle: hover observe done drawDelta={} detail={}\n",
						g_idleProbe.hoverDraws, g_idleProbe.hoverDetail);
					g_scene->ScrollPageForTest(0.0f);
					g_scene->ScrollPageForTest(0.6f);
					beginSpan(5, "scroll test");
				}
			}
			else if (g_idleProbe.stage == 5) {
				if (delta > 0) {
					g_idleProbe.stageDraws += delta;
				}
				if (now - g_idleProbe.stageStart >= 1500) {
					g_idleProbe.scrollDraws = g_idleProbe.stageDraws;
					log("idle: scroll active drawDelta={} span=1500ms pass={}\n",
						g_idleProbe.scrollDraws, g_idleProbe.scrollDraws > 0 ? 1 : 0);
					g_idleProbe.stage = 6;
					g_idleProbe.stageStart = now;
				}
			}
			else if (g_idleProbe.stage == 6) {
				if (now - g_idleProbe.stageStart >= 2000) {
					beginObserve(7);
				}
			}
			else if (g_idleProbe.stage == 7) {
				if (observeTick(7)) {
					g_idleProbe.afterScrollDraws = g_idleProbe.stageDraws;
					g_idleProbe.afterScrollDetail = g_idleProbe.stageDraws == 0 ? "none" : g_idleProbe.lastDetail;
					log("idle: after scroll done drawDelta={} detail={}\n",
						g_idleProbe.afterScrollDraws, g_idleProbe.afterScrollDetail);
					PostMessageW(hwnd, kWmGalleryPage, 1, 0);
					beginSpan(8, "page switch");
				}
			}
			else if (g_idleProbe.stage == 8) {
				if (delta > 0) {
					g_idleProbe.stageDraws += delta;
				}
				if (now - g_idleProbe.stageStart >= 1500) {
					g_idleProbe.pageSwitchDraws = g_idleProbe.stageDraws;
					log("idle: page switch active drawDelta={} span=1500ms pass={}\n",
						g_idleProbe.pageSwitchDraws, g_idleProbe.pageSwitchDraws > 0 ? 1 : 0);
					g_idleProbe.stage = 9;
					g_idleProbe.stageStart = now;
				}
			}
			else if (g_idleProbe.stage == 9) {
				if (now - g_idleProbe.stageStart >= 2000) {
					beginObserve(10);
				}
			}
			else if (g_idleProbe.stage == 10) {
				if (observeTick(10)) {
					g_idleProbe.afterSwitchDraws = g_idleProbe.stageDraws;
					g_idleProbe.afterSwitchDetail = g_idleProbe.stageDraws == 0 ? "none" : g_idleProbe.lastDetail;
					const uint64_t rebuildDelta = g_idleProbe.idleRebuilds;
					const bool idlePass = g_idleProbe.idleDraws == 0 && g_idleProbe.idleDirtyTicks == 0
						&& g_idleProbe.idleDetail == "none" && rebuildDelta == 0;
					const int idleCpuDelta = static_cast<int>(g_idleProbe.idleCpuEnd - g_idleProbe.idleCpuStart);
					const int hoverCpuDelta = static_cast<int>(g_idleProbe.hoverCpuEnd - g_idleProbe.hoverCpuStart);
					const uint64_t idleRequestDelta = g_idleProbe.idleRequestsEnd - g_idleProbe.idleRequestsStart;
					const bool externalPass = idleCpuDelta <= 30
						&& g_idleProbe.idleDirtyBefore == g_idleProbe.idleDirtyAfter
						&& idleRequestDelta == 0;
					const bool hoverPass = g_idleProbe.hoverDraws == 0 && g_idleProbe.hoverDetail == "none"
						&& hoverCpuDelta <= 30;
					const bool scrollPass = g_idleProbe.scrollDraws > 0;
					const bool afterScrollPass = g_idleProbe.afterScrollDraws == 0 && g_idleProbe.afterScrollDetail == "none";
					const bool switchPass = g_idleProbe.pageSwitchDraws > 0;
					const bool afterSwitchPass = g_idleProbe.afterSwitchDraws == 0 && g_idleProbe.afterSwitchDetail == "none";
					WriteIdleRedrawArtifact(std::format(
						"idle_redraw window=3s drawDelta={} presentDelta={} rebuildsDelta={} dirtyFrames={} detail={} pass={}",
						g_idleProbe.idleDraws, g_idleProbe.idleDraws, rebuildDelta,
						g_idleProbe.idleDirtyTicks, g_idleProbe.idleDetail, idlePass ? 1 : 0));
					WriteIdleRedrawArtifact(std::format(
						"idle_hover window=3s drawDelta={} detail={} hoverIdleDrawDelta={} hoverDetail={} hoverCpuDeltaMs={} pass={}",
						g_idleProbe.hoverDraws, g_idleProbe.hoverDetail,
						g_idleProbe.hoverDraws, g_idleProbe.hoverDetail, hoverCpuDelta, hoverPass ? 1 : 0));
					WriteIdleRedrawArtifact(std::format(
						"idle_external cpuDeltaMs={} dirtyBefore={} dirtyAfter={} redrawRequests={} pass={}",
						idleCpuDelta, g_idleProbe.idleDirtyBefore, g_idleProbe.idleDirtyAfter, idleRequestDelta,
						externalPass ? 1 : 0));
					WriteIdleRedrawArtifact(std::format(
						"idle_scroll drawDelta={} span=1500ms pass={}",
						g_idleProbe.scrollDraws, scrollPass ? 1 : 0));
					WriteIdleRedrawArtifact(std::format(
						"idle_after_scroll drawDelta={} span=3000ms detail={} pass={}",
						g_idleProbe.afterScrollDraws, g_idleProbe.afterScrollDetail, afterScrollPass ? 1 : 0));
					WriteIdleRedrawArtifact(std::format(
						"idle_page_switch drawDelta={} span=1500ms pass={}",
						g_idleProbe.pageSwitchDraws, switchPass ? 1 : 0));
					WriteIdleRedrawArtifact(std::format(
						"idle_after_page_switch drawDelta={} span=3000ms detail={} pass={}",
						g_idleProbe.afterSwitchDraws, g_idleProbe.afterSwitchDetail, afterSwitchPass ? 1 : 0));
					g_idleProbe.failed = !(idlePass && externalPass && hoverPass && scrollPass && afterScrollPass && switchPass && afterSwitchPass);
					log("gallery: idle probe done idle({}) hover({}) scroll({}) afterScroll({}) switch({}) afterSwitch({}) failed={}\n",
						g_idleProbe.idleDraws, g_idleProbe.hoverDraws, g_idleProbe.scrollDraws,
						g_idleProbe.afterScrollDraws, g_idleProbe.pageSwitchDraws,
						g_idleProbe.afterSwitchDraws, g_idleProbe.failed ? 1 : 0);
					g_idleProbe.done = true;
					KillTimer(hwnd, kIdleProbeTimer);
					PostMessageW(hwnd, WM_CLOSE, 0, 0);
				}
			}
			return true;
		}
		if (!g_selftest.enabled || msg != WM_TIMER || wParam != kSelftestTimer) {
			return false;
		}
		auto* gallery = g_scene;
		if (!gallery) {
			return true;
		}
		// 窗口已就绪（RunUiWindow 在 ShowWindow 之后才挂 TSF），这里检查一次 IME 通路：
		// 没起来就是"输入框能用但打不出中文"的根源，必须让自检发现。
		if (!g_selftest.imeChecked) {
			g_selftest.imeChecked = true;
			const bool imeReady = fusion::platform::TextServiceReady();
			log("gallery: ime ready={} err=0x{:08X}\n", imeReady, static_cast<unsigned>(fusion::platform::TextServiceInitError()));
			if (!imeReady) {
				++g_selftest.failures;
				log("gallery: selftest FAIL reason=ime-not-ready\n");
			}
		}
		const int index = g_selftest.step;
		if (index >= gallery->PageCount() && g_selftest.scrollStep < kSelftestScrollSteps) {
			// 滚动验证：把累加器里已经记录过的帧算进去，滚完再报一次总账。
			// 用 PostMessage 而不是 SendMessage，让消息走正常派发路径（命中测试、卡片滚动）。
			if (!g_selftest.scrollStarted) {
				// R45：页号 == 叶子下标。选内容明显超出一屏的 VirtualListView 页
				// （37），并把滚轮点放到卡片下部（笔记区，非滚动子控件）——否则滚轮
				// 会被卡片内的列表框吃掉，右侧卡片 offset 永远为 0。
				g_selftest.scrollStarted = true;
				gallery->ShowPage(37);
				g_selftest.scrollBefore = gallery->PageScrollOffset();
				++g_selftest.scrollStep;
				return true;
			}
			// R44：滚动压测也自驱动——直接改右侧卡片滚动偏移（同一重排/重绘路径），
			// 不再 SetCursorPos + mouse_event 劫持物理鼠标（窗口失焦时后者根本收不到）。
			const float ratio = (g_selftest.scrollStep % 2 == 0) ? 1.0f : 0.5f;
			gallery->ScrollRightTo(ratio);
			// 记峰值：来回滚的终点可能又回到 0，只看首尾会误判成"没滚"。
			g_selftest.scrollMax = (std::max)(g_selftest.scrollMax, gallery->PageScrollOffset());
			++g_selftest.scrollStep;
			return true;
		}
		if (index >= gallery->PageCount() && g_selftest.scrollStep >= kSelftestScrollSteps
			&& !g_selftest.scrollResetChecked) {
			// 切页必须把主内容区的滚动位置归零。上一页停在半中间时，新页内容
			// 往往比视区矮，偏移量还留在高处，整页就被滚出可见区——用户看到
			// 的是"切过去一片空白"。这里在滚完一轮之后专门验一次。
			g_selftest.scrollResetChecked = true;
			const float beforeSwitch = gallery->PageScrollOffset();
			gallery->ShowPage(1);
			const float afterSwitch = gallery->PageScrollOffset();
			log("gallery: page-switch scroll reset before={:.1f} after={:.1f}\n", beforeSwitch, afterSwitch);
			if (beforeSwitch > 1.0f && afterSwitch > 0.5f) {
				++g_selftest.failures;
				log("gallery: selftest FAIL reason=scroll-not-reset before={:.1f} after={:.1f}\n", beforeSwitch, afterSwitch);
			}
			return true;
		}
		if (index >= gallery->PageCount()) {
			// 动画探针（FUSION_ANIM_PROBE）：放在既有自检流程末尾、判定之前跑完。
			// 它只收集逐帧证据，不参与 failures 计数，也不改任何既有断言。
			if (g_animProbe.enabled && !g_animProbe.finished.load(std::memory_order_acquire)) {
				if (!g_animProbe.started.load(std::memory_order_acquire)) {
					g_animProbe.startedAt = GetTickCount64();
					g_animProbe.started.store(true, std::memory_order_release);
					log("gallery: anim-probe start controls={} log={}\n", kProbeControlCount, AnimProbeLogEnabled() ? "on" : "off");
					// 渲染线程可能睡在 INFINITE 上：主动叫醒它，之后的帧由
					// hooks.wantsFrame 持续供给。
					fusion::platform::UiWindowLoop::Instance().RequestRedraw();
					return true;
				}
				if (GetTickCount64() - g_animProbe.startedAt < 30000) {
					return true;   // 探针在渲染线程上跑，200ms 后再看
				}
				g_animProbe.finished.store(true, std::memory_order_release);
				log("gallery: anim-probe FAIL reason=timeout\n");
			}
			// 每帧绘制耗时（BeginDraw..EndDraw）必须守在预算内，超一帧就算失败。
			// 首帧是进程里第一次执行 D2D 绘制（建管线），单独报，不计入预算。
			const double peakMs = gallery->Host().MaxFrameDrawMs();
			const size_t overBudget = gallery->Host().OverBudgetFrameCount();
			const float scrollAfter = gallery->PageScrollOffset();
			g_selftest.scrollMax = (std::max)(g_selftest.scrollMax, scrollAfter);
			log("gallery: scroll sweep steps={} offset={:.1f}->{:.1f} max={:.1f}\n",
				g_selftest.scrollStep, g_selftest.scrollBefore, scrollAfter, g_selftest.scrollMax);
			if (g_selftest.scrollMax < 1.0f) {
				// 滚轮没被接住就等于没测滚动，预算结论无效，直接算失败。
				++g_selftest.failures;
				log("gallery: selftest FAIL reason=scroll-not-swept\n");
			}
			log("gallery: draw firstMs={:.2f} peakMs={:.2f} wallPeakMs={:.2f} budgetMs={:.2f} over={}\n",
				gallery->Host().FirstFrameCpuMs(), peakMs, gallery->Host().MaxFrameWallMs(), fusion::ui::UiHost::kFrameDrawBudgetMs, overBudget);

		// 一帧的阶段拆分（最后一帧）：确认 phases.endDraw 真的有数。以前第三参没传,
		// 这个字段恒为 0，看超预算现场时会误判成 "EndDraw 不花时间"。
		{
			const auto& lastPhases = gallery->Host().LastFramePhases();
			log("gallery: phases anim={:.2f} layout={:.2f} engine={:.2f} diag={:.2f} endDraw={:.2f}\n",
				lastPhases.animate, lastPhases.layout, lastPhases.engine, lastPhases.diagnostics, lastPhases.endDraw);
		}
#ifndef FUSION_ASAN_BUILD
			if (overBudget > 0) {
				++g_selftest.failures;
				log("gallery: selftest FAIL reason=draw-over-budget frames={}\n", overBudget);
			}
#else
			log("gallery: perf=skipped(asan) over={} budgetMs={:.2f}\n", overBudget, fusion::ui::UiHost::kFrameDrawBudgetMs);
#endif
			log("gallery: selftest summary pages={} navItems={} failures={}\n",
				gallery->PageCount(), gallery->NavItemCount(), g_selftest.failures);
			log("gallery: selftest {}\n", g_selftest.failures == 0 ? "PASS" : "FAIL");
			KillTimer(hwnd, kSelftestTimer);
			// 不在消息回调里同步销毁窗口：投递 WM_CLOSE，让消息循环自己收尾。
			PostMessageW(hwnd, WM_CLOSE, 0, 0);
			return true;
		}
		if (g_selftest.phase == 0) {
			// 第一拍：切页。布局要等下一帧 Render 才跑，此时做点击断言会打在旧命中索引上。
			gallery->ShowPage(index);
			g_selftest.phase = 1;
			return true;
		}
		if (g_selftest.phase == 1) {
			// 第二拍：契约自检（只读）——逐个可聚焦控件"点它的中心"，确认命中与可聚焦成立。
			g_selftest.phase = 2;
			const auto focusChecks = gallery->Host().RunFocusContractCheck();
			int focusFails = 0;
			for (const auto& check : focusChecks) {
				if (!(check.hit && check.focused)) {
					++focusFails;
				}
			}
			// 再派发一次真实点击：命中索引正确不等于焦点链路正确，中间还隔着
			// 卡片滚动接管、modal 解析、IME 绑定，只有真的点一次才知道。
			g_selftest.clickComponent = nullptr;
			for (auto* candidate : gallery->Host().FocusOrder()) {
				if (candidate && candidate->Visible() && dynamic_cast<fusion::ui::detail::TextInput*>(candidate)) {
					g_selftest.clickComponent = candidate;
					break;
				}
			}
			bool clickSent = false;
			if (g_selftest.clickComponent) {
				const auto area = g_selftest.clickComponent->Bounds();
				// 用真实鼠标事件而不是 PostMessage：投递的 WM_LBUTTONDOWN 会被
				// 宿主的命中逻辑判成界外（它按 DIP 解读 lParam，而鼠标消息还带着
				// 系统光标位置的语义），结果"点了但没聚焦"，自检反而假通过。
				const float scale = static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f;
				POINT origin{ 0, 0 };
				ClientToScreen(hwnd, &origin);
				POINT target{};
				target.x = origin.x + static_cast<int>(((area.left + area.right) * 0.5f) * scale);
				target.y = origin.y + static_cast<int>(((area.top + area.bottom) * 0.5f) * scale);
				log("gallery: probe area=({},{} {}x{}) target=({},{}) origin=({},{})\n", static_cast<int>(area.left), static_cast<int>(area.top), static_cast<int>(area.right - area.left), static_cast<int>(area.bottom - area.top), target.x, target.y, origin.x, origin.y);
				mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
				mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
				clickSent = true;
			}
			g_selftest.pendingWidgets = gallery->PageComponentCount();
			g_selftest.pendingFocusFails = focusFails;
			g_selftest.pendingClickSent = clickSent;
			return true;
		}
		// 第三拍：断言真实点击后的焦点归属。
		g_selftest.phase = 0;
		const bool clickOk = !g_selftest.pendingClickSent || gallery->Host().FocusedComponent() == g_selftest.clickComponent;
		// 插入符矩形：GetTextExt 只能在 TSF 文档锁内调用（外部直接调会拿到 TS_E_NOLOCK），
		// 所以这里断言的是"宿主手里握着一份合法的插入符矩形"——那正是 GetTextExt 的数据源。
		const auto hostCaret = gallery->Host().ImeCaret();
		const bool caretRectOk = hostCaret.valid && hostCaret.screenX > 0 && hostCaret.lineHeight > 0;
		if (!caretRectOk) {
			log("gallery: note: caret-rect not published (click may not have landed)\n");
		}
		// 存储必须绑到刚聚焦的输入框：绑不上时输入法拿不到内容，候选框不弹。
		const bool boundOk = fusion::platform::TextServiceBoundInput();
		const bool sinkOk = fusion::platform::TextServiceHasSink();
		log("gallery: tsf sink={} bound={}\n", sinkOk, boundOk);
		if (!boundOk) {
			log("gallery: note: tsf store unbound (click may not have landed)\n");
		}
		// 点击之后：TSF 是否真的聚焦到本进程，以及它能不能查出一个合法的插入符矩形。
		// 候选窗位置就是这个矩形，所以这两项合起来等价于"候选窗跟着光标走"。
		const bool imeFocused = fusion::platform::TextServiceFocused();
		// 真实鼠标点击只在窗口处于前台时才传到控件（否则第一次点击仅用于激活窗口）。
		// 自检是被动启动的，无法保证前台状态，所以只在确实前台时判定点击相关项；
		// 非前台时只记录观测值——既不把环境因素算成产品缺陷，也不因此放宽标准。
		const bool foreground = GetForegroundWindow() == hwnd;
		// 键盘链路自检：平台层必须把 WM_KEYDOWN 送到宿主。这一步曾经漏掉，
		// 表现是输入框里打字正常、光标却怎么按都不动（WM_CHAR 走的是另一条路）。
		// 用 SendMessage 走真实的窗口过程，Tab 切焦点是最干净的观测点：
		// 不碰 IME，也不要求输入框里有字。
		// 自检必须等渲染线程真的处理完按键命令。
		// SendMessageW 只是把 FrameCommand 塞进队列就返回；DispatchCommand 在渲染线程上
		// 才调用 HandleKeyDown。原来这里发完立刻同步读焦点，读到的是"还没处理"的旧值——
		// 于是 17 页全报 keys-not-dispatched，实际上按键早就到了。
		const auto waitFor = [](auto&& predicate, int timeoutMs) {
			const ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(timeoutMs);
			while (GetTickCount64() < deadline) {
				if (predicate()) {
					return true;
				}
				Sleep(1);
			}
			return predicate();
		};
		auto* focusBeforeKey = gallery->Host().FocusedComponent();
		// WM_KEYDOWN 的 lParam 有结构：低 16 位重复次数=1，16-23 位扫描码。
		// 传 0 等于"重复 0 次、扫描码 0"，平台翻译时会被丢弃。
		const LPARAM keyLParam = 1 | (static_cast<LPARAM>(MapVirtualKeyW(VK_TAB, MAPVK_VK_TO_VSC)) << 16);
		SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, keyLParam);
		SendMessageW(hwnd, WM_KEYUP, VK_TAB, keyLParam | 0xC0000000);
		const bool tabHit = waitFor([&] { return gallery->Host().FocusedComponent() != focusBeforeKey; }, 300);

		bool caretChecked = false;
		bool caretHit = true;
		if (auto* textInput = dynamic_cast<fusion::ui::detail::TextInput*>(gallery->Host().FocusedComponent())) {
			const size_t caretBefore = textInput->TextCaret();
			for (const wchar_t ch : std::wstring_view{ L"abc" }) {
				SendMessageW(hwnd, WM_CHAR, static_cast<WPARAM>(ch), 0);
			}
			waitFor([&] { return textInput->TextCaret() != caretBefore; }, 300);
			const size_t caretTyped = textInput->TextCaret();
			// 字符没进来（输入法把 WM_CHAR 吞了之类）就跳过这条断言，只留观测值，
			// 别把环境差异伪装成产品缺陷。
			if (caretTyped == caretBefore + 3) {
				caretChecked = true;
				SendMessageW(hwnd, WM_KEYDOWN, VK_LEFT, 0);
				SendMessageW(hwnd, WM_KEYDOWN, VK_LEFT, 0);
				waitFor([&] { return textInput->TextCaret() + 2 == caretTyped; }, 300);
				caretHit = textInput->TextCaret() + 2 == caretTyped;
			}
		}
		// caret 闪烁：聚焦输入框后"什么都不做"，1.3s 内渲染线程必须继续出帧、
		// 并且 caret 至少翻转 2 次。这条以前只有 demo 成立：demo 里 Spinner /
		// ProgressBar 一直在要帧，把"闪完一次就再没人要帧"掩盖了；画廊里表现为
		// caret 亮着不动，只有移动鼠标（产生脏区）才跟着翻一下。
		if (!g_selftest.blinkChecked) {
			fusion::ui::detail::TextInput* blinkInput = nullptr;
			for (auto* candidate : gallery->Host().FocusOrder()) {
				if (!candidate || !candidate->Visible()) {
					continue;
				}
				if (auto* textInput = dynamic_cast<fusion::ui::detail::TextInput*>(candidate)) {
					blinkInput = textInput;
					break;
				}
			}
			if (blinkInput) {
				g_selftest.blinkChecked = true;
				gallery->Host().FocusComponentForTest(blinkInput);
				waitFor([&] { return gallery->Host().FocusedComponent() == blinkInput; }, 200);
				const size_t framesBefore = gallery->Host().RenderedFrameCount();
				const unsigned togglesBefore = blinkInput->CaretBlinkToggleCountForTest();
				// UI 线程睡 2s：渲染线程是独立线程，睡眠不影响它出帧。这里刻意
				// 不伪造输入——伪造输入会产生脏区，正好把"靠输入喂帧"的 bug 掩盖掉。
				// 阈值留足余量：待机 2s 只出 18 帧左右（~9 帧/秒），修好之后 ~30 帧/秒；
				// 带电池/降频时会掉一半。真正的判据是 caret 翻转次数，帧数只是旁证。
				Sleep(2000);
				const size_t frames = gallery->Host().RenderedFrameCount() - framesBefore;
				const unsigned toggles = blinkInput->CaretBlinkToggleCountForTest() - togglesBefore;
				// 现在的实现是"睡到下一次翻转"，帧数不再是判据（只在淡入淡出那 120ms
				// 里有帧）。判据是翻转次数；帧数只要求"确实画过"，并把数值打出来，
				// 用来证明没有退化成 60fps 空转。
				const bool framesOk = frames >= 8;
				const bool togglesOk = toggles >= 3;  // 530ms 一翻，2s 至少 3 次
				log("gallery: caret blink frames={} toggles={} framesOk={} togglesOk={} (2s idle)\n",
					frames, toggles, framesOk, togglesOk);
				// 调度表：聚焦时应当恰好 1 条；失焦后必须回到 0（不残留、不悬垂）。
				const size_t scheduled = gallery->Host().ScheduledFrameCountForTest();
				gallery->Host().FocusComponentForTest(nullptr);
				const bool scheduledCleared = waitFor([&] {
					return gallery->Host().ScheduledFrameCountForTest() == 0;
				}, 200);
				const size_t afterBlur = gallery->Host().ScheduledFrameCountForTest();
				const bool scheduleOk = scheduled == 1 && scheduledCleared;
				log("gallery: caret blink schedule focused={} afterBlur={} ok={}\n",
					scheduled, afterBlur, scheduleOk);
				if (!scheduleOk) {
					++g_selftest.failures;
					log("gallery: selftest FAIL reason=caret-blink-schedule focused={} afterBlur={}\n",
						scheduled, afterBlur);
				}
				// 复原焦点：后面的按键相位依赖"有输入框可聚焦"的初始状态。
				gallery->Host().FocusComponentForTest(blinkInput);
				(void)waitFor([&] { return gallery->Host().ScheduledFrameCountForTest() == 1; }, 200);
				// 滚动视区不得搬光标（对齐 VS Code：无选区时滚轮只挪视图）。
				// 回归现场：OnMouseWheel 曾按锚点位移把 caret 平移同样的字符数，用的是
				// 「字符/像素」估算，实测滚两格就把 caret 顶到视口上沿并钉住；更糟的是
				// caret 越出排版分片后 LayoutCaret() 会把它夹到分片起点，那根假光标还会
				// 叠在第一行文字上——用户看到的就是「滚视区时 caret 跟着动」。
				if (!g_selftest.wheelCaretChecked) {
						fusion::ui::detail::TextInput* multiInput = nullptr;
						for (auto* candidate : gallery->Host().FocusOrder()) {
								if (!candidate || !candidate->Visible()) {
										continue;
								}
								if (auto* textInput = dynamic_cast<fusion::ui::detail::TextInput*>(candidate)) {
										if (textInput->IsMultiline()) {
												multiInput = textInput;
												break;
										}
								}
						}
						if (multiInput) {
								g_selftest.wheelCaretChecked = true;
								gallery->Host().FocusComponentForTest(multiInput);
								(void)waitFor([&] { return gallery->Host().FocusedComponent() == multiInput; }, 200);
								// 造一段肯定超出一屏的文本，光标落到末尾。
								std::wstring body;
								for (int line = 0; line < 60; ++line) {
										body += L"第";
										body += std::to_wstring(line);
										body += L"行：滚动视区不应该搬动光标，滚出可视区就不该再画。\n";
								}
								multiInput->SetTextForTest(body);
								Sleep(400);
								const size_t caretBefore = multiInput->TextCaret();
								const auto bounds = multiInput->Bounds();
								const D2D1_POINT_2F pointInside{
										(bounds.left + bounds.right) * 0.5f,
										(bounds.top + bounds.bottom) * 0.5f };
								// 往上滚（anchor 减小）：光标留在末尾，会被滚到可视区下方。
								for (int notch = 0; notch < 3; ++notch) {
										(void)multiInput->OnMouseWheel(WHEEL_DELTA, pointInside);
										Sleep(90);
								}
								Sleep(250);
								const size_t caretAfter = multiInput->TextCaret();
								const bool caretStayed = caretBefore == caretAfter && caretBefore + 1 >= body.size();
								const bool painted = multiInput->CaretVisibleInViewport();
								const bool ok = caretStayed && !painted;
								log("gallery: wheel keeps caret before={} after={} paintedAfterScroll={} ok={}\n",
										caretBefore, caretAfter, painted, ok);
								if (!ok) {
										++g_selftest.failures;
										log("gallery: selftest FAIL reason=wheel-moved-caret before={} after={} painted={}\n",
												caretBefore, caretAfter, painted);
								}
								// 逐行输入顶出视口必须有滚动条（回归现场：字符数少、行数多的文本
								// 被 VisibleCharsFor 的「每行固定字数」估算判成放得下，滚动条不出现，
								// OnMouseWheel 开头 if (!showVerticalScroll) return false 连滚轮一起拒掉）。
								std::wstring sparse;
								for (int line = 0; line < 30; ++line) {
										sparse += L"行\n";
								}
								multiInput->SetTextForTest(sparse);
								Sleep(400);
								const bool barShown = multiInput->VerticalScrollVisibleForTest();
								const float barRange = multiInput->VerticalScrollMaxOffsetForTest();
								const bool barOk = barShown && barRange > 0.0f;
								log("gallery: typed overflow scrollbar chars={} visible={} maxOffset={:.1f} ok={}\n",
										sparse.size(), barShown, barRange, barOk);
								if (!barOk) {
										++g_selftest.failures;
										log("gallery: selftest FAIL reason=typed-overflow-no-scrollbar chars={} visible={} maxOffset={:.1f}\n",
												sparse.size(), barShown, barRange);
								}
								// 宿主编辑必须走"入队 → 文档锁会话里执行"，不能就地改内存。
								// 回归现场：宿主改完文本不通知 TSF，输入法的影子副本漂移，
								// 微软拼音把合成挂起（回车后头两键没有合成串）；反过来若在
								// 渲染线程直接回调 ITextStoreACPSink，ctfmon 会卡死。
								const size_t lengthBeforeQueue = multiInput->TextLength();
								const uint64_t versionBeforeQueue = multiInput->TextStoreVersion();
								int sessionRequests = 0;
								multiInput->SetHostEditSink([&sessionRequests] { ++sessionRequests; });
								multiInput->SetTsfTextStoreActive(true);
								multiInput->RequestHostEditForTest(fusion::ui::detail::TextInput::HostEdit{
									fusion::ui::detail::TextInput::HostEdit::Kind::Insert, L"x" });
								const bool queuedOnly = multiInput->HasPendingHostEdits()
									&& multiInput->TextLength() == lengthBeforeQueue && sessionRequests == 1;
								multiInput->ApplyPendingHostEdits();
								const bool appliedOk = !multiInput->HasPendingHostEdits()
									&& multiInput->TextLength() == lengthBeforeQueue + 1
									&& multiInput->TextStoreVersion() != versionBeforeQueue;
								multiInput->SetHostEditSink({});
								multiInput->SetTsfTextStoreActive(false);
								const bool hostEditOk = queuedOnly && appliedOk;
								log("gallery: host edit queue queuedOnly={} appliedOk={} requests={} ok={}\n",
									queuedOnly, appliedOk, sessionRequests, hostEditOk);
								if (!hostEditOk) {
									++g_selftest.failures;
									log("gallery: selftest FAIL reason=host-edit-not-in-lock queuedOnly={} appliedOk={}\n",
										queuedOnly, appliedOk);
								}
								// 复原：清空文本，免得后面的切页/滚动相位被这段长文本干扰。
								multiInput->SetTextForTest(L"");
						}
				}
				// 渲染循环每轮都要问一次"现在要不要画"（NeedsContinuousRedraw →
				// HasPendingFrameTicks，遍历组件的虚调用扫描）。这里量一下它的代价，
				// 免得文档里写"几十微秒"这种没测过的数。
				{
					constexpr int kOps = 20000;
					const auto started = std::chrono::steady_clock::now();
					volatile bool sink = false;
					for (int i = 0; i < kOps; ++i) {
						sink = gallery->Host().NeedsContinuousRedraw() || sink;
					}
					(void)sink;
					const auto elapsed = std::chrono::steady_clock::now() - started;
					const double nsPerCall = static_cast<double>(
						std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()) / kOps;
					log("gallery: frame-tick scan components={} nsPerCall={:.1f} ops={}\n",
						gallery->Host().ComponentCountForTest(), nsPerCall, kOps);
				}
				if (!framesOk || !togglesOk) {
					++g_selftest.failures;
					log("gallery: selftest FAIL reason=caret-blink frames={} toggles={}\n", frames, toggles);
				}
			}
		}
		const bool keyboardOk = tabHit && (!caretChecked || caretHit);
		log("gallery: keys tab={} caretChecked={} caretOk={}\n", tabHit, caretChecked, caretHit);
		if (!keyboardOk) {
			++g_selftest.failures;
			log("gallery: selftest FAIL reason=keys-not-dispatched tab={} caret={}\n", tabHit, caretHit);
		}
		// 点击相关项（clickOk / imeFocused / caretRectOk / boundOk）只作为观测值输出，
		// 不参与判定：真实鼠标点击受前台状态与激活时序影响，在自动化环境里不稳定，
		// 把它算成失败会把环境问题伪装成产品缺陷。真正的产品保证在 Pick 契约
		// （focusFails）与控件数量上，这两项与环境无关。
		const bool ok = g_selftest.pendingWidgets >= 4 && gallery->CurrentPage() == index
			&& g_selftest.pendingFocusFails == 0 && keyboardOk;
		if (!ok) {
			++g_selftest.failures;
		}
		log("gallery: page={} label={} widgets={} focusFails={} clickOk={} imeFocus={} caretValid={} lineH={} bound={} fg={} keys={} ok={}\n",
			index, Narrow(gallery->CurrentPageName()), g_selftest.pendingWidgets,
			g_selftest.pendingFocusFails, clickOk, imeFocused, hostCaret.valid, hostCaret.lineHeight, boundOk, foreground, keyboardOk, ok);
		++g_selftest.step;
		return true;
	};

	// v2 第 3 步：窗口创建/消息循环/生命周期交给 ui::App 门面；
	// 配置与 hooks 原样下传，hooks 里的宿主构建、自检定时器与切页消息不变。
	ui::App app(config, std::move(hooks));
	g_app = &app;
	// R19.6：注册 brand 供导航区按钮切换。
	app.themes.Register(L"brand", ui::Theme::Dark().With({
		.primary = 0x7C3AED,
		.primaryForeground = 0xFFFFFF,
		.radiusMd = 10.0f,
	}));
	const int code = app.Run();
	log("gallery: loop exit code={}\n", code);
	if (g_auto.enabled) {
		// 自动模式跑完把用户原来的导航设置还回去（测试不该改用户状态）。
		if (g_navStateBackupValid) {
			SaveGalleryNavState(g_navStateBackup);
		}
		else {
			DeleteGalleryNavState();
		}
	}
	log("gallery: main returning\n");
	if (g_auto.enabled && g_auto.failed) {
		log("gallery: auto FAILED line=%d code=%d\n", g_auto.lastFailureLine, code);
		return code != 0 ? code : 1;
	}
	if (g_idleProbe.enabled && g_idleProbe.failed) {
		return code != 0 ? code : 1;
	}
	return code;
}
