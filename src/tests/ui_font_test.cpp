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
// v2(16/10) 验收：FontRegistry 多字体（FontSpec / 回退链 / 自定义字体 / run 级字体 / 缓存）。
//
// 真实窗口 + 真实 DirectWrite；结论落 FUSION_FONT_TRACE 的数值行（R6：截图只作辅证）：
//   mixed:   text=Hello 世界 🎯 missingGlyphs=0
//   runs:    run0=(...) run1=(...) run1HeightsOverRun0=... hit0=0 hit1=1
//   custom:  family=... loaded=1 missingGlyphs=0 width=...
//   fallback: chain=NoSuch,Microsoft YaHei fallbackSegments>0 missingGlyphs=0
//   cache:   hits=... misses=... hitRatio=...
//   layout:  controls=200 specs=20 totalMs=...
//   perf:    peakCpuMs=... wallPeakMs=... over=0
//   shot:    <path>.png

#include <d2d1_1.h>
#include <wincodec.h>
#include <wrl.h>


#ifndef NDEBUG
#include <crtdbg.h>
#endif

namespace {

	HANDLE g_trace = INVALID_HANDLE_VALUE;
	char g_tracePath[1024]{};

	void OpenTrace(bool truncate) {
		if (g_tracePath[0] == '\0') {
			const char* path = std::getenv("FUSION_FONT_TRACE");
			if (path == nullptr || path[0] == '\0') {
				return;
			}
			strncpy_s(g_tracePath, path, _TRUNCATE);
		}
		if (g_trace != INVALID_HANDLE_VALUE) {
			CloseHandle(g_trace);
			g_trace = INVALID_HANDLE_VALUE;
		}
		g_trace = CreateFileA(g_tracePath, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
			truncate ? CREATE_ALWAYS : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (g_trace != INVALID_HANDLE_VALUE && !truncate) {
			SetFilePointer(g_trace, 0, nullptr, FILE_END);
		}
	}

	void CloseTrace() {
		if (g_trace != INVALID_HANDLE_VALUE) {
			CloseHandle(g_trace);
			g_trace = INVALID_HANDLE_VALUE;
		}
	}

	void Log(const utils::log_format& fmt, auto&&... args) {
		if (g_trace == INVALID_HANDLE_VALUE) {
			return;
		}
		const std::string line = std::vformat(fmt.fmt, std::make_format_args(args...));
		DWORD written = 0;
		(void)WriteFile(g_trace, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
	}

	int g_failures = 0;

	void Expect(bool condition, const std::string& message) {
		if (!condition) {
			++g_failures;
		}
		Log("check: pass={} {}", condition ? 1 : 0, message);
		Log("\n");
	}

	std::string Narrow(const std::wstring& text) {
		std::string out;
		out.reserve(text.size());
		for (const wchar_t ch : text) {
			out.push_back(ch > 0 && ch < 128 ? static_cast<char>(ch) : '?');
		}
		return out;
	}

	std::wstring Widen(const char* text) {
		std::wstring out;
		if (text == nullptr) {
			return out;
		}
		while (*text != '\0') {
			out.push_back(static_cast<unsigned char>(*text) < 128 ? static_cast<wchar_t>(*text) : L'?');
			++text;
		}
		return out;
	}

	double NowMs() {
		LARGE_INTEGER counter{};
		LARGE_INTEGER frequency{};
		QueryPerformanceCounter(&counter);
		QueryPerformanceFrequency(&frequency);
		return static_cast<double>(counter.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart);
	}

	// PrintWindow(hwnd, hdc, PW_RENDERFULLCONTENT) + WIC PNG（不许整屏抓图）。
	bool CaptureWindowPng(HWND hwnd, const std::wstring& path) {
		RECT client{};
		if (!GetClientRect(hwnd, &client)) {
			return false;
		}
		const int width = client.right - client.left;
		const int height = client.bottom - client.top;
		if (width <= 0 || height <= 0) {
			return false;
		}
		BITMAPINFO info{};
		info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
		info.bmiHeader.biWidth = width;
		info.bmiHeader.biHeight = -height;   // top-down
		info.bmiHeader.biPlanes = 1;
		info.bmiHeader.biBitCount = 32;
		info.bmiHeader.biCompression = BI_RGB;
		void* bits = nullptr;
		HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
		if (bitmap == nullptr || bits == nullptr) {
			return false;
		}
		HDC screen = GetDC(hwnd);
		HDC memory = CreateCompatibleDC(screen);
		HGDIOBJ previous = SelectObject(memory, bitmap);
		const BOOL printed = PrintWindow(hwnd, memory, 2);
		SelectObject(memory, previous);
		DeleteDC(memory);
		ReleaseDC(hwnd, screen);
		bool ok = printed != FALSE;

		if (ok) {
			Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
			ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
				IID_PPV_ARGS(&wic))) && wic;
			Microsoft::WRL::ComPtr<IWICBitmap> wicBitmap;
			if (ok) {
				ok = SUCCEEDED(wic->CreateBitmapFromMemory(static_cast<UINT>(width), static_cast<UINT>(height),
					GUID_WICPixelFormat32bppBGRA, static_cast<UINT>(width * 4),
					static_cast<UINT>(width * height * 4), static_cast<BYTE*>(bits), &wicBitmap)) && wicBitmap;
			}
			Microsoft::WRL::ComPtr<IWICStream> stream;
			Microsoft::WRL::ComPtr<IWICBitmapEncoder> encoder;
			Microsoft::WRL::ComPtr<IWICBitmapFrameEncode> frame;
			if (ok) {
				ok = SUCCEEDED(wic->CreateStream(&stream)) && stream;
			}
			if (ok) {
				ok = SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
			}
			if (ok) {
				ok = SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && encoder;
			}
			if (ok) {
				ok = SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
			}
			if (ok) {
				ok = SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && frame;
			}
			if (ok) {
				ok = SUCCEEDED(frame->Initialize(nullptr));
			}
			if (ok) {
				ok = SUCCEEDED(frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height)));
			}
			if (ok) {
				WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
				ok = SUCCEEDED(frame->SetPixelFormat(&format));
			}
			if (ok) {
				ok = SUCCEEDED(frame->WriteSource(wicBitmap.Get(), nullptr));
			}
			if (ok) {
				ok = SUCCEEDED(frame->Commit());
			}
			if (ok) {
				ok = SUCCEEDED(encoder->Commit());
			}
			ok = ok && stream;
		}
		DeleteObject(bitmap);
		return ok;
	}

	// 系统字体复制到**仓库外**临时目录（不往仓库提交字体文件）。
	std::wstring PrepareCustomFont() {
		if (const wchar_t* explicitPath = _wgetenv(L"FUSION_FONT_TTF")) {
			if (explicitPath[0] != L'\0') {
				return explicitPath;
			}
		}
		wchar_t tempPath[MAX_PATH]{};
		if (GetTempPathW(MAX_PATH, tempPath) == 0) {
			return {};
		}
		const std::wstring target = std::wstring(tempPath) + L"fusion_font_test_custom.ttf";
		const wchar_t* candidates[] = {
			L"C:\\Windows\\Fonts\\consola.ttf",
			L"C:\\Windows\\Fonts\\cour.ttf",
			L"C:\\Windows\\Fonts\\segoeui.ttf",
		};
		for (const wchar_t* source : candidates) {
			if (GetFileAttributesW(source) == INVALID_FILE_ATTRIBUTES) {
				continue;
			}
			if (CopyFileW(source, target.c_str(), FALSE)) {
				return target;
			}
		}
		return {};
	}

	struct Layout {
		ui::TextBlock* mixed = nullptr;
		ui::TextBlock* runs = nullptr;
		ui::TextBlock* custom = nullptr;
		ui::TextBlock* fallback = nullptr;
		std::vector<ui::TextBlock*> specBlocks;
		fusion::ui::FontSpec mixedSpec{};
		fusion::ui::FontSpec fallbackSpec{};
		fusion::ui::FontSpec runSpec0{};
		fusion::ui::FontSpec runSpec1{};
		std::vector<fusion::ui::FontSpec> specs;
	};

	Layout g_layout;
	std::atomic<int> g_frame{ 0 };
	int g_checked = 0;
	int g_over = 0;
	double g_peakCpuMs = 0.0;
	double g_wallPeakMs = 0.0;
	double g_firstCpuMs = 0.0;
	double g_layoutMs = 0.0;
	double g_closeRequestedMs = -1.0;
	double g_closeMs = -1.0;
	// 取证帧（自检 + PrintWindow）不计入帧预算：这是测试装置，不是产品帧。
	bool g_perfStopped = false;
	fusion::ui::FontStats g_statsBefore{};
	fusion::ui::FontStats g_statsAfter{};
	ui::App* g_app = nullptr;
	std::wstring g_customFamily;

	void RunChecks(HWND hwnd) {
		auto* app = g_app;
		if (app == nullptr) {
			return;
		}
		const std::wstring mixedText = L"Hello 世界 🎯";
		// a) 同一行 Latin/CJK/emoji：缺字形 0。
		const std::size_t mixedMissing = app->fonts.CountMissingGlyphs(g_layout.mixedSpec, mixedText);
		Log("mixed: text=Hello 世界 🎯 missingGlyphs={} size={:.1f} fallbackChain={}\n",
			mixedMissing, g_layout.mixedSpec.size,
			Narrow(g_layout.mixedSpec.families.empty() ? std::wstring{} : g_layout.mixedSpec.families.front()));
		Expect(mixedMissing == 0, "same line Hello 世界 🎯 renders with missingGlyphs=0");

		// b) 同一段落两 run：family/weight/size 不同，bbox 与 RunRect 一致。
		const D2D1_RECT_F run0 = g_layout.runs->RunRect(0);
		const D2D1_RECT_F run1 = g_layout.runs->RunRect(1);
		const float height0 = run0.bottom - run0.top;
		const float height1 = run1.bottom - run1.top;
		const auto hit0 = g_layout.runs->HitTestText(D2D1::Point2F(
			(run0.left + run0.right) * 0.5f, (run0.top + run0.bottom) * 0.5f));
		const auto hit1 = g_layout.runs->HitTestText(D2D1::Point2F(
			(run1.left + run1.right) * 0.5f, (run1.top + run1.bottom) * 0.5f));
		// 单 run 排版高度：证明 22/18 真的落到 layout（行盒高度被最大 run 拉平，
		// 不能只看同一行的 RunRect 高度）。
		const D2D1_SIZE_F measured0 = app->fonts.MeasureText(g_layout.runSpec0, L"Segoe UI 18  ");
		const D2D1_SIZE_F measured1 = app->fonts.MeasureText(g_layout.runSpec1, L"微软雅黑 22 SemiBold");
		const bool adjacent = std::fabs(run0.right - run1.left) < 1.0f;
		Log("runs: run0=({:.1f},{:.1f},{:.1f},{:.1f}) run1=({:.1f},{:.1f},{:.1f},{:.1f})"
			" lineHeight0={:.1f} lineHeight1={:.1f} measured0=({:.1f},{:.1f}) measured1=({:.1f},{:.1f})"
			" adjacent={} hit0={} hit1={}\n",
			run0.left, run0.top, run0.right, run0.bottom,
			run1.left, run1.top, run1.right, run1.bottom,
			height0, height1, measured0.width, measured0.height, measured1.width, measured1.height,
			adjacent ? 1 : 0, hit0.runIndex, hit1.runIndex);
		Expect(adjacent && run1.right > run0.right && height0 > 0.0f,
			"RunRect(0)/RunRect(1) are adjacent, non-empty and cover the laid-out runs");
		Expect(hit0.runIndex == 0 && hit1.runIndex == 1,
			"HitTestText inside each run bbox returns its run index");
		Expect(measured0.height > 0.0f && std::fabs(measured1.height / measured0.height - 22.0f / 18.0f) < 0.12f,
			"per-run FontSpec size (22/18) really reaches the layout");

		// c) 自定义 ttf：按 family 名引用并显示。
		const std::wstring customText = L"Custom 0123 ABC xyz";
		const std::size_t customMissing = app->fonts.CountMissingGlyphs(
			g_layout.custom->font, customText);
		const float customWidth = g_layout.custom->ContentWidth(g_layout.custom->preferredWidth);
		const auto customFamilies = app->fonts.LoadedFamilies();
		Log("custom: family={} loaded={} missingGlyphs={} width={:.1f}\n",
			Narrow(g_customFamily), customFamilies.empty() ? 0 : 1, customMissing, customWidth);
		Expect(!customFamilies.empty(), "LoadFontFile exposes a family name from the custom collection");
		Expect(customMissing == 0 && customWidth > 0.0f,
			"custom ttf family is referenced by name and renders");

		// e) 首选 family 不存在（等同于"把文件拿掉"）：按回退链落到下一个 family。
		const int fallbackBefore = static_cast<int>(app->fonts.Stats().fallbackHits);
		const std::size_t fallbackSegments = app->fonts.ProbeFallback(g_layout.fallbackSpec, L"Hello 世界 🎯");
		const std::size_t fallbackMissing = app->fonts.CountMissingGlyphs(g_layout.fallbackSpec, L"Hello 世界 🎯");
		const float fallbackWidth = g_layout.fallback->ContentWidth(g_layout.fallback->preferredWidth);
		const int fallbackAfter = static_cast<int>(app->fonts.Stats().fallbackHits);
		Log("fallback: chain=__NoSuchFontFamily__,Microsoft YaHei segments={} delta={} missingGlyphs={} width={:.1f}\n",
			fallbackSegments, fallbackAfter - fallbackBefore, fallbackMissing, fallbackWidth);
		Expect(fallbackSegments > 0 && fallbackAfter > fallbackBefore,
			"removing the preferred family still renders through the fallback chain (fallbackHits>0)");
		Expect(fallbackMissing == 0 && fallbackWidth > 0.0f,
			"fallback-chain control still has real glyphs and width");

		// d) 200 控件 × 20 个 FontSpec：缓存命中主导 + 排版耗时 + over=0。
		const double layoutStart = NowMs();
		float totalHeight = 0.0f;
		for (auto* block : g_layout.specBlocks) {
			if (block != nullptr) {
				totalHeight += block->ContentHeight(block->preferredWidth);
			}
		}
		g_layoutMs = NowMs() - layoutStart;
		g_statsAfter = app->fonts.Stats();
		const std::uint64_t total = g_statsAfter.cacheHits + g_statsAfter.cacheMisses;
		const double hitRatio = total > 0
			? static_cast<double>(g_statsAfter.cacheHits) / static_cast<double>(total)
			: 0.0;
		Log("cache: hits={} misses={} hitRatio={:.3f} fallbackHits={} missingGlyphs={}\n",
			g_statsAfter.cacheHits, g_statsAfter.cacheMisses, hitRatio,
			g_statsAfter.fallbackHits, g_statsAfter.missingGlyphs);
		Log("layout: controls={} specs={} totalMs={:.3f} totalHeight={:.1f}\n",
			g_layout.specBlocks.size(), g_layout.specs.size(), g_layoutMs, totalHeight);
		Expect(total > 0 && hitRatio > 0.85, "font cache is hit-dominated for 200 controls / 20 specs");
		Expect(g_layout.specBlocks.size() == 200 && g_layout.specs.size() == 20,
			"200 controls share 20 distinct FontSpecs");

		// 截图（只作辅证；缺字形/回退以上面的数值为准）。
		const std::wstring artifactDir = Widen(FUSION_SOURCE_DIR) + L"\\artifacts\\fonts";
		CreateDirectoryW(artifactDir.c_str(), nullptr);
		const std::wstring shot = artifactDir + L"\\font_mixed.png";
		const bool captured = CaptureWindowPng(hwnd, shot);
		RECT client{};
		GetClientRect(hwnd, &client);
		Log("shot: path={} ok={} client={}x{}\n", Narrow(shot), captured ? 1 : 0,
			client.right - client.left, client.bottom - client.top);
		Expect(captured, "PrintWindow(PW_RENDERFULLCONTENT) screenshot written");

		Log("perf: firstCpuMs={:.3f} peakCpuMs={:.3f} wallPeakMs={:.3f} over={} frames=8..19 exclude=check+PrintWindow\n",
			g_firstCpuMs, g_peakCpuMs, g_wallPeakMs, g_over);
		Expect(g_over == 0 && g_peakCpuMs < 3.0, "frame CPU stays under 3ms budget (over=0)");
		Log("failures: {}\n", g_failures);
	}

} // namespace

int main() {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	OpenTrace(true);
	(void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
#ifndef NDEBUG
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
	// 泄漏报告由 CRT 在**进程退出**（App/静态对象都析构后）写入；这里只挂文件句柄。
	// 提前 _CrtDumpMemoryLeaks 会把仍在作用域的 App/全局镜像误报成泄漏。
	if (HANDLE leakReport = CreateFileA("font_leak_debug.txt", GENERIC_WRITE, FILE_SHARE_READ, nullptr,
		CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); leakReport != INVALID_HANDLE_VALUE) {
		_CrtSetReportMode(_CRT_WARN, _CRTDBG_MODE_FILE);
		_CrtSetReportFile(_CRT_WARN, leakReport);
	}
#endif

	fusion::platform::UiWindowConfig config;
	config.title = L"FontRegistry / 多字体验收 (16/10)";
	config.logicalWidth = 1080;
	config.logicalHeight = 820;
	config.manageTextService = false;

	fusion::platform::UiWindowHooks hooks;
	hooks.onFrame = [](fusion::ui::UiHost& host) {
		const int frame = ++g_frame;
		const double cpuMs = host.LastFrameCpuMs();
		const double wallMs = host.LastFrameDrawMs();
		if (frame == 1) {
			g_firstCpuMs = cpuMs;
		}
		else if (frame >= 8 && frame < 20 && !g_perfStopped) {
			// 静止窗口：跳过前 7 帧的建场景/静态段重录（首帧单列），只统计稳态。
			g_peakCpuMs = (std::max)(g_peakCpuMs, cpuMs);
			g_wallPeakMs = (std::max)(g_wallPeakMs, wallMs);
			if (cpuMs > 3.0) {
				++g_over;
			}
		}
		if (frame <= 24) {
			Log("frame: n={} cpuMs={:.3f} wallMs={:.3f}\n", frame, cpuMs, wallMs);
		}
		if (g_checked == 0 && frame >= 20 && g_app != nullptr) {
			g_checked = frame;
			g_perfStopped = true;   // 本帧及之后是取证，不计预算
			g_closeRequestedMs = NowMs();
			RunChecks(g_app->WindowHandle());
			g_app->close();
		}
	};

	#ifndef NDEBUG
	_CrtMemState memStart{};
	_CrtMemCheckpoint(&memStart);
#endif
	int exitCode = 0;
	{
	ui::App app(config, hooks);
	g_app = &app;

	const std::wstring customFontPath = PrepareCustomFont();
	const bool customLoaded = !customFontPath.empty() && app.fonts.LoadFontFile(customFontPath);
	const auto customFamilies = app.fonts.LoadedFamilies();
	g_customFamily = customFamilies.empty() ? std::wstring{} : customFamilies.front();
	Log("fontfile: path={} loaded={} family={}\n",
		Narrow(customFontPath), customLoaded ? 1 : 0, Narrow(g_customFamily));

	auto& root = app.Root(ui::Column{ .gap = 8.0f, .padding = 16.0f });

	// 1) 一行混排：Latin + CJK + emoji。
	g_layout.mixedSpec = app.fonts.DefaultFont.Get();
	g_layout.mixedSpec.size = 22.0f;
	g_layout.mixed = &root.Add<ui::TextBlock>({ .text = L"Hello 世界 🎯", .fontSize = 22.0f,
		.wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
	g_layout.mixed->font = g_layout.mixedSpec;

	// 2) 同段两 run：Segoe UI 18 normal / Microsoft YaHei 22 SemiBold。
	g_layout.runs = &root.Add<ui::TextBlock>({ .text = L"", .fontSize = 12.0f,
		.wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
	{
		fusion::ui::TextRun first;
		first.text = L"Segoe UI 18  ";
		first.font = fusion::ui::FontSpec{ .families = { L"Segoe UI" }, .size = 18.0f };
		first.color = D2D1::ColorF(0.09f, 0.09f, 0.11f, 1.0f);
		fusion::ui::TextRun second;
		second.text = L"微软雅黑 22 SemiBold";
		second.font = fusion::ui::FontSpec{ .families = { L"Microsoft YaHei" },
			.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD, .size = 22.0f };
		second.color = D2D1::ColorF(0.106f, 0.165f, 0.325f, 1.0f);
		g_layout.runSpec0 = first.font;
		g_layout.runSpec1 = second.font;
		g_layout.runs->SetRuns({ first, second });
	}

	// 3) 自定义 ttf：按 family 名引用。
	g_layout.custom = &root.Add<ui::TextBlock>({ .text = L"Custom 0123 ABC xyz", .fontSize = 20.0f,
		.wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
	if (!g_customFamily.empty()) {
		g_layout.custom->font = fusion::ui::FontSpec{ .families = { g_customFamily }, .size = 20.0f };
	}

	// 4) 回退链：首选 family 不存在。
	g_layout.fallbackSpec = fusion::ui::FontSpec{
		.families = { L"__NoSuchFontFamily__", L"Microsoft YaHei", L"Segoe UI Emoji" }, .size = 20.0f };
	g_layout.fallback = &root.Add<ui::TextBlock>({ .text = L"Fallback 世界 still renders", .fontSize = 20.0f,
		.wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
	g_layout.fallback->font = g_layout.fallbackSpec;

	// 5) 200 控件 × 20 个 FontSpec（10 个 family/size 组合 × normal/semibold × 对齐无关重复）。
	const wchar_t* families[] = { L"Segoe UI", L"Microsoft YaHei" };
	for (int index = 0; index < 20; ++index) {
		fusion::ui::FontSpec spec;
		spec.families = { families[index % 2], L"Segoe UI Emoji" };
		spec.size = 11.0f + static_cast<float>(index / 4) * 2.0f;
		spec.weight = (index % 5 == 0) ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
		g_layout.specs.push_back(spec);
	}
	g_layout.specBlocks.reserve(200);
	for (int index = 0; index < 200; ++index) {
		const auto& spec = g_layout.specs[static_cast<std::size_t>(index % 20)];
		ui::TextBlock::Options options;
		options.text = std::format(L"Spec #{} 世界 {}", index, index % 20);
		options.font = spec;
		options.wrap = DWRITE_WORD_WRAPPING_NO_WRAP;
		g_layout.specBlocks.push_back(&root.Add<ui::TextBlock>(std::move(options)));
	}

	exitCode = app.Run();
	Log("exit: code={} frames={} failures={}\n", exitCode, g_frame.load(), g_failures);
	// 全局 FontSpec 镜像（测试装置）在 CRT 泄漏快照前释放，避免被算成泄漏。
	g_layout = Layout{};
	g_customFamily.clear();
	g_customFamily.shrink_to_fit();
	g_app = nullptr;
	}

	g_closeMs = g_closeRequestedMs > 0.0 ? NowMs() - g_closeRequestedMs : -1.0;
	Log("close: ms={:.1f} under2s={} exit={}\n", g_closeMs, g_closeMs >= 0.0 && g_closeMs < 2000.0 ? 1 : 0, exitCode);
	Expect(g_closeMs >= 0.0 && g_closeMs < 2000.0, "window close completes in under 2s");

#ifndef NDEBUG
	// R0 基线对照：LIFECYCLE.md / lifecycle_leak_calibration 的稳态背景是
	// 23..28 个 ~80B 小块（UIAnimation/COM 池），判据 <=32 blocks / 8192 bytes。
	_CrtMemState memEnd{};
	_CrtMemCheckpoint(&memEnd);
	// lTotalCount 是总字节数（UCRT），块数按 lCounts[] 求和。
	long long startBlocks = 0;
	long long endBlocks = 0;
	long long startBytes = 0;
	long long endBytes = 0;
	for (std::size_t index = 0; index < _MAX_BLOCKS; ++index) {
		startBlocks += static_cast<long long>(memStart.lCounts[index]);
		endBlocks += static_cast<long long>(memEnd.lCounts[index]);
		startBytes += static_cast<long long>(memStart.lSizes[index]);
		endBytes += static_cast<long long>(memEnd.lSizes[index]);
	}
	const long long blocks = endBlocks - startBlocks;
	const long long bytes = endBytes - startBytes;
	const long long newBlocks = blocks > 0 ? blocks : 0;
	const long long newBytes = bytes > 0 ? bytes : 0;
	Log("crt: config=debug allocDeltaBlocks={} allocDeltaBytes={} baseline=23..28/1984..2032 (process-lifetime singletons; authoritative leak = exit report font_leak_debug.txt)\n",
		newBlocks, newBytes);
	// 不断言 allocDelta：App 首次构造会留下 DWrite/COM/动画后端的进程级单例。
	// 真正的泄漏判据是进程退出时 CRT 写的 font_leak_debug.txt（基线 23..28 blocks /
	// 1984..2032 bytes，容差 32/8192），由验收脚本解析后落 font_accept.txt。
#endif
	CloseTrace();
	(void)CoUninitialize();
	return (exitCode == 0 && g_failures == 0) ? 0 : 1;
}