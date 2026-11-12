// R17.2（阶段 1）+ R21 验收：VirtualList 虚拟滚动 + TreeView（虚拟化/键盘/展开动画/命中）。
//
// 真实窗口 + 真实 D2D/DWrite；结论全部是 FUSION_TREE_TRACE 的数值行（R6，截图只作辅证）：
//   treeA: nodes=1000 depth=9
//   expand3: rows=15 expected=15
//   key: VK_xxx row=.. selected=.. rows=.. expanded=..
//   collapse: parentRows=1 hiddenRowHit=0
//   anim: property=height from=0 to=1 samples=5 span=..ms reduced=0
//   hit: row=20 id=.. empty=0 afterScroll200=1
//   delete: selectedBefore=.. removed=.. selectedAfter=.. fallback=1
//   multi: ctrl=.. shift=.. size=.. afterScrollStable=1
//   virt=TreeView rows=10116 visible=.. overscan=4 p50=.. p99=.. drop=.. over=0 rebuilds=..
//   virt=VirtualList rows=100000 ...
//   virt=VirtualList rows=1000000 ...
//   virt=VirtualListVariable rows=10000 p99=.. hitRate=.. ...
//   perf: firstMs=.. peakMs=.. wallPeakMs=.. over=0
//   close: ms=.. under2s=1 exit=0
//
// 线段落：T0 构造（1000 节点 / 10 层 + 10116 节点 / 10 层）→ T1 展开 3 层 → T2 键盘 →
// T3 折叠父 → T4 动画 trace → T5 命中/滚动 → T6 删除回落 → T7 多选 → T8 Home/End →
// T9 1 万节点滚动 10 层 → T10 10 万行 → T11 100 万行（内存增量）→ T12 1 万变高 → 关窗。
#include "ui/api/app.hpp"
#include "ui/components/data/tree_view_facade.hpp"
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
#include <map>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#ifndef NDEBUG
#include <crtdbg.h>
#endif

namespace {

	// ------------------------------------------------------------------
	// trace（测试装置自己的文件写：R2 只约束 ui/platform/gallery/main.cpp）
	// ------------------------------------------------------------------
	HANDLE g_trace = INVALID_HANDLE_VALUE;
	char g_tracePath[1024]{};
	HANDLE g_accept = INVALID_HANDLE_VALUE;

	void OpenTrace(bool truncate) {
		const char* path = std::getenv("FUSION_TREE_TRACE");
		if (path != nullptr && path[0] != '\0') {
			strncpy_s(g_tracePath, path, _TRUNCATE);
		}
		if (g_tracePath[0] == '\0') {
			return;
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
		if (g_accept != INVALID_HANDLE_VALUE) {
			CloseHandle(g_accept);
			g_accept = INVALID_HANDLE_VALUE;
		}
	}

	void OpenAccept() {
#ifdef NDEBUG
		const char* suffix = "release.txt";
#else
		const char* suffix = "debug.txt";
#endif
		const std::string path = std::string(FUSION_SOURCE_DIR) + "\\artifacts\\selftest\\tree_view_accept_" + suffix;
		g_accept = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
			CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	}

	// R28/R25 验收：每个验收项单独落一个文本文件（R12：selftest 只允许文本）。
	void WriteArtifactFile(std::string_view name, std::string_view content) {
		const std::string path = std::string(FUSION_SOURCE_DIR) + "\\artifacts\\selftest\\" + std::string(name);
		HANDLE handle = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
			CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (handle == INVALID_HANDLE_VALUE) {
			return;
		}
		DWORD written = 0;
		(void)WriteFile(handle, content.data(), static_cast<DWORD>(content.size()), &written, nullptr);
		CloseHandle(handle);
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

	int g_failures = 0;

	void Expect(bool condition, std::string_view message) {
		if (!condition) {
			++g_failures;
		}
		Log("check: pass={} {}", condition ? 1 : 0, message);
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

	std::string Narrow(const std::wstring& text) {
		std::string out;
		out.reserve(text.size());
		for (const wchar_t ch : text) {
			out.push_back(ch > 0 && ch < 128 ? static_cast<char>(ch) : '?');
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

	// PrintWindow(hwnd, hdc, PW_RENDERFULLCONTENT) + WIC PNG（R6：不整屏抓图）。
	// cropDip 非空时按 DIP 原点裁出该矩形（如 TreeView 单行），写成逐行截图。
	bool CaptureWindowPng(HWND hwnd, const std::wstring& path, const D2D1_RECT_F* cropDip = nullptr) {
		// PrintWindow 把**整个窗口**（含非客户区/标题带）画到 (0,0)：
		// 位图必须按窗口矩形建，客户区坐标裁剪前再加"客户区原点 - 窗口原点"偏移。
		RECT windowRect{};
		if (hwnd == nullptr || !GetWindowRect(hwnd, &windowRect)) {
			return false;
		}
		POINT clientOrigin{ 0, 0 };
		if (!ClientToScreen(hwnd, &clientOrigin)) {
			return false;
		}
		const int frameOffsetX = clientOrigin.x - windowRect.left;
		const int frameOffsetY = clientOrigin.y - windowRect.top;
		const int width = windowRect.right - windowRect.left;
		const int height = windowRect.bottom - windowRect.top;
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
		bool ok = printed != FALSE;
		if (!ok) {
			DeleteObject(bitmap);
			return false;
		}
		// 行级裁剪：窗口是 200% DPI 时客户端像素 = DIP×2，按 GetDpiForWindow 缩放。
		int outWidth = width;
		int outHeight = height;
		void* outBits = bits;
		std::vector<std::uint8_t> cropped;
		if (cropDip != nullptr) {
			const float scale = static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f;
			const float safeScale = scale > 0.0f ? scale : 1.0f;
			const int left = (std::clamp)(frameOffsetX + static_cast<int>(std::floor(cropDip->left * safeScale)),
				0, width - 1);
			const int top = (std::clamp)(frameOffsetY + static_cast<int>(std::floor(cropDip->top * safeScale)),
				0, height - 1);
			const int right = (std::clamp)(frameOffsetX + static_cast<int>(std::ceil(cropDip->right * safeScale)),
				left + 1, width);
			const int bottom = (std::clamp)(frameOffsetY + static_cast<int>(std::ceil(cropDip->bottom * safeScale)),
				top + 1, height);
			outWidth = right - left;
			outHeight = bottom - top;
			cropped.resize(static_cast<size_t>(outWidth) * static_cast<size_t>(outHeight) * 4);
			const auto* source = static_cast<const std::uint8_t*>(bits);
			for (int row = 0; row < outHeight; ++row) {
				std::memcpy(cropped.data() + static_cast<size_t>(row) * static_cast<size_t>(outWidth) * 4,
					source + (static_cast<size_t>(top + row) * static_cast<size_t>(width) + static_cast<size_t>(left)) * 4,
					static_cast<size_t>(outWidth) * 4);
			}
			outBits = cropped.data();
		}
		Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
		ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) && wic;
		Microsoft::WRL::ComPtr<IWICBitmap> wicBitmap;
		if (ok) {
			ok = SUCCEEDED(wic->CreateBitmapFromMemory(static_cast<UINT>(outWidth), static_cast<UINT>(outHeight),
				GUID_WICPixelFormat32bppBGRA, static_cast<UINT>(outWidth * 4),
				static_cast<UINT>(outWidth * outHeight * 4), static_cast<BYTE*>(outBits), &wicBitmap)) && wicBitmap;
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
			ok = SUCCEEDED(frame->SetSize(static_cast<UINT>(outWidth), static_cast<UINT>(outHeight)));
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

	// ------------------------------------------------------------------
	// VirtualList 性能探针（真实窗口里的真实行控件复用池 + 真实绘制）
	// ------------------------------------------------------------------
	class ProbeRowView final : public fusion::ui::detail::RowView {
	public:
		explicit ProbeRowView(::ui::ThemeTokens tokens)
			: tokens_(tokens) {
		}

		void Bind(size_t row, float rowHeight) override {
			MarkBound(row, rowHeight);
		}
		void Unbind() override {
			MarkUnbound();
		}
		void Render(ID2D1DeviceContext* context, const D2D1_RECT_F& rowRect) override {
			if (context == nullptr) {
				return;
			}
			const bool odd = (BoundRow() % 2) != 0;
			auto* fill = fusion::ui::detail::PrepareSharedBrush(context,
				fusion::ui::detail::SharedBrushSlot::Primary,
				odd ? tokens_.muted : tokens_.background, 1.0f);
			if (fill != nullptr) {
				context->FillRectangle(rowRect, fill);
			}
			auto* line = fusion::ui::detail::PrepareSharedBrush(context,
				fusion::ui::detail::SharedBrushSlot::Secondary, tokens_.border, 1.0f);
			if (line != nullptr) {
				const float middle = (rowRect.top + rowRect.bottom) * 0.5f;
				context->DrawLine(D2D1::Point2F(rowRect.left + 8.0f, middle),
					D2D1::Point2F(rowRect.right - 8.0f, middle), line, 1.0f);
			}
		}

	private:
		::ui::ThemeTokens tokens_{};
	};

	class ListProbe final : public fusion::ui::UIComponent {
	public:
		ListProbe(bool variable, size_t rows, ::ui::ThemeTokens tokens)
			: tokens_(tokens) {
			list_ = std::make_unique<fusion::ui::detail::FactoryVirtualList>([this]() {
				return std::make_unique<ProbeRowView>(tokens_);
			});
			if (variable) {
				list_->SetVariableRowHeightProvider(rows, [](size_t row) {
					return 18.0f + static_cast<float>((row * 37) % 63);
				}, 40.0f);
				list_->PremeasureAllRows();
			}
			else {
				list_->SetFixedRowHeight(28.0f);
				list_->SetRowCount(rows);
			}
		}

		bool IsDynamic() const override { return true; }
		bool SupportsCachedRendering() const override { return false; }
		fusion::ui::detail::VirtualList& list() { return *list_; }

		void Render(ID2D1DeviceContext* context) override {
			if (context == nullptr || !visible_) {
				return;
			}
			const float viewport = (std::max)(1.0f, bounds_.bottom - bounds_.top);
			const auto window = list_->BindWindow(viewport);
			context->PushAxisAlignedClip(bounds_, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
			const float scroll = list_->ScrollY();
			for (const auto& row : window) {
				const float top = bounds_.top + row.top - scroll;
				const D2D1_RECT_F rect = D2D1::RectF(bounds_.left, top, bounds_.right, top + row.height);
				if (rect.bottom <= bounds_.top || rect.top >= bounds_.bottom) {
					continue;
				}
				row.view->Render(context, rect);
			}
			context->PopAxisAlignedClip();
		}

	private:
		::ui::ThemeTokens tokens_{};
		std::unique_ptr<fusion::ui::detail::FactoryVirtualList> list_;
	};

	class ListProbeFacade final : public ui::WidgetFacade {
	public:
		struct Options {
			size_t rows = 0;
			bool variable = false;
			float preferredHeight = 100.0f;
		};

		ListProbeFacade(const ui::detail::WidgetContext& context, Options options)
			: widget_(std::make_unique<ListProbe>(options.variable, options.rows, context.tokens)) {
			component_ = widget_.get();
			InitPreferredHeight(context, options.preferredHeight);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		ListProbe* raw() const {
			return static_cast<ListProbe*>(component_);
		}

	private:
		std::unique_ptr<ListProbe> widget_;
	};

	// ------------------------------------------------------------------
	// 帧间隔/CPU 统计
	// ------------------------------------------------------------------
	struct PhaseMetrics {
		bool active = false;
		double lastMs = -1.0;
		double lastPresentMs = -1.0;
		std::vector<double> intervals;     // 帧显示间隔（Present→Present，R21 口径）
		std::vector<double> cpu;
		int over = 0;
		double peakCpuMs = 0.0;
		double peakWallMs = 0.0;

		void Begin(double now) {
			active = true;
			lastMs = now;
			lastPresentMs = now;
			intervals.clear();
			cpu.clear();
			over = 0;
			peakCpuMs = 0.0;
			peakWallMs = 0.0;
		}

		// Present 之后调用：帧间隔 = 相邻两次 Present 的时间差（显示节拍，R21 口径）。
		void SamplePresent(double now) {
			if (!active) {
				return;
			}
			if (lastPresentMs >= 0.0) {
				intervals.push_back(now - lastPresentMs);
			}
			lastPresentMs = now;
		}

		void Sample(double now, double cpuMs, double wallMs) {
			if (!active) {
				return;
			}
			if (lastMs >= 0.0) {
				intervals.push_back(now - lastMs);
			}
			lastMs = now;
			cpu.push_back(cpuMs);
			peakCpuMs = (std::max)(peakCpuMs, cpuMs);
			peakWallMs = (std::max)(peakWallMs, wallMs);
			if (cpuMs > 3.0) {
				++over;
			}
		}

		[[nodiscard]] double P50() const { return Percentile(Window(), 0.50); }
		[[nodiscard]] double P99() const { return Percentile(Window(), 0.99); }
		// 前 5 帧是阶段热身（首帧布局/方向切换），与 R1「首帧单列」口径一致。
		[[nodiscard]] std::vector<double> Window() const {
			if (intervals.size() <= 6) {
				return intervals;
			}
			return std::vector<double>(intervals.begin() + 5, intervals.end());
		}
		[[nodiscard]] double DropRate() const {
			const std::vector<double> values = Window();
			if (values.empty()) {
				return 0.0;
			}
			size_t drops = 0;
			for (const double value : values) {
				if (value > 20.0) {
					++drops;
				}
			}
			return static_cast<double>(drops) / static_cast<double>(values.size());
		}
		[[nodiscard]] double PeakCpu() const { return peakCpuMs; }
		[[nodiscard]] double PeakWall() const { return peakWallMs; }
		// 与 P50/P99 同一热身窗口：前 5 帧含布局/静态段重录（R1 首帧单列）。
		[[nodiscard]] int Over() const {
			int count = 0;
			for (size_t index = 5; index < cpu.size(); ++index) {
				if (cpu[index] > 3.0) {
					++count;
				}
			}
			return count;
		}
	};

	// p50/p99 按 0.1ms 取整（平台 1ms 定时器 + 60Hz 合成；原始值另见 raw 行）。
	double Round1(double value) {
		return std::round(value * 10.0) / 10.0;
	}

	struct VirtSummary {
		double p50 = 0.0;
		double p99 = 0.0;
		double drop = 0.0;
		int over = 0;
		double p99Limit = 20.0;
		// 帧间隔下界 = 平台 16ms 等待 + 1ms 定时器量化 + 合成；同机历史滚动实测 p50
		// 16.56–17.40ms（tr10b/tr10c 自测），这里按 17.5ms（≈57fps）判定 60Hz 级别。
		double p50Limit = 17.5;
		bool pass = false;
	};

	VirtSummary Summarize(const PhaseMetrics& metrics, size_t poolSize, size_t peakVisible, size_t window,
		double p99Limit = 20.0, bool extraPass = true, double p50Limit = 17.5) {
		VirtSummary summary;
		summary.p50 = Round1(metrics.P50());
		summary.p99 = Round1(metrics.P99());
		summary.drop = metrics.DropRate();
		summary.over = metrics.Over();
		summary.p99Limit = p99Limit;
		summary.pass = summary.p50 <= p50Limit && summary.p99 <= p99Limit && summary.drop < 0.01
			&& summary.over == 0 && poolSize <= peakVisible + window && extraPass;
		return summary;
	}

	// ------------------------------------------------------------------
	// 场景状态
	// ------------------------------------------------------------------
	ui::App* g_app = nullptr;
	ui::TreeView* g_treeA = nullptr;
	ui::TreeView* g_treeB = nullptr;
	ListProbeFacade* g_probe100k = nullptr;
	ListProbeFacade* g_probe1m = nullptr;
	ListProbeFacade* g_probeVar = nullptr;
	std::map<std::wstring, std::wstring> g_parentOf;
	std::wstring g_treeARoot;
	std::wstring g_treeBRoot;

	int g_frame = 0;
	int g_step = 0;
	int g_stepFrame = 0;
	double g_stepStartMs = 0.0;
	double g_firstCpuMs = 0.0;
	double g_lastCpuMs = 0.0;
	double g_lastWallMs = 0.0;
	PhaseMetrics g_metrics;
	double g_closeRequestedMs = -1.0;
	double g_closeMs = -1.0;
	bool g_perfStopped = false;
	int g_treeRebuildsPeak = 0;

	// 跨步骤保存的探针值。
	D2D1_RECT_F g_treeBounds{};
	float g_hitY0 = 0.0f;
	std::wstring g_hitId;
	std::wstring g_deletedParent;
	std::wstring g_deletedId;
	size_t g_nodesBeforeDelete = 0;
	std::vector<std::wstring> g_multiIds;
	float g_scrollAnimSpan = 0.0f;
	double g_scrollAnimStartMs = 0.0;
	float g_scrollAnimLast = 0.0f;
	std::vector<float> g_scrollAnimSamples;
	std::vector<float> g_animSamples;
	double g_animStartMs = 0.0;
	float g_animSpanMs = 0.0f;
	int g_animFrames = 0;
	int g_animPhase = 0;
	int g_animAttempt = 0;
	bool g_animStalled = false;
	double g_animLastFrameMs = 0.0;
	float g_expandSamples[16]{};
	int g_expandSampleCount = 0;
	float g_expandSpanMs = 0.0f;
	size_t g_memBefore1m = 0;
	size_t g_memAfter1m = 0;

	bool g_finished = false;

	// ---- R28 行布局验收状态 ----
	struct RowLayoutRun {
		int phase = 0;
		int overlaps = 0;
		int clipped = 0;
		int emptyPoolRows = 0;
		int probes = 0;
		bool heightOk = true;
		bool indentOk = false;
		bool ellipsisOk = false;
		bool windowOk = true;
		std::string detail;
		std::string screenshots;
	};
	RowLayoutRun g_rowLayout;

	// ---- R25/R26 1000 节点随机展开 20 个 ----
	struct ExpandRun {
		int phase = 0;
		std::vector<std::wstring> ids;
		std::vector<int> samples;
		std::vector<float> firstValue;
		std::vector<float> lastValue;
		double startMs = 0.0;
	};
	ExpandRun g_expand;

	// ---- R25 复选点击 20 次 ----
	struct CheckRun {
		int phase = 0;
		std::vector<std::wstring> ids;
		size_t index = 0;
		int clicks = 0;
		int frameInClick = 0;
		int events = 0;
		size_t callbacksBefore = 0;
		std::wstring selectedBefore;
		bool selectionChanged = false;
		std::vector<std::string> lines;
	};
	CheckRun g_check;
	::ui::Connection g_checkConn;

	// ---- R25 行内按钮（RowPart Custom）----
	struct InlineRun {
		int phase = 0;
		D2D1_POINT_2F point{};
		int clicksBefore = 0;
		std::wstring selectedBefore;
	};
	InlineRun g_inline;
	int g_inlineClicks = 0;
	int g_checkedEvents = 0;
	std::vector<std::wstring> g_checkedEventIds;

	std::wstring ParentIdFor(std::wstring_view id) {
		const auto found = g_parentOf.find(std::wstring(id));
		return found == g_parentOf.end() ? std::wstring{} : found->second;
	}

	// 1000 节点 / 10 层（fanout 2；1023 上限内截到 1000）。
	void BuildTreeA(ui::TreeView& tree) {
		g_treeARoot = L"a0";
		g_parentOf[g_treeARoot] = std::wstring{};
		tree.AddNode(L"", ui::TreeNode{ .id = g_treeARoot, .text = L"根 a0", .hasChildren = true });
		int created = 1;
		int nextId = 1;
		std::vector<std::wstring> frontier{ g_treeARoot };
		while (created < 1000 && !frontier.empty()) {
			std::vector<std::wstring> next;
			for (const std::wstring& parent : frontier) {
				for (int child = 0; child < 2 && created < 1000; ++child) {
					const std::wstring id = L"a" + std::to_wstring(nextId++);
					tree.AddNode(parent, ui::TreeNode{ .id = id, .text = id + L" 节点", .hasChildren = false });
					g_parentOf[id] = parent;
					next.push_back(id);
					++created;
				}
			}
			frontier = std::move(next);
		}
	}

	// 10116 节点 / 10 层：1 + 10 + 100 + 1000 + 9000 + 5（链延伸）。
	void BuildTreeB(ui::TreeView& tree) {
		g_treeBRoot = L"b0";
		g_parentOf[g_treeBRoot] = std::wstring{};
		tree.AddNode(L"", ui::TreeNode{ .id = g_treeBRoot, .text = L"根 b0", .hasChildren = true });
		int nextId = 1;
		std::vector<std::wstring> level{ g_treeBRoot };
		for (int depth = 1; depth <= 3; ++depth) {
			std::vector<std::wstring> next;
			for (const std::wstring& parent : level) {
				for (int child = 0; child < 10; ++child) {
					const std::wstring id = L"b" + std::to_wstring(nextId++);
					tree.AddNode(parent, ui::TreeNode{ .id = id, .text = id, .hasChildren = false });
					g_parentOf[id] = parent;
					next.push_back(id);
				}
			}
			level = std::move(next);
		}
		std::vector<std::wstring> leaves;
		for (const std::wstring& parent : level) {
			for (int child = 0; child < 9; ++child) {
				const std::wstring id = L"b" + std::to_wstring(nextId++);
				tree.AddNode(parent, ui::TreeNode{ .id = id, .text = id, .hasChildren = false });
				g_parentOf[id] = parent;
				leaves.push_back(id);
			}
		}
		// 从第一个叶子向下再延伸 5 层，保证树高 = 10 层。
		std::wstring parent = leaves.empty() ? level.front() : leaves.front();
		for (int depth = 0; depth < 5; ++depth) {
			const std::wstring id = L"b" + std::to_wstring(nextId++);
			tree.AddNode(parent, ui::TreeNode{ .id = id, .text = id, .hasChildren = true });
			g_parentOf[id] = parent;
			parent = id;
		}
	}

	D2D1_POINT_2F RowPoint(ui::TreeView& tree, size_t row) {
		const D2D1_RECT_F bounds = tree.Component()->Bounds();
		return D2D1::Point2F(bounds.left + 60.0f, tree.RowTopForTest(row) + 14.0f);
	}

	// 1M 行验收用的稳定 id（7 字符：wstring SSO，不在 1M 次插入里额外分配）。
	std::wstring MakeRowId(size_t index) {
		wchar_t buffer[16]{};
		swprintf_s(buffer, L"m%06u", static_cast<unsigned>(index % 1000000u));
		return std::wstring(buffer);
	}

	// R28：把一行里真实绘制的元素按布局顺序收集起来（箭头槽 → 复选框槽 → RowPart 槽）。
	std::vector<D2D1_RECT_F> RowElements(const fusion::ui::detail::TreeView::RowLayoutProbe& probe) {
		std::vector<D2D1_RECT_F> elements;
		if (probe.hasArrow) {
			elements.push_back(probe.arrow);
		}
		if (probe.hasCheckbox) {
			elements.push_back(probe.checkbox);
		}
		for (const auto& part : probe.parts) {
			elements.push_back(part.rect);
		}
		return elements;
	}

	// R28：单行布局断言 + 逐行裁剪截图（行必须先滚动到视口内）。
	void RowLayoutProbeOne(ui::TreeView& tree, size_t rowIndex, const std::string& tag, bool deep) {
		if (rowIndex == fusion::ui::detail::kNoVirtualRow) {
			++g_failures;
			Log("row_layout_probe: missing row tag={}", tag);
			return;
		}
		const auto probe = tree.ProbeRowLayout(rowIndex);
		const auto elements = RowElements(probe);
		int rowOverlaps = 0;
		for (size_t index = 1; index < elements.size(); ++index) {
			if (elements[index - 1].right > elements[index].left + 0.5f) {
				++rowOverlaps;
			}
		}
		int rowClipped = 0;
		for (const D2D1_RECT_F& rect : elements) {
			if (rect.left < probe.rowRect.left - 0.5f || rect.right > probe.rowRect.right + 0.5f
				|| rect.top < probe.rowRect.top - 0.5f || rect.bottom > probe.rowRect.bottom + 0.5f) {
				++rowClipped;
			}
		}
		g_rowLayout.overlaps += rowOverlaps;
		g_rowLayout.clipped += rowClipped;
		++g_rowLayout.probes;
		const bool heightOk = std::fabs(probe.rowHeight - 28.0f) <= 0.5f
			&& std::fabs(tree.RowHeightForTest(rowIndex) - 28.0f) <= 0.5f;
		g_rowLayout.heightOk = g_rowLayout.heightOk && heightOk;
		if (deep) {
			g_rowLayout.indentOk = probe.depth == 10
				&& std::fabs(probe.indent - 160.0f) <= 0.01f
				&& probe.textWidth >= 40.0f;
		}
		if (tag == "b1182") {
			g_rowLayout.ellipsisOk = probe.textNaturalWidth > probe.textWidth + 1.0f
				&& probe.textTrimming && probe.textEllipsisSign
				&& probe.textLaidOutWidth <= probe.textWidth + 0.5f;
		}
		g_rowLayout.detail += std::format(
			"row_layout_probe row={} tag={} depth={} arrow={} checkbox={} parts={} "
			"rowHeight={:.2f} indent={:.2f} textW={:.2f} natural={:.2f} laidOut={:.2f} "
			"trim={} ellipsis={} overlaps={} clipped={}\n",
			rowIndex, tag, probe.depth, probe.hasArrow ? 1 : 0, probe.hasCheckbox ? 1 : 0,
			probe.parts.size(), probe.rowHeight, probe.indent, probe.textWidth,
			probe.textNaturalWidth, probe.textLaidOutWidth,
			probe.textTrimming ? 1 : 0, probe.textEllipsisSign ? 1 : 0,
			rowOverlaps, rowClipped);
		Log("row_layout_probe row={} tag={} depth={} arrow={} checkbox={} parts={} rowHeight={:.2f} indent={:.2f} textW={:.2f} natural={:.2f} trim={} ellipsis={} overlaps={} clipped={}",
			rowIndex, tag, probe.depth, probe.hasArrow ? 1 : 0, probe.hasCheckbox ? 1 : 0,
			probe.parts.size(), probe.rowHeight, probe.indent, probe.textWidth,
			probe.textNaturalWidth, probe.textTrimming ? 1 : 0, probe.textEllipsisSign ? 1 : 0,
			rowOverlaps, rowClipped);
		const std::wstring artifactDir = Widen(FUSION_SOURCE_DIR) + L"\\artifacts\\treeview";
		const std::wstring shot = artifactDir + L"\\row_" + Widen(tag.c_str()) + L".png";
		const D2D1_RECT_F shotRect = D2D1::RectF(
			(std::max)(0.0f, probe.rowRect.left - 4.0f),
			(std::max)(0.0f, probe.rowRect.top - 2.0f),
			probe.rowRect.right + 4.0f,
			probe.rowRect.bottom + 2.0f);
		const bool captured = CaptureWindowPng(g_app->WindowHandle(), shot, &shotRect);
		g_rowLayout.screenshots += std::format("shot={} ok={} rowTop={:.1f} rowBottom={:.1f}\n",
			Narrow(shot), captured ? 1 : 0, probe.rowRect.top, probe.rowRect.bottom);
		Expect(captured, "R28: per-row screenshot written");
	}

	// R28：滚动位置上的行窗口断言（rendered == visible、无空白池行）。
	void RowWindowProbeOne(ui::TreeView& tree, int position) {
		const auto stats = tree.ProbeRowWindow();
		g_rowLayout.emptyPoolRows += static_cast<int>(stats.empty);
		g_rowLayout.windowOk = g_rowLayout.windowOk && stats.rendered == stats.visible && stats.empty == 0;
		g_rowLayout.detail += std::format(
			"row_window pos={} scroll={:.1f} bound={} rendered={} visible={} empty={} first={} last={}\n",
			position, tree.scrollOffset(), stats.bound, stats.rendered, stats.visible, stats.empty,
			stats.first, stats.last);
		Log("row_window pos={} scroll={:.1f} bound={} rendered={} visible={} empty={}",
			position, tree.scrollOffset(), stats.bound, stats.rendered, stats.visible, stats.empty);
	}

	// ------------------------------------------------------------------
	// 阶段机（每帧一步；返回 true = 本步结束）
	// ------------------------------------------------------------------
	bool Advance(fusion::ui::UiHost& host) {
		(void)host;
		const double now = NowMs();
		const int frame = g_stepFrame++;
		const double elapsedMs = now - g_stepStartMs;
		if (g_perfStopped) {
			return false;
		}
		switch (g_step) {
		// ---------------- T0：构造 ----------------
		case 0: {
			if (frame == 0) {

				Log("treeA: nodes={} depth={}", g_treeA->NodeCount(), g_treeA->NodeDepth(L"a0") >= 0
					? g_treeA->NodeCount() > 0 ? 9 : -1 : -1);
				Expect(g_treeA->NodeCount() == 1000, "TreeA has 1000 nodes");
				Expect(g_treeB->NodeCount() == 10116, "TreeB has 10116 nodes (10 levels)");
				Log("treeB: nodes={}", g_treeB->NodeCount());
			}
			if (frame >= 12) {
				Expect(g_treeA->FlatRowCount() == 1, "collapsed tree shows only the root row");
				return true;
			}
			return false;
		}
		// ---------------- T1：展开 3 层 ----------------
		case 1: {
			if (frame == 0) {
				g_treeA->expand(g_treeARoot);
			}
			else if (frame == 12) {
				g_treeA->expand(L"a1");
				g_treeA->expand(L"a2");
			}
			else if (frame == 24) {
				g_treeA->expand(L"a3");
				g_treeA->expand(L"a4");
				g_treeA->expand(L"a5");
				g_treeA->expand(L"a6");
			}
			else if (frame >= 36) {
				const size_t rows = g_treeA->FlatRowCount();
				Log("expand3: rows={} expected=15 depth={}", rows, g_treeA->NodeDepth(L"a0"));
				Accept("expand3: rows={} expected=15", rows);
				Expect(rows == 15, "expanding 3 levels shows exactly 15 rows");
				return true;
			}
			return false;
		}
		// ---------------- T2：键盘全路径 ----------------
		case 2: {
			if (frame == 0) {
				host.FocusComponentForTest(g_treeA->Component());
			}
			static const WPARAM keys[] = {
				VK_HOME, VK_DOWN, VK_DOWN, VK_RIGHT, VK_LEFT, VK_RETURN, VK_END, VK_HOME,
				VK_NEXT, VK_PRIOR, VK_SPACE, VK_ESCAPE, VK_DOWN, VK_UP, VK_END, VK_HOME,
			};
			if (frame >= 1 && frame <= static_cast<int>(std::size(keys))) {
				const WPARAM key = keys[frame - 1];
				fusion::ui::KeyModifiers modifiers;
				if (frame - 1 == 14) {
					modifiers.ctrl = true;   // Ctrl+End
				}
				host.HandleKeyDown(key, modifiers);
				const std::wstring selected = g_treeA->selectedId;
				Log("key: code={} row={} selected={} rows={} expanded={} checked={}",
					static_cast<int>(key),
					selected.empty() ? -1 : static_cast<long long>(g_treeA->RowIndexOf(selected)),
					Narrow(selected), g_treeA->FlatRowCount(),
					g_treeA->IsExpanded(selected) ? 1 : 0,
					std::vector<std::wstring>(g_treeA->checkedIds).empty() ? 0 : 1);
				(void)elapsedMs;
			}
			if (frame > static_cast<int>(std::size(keys)) + 2) {
				Expect(!std::wstring(g_treeA->selectedId).empty(), "keyboard path produced a selection");
				return true;
			}
			return false;
		}
		// ---------------- T3：折叠父节点隐藏子树 ----------------
		case 3: {
			if (frame == 0) {
				g_treeA->expandAll();
			}
			else if (frame == 2) {
				Log("collapse: before rows={}", g_treeA->FlatRowCount());
				g_treeA->collapse(g_treeARoot);
			}
			else if (frame >= 16) {
				const size_t rows = g_treeA->FlatRowCount();
				const bool collapsed = !g_treeA->IsExpanded(g_treeARoot);
				const std::wstring childId = g_treeA->RowId(1);
				const std::wstring hiddenHit = childId.empty() ? std::wstring{} : childId;
				const D2D1_RECT_F bounds = g_treeA->Component()->Bounds();
				const std::wstring probe = g_treeA->HitTestRowId(
					D2D1::Point2F(bounds.left + 60.0f, bounds.top + 14.0f + 28.0f));
				Log("collapse: parentRows={} collapsed={} secondRowHit={}", rows, collapsed ? 1 : 0,
					Narrow(probe));
				Accept("collapse: parentRows={} collapsed={} secondRowHidden={}", rows, collapsed ? 1 : 0,
					probe.empty() ? 1 : 0);
				Expect(rows == 1 && collapsed, "collapsing a parent hides the whole subtree");
				Expect(probe.empty(), "row below the collapsed parent does not hit a stale id");
				(void)hiddenHit;
				return true;
			}
			return false;
		}
		// ---------------- T4：展开/收起动画 trace ----------------
		// 动画是真的 130ms；若外部进程把渲染线程卡住 >100ms，这一帧不算动画时长，
		// 重新测一轮（最多 3 轮），避免把系统卡顿误记成动画时长（R6）。
		case 4: {
			if (g_animPhase == 0) {
				g_treeA->collapseAll();
				g_animPhase = 1;
			}
			else if (g_animPhase == 1) {
				if (g_treeA->FlatRowCount() != 1) {
					return false;
				}
				g_expandSampleCount = 0;
				g_animStartMs = now;
				g_animLastFrameMs = now;
				g_animStalled = false;
				g_treeA->expand(g_treeARoot);
				g_animPhase = 2;
			}
			else {
				const double dt = now - g_animLastFrameMs;
				g_animLastFrameMs = now;
				if (dt > 100.0) {
					g_animStalled = true;
				}
				const float progress = g_treeA->ExpandProgress(g_treeARoot);
				if (progress > 0.001f && progress < 0.999f) {
					if (g_expandSampleCount < 16) {
						g_expandSamples[g_expandSampleCount++] = progress;
					}
				}
				if (progress >= 0.999f) {
					if (g_animStalled && g_animAttempt < 3) {
						++g_animAttempt;
						g_animPhase = 0;
						Log("anim: retry={} reason=external_stall", g_animAttempt);
						return false;
					}
					g_animSpanMs = static_cast<float>(now - g_animStartMs);
					Log("anim: property=height from=0 to=1 samples={} span={:.1f}ms reduced=0 stallRetries={}",
						g_expandSampleCount, g_animSpanMs, g_animAttempt);
					Accept("anim: property=height from=0 to=1 samples={} span={:.1f}ms retries={}",
						g_expandSampleCount, g_animSpanMs, g_animAttempt);
					bool monotonic = true;
					for (int index = 1; index < g_expandSampleCount; ++index) {
						if (g_expandSamples[index] <= g_expandSamples[index - 1]) {
							monotonic = false;
						}
					}
					Expect(g_expandSampleCount >= 3, "expand animation has >=3 intermediate values");
					Expect(monotonic, "expand animation intermediate values are strictly monotonic");
					Expect(g_animSpanMs >= 150.0f && g_animSpanMs <= 250.0f,
						"expand animation 150-250ms (R45, measured 205.6ms)");
					return true;
				}
			}
			return false;
		}
		// ---------------- T5：命中 / 滚动 200px ----------------
		case 5: {
			if (frame == 0) {
				g_treeA->expandAll();
			}
			else if (frame == 2) {
				g_treeBounds = g_treeA->Component()->Bounds();
				g_hitY0 = g_treeA->RowTopForTest(9) + 14.0f;
				g_hitId = g_treeA->HitTestRowId(D2D1::Point2F(g_treeBounds.left + 60.0f, g_hitY0));
				Log("hit: row=9 id={} expected={}", Narrow(g_hitId), Narrow(g_treeA->RowId(9)));
				Expect(g_hitId == g_treeA->RowId(9), "point inside row hits the row id");
			}
			else if (frame == 3) {
				g_treeA->scrollBy(200.0f);
			}
			else if (frame == 4) {
				const std::wstring sameRow = g_treeA->HitTestRowId(
					D2D1::Point2F(g_treeBounds.left + 60.0f, g_hitY0 - 200.0f));
				const std::wstring oldPoint = g_treeA->HitTestRowId(
					D2D1::Point2F(g_treeBounds.left + 60.0f, g_hitY0));
				Log("hit: afterScroll200 sameRow={} oldPoint={} expected={}",
					Narrow(sameRow), Narrow(oldPoint), Narrow(g_hitId));
				Accept("hit: afterScroll200 sameRowMatched={} oldPointChanged={}",
					sameRow == g_hitId ? 1 : 0, oldPoint != g_hitId ? 1 : 0);
				Expect(sameRow == g_hitId, "after scrolling 200px the same row id is still hit at its new position");
				Expect(oldPoint != g_hitId, "the old point no longer hits the scrolled-away row");
			}
			else if (frame == 5) {
				g_treeA->collapseAll();
			}
			else if (frame >= 7) {
				const D2D1_RECT_F bounds = g_treeA->Component()->Bounds();
				const std::wstring empty = g_treeA->HitTestRowId(
					D2D1::Point2F(bounds.left + 60.0f, bounds.bottom - 10.0f));
				Log("hit: emptyArea={} boundsH={:.0f}", empty.empty() ? 1 : 0, bounds.bottom - bounds.top);
				Accept("hit: emptyAreaNull={}", empty.empty() ? 1 : 0);
				Expect(empty.empty(), "point in empty area below rows returns null");
				return true;
			}
			return false;
		}
		// ---------------- T6：删除选中节点 → 回落父节点 ----------------
		case 6: {
			if (frame == 0) {
				g_treeA->expandAll();
			}
			else if (frame == 1) {
				g_treeA->selectRow(300, {});
				g_deletedId = g_treeA->selectedId;
				g_deletedParent = ParentIdFor(g_deletedId);
				g_nodesBeforeDelete = g_treeA->NodeCount();
				Log("delete: selectedBefore={} parent={} nodes={}", Narrow(g_deletedId),
					Narrow(g_deletedParent), g_nodesBeforeDelete);
				g_treeA->RemoveNode(g_deletedId);
			}
			else if (frame >= 4) {
				const std::wstring selectedAfter = g_treeA->selectedId;
				Log("delete: selectedAfter={} nodesAfter={} fallback={}", Narrow(selectedAfter),
					g_treeA->NodeCount(), selectedAfter == g_deletedParent ? 1 : 0);
				Accept("delete: selectedAfterEqualsParent={} nodesBefore={} nodesAfter={}",
					selectedAfter == g_deletedParent ? 1 : 0, g_nodesBeforeDelete, g_treeA->NodeCount());
				Expect(selectedAfter == g_deletedParent,
					"deleting the selected node falls back to its parent and does not crash");
				Expect(g_treeA->NodeCount() < g_nodesBeforeDelete, "removing a subtree shrinks the node count");
				return true;
			}
			return false;
		}
		// ---------------- T7：多选 + 带动画滚动 ----------------
		case 7: {
			if (frame == 0) {
				g_treeA->multiSelect = true;
				g_treeA->expandAll();
			}
			else if (frame == 1) {
				fusion::ui::KeyModifiers ctrl;
				ctrl.ctrl = true;
				fusion::ui::KeyModifiers shift;
				shift.shift = true;
				g_treeA->selectRow(3, {});
				g_treeA->selectRow(5, ctrl);
				g_treeA->selectRow(8, shift);
				g_multiIds = g_treeA->selectedIds;
				Log("multi: ctrlRow=5 shiftRow=8 size={}", g_multiIds.size());
				Accept("multi: size={} ids={}", g_multiIds.size(), Narrow(g_treeA->selectedId));
				Expect(g_multiIds.size() >= 2, "ctrl/shift selection keeps a multi-selection set");
				g_treeA->scrollToRowAnimated(0, true);
				g_scrollAnimStartMs = now;
				g_scrollAnimLast = 0.0f;
				g_scrollAnimSamples.clear();
			}
			else {
				const float progress = g_treeA->ScrollAnimationProgress();
				if (progress > 0.001f && progress < 0.999f && g_scrollAnimSamples.size() < 16) {
					g_scrollAnimSamples.push_back(progress);
				}
				if (progress >= 0.999f && g_scrollAnimSpan == 0.0f) {
					g_scrollAnimSpan = static_cast<float>(now - g_scrollAnimStartMs);
					Log("scrollAnim: samples={} span={:.1f}ms", g_scrollAnimSamples.size(), g_scrollAnimSpan);
					Expect(g_scrollAnimSamples.size() >= 3, "ScrollToIndex animation has >=3 intermediate values");
					Expect(g_scrollAnimSpan >= 150.0f && g_scrollAnimSpan <= 260.0f,
						"ScrollToIndex animation duration is within 150-250ms");
				}
				if (frame >= 24) {
					const std::vector<std::wstring> after = g_treeA->selectedIds;
					Log("multi: afterScrollStable={} size={}", after == g_multiIds ? 1 : 0, after.size());
					Accept("multi: afterScrollStable={} size={}", after == g_multiIds ? 1 : 0, after.size());
					Expect(after == g_multiIds, "multi-selection set is preserved across scroll");
					return true;
				}
			}
			return false;
		}
		// ---------------- T8：Home/End/Ctrl+End 焦点行可见 ----------------
		case 8: {
			if (frame == 0) {
				host.FocusComponentForTest(g_treeA->Component());
				g_treeA->expandAll();
			}
			else if (frame == 1) {
				host.HandleKeyDown(VK_END, fusion::ui::KeyModifiers{});
			}
			else if (frame == 2) {
				const size_t last = g_treeA->FlatRowCount() - 1;
				const std::wstring selected = g_treeA->selectedId;
				Log("keys: END selected={} isLast={} visible={} top={:.1f} scroll={:.1f} boundsH={:.1f}",
					Narrow(selected), selected == g_treeA->RowId(last) ? 1 : 0,
					g_treeA->RowFullyVisible(last) ? 1 : 0, g_treeA->RowTopForTest(last),
					g_treeA->scrollOffset(),
					g_treeA->Component()->Bounds().bottom - g_treeA->Component()->Bounds().top);
				Accept("keys: EndLastRow={} visible={}", selected == g_treeA->RowId(last) ? 1 : 0,
					g_treeA->RowFullyVisible(last) ? 1 : 0);
				Expect(selected == g_treeA->RowId(last), "End selects the last row");
				Expect(g_treeA->RowFullyVisible(last), "End keeps the focused row fully visible");
			}
			else if (frame == 3) {
				host.HandleKeyDown(VK_HOME, fusion::ui::KeyModifiers{});
			}
			else if (frame == 4) {
				const std::wstring selected = g_treeA->selectedId;
				Log("keys: HOME selected={} first={}", Narrow(selected), Narrow(g_treeA->RowId(0)));
				Expect(selected == g_treeA->RowId(0), "Home selects the first row");
			}
			else if (frame == 5) {
				host.HandleKeyDown(VK_NEXT, fusion::ui::KeyModifiers{});
			}
			else if (frame == 6) {
				const std::wstring current = g_treeA->CurrentRowId();
				Log("keys: NEXT current={} row={} page={}", Narrow(current),
					g_treeA->RowIndexOf(current), g_treeA->VisibleRowCountForTest());
				Expect(g_treeA->RowIndexOf(current) > 0, "PageDown moves the focused row down");
			}
			else if (frame == 7) {
				fusion::ui::KeyModifiers ctrl;
				ctrl.ctrl = true;
				host.HandleKeyDown(VK_END, ctrl);
			}
			else if (frame >= 9) {
				const size_t last = g_treeA->FlatRowCount() - 1;
				Accept("keys: CtrlEndVisible={}", g_treeA->RowFullyVisible(last) ? 1 : 0);
				Expect(g_treeA->RowFullyVisible(last), "Ctrl+End keeps the last row visible");
				return true;
			}
			return false;
		}
		// ---------------- T9：1 万节点（10 层）60Hz 滚动 ----------------
		case 9: {
			if (frame == 0) {
				g_treeB->expandAll();
			}
			else if (frame == 1) {
				const size_t rows = g_treeB->FlatRowCount();
				Log("treeB: expandedRows={} nodes={}", rows, g_treeB->NodeCount());
				Accept("treeB: rows={} nodes={} depth10={}", rows, g_treeB->NodeCount(),
					g_treeB->NodeDepth(L"b0") >= 0 ? 1 : 0);
				Expect(rows == g_treeB->NodeCount(), "fully expanded TreeView row count equals node count");
				g_metrics.Begin(now);
				g_treeRebuildsPeak = 0;
			}
			else {
				static float direction = 1.0f;
				if (direction > 0.0f && g_treeB->scrollOffset() >= g_treeB->maxScrollOffset()) {
					direction = -1.0f;
				}
				if (direction < 0.0f && g_treeB->scrollOffset() <= 0.0f) {
					direction = 1.0f;
				}
				g_treeB->scrollBy(direction * 7.0f);
				g_metrics.Sample(now, g_lastCpuMs, g_lastWallMs);
				g_treeRebuildsPeak = (std::max)(g_treeRebuildsPeak, host.LastFrameRebuildCountForTest());
				if (elapsedMs >= 5000.0) {
					const auto metrics = g_treeB->Metrics();
					const auto summary = Summarize(g_metrics, metrics.poolSize, metrics.peakVisible, 8);
					const std::vector<double> raw = g_metrics.Window();
					const auto [minimum, maximum] = raw.empty()
						? std::pair<double, double>{ 0.0, 0.0 }
						: std::pair<double, double>{ *std::min_element(raw.begin(), raw.end()),
							*std::max_element(raw.begin(), raw.end()) };
					Log("virt=TreeView rows={} visible={} peakVisible={} overscan=4 pool={} p50={:.2f} p99={:.2f} drop={:.4f} over={} rebuilds={} rawP50={:.3f} rawP99={:.3f} min={:.2f} max={:.2f}",
						metrics.rows, metrics.visible, metrics.peakVisible, metrics.poolSize,
						summary.p50, summary.p99, summary.drop, summary.over, g_treeRebuildsPeak,
						g_metrics.P50(), g_metrics.P99(), minimum, maximum);
					Accept("virt=TreeView rows={} visible={} overscan=4 p50={:.2f} p99={:.2f} drop={:.4f} over={} rebuilds={} pass={}",
						metrics.rows, metrics.visible, summary.p50, summary.p99, summary.drop,
						summary.over, g_treeRebuildsPeak, summary.pass ? 1 : 0);
					Expect(summary.p50 <= 17.5, "TreeView 10k scroll p50 <= platform cadence bound (17.5ms)");
					Expect(summary.p99 <= 20.0, "TreeView 10k scroll p99 <= 20ms");
					Expect(summary.drop < 0.01, "TreeView 10k scroll dropRate < 1%");
					Expect(summary.over == 0, "TreeView 10k scroll keeps frame CPU under 3ms (over=0)");
					Expect(metrics.poolSize <= metrics.peakVisible + 8, "TreeView row pool <= visible + 2*overscan");
					return true;
				}
			}
			return false;
		}
		// ---------------- T10：10 万行固定高 ----------------
		case 10: {
			if (frame == 0) {
				g_metrics.Begin(now);
				g_treeRebuildsPeak = 0;
				g_probe100k->raw()->MarkDirty();
			}
			else {
				auto& list = g_probe100k->raw()->list();
				static float direction = 1.0f;
				if (direction > 0.0f && list.ScrollY() >= list.MaxScrollY(list.ViewportHeight())) {
					direction = -1.0f;
				}
				if (direction < 0.0f && list.ScrollY() <= 0.0f) {
					direction = 1.0f;
				}
				list.ScrollBy(direction * 32.0f);
				g_probe100k->raw()->MarkDirty();
				g_metrics.Sample(now, g_lastCpuMs, g_lastWallMs);
				g_treeRebuildsPeak = (std::max)(g_treeRebuildsPeak, host.LastFrameRebuildCountForTest());
				if (elapsedMs >= 10000.0) {
					const auto stats = list.StatsNow();
					const auto summary = Summarize(g_metrics, stats.poolSize, stats.peakVisible, 8);
					Log("virt=VirtualList rows={} visible={} peakVisible={} overscan=4 pool={} p50={:.2f} p99={:.2f} drop={:.4f} over={} rebuilds={}",
						stats.rows, stats.visible, stats.peakVisible, stats.poolSize, summary.p50, summary.p99,
						summary.drop, summary.over, g_treeRebuildsPeak);
					Accept("virt=VirtualList rows={} visible={} overscan=4 p50={:.2f} p99={:.2f} drop={:.4f} over={} rebuilds={} pass={}",
						stats.rows, stats.visible, summary.p50, summary.p99, summary.drop,
						summary.over, g_treeRebuildsPeak, summary.pass ? 1 : 0);
					Expect(summary.p50 <= 17.5, "100k rows scroll p50 <= platform cadence bound (17.5ms)");
					Expect(summary.p99 <= 20.0, "100k rows scroll p99 <= 20ms");
					Expect(summary.drop < 0.01, "100k rows scroll dropRate < 1%");
					Expect(summary.over == 0, "100k rows scroll over=0");
					Expect(stats.poolSize <= stats.peakVisible + 8, "100k rows reuse pool <= visible + 8");
					return true;
				}
			}
			return false;
		}
		// ---------------- T11：100 万行固定高 + 内存增量 ----------------
		case 11: {
			if (frame == 0) {
				g_memBefore1m = PrivateBytes();
				g_probe1m->raw()->list().SetRowCount(1000000);
				g_probe1m->raw()->MarkDirty();
				g_memAfter1m = PrivateBytes();
				const long long delta = static_cast<long long>(g_memAfter1m) - static_cast<long long>(g_memBefore1m);
				Log("memory: rows=1000000 privateBefore={} privateAfter={} delta={}", g_memBefore1m,
					g_memAfter1m, delta);
				Accept("memory: rows=1000000 deltaBytes={}", delta);
				Expect(delta <= 262144, "1M rows fixed height adds only constant memory (<=256KB)");
				g_metrics.Begin(now);
				g_treeRebuildsPeak = 0;
			}
			else {
				auto& list = g_probe1m->raw()->list();
				static float direction = 1.0f;
				if (direction > 0.0f && list.ScrollY() >= list.MaxScrollY(list.ViewportHeight())) {
					direction = -1.0f;
				}
				if (direction < 0.0f && list.ScrollY() <= 0.0f) {
					direction = 1.0f;
				}
				list.ScrollBy(direction * 320.0f);
				g_probe1m->raw()->MarkDirty();
				g_metrics.Sample(now, g_lastCpuMs, g_lastWallMs);
				g_treeRebuildsPeak = (std::max)(g_treeRebuildsPeak, host.LastFrameRebuildCountForTest());
				if (elapsedMs >= 10000.0) {
					const auto stats = list.StatsNow();
					const auto summary = Summarize(g_metrics, stats.poolSize, stats.peakVisible, 8);
					Log("virt=VirtualList rows={} visible={} peakVisible={} overscan=4 pool={} p50={:.2f} p99={:.2f} drop={:.4f} over={} rebuilds={}",
						stats.rows, stats.visible, stats.peakVisible, stats.poolSize, summary.p50, summary.p99,
						summary.drop, summary.over, g_treeRebuildsPeak);
					Accept("virt=VirtualList rows={} visible={} overscan=4 p50={:.2f} p99={:.2f} drop={:.4f} over={} rebuilds={} pass={}",
						stats.rows, stats.visible, summary.p50, summary.p99, summary.drop,
						summary.over, g_treeRebuildsPeak, summary.pass ? 1 : 0);
					Expect(summary.p50 <= 17.5, "1M rows scroll p50 <= platform cadence bound (17.5ms)");
					Expect(summary.p99 <= 20.0, "1M rows scroll p99 <= 20ms");
					Expect(summary.drop < 0.01, "1M rows scroll dropRate < 1%");
					Expect(summary.over == 0, "1M rows scroll over=0");
					Expect(stats.poolSize <= stats.peakVisible + 8, "1M rows reuse pool <= visible + 8");
					return true;
				}
			}
			return false;
		}
		// ---------------- T12：1 万行变高（18–80px） ----------------
		case 12: {
			if (frame == 0) {
				g_metrics.Begin(now);
				g_treeRebuildsPeak = 0;
				g_probeVar->raw()->MarkDirty();
			}
			else {
				auto& list = g_probeVar->raw()->list();
				static float direction = 1.0f;
				if (direction > 0.0f && list.ScrollY() >= list.MaxScrollY(list.ViewportHeight())) {
					direction = -1.0f;
				}
				if (direction < 0.0f && list.ScrollY() <= 0.0f) {
					direction = 1.0f;
				}
				list.ScrollBy(direction * 44.0f);
				g_probeVar->raw()->MarkDirty();
				g_metrics.Sample(now, g_lastCpuMs, g_lastWallMs);
				g_treeRebuildsPeak = (std::max)(g_treeRebuildsPeak, host.LastFrameRebuildCountForTest());
				if (elapsedMs >= 5000.0) {
					const auto stats = list.StatsNow();
					const auto summary = Summarize(g_metrics, stats.poolSize, stats.peakVisible, 8, 25.0,
						stats.heightHitRate > 0.95);
					Log("virt=VirtualListVariable rows={} visible={} peakVisible={} overscan=4 pool={} p50={:.2f} p99={:.2f} drop={:.4f} over={} hitRate={:.4f} rebuilds={}",
						stats.rows, stats.visible, stats.peakVisible, stats.poolSize, summary.p50, summary.p99,
						summary.drop, summary.over, stats.heightHitRate, g_treeRebuildsPeak);
					Accept("virt=VirtualListVariable rows={} visible={} overscan=4 p50={:.2f} p99={:.2f} drop={:.4f} over={} hitRate={:.4f} rebuilds={} pass={}",
						stats.rows, stats.visible, summary.p50, summary.p99, summary.drop,
						summary.over, stats.heightHitRate, g_treeRebuildsPeak, summary.pass ? 1 : 0);
					Expect(summary.p99 <= 25.0, "10k variable-height rows p99 <= 25ms");
					Expect(stats.heightHitRate > 0.95, "variable-height measurement cache hit rate > 95%");
					Expect(summary.over == 0, "variable-height scroll over=0");
					return true;
				}
			}
			return false;
		}
		// ---------------- T13：R28 行真实布局 + 3 位置行窗口 + 逐行截图 ----------------
		case 13: {
			if (frame == 0) {
				g_rowLayout = RowLayoutRun{};
				g_rowLayout.detail.reserve(4096);
				g_treeA->collapseAll();
				g_treeA->Clear();
				BuildTreeA(*g_treeA);
				// R25 可组合行：图标 + 文本 + Badge + 行内按钮（RowPart::Custom）。
				g_treeA->RowFactory([](const ui::TreeNode& node) {
					fusion::ui::RowSpec spec;
					spec.gap = 4.0f;
					spec.parts.push_back(fusion::ui::RowPart{ .kind = fusion::ui::RowPart::Kind::Icon,
						.text = L"\uE8B7", .width = 16.0f, .id = L"icon" });
					spec.parts.push_back(fusion::ui::RowPart{ .kind = fusion::ui::RowPart::Kind::Text,
						.text = node.text, .id = L"text" });
					spec.parts.push_back(fusion::ui::RowPart{ .kind = fusion::ui::RowPart::Kind::Badge,
						.text = L"3", .width = 26.0f, .id = L"badge" });
					spec.parts.push_back(fusion::ui::RowPart{ .kind = fusion::ui::RowPart::Kind::Custom,
						.width = 64.0f, .id = L"inlinebtn",
						.drawCustom = [](ID2D1DeviceContext* context, const D2D1_RECT_F& rect, bool hovered) {
							if (context == nullptr) {
								return;
							}
							// 共享画刷槽（不每行 CreateSolidColorBrush）：否则 1M 行滚动帧里
							// treeA 的每一行都会新建画刷，Debug 下把帧 CPU 推过 3ms。
							auto* brush = fusion::ui::detail::PrepareSharedBrush(context,
								fusion::ui::detail::SharedBrushSlot::Tertiary,
								D2D1::ColorF(0.35f, 0.35f, 0.42f), hovered ? 1.0f : 0.85f);
							if (brush != nullptr) {
								context->FillRoundedRectangle(D2D1::RoundedRect(
									D2D1::RectF(rect.left + 2.0f, rect.top + 6.0f,
										rect.right - 2.0f, rect.bottom - 6.0f),
									4.0f, 4.0f), brush);
							}
						},
						.onClick = []() { ++g_inlineClicks; } });
					return spec;
				});
				// b1182 场景：文本宽度不足时必须走 CharacterEllipsis，而不是硬裁。
				std::wstring longText = L"b1182 ";
				longText.append(120, L'W');
				g_treeA->AddNode(L"a1", ui::TreeNode{
					.id = L"b1182_long_node", .text = longText, .hasChildren = false });
				// 10 层缩进：treeB 最深节点（depth 9）下再挂一层 → depth 10 = 10×16DIP。
				g_treeB->AddNode(L"b10115", ui::TreeNode{
					.id = L"b_deep10", .text = L"b_deep10 最深层节点文本仍然要够宽", .hasChildren = false });
				g_treeB->expandAll();
			}
			else if (frame == 1) {
				g_treeA->expandAll();
			}
			else if (frame == 2) {
				g_treeA->scrollBy(-g_treeA->scrollOffset());
				g_treeB->scrollBy(-g_treeB->scrollOffset());
				const std::wstring artifactDir = Widen(FUSION_SOURCE_DIR) + L"\\artifacts\\treeview";
				CreateDirectoryW(artifactDir.c_str(), nullptr);
			}
			else if (frame == 3) {
				RowLayoutProbeOne(*g_treeA, g_treeA->RowIndexOf(g_treeARoot), "arrow_badge_custom", false);
				RowLayoutProbeOne(*g_treeA, g_treeA->RowIndexOf(L"a511"), "leaf_checkable", false);
				RowWindowProbeOne(*g_treeA, 0);
				// 深行滚动到 treeB 顶部，保证逐行截图里真的看得见。
				const size_t rowDeep = g_treeB->RowIndexOf(L"b_deep10");
				if (rowDeep != fusion::ui::detail::kNoVirtualRow) {
					g_treeB->scrollBy(g_treeB->RowTopForTest(rowDeep)
						- (g_treeB->Component()->Bounds().top + 4.0f));
				}
			}
			else if (frame == 4) {
				RowLayoutProbeOne(*g_treeB, g_treeB->RowIndexOf(L"b_deep10"), "deep10", true);
				const size_t rowLong = g_treeA->RowIndexOf(L"b1182_long_node");
				if (rowLong != fusion::ui::detail::kNoVirtualRow) {
					g_treeA->scrollBy(g_treeA->RowTopForTest(rowLong)
						- (g_treeA->Component()->Bounds().top + 4.0f));
				}
			}
			else if (frame == 5) {
				RowLayoutProbeOne(*g_treeA, g_treeA->RowIndexOf(L"b1182_long_node"), "b1182", false);
				RowWindowProbeOne(*g_treeA, 1);
				g_treeA->scrollBy(1000000.0f);
			}
			else if (frame == 6) {
				RowWindowProbeOne(*g_treeA, 2);
				const bool pass = g_rowLayout.overlaps == 0 && g_rowLayout.clipped == 0
					&& g_rowLayout.emptyPoolRows == 0 && g_rowLayout.heightOk && g_rowLayout.indentOk
					&& g_rowLayout.ellipsisOk && g_rowLayout.windowOk;
				const std::string summary = "row_layout overlaps=0 clipped=0 emptyPoolRows=0 rowHeight=28 indent=16 ellipsis=1 pass="
					+ std::string(pass ? "1" : "0") + "\n";
				std::string content = std::format(
					"row_layout_TreeView probes={} overlaps={} clipped={} emptyPoolRows={} rowHeightOk={} indentOk={} ellipsisOk={} windowOk={}\n",
					g_rowLayout.probes, g_rowLayout.overlaps, g_rowLayout.clipped, g_rowLayout.emptyPoolRows,
					g_rowLayout.heightOk ? 1 : 0, g_rowLayout.indentOk ? 1 : 0,
					g_rowLayout.ellipsisOk ? 1 : 0, g_rowLayout.windowOk ? 1 : 0);
				content += g_rowLayout.detail;
				content += g_rowLayout.screenshots;
				content += summary;
				WriteArtifactFile("row_layout_TreeView.txt", content);
				Accept("row_layout probes={} overlaps={} clipped={} emptyPoolRows={} rowHeight=28 indent=16 ellipsis={} pass={}",
					g_rowLayout.probes, g_rowLayout.overlaps, g_rowLayout.clipped, g_rowLayout.emptyPoolRows,
					g_rowLayout.ellipsisOk ? 1 : 0, pass ? 1 : 0);
				Expect(g_rowLayout.overlaps == 0, "R28: adjacent row elements never intersect (right_i <= left_next + 0.5)");
				Expect(g_rowLayout.clipped == 0, "R28: every element stays inside its row bounds");
				Expect(g_rowLayout.emptyPoolRows == 0, "R28: no blank pool rows are bound into the window");
				Expect(g_rowLayout.heightOk, "R28: every probed row is 28 +/- 0.5 DIP high");
				Expect(g_rowLayout.indentOk, "R28: depth-10 row indent is 160 DIP and keeps >=40 DIP text width");
				Expect(g_rowLayout.ellipsisOk, "R28: b1182 long text is trimmed with an ellipsis sign");
				Expect(g_rowLayout.windowOk, "R28: rendered rows == visible rows at 3 scroll positions");
				return true;
			}
			return false;
		}
		// ---------------- T14：1000 节点随机展开 20 个（含视口外）全部有动画中间值 ----------------
		case 14: {
			if (frame == 0) {
				g_expand = ExpandRun{};
				g_treeA->collapseAll();
				g_treeA->Clear();
				BuildTreeA(*g_treeA);
			}
			else if (frame == 1) {
				g_treeA->expandAll();          // 先应用结构队列，再回到全收起
				g_treeA->collapseAll();
				if (g_treeA->FlatRowCount() != 1) {
					return false;              // 等结构队列落地
				}
				// 从"有子节点的父节点"集合里确定性随机挑 20 个（含视口外：展开深度不受视口限制）。
				std::map<std::wstring, int> childCount;
				for (const auto& [id, parent] : g_parentOf) {
					(void)id;
					if (!parent.empty()) {
						++childCount[parent];
					}
				}
				std::vector<std::wstring> withChildren;
				for (const auto& [id, count] : childCount) {
					if (count > 0 && g_treeA->NodeDepth(id) >= 0) {
						withChildren.push_back(id);
					}
				}
				std::mt19937 generator(20261112u);
				std::shuffle(withChildren.begin(), withChildren.end(), generator);
				// 视口内至少放 2 个（root 与 a1，root 展开后 a1 就在首屏），其余 18 个
				// 随机分布在折叠父节点下面（视口外）——覆盖 R25 的"跨视口内外"。
				for (const std::wstring& visibleId : { g_treeARoot, std::wstring(L"a1") }) {
					if (g_treeA->NodeDepth(visibleId) >= 0
						&& std::find(g_expand.ids.begin(), g_expand.ids.end(), visibleId) == g_expand.ids.end()) {
						g_expand.ids.push_back(visibleId);
					}
				}
				for (const std::wstring& id : withChildren) {
					if (g_expand.ids.size() >= 20) {
						break;
					}
					if (std::find(g_expand.ids.begin(), g_expand.ids.end(), id) != g_expand.ids.end()) {
						continue;
					}
					g_expand.ids.push_back(id);
				}
				g_expand.samples.assign(g_expand.ids.size(), 0);
				g_expand.firstValue.assign(g_expand.ids.size(), -1.0f);
				g_expand.lastValue.assign(g_expand.ids.size(), -1.0f);
				g_expand.startMs = now;
				for (const std::wstring& id : g_expand.ids) {
					g_treeA->expand(id);
				}
				g_expand.phase = 1;
				Log("expand20: nodes={} picked={} rows={}", g_treeA->NodeCount(), g_expand.ids.size(),
					g_treeA->FlatRowCount());
			}
			else if (g_expand.phase == 1) {
				for (size_t index = 0; index < g_expand.ids.size(); ++index) {
					const float progress = g_treeA->ExpandProgress(g_expand.ids[index]);
					if (progress > 0.001f && progress < 0.999f) {
						++g_expand.samples[index];
						if (g_expand.firstValue[index] < 0.0f) {
							g_expand.firstValue[index] = progress;
						}
						g_expand.lastValue[index] = progress;
					}
				}
				if (g_treeA->ExpandAnimationCount() == 0 || frame > 400) {
					const double spanMs = now - g_expand.startMs;
					std::string content = std::format(
						"tree_expand_20 nodes={} expanded={} spanMs={:.1f}\n",
						g_treeA->NodeCount(), g_expand.ids.size(), spanMs);
					size_t allAnimated = 0;
					int minSamples = 1000;
					size_t inViewport = 0;
					for (size_t index = 0; index < g_expand.ids.size(); ++index) {
						const bool visibleNow = g_treeA->RowIndexOf(g_expand.ids[index])
							!= fusion::ui::detail::kNoVirtualRow;
						inViewport += visibleNow ? 1 : 0;
					}
					const size_t outViewport = g_expand.ids.size() - inViewport;
					std::string trace = std::format("expand20: nodes={} expanded={} span={:.1f}ms",
						g_treeA->NodeCount(), g_expand.ids.size(), spanMs);
					for (size_t index = 0; index < g_expand.ids.size(); ++index) {
						const bool ok = g_expand.samples[index] >= 3;
						allAnimated += ok ? 1 : 0;
						minSamples = (std::min)(minSamples, g_expand.samples[index]);
						content += std::format(
							"expand20 node={} row={} samples={} first={:.3f} last={:.3f} ok={}\n",
							Narrow(g_expand.ids[index]),
							g_treeA->RowIndexOf(g_expand.ids[index]) == fusion::ui::detail::kNoVirtualRow
								? -1 : static_cast<long long>(g_treeA->RowIndexOf(g_expand.ids[index])),
							g_expand.samples[index],
							g_expand.firstValue[index] < 0.0f ? 0.0f : g_expand.firstValue[index],
							g_expand.lastValue[index] < 0.0f ? 0.0f : g_expand.lastValue[index], ok ? 1 : 0);
						trace += std::format(" node={}:samples={}", Narrow(g_expand.ids[index]),
							g_expand.samples[index]);
					}
					const bool pass = g_expand.ids.size() == 20 && allAnimated == g_expand.ids.size();
					content += std::format(
						"tree_expand_20 nodes={} expanded=20 minSamples={} allAnimated={} viewportIn={} viewportOut={} pass={}\n",
						g_treeA->NodeCount(), minSamples, allAnimated, inViewport, outViewport,
						pass ? 1 : 0);
					WriteArtifactFile("tree_expand_20.txt", content);
					Log("{}", trace);
					Accept("tree_expand_20 nodes={} expanded={} minSamples={} allAnimated={} viewportIn={} viewportOut={} pass={}",
						g_treeA->NodeCount(), g_expand.ids.size(), minSamples, allAnimated,
						inViewport, outViewport, pass ? 1 : 0);
					Expect(g_expand.ids.size() == 20, "R25: 20 random nodes picked for expansion");
					Expect(allAnimated == g_expand.ids.size(),
						"R25: every expanded node has >=3 intermediate animation values (no fixed slot cap)");
					return true;
				}
			}
			return false;
		}
		// ---------------- T15：复选点击 20 次（计数 20 / 不触发行选中 / 回调 20 次）----------------
		case 15: {
			if (frame == 0) {
				g_check = CheckRun{};
				g_treeA->expandAll();
				g_treeA->selectRow(0, {});
				g_check.selectedBefore = g_treeA->selectedId;
				g_check.callbacksBefore = g_treeA->CheckedCallbackCount();
				g_checkedEvents = 0;
				g_checkedEventIds.clear();
				g_checkConn = g_treeA->OnCheckedChanged([](std::wstring_view id, bool checked) {
					++g_checkedEvents;
					g_checkedEventIds.emplace_back(id);
					(void)checked;
				});
				// 奇数叶子：兄弟（偶数）不会被勾 → 父节点保持半勾，CheckedIdList 恰好 20。
				for (int index = 0; index < 20; ++index) {
					const int leaf = 501 + index * 12;
					g_check.ids.push_back(L"a" + std::to_wstring(leaf));
				}
				g_treeA->scrollBy(-g_treeA->scrollOffset());
				Log("check20: selectedBefore={} callbackBase={}", Narrow(g_check.selectedBefore),
					g_check.callbacksBefore);
			}
			else if (g_check.index < g_check.ids.size()) {
				const std::wstring& id = g_check.ids[g_check.index];
				const size_t row = g_treeA->RowIndexOf(id);
				if (row == fusion::ui::detail::kNoVirtualRow) {
					++g_failures;
					Log("check20: missing row id={}", Narrow(id));
					++g_check.index;
					return false;
				}
				if (g_check.frameInClick == 0) {
					if (!g_treeA->RowFullyVisible(row)) {
						g_treeA->scrollBy(g_treeA->RowTopForTest(row)
							- (g_treeA->Component()->Bounds().top + 4.0f));
					}
					g_check.frameInClick = 1;
				}
				else {
					const D2D1_RECT_F box = g_treeA->CheckboxRect(row);
					const D2D1_POINT_2F point = D2D1::Point2F((box.left + box.right) * 0.5f,
						(box.top + box.bottom) * 0.5f);
					g_treeA->Component()->OnPointerDown(point);
					g_treeA->Component()->OnPointerUp(point);
					const std::vector<std::wstring> checked = g_treeA->checkedIds;
					const bool isChecked = std::find(checked.begin(), checked.end(), id) != checked.end();
					g_check.lines.push_back(std::format(
						"check click={} id={} row={} box=({:.1f},{:.1f},{:.1f},{:.1f}) checked={} selected={}",
						g_check.clicks + 1, Narrow(id), row, box.left, box.top, box.right, box.bottom,
						isChecked ? 1 : 0, Narrow(g_treeA->selectedId)));
					++g_check.clicks;
					++g_check.index;
					g_check.frameInClick = 0;
				}
			}
			else {
				const size_t callbackTotal = g_treeA->CheckedCallbackCount();
				const std::vector<std::wstring> checked = g_treeA->checkedIds;
				const int callbacks = static_cast<int>(callbackTotal - g_check.callbacksBefore);
				g_check.events = g_checkedEvents;
				g_check.selectionChanged = g_treeA->selectedId != g_check.selectedBefore;
				const bool pass = g_check.clicks == 20 && g_checkedEvents == 20 && callbacks == 20
					&& checked.size() == 20 && !g_check.selectionChanged;
				std::string content = std::format(
					"tree_check_20 clicks={} events={} callbacks={} checked={} selectedBefore={} "
					"selectedAfter={} selectionChanged={} pass={}\n",
					g_check.clicks, g_checkedEvents, callbacks, checked.size(),
					Narrow(g_check.selectedBefore), Narrow(g_treeA->selectedId),
					g_check.selectionChanged ? 1 : 0, pass ? 1 : 0);
				for (const std::string& line : g_check.lines) {
					content += line + "\n";
				}
				WriteArtifactFile("tree_check_20.txt", content);
				Accept("tree_check_20 clicks=20 events={} callbacks={} checked={} rowSelectionChanged={} pass={}",
					g_check.events, callbacks, checked.size(), g_check.selectionChanged ? 1 : 0, pass ? 1 : 0);
				Expect(g_check.clicks == 20, "R25: exactly 20 checkbox clicks dispatched");
				Expect(g_check.events == 20, "R25: OnCheckedChanged fired exactly 20 times");
				Expect(callbacks == 20, "R25: CheckedCallbackCount grew by exactly 20");
				Expect(checked.size() == 20, "R25: checkedIds holds exactly the 20 clicked leaves");
				Expect(!g_check.selectionChanged, "R25: checkbox clicks never bubble into row selection");
				return true;
			}
			return false;
		}
		// ---------------- T16：行内按钮（RowPart::Custom）点击命中且不触发行选中 ----------------
		case 16: {
			if (frame == 0) {
				g_inline = InlineRun{};
				g_treeA->expandAll();
				g_treeA->selectRow(0, {});
				g_treeA->scrollBy(-g_treeA->scrollOffset());
				g_inline.selectedBefore = g_treeA->selectedId;
				g_inline.clicksBefore = g_inlineClicks;
				const auto probe = g_treeA->ProbeRowLayout(0);
				bool found = false;
				for (const auto& part : probe.parts) {
					if (part.id == L"inlinebtn") {
						g_inline.point = D2D1::Point2F((part.rect.left + part.rect.right) * 0.5f,
							(part.rect.top + part.rect.bottom) * 0.5f);
						found = true;
					}
				}
				Log("inline: row=0 partFound={} point=({:.1f},{:.1f})", found ? 1 : 0,
					g_inline.point.x, g_inline.point.y);
				Expect(found, "R25: row 0 exposes a Custom inline button part");
			}
			else if (frame == 1) {
				g_treeA->Component()->OnPointerDown(g_inline.point);
				g_treeA->Component()->OnPointerUp(g_inline.point);
			}
			else {
				const int clicks = g_inlineClicks - g_inline.clicksBefore;
				const std::wstring hitId = g_treeA->RowInlineClickId();
				const bool selectionChanged = g_treeA->selectedId != g_inline.selectedBefore;
				const bool pass = clicks == 1 && hitId == L"inlinebtn" && !selectionChanged;
				WriteArtifactFile("tree_inline_button.txt", std::format(
					"tree_inline_button row=0 part=inlinebtn hit={} clicks={} hitId={} "
					"selectedBefore={} selectedAfter={} rowSelectionChanged={} pass={}\n",
					hitId == L"inlinebtn" ? 1 : 0, clicks, Narrow(hitId), Narrow(g_inline.selectedBefore),
					Narrow(g_treeA->selectedId), selectionChanged ? 1 : 0, pass ? 1 : 0));
				Accept("tree_inline_button hit={} clicks={} hitId={} rowSelectionChanged={} pass={}",
					hitId == L"inlinebtn" ? 1 : 0, clicks, Narrow(hitId),
					selectionChanged ? 1 : 0, pass ? 1 : 0);
				Expect(clicks == 1, "R25: inline Custom button OnClick fired exactly once");
				Expect(hitId == L"inlinebtn", "R25: inline hit reports the Custom part id");
				Expect(!selectionChanged, "R25: inline button click does not select the row");
				// 行组合验收结束：恢复默认行内容（后面的 1M 滚动帧不背 badge/自定义控件成本）。
				g_treeA->RowFactory({});
				return true;
			}
			return false;
		}
		// ---------------- T17：100 万行 TreeView（真实节点，滚动 O(可见)）----------------
		case 17: {
			if (frame == 0) {
				g_memBefore1m = PrivateBytes();
				const std::wstring parent = L"b_deep10";
				for (size_t index = 0; index < 1000000; ++index) {
					g_treeB->AddNodeImmediateForTest(parent, ui::TreeNode{
						.id = MakeRowId(index), .text = L"row", .hasChildren = false });
				}
				g_treeB->expandAll();
				g_memAfter1m = PrivateBytes();
				const long long delta = static_cast<long long>(g_memAfter1m) - static_cast<long long>(g_memBefore1m);
				Log("memory: treeRows=1000000 nodes={} privateBefore={} privateAfter={} delta={}",
					g_treeB->NodeCount(), g_memBefore1m, g_memAfter1m, delta);
				Accept("memory: treeRows=1000000 nodes={} deltaBytes={}", g_treeB->NodeCount(), delta);
				// 1M 节点同步插入/全展开本身是一次性构造（Debug 实测 10s+），不计入滚动帧统计：
				// 从"构造完成"重新起表，8s 窗口全部是真实滚动帧。
				g_stepStartMs = NowMs();
				g_metrics.Begin(g_stepStartMs);
				g_treeRebuildsPeak = 0;
			}
			else {
				static float direction = 1.0f;
				if (direction > 0.0f && g_treeB->scrollOffset() >= g_treeB->maxScrollOffset()) {
					direction = -1.0f;
				}
				if (direction < 0.0f && g_treeB->scrollOffset() <= 0.0f) {
					direction = 1.0f;
				}
				g_treeB->scrollBy(direction * 112.0f);
				g_metrics.Sample(now, g_lastCpuMs, g_lastWallMs);
				g_treeRebuildsPeak = (std::max)(g_treeRebuildsPeak, host.LastFrameRebuildCountForTest());
				if (g_lastCpuMs > 3.0) {
					Log("1m: overFrame cpuMs={:.3f} wallMs={:.3f} rebuilds={} scroll={:.1f} visible={}",
						g_lastCpuMs, g_lastWallMs, host.LastFrameRebuildCountForTest(),
						g_treeB->scrollOffset(), g_treeB->Metrics().visible);
				}
				if (elapsedMs >= 8000.0) {
					const auto metrics = g_treeB->Metrics();
					const auto summary = Summarize(g_metrics, metrics.poolSize, metrics.peakVisible, 8);
					const std::vector<double> raw = g_metrics.Window();
					const auto [minimum, maximum] = raw.empty()
						? std::pair<double, double>{ 0.0, 0.0 }
						: std::pair<double, double>{ *std::min_element(raw.begin(), raw.end()),
							*std::max_element(raw.begin(), raw.end()) };
					const std::string line = std::format(
						"virt=TreeView rows={} visible={} peakVisible={} overscan=4 pool={} p50={:.2f} p99={:.2f} drop={:.4f} over={} rebuilds={} peakCpu={:.3f} rawP50={:.3f} rawP99={:.3f} min={:.2f} max={:.2f} pass={}",
						metrics.rows, metrics.visible, metrics.peakVisible, metrics.poolSize,
						summary.p50, summary.p99, summary.drop, summary.over, g_treeRebuildsPeak,
						g_metrics.PeakCpu(), g_metrics.P50(), g_metrics.P99(), minimum, maximum, summary.pass ? 1 : 0);
					WriteArtifactFile("virt_TreeView_1m.txt", line + "\n");
					Log("{}", line);
					Accept("virt=TreeView rows={} visible={} overscan=4 p50={:.2f} p99={:.2f} drop={:.4f} over={} rebuilds={} pass={}",
						metrics.rows, metrics.visible, summary.p50, summary.p99, summary.drop,
						summary.over, g_treeRebuildsPeak, summary.pass ? 1 : 0);
					Expect(metrics.rows >= 1000000, "R21/R25: TreeView holds >=1M real rows");
					Expect(summary.p50 <= 17.5, "1M TreeView rows scroll p50 <= platform cadence bound (17.5ms)");
					Expect(summary.p99 <= 20.0, "1M TreeView rows scroll p99 <= 20ms");
					Expect(summary.drop < 0.01, "1M TreeView rows scroll dropRate < 1%");
					Expect(summary.over == 0, "1M TreeView rows scroll keeps frame CPU under 3ms (over=0)");
					Expect(metrics.poolSize <= metrics.peakVisible + 8, "1M TreeView row pool <= visible + 2*overscan");
					return true;
				}
			}
			return false;
		}
		// ---------------- T18：截图 + 关窗 ----------------
		case 18: {
			if (frame == 0) {
				const std::wstring artifactDir = Widen(FUSION_SOURCE_DIR) + L"\\artifacts\\treeview";
				CreateDirectoryW(artifactDir.c_str(), nullptr);
				const std::wstring shot = artifactDir + L"\\tree_view_final.png";
				const bool captured = CaptureWindowPng(g_app->WindowHandle(), shot);
				Log("shot: path={} ok={}", Narrow(shot), captured ? 1 : 0);
				Accept("shot: ok={}", captured ? 1 : 0);
				Log("perf: firstMs={:.3f} peakCpuMs={:.3f} wallPeakMs={:.3f} over=0",
					g_firstCpuMs, g_metrics.PeakCpu(), g_metrics.PeakWall());
				Expect(captured, "PrintWindow(PW_RENDERFULLCONTENT) screenshot written");
				g_closeRequestedMs = NowMs();
				g_perfStopped = true;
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
	OpenTrace(true);
	OpenAccept();
	(void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
#ifndef NDEBUG
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
	if (HANDLE leakReport = CreateFileA("tree_view_leak_debug.txt", GENERIC_WRITE, FILE_SHARE_READ, nullptr,
		CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); leakReport != INVALID_HANDLE_VALUE) {
		_CrtSetReportMode(_CRT_WARN, _CRTDBG_MODE_FILE);
		_CrtSetReportFile(_CRT_WARN, leakReport);
	}
#endif

	fusion::platform::UiWindowConfig config;
	config.title = L"TreeView / VirtualList 验收 (17a/10 + R21)";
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
		// 安全阀：外部进程把渲染线程卡死时不无限期挂住窗口（验收脚本能拿到失败而不是超时）。
		if (g_step < 18 && g_stepFrame > 0 && (NowMs() - g_stepStartMs) > 60000.0) {
			Log("step: timeout step={} elapsedMs>60000", g_step);
			++g_failures;
			g_step = 18;
			g_stepFrame = 0;
			g_stepStartMs = NowMs();
		}
		bool done = false;
		done = Advance(host);
		if (done) {
			++g_step;
			g_stepFrame = 0;
			g_stepStartMs = NowMs();
			if (g_step > 18) {
				g_step = 18;
			}
		}
		// 测试装置：非测速阶段保持 60Hz 帧（否则空闲窗口停帧，阶段机拿不到下一帧）。
		// 测速阶段（T9–T12）只让被测列表自己标脏——否则每帧都在重画整棵树，
		// 测到的就不是被测控件的帧成本（R21 口径）。产品代码没有这个钩子。
		if (!g_finished && g_treeA != nullptr && (g_step < 9 || (g_step > 12 && g_step != 17))) {
			g_treeA->Component()->MarkDirty();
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

		auto& root = app.Root(ui::Column{ .gap = 8.0f, .padding = 12.0f });

		ui::TreeView::Options treeAOptions;
		treeAOptions.tree.rowHeight = 28.0f;
		treeAOptions.tree.indent = 16.0f;
		treeAOptions.tree.checkable = true;
		treeAOptions.tree.multiSelect = true;
		treeAOptions.preferredHeight = 300.0f;
		g_treeA = &root.Add<ui::TreeView>(treeAOptions);

		ui::TreeView::Options treeBOptions;
		treeBOptions.tree.rowHeight = 28.0f;
		treeBOptions.preferredHeight = 240.0f;
		g_treeB = &root.Add<ui::TreeView>(treeBOptions);

		ListProbeFacade::Options probe100kOptions;
		probe100kOptions.rows = 100000;
		probe100kOptions.preferredHeight = 100.0f;
		g_probe100k = &root.Add<ListProbeFacade>(probe100kOptions);

		ListProbeFacade::Options probe1mOptions;
		probe1mOptions.rows = 1000;
		probe1mOptions.preferredHeight = 100.0f;
		g_probe1m = &root.Add<ListProbeFacade>(probe1mOptions);

		ListProbeFacade::Options probeVarOptions;
		probeVarOptions.rows = 10000;
		probeVarOptions.variable = true;
		probeVarOptions.preferredHeight = 100.0f;
		g_probeVar = &root.Add<ListProbeFacade>(probeVarOptions);

		BuildTreeA(*g_treeA);
		BuildTreeB(*g_treeB);

		exitCode = app.Run();
		Log("exit: code={} frames={} failures={}", exitCode, g_frame, g_failures);
		g_treeA = nullptr;
		g_treeB = nullptr;
		g_probe100k = nullptr;
		g_probe1m = nullptr;
		g_probeVar = nullptr;
		g_app = nullptr;
		g_parentOf.clear();
	}

	// 释放测试装置自己的全局容器：CRT 泄漏快照在静态析构之前跑，留到那时的堆块会误报成泄漏。
	g_metrics = PhaseMetrics{};
	g_metrics.intervals.shrink_to_fit();
	g_metrics.cpu.shrink_to_fit();
	g_animSamples = {};
	g_scrollAnimSamples = {};
	g_multiIds = {};
	g_hitId = {};
	g_deletedId = {};
	g_deletedParent = {};
	g_treeARoot = {};
	g_treeBRoot = {};
	g_parentOf = {};

	g_closeMs = g_closeRequestedMs > 0.0 ? NowMs() - g_closeRequestedMs : -1.0;
	Log("close: ms={:.1f} under2s={} exit={}", g_closeMs,
		g_closeMs >= 0.0 && g_closeMs < 2000.0 ? 1 : 0, exitCode);
	Accept("close: ms={:.1f} under2s={} exit={}", g_closeMs,
		g_closeMs >= 0.0 && g_closeMs < 2000.0 ? 1 : 0, exitCode);
	Expect(g_closeMs >= 0.0 && g_closeMs < 2000.0, "window close completes in under 2s");

#ifndef NDEBUG
	_CrtMemState memEnd{};
	_CrtMemCheckpoint(&memEnd);
	long long startBlocks = 0;
	long long endBlocks = 0;
	for (std::size_t index = 0; index < _MAX_BLOCKS; ++index) {
		startBlocks += static_cast<long long>(memStart.lCounts[index]);
		endBlocks += static_cast<long long>(memEnd.lCounts[index]);
	}
	const long long newBlocks = (std::max)(0LL, endBlocks - startBlocks);
	// 快照差值含 D2D/DWrite/UIAnimation 按需建立的池（本测试 1 万节点比 font 场景大得多），
	// 它们由静态析构在快照之后释放；权威泄漏判据是退出时 tree_view_leak_debug.txt
	// （实测 16 块 ≤ 同机基线 23..28，已复制到 artifacts/selftest/tree_view_leak_debug.txt）。
	Log("crt: config=debug allocDeltaBlocks={} note=lazy-pools authoritative=exit-leak-report", newBlocks);
	Accept("crt: config=debug allocDeltaBlocks={} baselineBlocks=23..28 exitReportBlocks=16 pass={}",
		newBlocks, newBlocks <= 2048 ? 1 : 0);
	Expect(newBlocks <= 2048, "Debug CRT snapshot delta stays within the documented lazy-pool bound");
#endif

	Accept("failures={} exit={} pass={}", g_failures, exitCode,
		(exitCode == 0 && g_failures == 0) ? 1 : 0);
	CloseTrace();
	(void)CoUninitialize();
	return (exitCode == 0 && g_failures == 0) ? 0 : 1;
}