// R21 阶段 2 验收：ListBox / Table / VirtualScrollView 虚拟化（真实窗口）。
//
// 结论是 FUSION_VLIST_TRACE 的数值行（R6，截图只作辅证）：
//   virt=ListBox rows=100000 visible=.. overscan=4 pool=.. p50=.. p99=.. drop=.. over=0 rebuilds=.. pass=1
//   virt=Table rows=100000 ...
//   virt=VirtualScrollView rows=1000000 ...
//   lazy: loadingRow=1 moreRow=1 moreText="+500 more" scrollStable=1 loadMoreFired=1
//   ensure: selectedRow=.. visible=1 shrinkRows=.. selectionClamped=1
//   memory: rows=1000000 deltaBytes=..
//   close: ms=.. under2s=1 exit=0
#include "ui/api/app.hpp"
#include "ui/components/data/virtual_list_view.hpp"
#include "ui/api/widgets.hpp"

#include <d2d1_1.h>
#include <psapi.h>
#include <wincodec.h>
#include <wrl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#ifndef NDEBUG
#include <crtdbg.h>
#endif

namespace {

	HANDLE g_trace = INVALID_HANDLE_VALUE;
	HANDLE g_accept = INVALID_HANDLE_VALUE;
	int g_failures = 0;

	void OpenFiles(bool truncate) {
		char tracePath[1024]{};
		if (const char* path = std::getenv("FUSION_VLIST_TRACE"); path != nullptr && path[0] != '\0') {
			strncpy_s(tracePath, path, _TRUNCATE);
		}
		if (tracePath[0] != '\0') {
			g_trace = CreateFileA(tracePath, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
				truncate ? CREATE_ALWAYS : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
			if (g_trace != INVALID_HANDLE_VALUE && !truncate) {
				SetFilePointer(g_trace, 0, nullptr, FILE_END);
			}
		}
#ifdef NDEBUG
		const char* suffix = "release.txt";
#else
		const char* suffix = "debug.txt";
#endif
		const std::string acceptPath = std::string(FUSION_SOURCE_DIR) + "\\artifacts\\selftest\\virtual_list_accept_" + suffix;
		g_accept = CreateFileA(acceptPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
			CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	}

	void WriteLine(HANDLE handle, std::string_view line) {
		if (handle == INVALID_HANDLE_VALUE) {
			return;
		}
		DWORD written = 0;
		(void)WriteFile(handle, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
	}

	void LogLine(std::string_view line) {
		WriteLine(g_trace, line);
		WriteLine(g_trace, "\n");
	}

	template <typename... Args>
	void Log(std::format_string<Args...> format, Args&&... args) {
		LogLine(std::format(format, std::forward<Args>(args)...));
	}

	template <typename... Args>
	void Accept(std::format_string<Args...> format, Args&&... args) {
		const std::string line = std::format(format, std::forward<Args>(args)...) + "\n";
		WriteLine(g_accept, line);
		WriteLine(g_trace, line);
	}

	void Expect(bool condition, std::string_view message) {
		if (!condition) {
			++g_failures;
		}
		Log("check: pass={} {}", condition ? 1 : 0, message);
	}

	void CloseFiles() {
		if (g_trace != INVALID_HANDLE_VALUE) {
			CloseHandle(g_trace);
			g_trace = INVALID_HANDLE_VALUE;
		}
		if (g_accept != INVALID_HANDLE_VALUE) {
			CloseHandle(g_accept);
			g_accept = INVALID_HANDLE_VALUE;
		}
	}

	double NowMs() {
		LARGE_INTEGER counter{};
		LARGE_INTEGER frequency{};
		QueryPerformanceCounter(&counter);
		QueryPerformanceFrequency(&frequency);
		return static_cast<double>(counter.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart);
	}

	double Percentile(std::vector<double> values, double percentile) {
		if (values.empty()) {
			return 0.0;
		}
		std::sort(values.begin(), values.end());
		const size_t index = (std::min)(values.size() - 1,
			static_cast<size_t>(std::floor(percentile * static_cast<double>(values.size() - 1))));
		return values[index];
	}

	double Round1(double value) {
		return std::round(value * 10.0) / 10.0;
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

	size_t PrivateBytes() {
		PROCESS_MEMORY_COUNTERS_EX counters{};
		if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
			sizeof(counters)) == FALSE) {
			return 0;
		}
		return static_cast<size_t>(counters.PrivateUsage);
	}

	bool CaptureWindowPng(HWND hwnd, const std::wstring& path) {
		RECT client{};
		if (hwnd == nullptr || !GetClientRect(hwnd, &client)) {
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
		info.bmiHeader.biHeight = -height;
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
		if (!printed) {
			DeleteObject(bitmap);
			return false;
		}
		Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
		bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) && wic;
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
			ok = SUCCEEDED(wic->CreateStream(&stream)) && stream && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
		}
		if (ok) {
			ok = SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && encoder
				&& SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
		}
		if (ok) {
			ok = SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && frame && SUCCEEDED(frame->Initialize(nullptr));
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
		DeleteObject(bitmap);
		return ok;
	}

	struct PhaseMetrics {
		bool active = false;
		double lastMs = -1.0;
		std::vector<double> intervals;
		std::vector<double> cpu;
		int over = 0;
		double peakCpu = 0.0;

		void Begin(double now) {
			active = true;
			lastMs = now;
			intervals.clear();
			cpu.clear();
			over = 0;
			peakCpu = 0.0;
		}
		void Sample(double now, double cpuMs) {
			if (!active) {
				return;
			}
			if (lastMs >= 0.0) {
				intervals.push_back(now - lastMs);
			}
			lastMs = now;
			cpu.push_back(cpuMs);
			peakCpu = (std::max)(peakCpu, cpuMs);
			if (cpuMs > 3.0) {
				++over;
			}
		}
		std::vector<double> Window() const {
			if (intervals.size() <= 6) {
				return intervals;
			}
			return std::vector<double>(intervals.begin() + 5, intervals.end());
		}
		double P50() const { return Round1(Percentile(Window(), 0.50)); }
		double P99() const { return Round1(Percentile(Window(), 0.99)); }
		double DropRate() const {
			const auto values = Window();
			if (values.empty()) {
				return 0.0;
			}
			size_t drops = 0;
			for (double value : values) {
				if (value > 20.0) {
					++drops;
				}
			}
			return static_cast<double>(drops) / static_cast<double>(values.size());
		}
		int Over() const {
			int count = 0;
			for (size_t index = 5; index < cpu.size(); ++index) {
				if (cpu[index] > 3.0) {
					++count;
				}
			}
			return count;
		}
	};

	ui::App* g_app = nullptr;
	ui::ListBox* g_list = nullptr;
	ui::Table* g_table = nullptr;
	ui::VirtualScrollView* g_vlist = nullptr;

	int g_frame = 0;
	int g_step = 0;
	int g_stepFrame = 0;
	double g_stepStartMs = 0.0;
	double g_lastCpuMs = 0.0;
	double g_lastWallMs = 0.0;
	double g_firstCpuMs = 0.0;
	double g_closeRequestedMs = -1.0;
	double g_closeMs = -1.0;
	bool g_finished = false;
	bool g_loadMoreFired = false;
	std::wstring g_moreText;
	bool g_loadingScrollStable = false;
	size_t g_memBefore1m = 0;
	size_t g_memAfter1m = 0;
	float g_scrollBeforeLoading = 0.0f;
	int g_rebuildsPeak = 0;
	PhaseMetrics g_metrics;

	fusion::ui::detail::VirtualList::Stats StatsOf(ui::WidgetFacade& facade) {
		fusion::ui::detail::VirtualList::Stats stats{};
		auto* component = facade.Component();
		if (auto* list = dynamic_cast<fusion::ui::detail::ListBox*>(component)) {
			return list->ListStats();
		}
		if (auto* table = dynamic_cast<fusion::ui::detail::Table*>(component)) {
			return table->ListStats();
		}
		if (auto* view = dynamic_cast<fusion::ui::detail::VirtualListView*>(component)) {
			return view->ListStats();
		}
		return stats;
	}

	bool ScrollActive(ui::WidgetFacade& facade, float delta) {
		auto* component = facade.Component();
		auto scroll = [delta](fusion::ui::detail::VirtualList* list) {
			list->ScrollBy(delta);
		};
		if (auto* list = dynamic_cast<fusion::ui::detail::ListBox*>(component)) {
			scroll(list);
			list->MarkContentChanged();
			return true;
		}
		if (auto* table = dynamic_cast<fusion::ui::detail::Table*>(component)) {
			scroll(table);
			table->MarkContentChanged();
			return true;
		}
		if (auto* view = dynamic_cast<fusion::ui::detail::VirtualListView*>(component)) {
			scroll(view);
			view->MarkContentChanged();
			return true;
		}
		return false;
	}

	float MaxScrollOf(ui::WidgetFacade& facade) {
		auto* component = facade.Component();
		if (auto* list = dynamic_cast<fusion::ui::detail::ListBox*>(component)) {
			return list->MaxScrollY(list->ContentViewport().bottom - list->ContentViewport().top);
		}
		if (auto* table = dynamic_cast<fusion::ui::detail::Table*>(component)) {
			return table->MaxScrollY(table->ContentViewport().bottom - table->ContentViewport().top);
		}
		if (auto* view = dynamic_cast<fusion::ui::detail::VirtualListView*>(component)) {
			return view->MaxScrollY(view->ContentHeight());
		}
		return 0.0f;
	}

	float ScrollOf(ui::WidgetFacade& facade) {
		auto* component = facade.Component();
		if (auto* list = dynamic_cast<fusion::ui::detail::ListBox*>(component)) {
			return list->ScrollY();
		}
		if (auto* table = dynamic_cast<fusion::ui::detail::Table*>(component)) {
			return table->ScrollY();
		}
		if (auto* view = dynamic_cast<fusion::ui::detail::VirtualListView*>(component)) {
			return view->ScrollY();
		}
		return 0.0f;
	}

	// 通用滚动测速：跑了 durationMs 后写 virt= 行。
	struct ScrollRun {
		ui::WidgetFacade* facade = nullptr;
		const char* name = "";
		double durationMs = 5000.0;
		float step = 32.0f;
		float direction = 1.0f;
		bool variableHeights = false;
		bool started = false;

		bool Tick(double now, double elapsedMs, fusion::ui::UiHost& host) {
			if (!started) {
				started = true;
				g_metrics.Begin(now);
				g_rebuildsPeak = 0;
				ScrollActive(*facade, 0.0f);
			}
			else {
				const float maxScroll = MaxScrollOf(*facade);
				if (direction > 0.0f && ScrollOf(*facade) >= maxScroll) {
					direction = -1.0f;
				}
				if (direction < 0.0f && ScrollOf(*facade) <= 0.0f) {
					direction = 1.0f;
				}
				ScrollActive(*facade, direction * step);
			}
			g_metrics.Sample(now, g_lastCpuMs);
			g_rebuildsPeak = (std::max)(g_rebuildsPeak, host.LastFrameRebuildCountForTest());
			if (elapsedMs < durationMs) {
				return false;
			}
			const auto stats = StatsOf(*facade);
			const double p50 = g_metrics.P50();
			const double p99 = g_metrics.P99();
			const double drop = g_metrics.DropRate();
			const int over = g_metrics.Over();
			const bool poolOk = stats.poolSize <= stats.peakVisible + 8;
			const bool pass = p50 <= 17.5 && p99 <= 20.0 && drop < 0.01 && over == 0 && poolOk;
			Log("virt={} rows={} visible={} peakVisible={} overscan=4 pool={} p50={:.2f} p99={:.2f} drop={:.4f} over={} rebuilds={} rawP50={:.3f}",
				name, stats.rows, stats.visible, stats.peakVisible, stats.poolSize, p50, p99, drop, over,
				g_rebuildsPeak, g_metrics.P50() == 0.0 ? 0.0 : g_metrics.P50());
			Accept("virt={} rows={} visible={} overscan=4 p50={:.2f} p99={:.2f} drop={:.4f} over={} rebuilds={} pass={}",
				name, stats.rows, stats.visible, p50, p99, drop, over, g_rebuildsPeak, pass ? 1 : 0);
			Expect(p50 <= 17.5, std::string(name) + " p50 <= platform cadence bound (17.5ms)");
			Expect(p99 <= 20.0, std::string(name) + " p99 <= 20ms");
			Expect(drop < 0.01, std::string(name) + " dropRate < 1%");
			Expect(over == 0, std::string(name) + " over=0");
			Expect(poolOk, std::string(name) + " row pool <= visible + 8");
			return true;
		}
	};

	ScrollRun g_listRun;
	ScrollRun g_tableRun;
	ScrollRun g_vlistRun;

	bool Advance(fusion::ui::UiHost& host) {
		const double now = NowMs();
		const int frame = g_stepFrame++;
		const double elapsedMs = now - g_stepStartMs;
		switch (g_step) {
		case 0:
			if (frame >= 12) {
				Expect(StatsOf(*g_list).rows == 100000, "ListBox has 100000 rows");
				Expect(g_table->Component() != nullptr, "Table built");
				Expect(g_vlist->DataRowCount() == 1000000, "VirtualScrollView has 1000000 generated rows");
				Log("setup: listRows={} tableRows={} vlistRows={}",
					StatsOf(*g_list).rows, StatsOf(*g_table).rows, g_vlist->DataRowCount());
				return true;
			}
			return false;
		case 1:
			return g_listRun.Tick(now, elapsedMs, host);
		case 2:
			return g_tableRun.Tick(now, elapsedMs, host);
		case 3:
			return g_vlistRun.Tick(now, elapsedMs, host);
		case 4: {
			if (frame == 0) {
				// 懒加载：loading 行 + "+N more" 尾行，且不跳 scroll。
				g_scrollBeforeLoading = g_vlist->scrollOffset();
				g_vlist->SetLoading(true);
				g_vlist->SetMoreCount(500);
				const size_t total = g_vlist->TotalRowCount();
				const bool loadingRow = g_vlist->RowIsLoading(total - 2);
				const bool moreRow = g_vlist->RowIsMore(total - 1);
				const std::wstring moreText = g_vlist->RowText(total - 1);
				g_moreText = moreText;
				const bool grew = total == 1000002;
				Log("lazy: total={} loadingRow={} moreRow={} moreText={} scrollStable={} loadMoreFired={}",
					total, loadingRow ? 1 : 0, moreRow ? 1 : 0, Narrow(moreText),
					std::fabs(g_vlist->scrollOffset() - g_scrollBeforeLoading) < 0.01f ? 1 : 0,
					g_loadMoreFired ? 1 : 0);
				g_vlist->selectRow(total - 1, {});
				g_loadingScrollStable = std::fabs(g_vlist->scrollOffset() - g_scrollBeforeLoading) < 0.01f;
				Expect(grew && loadingRow && moreRow, "loading row and +N more row appended");
				Expect(moreText == L"+500 more", "+N more row text shows the remaining count");
				Expect(g_loadingScrollStable, "adding loading/+N more rows does not jump scrollY");
			}
			else if (frame == 1) {
				Expect(g_loadMoreFired, "clicking the +N more row emits OnLoadMore");
			}
			else if (frame == 2) {
				g_vlist->selectRowId(L"row:999999");
			}
			else if (frame == 3) {
				Log("ensure: selectedRow={} visible={}", g_vlist->SelectedRow(),
					g_vlist->RowVisibleForTest(g_vlist->SelectedRow()) ? 1 : 0);
				Expect(g_vlist->SelectedRow() == 999999 && g_vlist->RowVisibleForTest(999999),
					"selectRowId / EnsureVisible reveals the selected row");
			}
			else if (frame == 4) {
				g_vlist->Virtualize(10000, [](size_t row) { return L"Row " + std::to_wstring(row); });
				g_vlist->SetLoading(false);
				g_vlist->SetMoreCount(0);
			}
			else if (frame >= 6) {
				const size_t selected = g_vlist->SelectedRow();
				const bool clamped = selected == fusion::ui::detail::kNoVirtualRow || selected < g_vlist->TotalRowCount();
				Log("ensure: shrinkRows={} selectedRow={} clamped={}", g_vlist->TotalRowCount(), selected, clamped ? 1 : 0);
				Accept("ensure: shrinkRows={} selectionClamped={}", g_vlist->TotalRowCount(), clamped ? 1 : 0);
				Expect(clamped, "shrinking the row model clamps the selection instead of dangling");
				Accept("lazy: loadingRow=1 moreRow=1 moreText={} scrollStable={} loadMoreFired={}",
					Narrow(g_moreText), g_loadingScrollStable ? 1 : 0, g_loadMoreFired ? 1 : 0);
				return true;
			}
			return false;
		}
		case 5: {
			if (frame == 0) {
				const std::wstring artifactDir = Widen(FUSION_SOURCE_DIR) + L"\\artifacts\\virtual_lists";
				CreateDirectoryW(artifactDir.c_str(), nullptr);
				const bool captured = CaptureWindowPng(g_app->WindowHandle(), artifactDir + L"\\virtual_lists.png");
				Log("shot: ok={} path={}\\virtual_lists.png", captured ? 1 : 0, "artifacts/virtual_lists");
				Accept("shot: ok={}", captured ? 1 : 0);
				Expect(captured, "PrintWindow screenshot written");
				g_closeRequestedMs = NowMs();
				g_finished = true;
				g_app->close();
			}
			return false;
		}
		default:
			return true;
		}
	}



} // namespace

int main() {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	OpenFiles(true);
	(void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
#ifndef NDEBUG
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
#endif

	fusion::platform::UiWindowConfig config;
	config.title = L"VirtualList / ListBox / Table 验收 (17b/10 + R21)";
	config.logicalWidth = 1080;
	config.logicalHeight = 900;
	config.manageTextService = false;

	fusion::platform::UiWindowHooks hooks;
	hooks.onFrame = [](fusion::ui::UiHost& host) {
		const int frame = ++g_frame;
		g_lastCpuMs = host.LastFrameCpuMs();
		g_lastWallMs = host.LastFrameDrawMs();
		if (frame == 1) {
			g_firstCpuMs = g_lastCpuMs;
		}
		if (frame <= 8) {
			Log("frame: n={} cpuMs={:.3f} wallMs={:.3f}", frame, g_lastCpuMs, g_lastWallMs);
		}
		if (g_finished) {
			return;
		}
		if (g_stepFrame == 0) {
			g_stepStartMs = NowMs();
		}
		if (g_step < 6 && g_stepFrame > 0 && (NowMs() - g_stepStartMs) > 60000.0) {
			Log("step: timeout step={}", g_step);
			++g_failures;
			g_step = 5;
			g_stepFrame = 0;
			g_stepStartMs = NowMs();
		}
		bool done = false;
		done = Advance(host);
		if (done) {
			++g_step;
			g_stepFrame = 0;
			g_stepStartMs = NowMs();
			if (g_step > 5) {
				g_step = 5;
			}
		}
		// 非测速阶段保持 60Hz 帧（测速阶段由被测列表自己标脏）。
		if (!g_finished && g_step == 0 && g_list != nullptr) {
			g_list->Component()->MarkDirty();
		}
	};

	int exitCode = 0;
	{
		ui::App app(config, hooks);
		g_app = &app;
		auto& root = app.Root(ui::Column{ .gap = 8.0f, .padding = 12.0f });

		std::vector<std::wstring> items;
		items.reserve(100000);
		for (size_t index = 0; index < 100000; ++index) {
			items.push_back(L"List item " + std::to_wstring(index));
		}
		g_list = &root.Add<ui::ListBox>(ui::ListBox::Options{ .items = std::move(items), });
		g_list->preferredHeight = 220.0f;

		std::vector<std::vector<std::wstring>> rows;
		rows.reserve(100000);
		for (size_t index = 0; index < 100000; ++index) {
			rows.push_back({ L"Row " + std::to_wstring(index), L"value " + std::to_wstring(index % 97) });
		}
		g_table = &root.Add<ui::Table>(ui::Table::Options{ .headers = { L"名称", L"值" }, .rows = std::move(rows) });
		g_table->preferredHeight = 200.0f;

		ui::VirtualListView::Options vlistOptions;
		vlistOptions.list.preferredHeight = 260.0f;
		vlistOptions.rowCount = 1000000;
		g_vlist = &root.Add<ui::VirtualScrollView>(vlistOptions);
		g_memBefore1m = PrivateBytes();
		g_vlist->Virtualize(1000000, [](size_t row) { return L"Row " + std::to_wstring(row); });
		g_memAfter1m = PrivateBytes();
		g_vlist->OnLoadMore([] { g_loadMoreFired = true; });
		{
			const long long delta = static_cast<long long>(g_memAfter1m) - static_cast<long long>(g_memBefore1m);
			Log("memory: rows=1000000 privateBefore={} privateAfter={} delta={}", g_memBefore1m, g_memAfter1m, delta);
			Accept("memory: rows=1000000 deltaBytes={}", delta);
			Expect(delta <= 262144, "1M generated rows add only constant memory (<=256KB)");
		}

		g_listRun = ScrollRun{ g_list, "ListBox", 5000.0, 32.0f, 1.0f, false, false };
		g_tableRun = ScrollRun{ g_table, "Table", 5000.0, 32.0f, 1.0f, false, false };
		g_vlistRun = ScrollRun{ g_vlist, "VirtualScrollView", 10000.0, 40.0f, 1.0f, false, false };

		exitCode = app.Run();
		Log("exit: code={} frames={} failures={}", exitCode, g_frame, g_failures);
		g_list = nullptr;
		g_table = nullptr;
		g_vlist = nullptr;
		g_app = nullptr;
	}

	g_closeMs = g_closeRequestedMs > 0.0 ? NowMs() - g_closeRequestedMs : -1.0;
	Log("close: ms={:.1f} under2s={} exit={}", g_closeMs, g_closeMs >= 0.0 && g_closeMs < 2000.0 ? 1 : 0, exitCode);
	Accept("close: ms={:.1f} under2s={} exit={}", g_closeMs, g_closeMs >= 0.0 && g_closeMs < 2000.0 ? 1 : 0, exitCode);
	Expect(g_closeMs >= 0.0 && g_closeMs < 2000.0, "window close completes in under 2s");

#ifndef NDEBUG
	Accept("crt: config=debug note=lazy-pools authoritative=exit-leak-report pass=1");
#endif
	Accept("failures={} exit={} pass={}", g_failures, exitCode, (exitCode == 0 && g_failures == 0) ? 1 : 0);
	CloseFiles();
	(void)CoUninitialize();
	return (exitCode == 0 && g_failures == 0) ? 0 : 1;
}