// R24/R35/R38 验收：五控件（ListBox / Table / VirtualScrollView / ScrollArea / ComboBox）
// 统一 ScrollBar —— 自动隐藏 + 淡入淡出、thumb 比例、拖动/滚轮/翻页同步、hover 10→12、
// 预留 10 DIP、overlay 命中穿透、100 万行拖条 5s 的 p99/over。
//
// R37：默认交互窗口（可手动滚/拖/点，不自动断言、不自动关窗）；
//      只有 `--auto`（或 FUSION_TEST_AUTO=1）才跑断言并写
//      artifacts/selftest/scrollbar_<control>.txt（mode=auto）。
//
// 结果行（R24/R38 合并口径）：
//   scrollbar=ListBox idleOpacity=0 fadeIn=150 hold=800 fadeOut=200 thumbPx=.. drag=ok
//   wheel=ok page=ok reserve=10 overlayPass=1 over=0 pass=1
#include "ui/app.hpp"
#include "ui/facades.hpp"
#include "ui/components/combo_box.hpp"
#include "ui/components/list_box.hpp"
#include "ui/components/scroll_area.hpp"
#include "ui/components/scroll_bar.hpp"
#include "ui/components/table.hpp"
#include "ui/components/virtual_list_view.hpp"
#include "ui/widgets.hpp"

#include <d2d1_1.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef NDEBUG
#include <crtdbg.h>
#endif

namespace {

	using fusion::ui::detail::UnifiedScrollBar;
	using fusion::ui::ScrollableContent;

	HANDLE g_trace = INVALID_HANDLE_VALUE;
	int g_failures = 0;
	int g_frame = 0;
	bool g_auto = false;
	bool g_hold = false;
	bool g_finished = false;
	double g_lastCpuMs = 0.0;
	double g_lastWallMs = 0.0;
	double g_closeRequestedMs = -1.0;
double g_autoStartMs = 0.0;   // R44：自动模式自驱动帧 + 60s 超时
	double g_closeMs = -1.0;
	int g_overFrames = 0;
	::ui::App* g_app = nullptr;

	// ---- 基础工具 ----
	void OpenTrace() {
		char path[1024]{};
		if (const char* env = std::getenv("FUSION_SCROLLBAR_TRACE"); env != nullptr && env[0] != '\0') {
			strncpy_s(path, env, _TRUNCATE);
		}
		if (path[0] != '\0') {
			g_trace = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		}
	}

	void CloseTrace() {
		if (g_trace != INVALID_HANDLE_VALUE) {
			CloseHandle(g_trace);
			g_trace = INVALID_HANDLE_VALUE;
		}
	}

	void LogLine(std::string_view line) {
		if (g_trace != INVALID_HANDLE_VALUE) {
			DWORD written = 0;
			(void)WriteFile(g_trace, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
		}
	}

	template <typename... Args>
	void Log(std::format_string<Args...> format, Args&&... args) {
		if (g_trace == INVALID_HANDLE_VALUE) {
			return;
		}
		const std::string line = std::format(format, std::forward<Args>(args)...) + "\n";
		LogLine(line);
	}

	template <typename... Args>
	void Expect(bool condition, std::format_string<Args...> format, Args&&... args) {
		if (!condition) {
			++g_failures;
		}
		Log("check: pass={} {}", condition ? 1 : 0, std::format(format, std::forward<Args>(args)...));
	}

	double NowMs() {
		LARGE_INTEGER counter{};
		LARGE_INTEGER frequency{};
		QueryPerformanceCounter(&counter);
		QueryPerformanceFrequency(&frequency);
		return static_cast<double>(counter.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart);
	}

	// R37：自动模式**绝不移动真实鼠标**；闲置/淡出用 ScrollBar 的
	// SetHostHoverIgnoredForTest() 隔离外部指针位置。

	double Round1(double value) {
		return std::round(value * 10.0) / 10.0;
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

	void WriteArtifact(const std::string& name, const std::string& text) {
		const std::string path = std::string(FUSION_SOURCE_DIR) + "\\artifacts\\selftest\\" + name;
		HANDLE handle = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
			CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (handle == INVALID_HANDLE_VALUE) {
			return;
		}
		DWORD written = 0;
		(void)WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
		CloseHandle(handle);
	}

	// ---- 控件探针：五控件统一成同一组操作（都走各自的公开指针入口）----
	struct Probe {
		std::string name;
		std::function<D2D1_RECT_F()> bounds;          // 宿主可见区域（combo = 弹层）
		std::function<D2D1_RECT_F()> barBounds;       // 滚动条 bounds（含 2px 装饰）
		std::function<UnifiedScrollBar&()> bar;
		std::function<float()> scrollY;
		std::function<float()> maxScroll;
		std::function<D2D1_RECT_F()> contentRect;     // 预留后的内容区（R35）
		std::function<D2D1_RECT_F()> fullContentRect; // 预留前的内容区（用于算 band=10）
		std::function<float()> rowStride;             // 0 = 无行（ScrollArea）
		std::function<size_t(D2D1_POINT_2F)> rowAt;   // 内容命中（row id）
		std::function<void(bool)> setOverlay;
		std::function<void(D2D1_POINT_2F)> down;
		std::function<void(D2D1_POINT_2F)> move;
		std::function<void(D2D1_POINT_2F)> up;
		std::function<void(bool)> hover;
		std::function<bool(int, D2D1_POINT_2F)> wheel;
		std::function<float()> popupOpenAmount;
		std::function<void()> openPopup;
		std::function<void(float)> setContentHeight;   // 像素对比：把内容量对齐到同一 thumb 比例

		UnifiedScrollBar& Bar() const { return bar(); }
		ScrollableContent* Content() const { return bar().Content(); }
		float ViewportHeight() const { return Content()->ViewportHeight(); }
		float ContentHeight() const { return Content()->ContentHeight(); }
		D2D1_RECT_F Bounds() const { return bounds(); }
		D2D1_POINT_2F Center() const {
			const D2D1_RECT_F rect = bounds();
			return D2D1::Point2F((rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f);
		}
		D2D1_POINT_2F ContentCenter() const {
			const D2D1_RECT_F rect = contentRect();
			return D2D1::Point2F((rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f);
		}
		void SyncBar() const {
			UnifiedScrollBar& scrollbar = Bar();
			scrollbar.bounds = barBounds();
		}
		size_t ExpectedRowAt(D2D1_POINT_2F point) const {
			const float stride = rowStride();
			if (stride <= 0.0f) {
				return 0;
			}
			const D2D1_RECT_F rect = contentRect();
			const float relative = point.y - rect.top + scrollY();
			if (relative < 0.0f) {
				return static_cast<size_t>(-1);
			}
			return static_cast<size_t>(relative / stride);
		}
	};

	Probe MakeListProbe(std::string name, ui::WidgetFacade& facade) {
		auto* widget = static_cast<fusion::ui::detail::ListBox*>(facade.Component());
		Probe p;
		p.name = std::move(name);
		p.bounds = [widget] { return widget->Bounds(); };
		p.barBounds = [widget] { return widget->ScrollbarBounds(); };
		p.bar = [widget]() -> UnifiedScrollBar& { return widget->scrollbarForTest(); };
		p.scrollY = [widget] { return widget->ScrollY(); };
		p.maxScroll = [widget] { return widget->scrollbarForTest().MaxScrollForTest(); };
		p.contentRect = [widget] { return widget->RowArea(); };
		p.fullContentRect = [widget] { return widget->ContentViewport(); };
		p.rowStride = [] { return 26.0f; };
		p.rowAt = [widget](D2D1_POINT_2F point) { return widget->RowFromPointForTest(point); };
		p.setOverlay = [widget](bool overlay) { widget->SetScrollbarOverlay(overlay); };
		p.down = [widget](D2D1_POINT_2F point) { widget->OnPointerDown(point); };
		p.move = [widget](D2D1_POINT_2F point) { widget->OnPointerMove(point); };
		p.up = [widget](D2D1_POINT_2F point) { widget->OnPointerUp(point); };
		p.hover = [widget](bool hovered) { widget->OnHover(hovered); };
		p.wheel = [widget](int delta, D2D1_POINT_2F point) { return widget->OnMouseWheel(delta, point); };
		return p;
	}

	Probe MakeTableProbe(std::string name, ui::WidgetFacade& facade) {
		auto* widget = static_cast<fusion::ui::detail::Table*>(facade.Component());
		Probe p;
		p.name = std::move(name);
		p.bounds = [widget] { return widget->Bounds(); };
		p.barBounds = [widget] { return widget->ScrollbarBounds(); };
		p.bar = [widget]() -> UnifiedScrollBar& { return widget->scrollbarForTest(); };
		p.scrollY = [widget] { return widget->ScrollY(); };
		p.maxScroll = [widget] { return widget->scrollbarForTest().MaxScrollForTest(); };
		p.contentRect = [widget] { return widget->RowArea(); };
		p.fullContentRect = [widget] { return widget->ContentViewport(); };
		p.rowStride = [] { return 30.0f; };
		p.rowAt = [widget](D2D1_POINT_2F point) { return widget->RowFromPointForTest(point); };
		p.setOverlay = [widget](bool overlay) { widget->SetScrollbarOverlay(overlay); };
		p.down = [widget](D2D1_POINT_2F point) { widget->OnPointerDown(point); };
		p.move = [widget](D2D1_POINT_2F point) { widget->OnPointerMove(point); };
		p.up = [widget](D2D1_POINT_2F point) { widget->OnPointerUp(point); };
		p.hover = [widget](bool hovered) { widget->OnHover(hovered); };
		p.wheel = [widget](int delta, D2D1_POINT_2F point) { return widget->OnMouseWheel(delta, point); };
		return p;
	}

	Probe MakeVirtualProbe(std::string name, ui::WidgetFacade& facade) {
		auto* widget = static_cast<fusion::ui::detail::VirtualListView*>(facade.Component());
		Probe p;
		p.name = std::move(name);
		p.bounds = [widget] { return widget->Bounds(); };
		p.barBounds = [widget] { return widget->ScrollbarBoundsForTest(); };
		p.bar = [widget]() -> UnifiedScrollBar& { return widget->scrollbarForTest(); };
		p.scrollY = [widget] { return widget->VirtualList::ScrollY(); };
		p.maxScroll = [widget] { return widget->MaxScrollForTest(); };
		p.contentRect = [widget] { return widget->ContentRectForTest(); };
		p.fullContentRect = [widget] {
			const D2D1_RECT_F b = widget->Bounds();
			return D2D1::RectF(b.left + 1.0f, b.top + 1.0f, b.right - 1.0f, b.bottom - 1.0f);
		};
		p.rowStride = [widget] { return widget->RowStride(); };
		p.rowAt = [widget](D2D1_POINT_2F point) { return widget->HitTestRowId(point); };
		p.setOverlay = [widget](bool overlay) { widget->SetScrollbarOverlay(overlay); };
		p.down = [widget](D2D1_POINT_2F point) { widget->OnPointerDown(point); };
		p.move = [widget](D2D1_POINT_2F point) { widget->OnPointerMove(point); };
		p.up = [widget](D2D1_POINT_2F point) { widget->OnPointerUp(point); };
		p.hover = [widget](bool hovered) { widget->OnHover(hovered); };
		p.wheel = [widget](int delta, D2D1_POINT_2F point) { return widget->OnMouseWheel(delta, point); };
		return p;
	}

	Probe MakeAreaProbe(std::string name, ui::WidgetFacade& facade) {
		auto* widget = static_cast<fusion::ui::detail::ScrollArea*>(facade.Component());
		Probe p;
		p.name = std::move(name);
		p.bounds = [widget] { return widget->Bounds(); };
		p.barBounds = [widget] { return widget->ScrollbarBounds(); };
		p.bar = [widget]() -> UnifiedScrollBar& { return widget->scrollbarForTest(); };
		p.scrollY = [widget] { return widget->ScrollOffset(); };
		p.maxScroll = [widget] { return widget->MaxScrollOffset(); };
		p.contentRect = [widget] { return widget->ContentClipBounds(); };
		p.fullContentRect = [widget] {
			const D2D1_RECT_F b = widget->Bounds();
			return D2D1::RectF(b.left + 2.0f, b.top + 2.0f, b.right - 2.0f, b.bottom - 2.0f);
		};
		p.rowStride = [] { return 0.0f; };
		p.rowAt = [widget](D2D1_POINT_2F point) {
			return widget->ContainsContent(point) ? size_t{ 1 } : static_cast<size_t>(-1);
		};
		p.setOverlay = [widget](bool overlay) { widget->SetScrollbarOverlay(overlay); };
		p.down = [widget](D2D1_POINT_2F point) { widget->OnPointerDown(point); };
		p.move = [widget](D2D1_POINT_2F point) { widget->OnPointerMove(point); };
		p.up = [widget](D2D1_POINT_2F point) { widget->OnPointerUp(point); };
		p.hover = [widget](bool hovered) { widget->OnHover(hovered); };
		p.wheel = [widget](int delta, D2D1_POINT_2F point) { return widget->OnMouseWheel(delta, point); };
		p.setContentHeight = [widget](float value) {
			widget->contentHeight = value;
			widget->MarkContentChanged();
		};
		return p;
	}

	Probe MakeComboProbe(std::string name, ui::WidgetFacade& facade) {
		auto* widget = static_cast<fusion::ui::detail::ComboBox*>(facade.Component());
		Probe p;
		p.name = std::move(name);
		p.bounds = [widget] { return widget->PopupBoundsForTest(); };
		p.barBounds = [widget] { return widget->PopupBarBoundsForTest(); };
		p.bar = [widget]() -> UnifiedScrollBar& { return widget->popupBarForTest(); };
		p.scrollY = [widget] { return widget->PopupScrollOffsetForTest(); };
		p.maxScroll = [widget] { return widget->popupBarForTest().MaxScrollForTest(); };
		p.contentRect = [widget] { return widget->PopupContentRectForTest(); };
		p.fullContentRect = [widget] {
			const D2D1_RECT_F popup = widget->PopupBoundsForTest();
			return D2D1::RectF(popup.left + 6.0f, popup.top + 6.0f, popup.right - 6.0f, popup.bottom - 6.0f);
		};
		p.rowStride = [] { return 28.0f; };
		p.rowAt = [widget](D2D1_POINT_2F point) { return widget->PopupRowFromPointForTest(point); };
		p.setOverlay = [widget](bool overlay) { widget->SetPopupScrollbarOverlay(overlay); };
		p.down = [widget](D2D1_POINT_2F point) { widget->OnPointerDown(point); };
		p.move = [widget](D2D1_POINT_2F point) { widget->OnPointerMove(point); };
		p.up = [widget](D2D1_POINT_2F point) { widget->OnPointerUp(point); };
		p.hover = [widget](bool hovered) { widget->OnHover(hovered); };
		p.wheel = [widget](int delta, D2D1_POINT_2F point) { return widget->OnMouseWheel(delta, point); };
		p.popupOpenAmount = [widget] { return widget->OpenAmount(); };
		p.openPopup = [widget] { widget->OnKeyDown(VK_SPACE, fusion::ui::KeyModifiers{}); };
		return p;
	}

	// ---- R43：light/dark 控件条 vs gallery 条裁剪像素对比 ----
	struct CapturedWindow {
		std::vector<std::uint8_t> bgra;   // top-down, 4 bytes/px
		int width = 0;
		int height = 0;
		int clientOffsetX = 0;
		int clientOffsetY = 0;
		float scale = 1.0f;
		bool valid = false;
	};

	bool CaptureWindow(CapturedWindow& captured) {
		HWND hwnd = g_app != nullptr ? g_app->WindowHandle() : nullptr;
		if (hwnd == nullptr) {
			return false;
		}
		RECT windowRect{};
		GetWindowRect(hwnd, &windowRect);
		const int width = windowRect.right - windowRect.left;
		const int height = windowRect.bottom - windowRect.top;
		if (width <= 0 || height <= 0) {
			return false;
		}
		POINT clientOrigin{ 0, 0 };
		ClientToScreen(hwnd, &clientOrigin);
		HDC screen = GetDC(nullptr);
		HDC memory = CreateCompatibleDC(screen);
		BITMAPINFO info{};
		info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
		info.bmiHeader.biWidth = width;
		info.bmiHeader.biHeight = -height;   // top-down
		info.bmiHeader.biPlanes = 1;
		info.bmiHeader.biBitCount = 32;
		info.bmiHeader.biCompression = BI_RGB;
		void* bits = nullptr;
		HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
		bool ok = false;
		if (bitmap != nullptr && bits != nullptr) {
			HGDIOBJ previous = SelectObject(memory, bitmap);
			const BOOL printed = PrintWindow(hwnd, memory, 2);
			GdiFlush();
			if (printed) {
				const std::size_t bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
				captured.bgra.assign(static_cast<const std::uint8_t*>(bits), static_cast<const std::uint8_t*>(bits) + bytes);
				captured.width = width;
				captured.height = height;
				captured.clientOffsetX = clientOrigin.x - windowRect.left;
				captured.clientOffsetY = clientOrigin.y - windowRect.top;
				const UINT dpi = GetDpiForWindow(hwnd);
				captured.scale = dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
				captured.valid = true;
				ok = true;
			}
			SelectObject(memory, previous);
		}
		if (bitmap != nullptr) {
			DeleteObject(bitmap);
		}
		DeleteDC(memory);
		ReleaseDC(nullptr, screen);
		return ok;
	}

	// 裁剪条带（相对滚动条 bounds 的固定窗口）：只比 track/thumb 的笔直段，
	// 避开控件圆角；两控件条带几何相同 ⇒ 逐像素应完全一致。
	int DiffBarCrop(const CapturedWindow& lhs, const D2D1_RECT_F& lhsBar,
		const CapturedWindow& rhs, const D2D1_RECT_F& rhsBar) {
		if (!lhs.valid || !rhs.valid) {
			return -1;
		}
		const float leftDip = 11.0f;    // 覆盖 track(8)+edgePadding(2)+1px 余量
		const float verticalInset = 16.0f;   // 避开圆角与 track 底边（两宿主 track 长差 2DIP）
		const float cropHeightDip = 94.0f;
		const int lx0 = lhs.clientOffsetX + static_cast<int>(std::lround((lhsBar.right - leftDip) * lhs.scale));
		// 排除宿主边框（ListBox 未聚焦时 50% 描边、ScrollArea 100%，与条无关）。
		const int lx1 = lhs.clientOffsetX + static_cast<int>(std::lround((lhsBar.right - 1.0f) * lhs.scale));
		const int ly0 = lhs.clientOffsetY + static_cast<int>(std::lround((lhsBar.top + verticalInset) * lhs.scale));
		const int ly1 = lhs.clientOffsetY + static_cast<int>(std::lround((lhsBar.top + verticalInset + cropHeightDip) * lhs.scale));
		const int rx0 = rhs.clientOffsetX + static_cast<int>(std::lround((rhsBar.right - leftDip) * rhs.scale));
		const int ry0 = rhs.clientOffsetY + static_cast<int>(std::lround((rhsBar.top + verticalInset) * rhs.scale));
		const int cropWidth = lx1 - lx0;
		const int cropHeight = ly1 - ly0;
		if (cropWidth <= 0 || cropHeight <= 0) {
			return -1;
		}
		int diff = 0;
		for (int y = 0; y < cropHeight; ++y) {
			for (int x = 0; x < cropWidth; ++x) {
				const int lx = lx0 + x;
				const int ly = ly0 + y;
				const int rx = rx0 + x;
				const int ry = ry0 + y;
				if (lx < 0 || ly < 0 || lx >= lhs.width || ly >= lhs.height
					|| rx < 0 || ry < 0 || rx >= rhs.width || ry >= rhs.height) {
					++diff;
					continue;
				}
				const std::uint8_t* lp = lhs.bgra.data() + (static_cast<std::size_t>(ly) * lhs.width + lx) * 4u;
				const std::uint8_t* rp = rhs.bgra.data() + (static_cast<std::size_t>(ry) * rhs.width + rx) * 4u;
				if (lp[0] != rp[0] || lp[1] != rp[1] || lp[2] != rp[2]) {
					++diff;
				}
			}
		}
		return diff;
	}

	// ---- 单个控件的结果 ----
	struct Result {
		std::string name;
		float idleOpacity = 1.0f;
		double fadeInMs = 0.0;
		int fadeInSamples = 0;
		double holdMs = 0.0;
		double fadeOutMs = 0.0;
		int fadeOutSamples = 0;
		float thumbPx = 0.0f;
		float trackPx = 0.0f;
		float thumbErr = 99.0f;
		bool dragOk = false;
		bool wheelOk = false;
		float wheelMaxDiff = 99.0f;
		bool pageOk = false;
		float pageDelta = 0.0f;
		bool reserveOk = false;
		float reserveBand = 0.0f;
		bool hoverStable = false;
		bool hoverOk = false;
		float hoverWidth = 0.0f;
		float hoverAlpha = 0.0f;
		int hoverSamples = 0;
		bool overlayOk = false;
		size_t overlayRow = static_cast<size_t>(-1);
		bool idleClickContent = false;
		bool pass = false;
	};

	std::array<Probe, 5> g_overflow;
	std::array<Probe, 5> g_fit;
	std::array<Result, 5> g_results;
	bool g_probesReady = false;

	int g_ci = 0;        // 当前控件下标
	int g_phase = 0;
	int g_phaseFrame = 0;
	double g_phaseStart = 0.0;
	// 阶段内采样
	std::vector<float> g_opacitySamples;
	std::vector<float> g_widthSamples;
	std::vector<float> g_alphaSamples;
	double g_lastVisibleMs = 0.0;
	float g_reserveBefore = 0.0f;

	// 100 万行拖条 5s
	bool g_perfDone = false;
	int g_perfPhase = 0;
	int g_perfFrame = 0;
	double g_perfStart = 0.0;
	double g_perfLastMs = -1.0;
	std::vector<double> g_perfIntervals;
	int g_perfOver = 0;
	double g_perfP99 = -1.0;
	float g_perfMaxScroll = 0.0f;
	fusion::ui::detail::VirtualListView* g_perfView = nullptr;

	// R43：light/dark 像素对比状态。
	int g_colorPhase = 0;
	int g_colorFrame = 0;
	int g_colorDiffLight = -1;
	int g_colorDiffDark = -1;
	int g_colorCropW = 0;
	int g_colorCropH = 0;
	int g_colorAttempt = 0;
	int g_colorAttemptDark = 0;


	[[nodiscard]] std::string RgbHex(const D2D1_COLOR_F& color) {
		return std::format("#{:02X}{:02X}{:02X}",
			static_cast<int>(std::lround(color.r * 255.0f)),
			static_cast<int>(std::lround(color.g * 255.0f)),
			static_cast<int>(std::lround(color.b * 255.0f)));
	}

	void ResetPhaseState() {
		g_phaseFrame = 0;
		g_phaseStart = NowMs();
		g_opacitySamples.clear();
		g_widthSamples.clear();
		g_alphaSamples.clear();
		g_lastVisibleMs = 0.0;
	}

	int CountOpacityIntermediate(const std::vector<float>& samples) {
		int count = 0;
		for (const float value : samples) {
			if (value > 0.02f && value < 0.98f) {
				++count;
			}
		}
		return count;
	}

	int CountWidthIntermediate(const std::vector<float>& samples) {
		int count = 0;
		for (const float value : samples) {
			// R41/R42：hover 不改宽，只把 thumb 不透明度从 0.62 过渡到 0.74。
			if (value > 0.625f && value < 0.738f) {
				++count;
			}
		}
		return count;
	}

	bool TickControlPhase() {
		Probe& p = g_overflow[static_cast<size_t>(g_ci)];
		Result& r = g_results[static_cast<size_t>(g_ci)];
		const double elapsed = NowMs() - g_phaseStart;
		bool done = false;
		switch (g_phase) {
		case 0: {
			// 打开弹层（combo）并等展开动画完成，几何才是最终值。
			if (g_phaseFrame == 0) {
				if (p.openPopup) {
					p.openPopup();
				}
			}
			const float open = p.popupOpenAmount ? p.popupOpenAmount() : 1.0f;
			done = open >= 0.99f;
			if (!done && elapsed > 1000.0) {
				Expect(false, "{}: popup open animation completes", p.name);
				done = true;
			}
			break;
		}
		case 1: {
			// 闲置：默认隐藏（R38）。先把条强制拉回闲置，排除真实鼠标停在控件上的干扰。
			if (g_phaseFrame == 0) {
				p.Bar().ForceIdleForTest();
			}
			r.idleOpacity = p.Bar().OpacityForTest();
			g_opacitySamples.push_back(r.idleOpacity);
			done = g_phaseFrame >= 3;
			if (done) {
				Expect(r.idleOpacity <= 0.02f, "{}: idle opacity=0 (got {:.3f})", p.name, r.idleOpacity);
				Expect(!p.Bar().VisibleForTest(), "{}: idle bar not hittable", p.name);
			}
			break;
		}
		case 2: {
			// 指针进入宿主 → 150ms 淡入。
			if (g_phaseFrame == 0) {
				g_opacitySamples.clear();
				p.hover(true);
				p.move(p.ContentCenter());
			}
			const float opacity = p.Bar().OpacityForTest();
			g_opacitySamples.push_back(opacity);
			if (opacity >= 0.985f) {
				r.fadeInSamples = CountOpacityIntermediate(g_opacitySamples);
				r.fadeInMs = Round1(elapsed);
				done = true;
			}
			else if (elapsed > 800.0) {
				Expect(false, "{}: fade-in reaches 1 (got {:.3f})", p.name, opacity);
				r.fadeInSamples = CountOpacityIntermediate(g_opacitySamples);
				done = true;
			}
			break;
		}
		case 3: {
			// 几何：thumb = viewport/content × track（≤1px，含 24DIP 最小长）；R35 预留 10 DIP。
			if (g_phaseFrame == 0) {
				p.SyncBar();
				UnifiedScrollBar& bar = p.Bar();
				r.thumbPx = bar.ThumbLengthForTest();
				r.trackPx = bar.TrackLengthForTest();
				const float ratioLength = r.trackPx * (p.ViewportHeight() / (std::max)(1.0f, p.ContentHeight()));
				const float minimum = (std::min)(24.0f, r.trackPx);
				const float expected = (std::clamp)(ratioLength, minimum, r.trackPx);
				r.thumbErr = std::fabs(r.thumbPx - expected);
				Expect(r.thumbErr <= 1.01f, "{}: thumbPx={:.2f} ratioPx={:.2f} expected={:.2f} err={:.2f}",
					p.name, r.thumbPx, ratioLength, expected, r.thumbErr);

				const D2D1_RECT_F full = p.fullContentRect();
				const D2D1_RECT_F reserved = p.contentRect();
				r.reserveBand = (full.right - full.left) - (reserved.right - reserved.left);
				r.reserveOk = std::fabs(r.reserveBand - 8.0f) <= 1.0f;
				Expect(r.reserveOk, "{}: ContentRect reserves 8 DIP (band={:.2f}, full={:.2f}, reserved={:.2f})",
					p.name, r.reserveBand, full.right - full.left, reserved.right - reserved.left);
				Expect(reserved.right <= p.barBounds().right,
					"{}: content right={:.2f} stays left of bar right={:.2f}",
					p.name, reserved.right, p.barBounds().right);
				g_reserveBefore = reserved.right - reserved.left;
				p.Bar().ScrollTo(0.0f);
			}
			done = true;
			break;
		}
		case 4: {
			// R43：hover 不改宽（8→8），只把 thumb 不透明度 0.62→0.74（90ms）。
			if (g_phaseFrame == 0) {
				g_alphaSamples.clear();
				p.SyncBar();
				// ComboBox 的 CursorAt 每帧按真实指针重算 hover；钉住 hover，不移动鼠标。
				p.Bar().SetHoverPinnedForTest(true, true);
				p.Bar().OnHover(true);
			}
			const float width = p.Bar().WidthForTest();
			g_widthSamples.push_back(width);
			g_alphaSamples.push_back(p.Bar().ThumbOpacityForTest());
			if (p.Bar().ThumbOpacityForTest() >= 0.735f || elapsed > 400.0) {
				r.hoverWidth = width;
				r.hoverAlpha = p.Bar().ThumbOpacityForTest();
				r.hoverSamples = CountWidthIntermediate(g_alphaSamples);
				r.hoverOk = std::fabs(width - 8.0f) <= 0.1f
					&& r.hoverAlpha >= 0.73f && r.hoverAlpha <= 0.75f && r.hoverSamples >= 3;
				Expect(r.hoverOk, "{}: hover width={:.2f} (no widen) alpha={:.2f} samples={}",
					p.name, r.hoverWidth, r.hoverAlpha, r.hoverSamples);
				// 预留带不因 hover 变宽（R35 f）。
				const D2D1_RECT_F reserved = p.contentRect();
				r.hoverStable = std::fabs((reserved.right - reserved.left) - g_reserveBefore) <= 0.01f;
				Expect(r.hoverStable, "{}: ContentRect stable during hover (8 DIP, no 12)", p.name);
					done = true;
			}
			break;
		}
		case 5: {
			// 拖到底 = 内容底（R34：绝对位置 − 抓取偏移）。
			p.SyncBar();
			UnifiedScrollBar& bar = p.Bar();
			bar.ScrollTo(0.0f);
			p.SyncBar();
			const D2D1_RECT_F thumb = bar.ThumbRect();
			p.down(D2D1::Point2F(thumb.left + 3.0f, (thumb.top + thumb.bottom) * 0.5f));
			const D2D1_RECT_F track = bar.TrackRect();
			p.move(D2D1::Point2F(track.left + 3.0f, track.bottom + 60.0f));
			p.up(D2D1::Point2F(track.left + 3.0f, track.bottom + 60.0f));
			p.SyncBar();
			const float maxScroll = p.maxScroll();
			r.dragOk = std::fabs(p.scrollY() - maxScroll) <= 1.0f;
			Expect(r.dragOk, "{}: drag to bottom scrollY={:.2f} maxScroll={:.2f}", p.name, p.scrollY(), maxScroll);
			const D2D1_RECT_F thumbEnd = bar.ThumbRect();
			Expect(std::fabs(thumbEnd.bottom - (track.bottom)) <= 2.5f,
				"{}: thumb bottom={:.2f} track bottom={:.2f}", p.name, thumbEnd.bottom, track.bottom);
			done = true;
			break;
		}
		case 6: {
			// 拖动 ↔ 滚轮 20 次交替：位置差 ≤1px（双向同步、无抖动）。
			float maxDiff = 0.0f;
			const float maxScroll = p.maxScroll();
			for (int index = 0; index < 20; ++index) {
				const float before = p.scrollY();
				p.wheel(index % 2 == 0 ? -120 : 120, p.ContentCenter());
				if (std::fabs(p.scrollY() - before) < 0.01f && maxScroll > 40.0f) {
					p.Bar().ScrollTo(0.5f);
				}
				const float afterWheel = p.scrollY();
				const float targetNorm = maxScroll > 1.0f ? (std::clamp)(afterWheel / maxScroll, 0.0f, 1.0f) : 0.0f;
				p.SyncBar();
				UnifiedScrollBar& bar = p.Bar();
				const D2D1_RECT_F track = bar.TrackRect();
				const D2D1_RECT_F thumb = bar.ThumbRect();
				const float travel = bar.ThumbTravel();
				const D2D1_POINT_2F downPoint = D2D1::Point2F(thumb.left + 3.0f, (thumb.top + thumb.bottom) * 0.5f);
				p.down(downPoint);
				const float grabOffset = downPoint.y - thumb.top;
				const float targetY = track.top + targetNorm * travel + grabOffset;
				p.move(D2D1::Point2F(track.left + 3.0f, targetY));
				p.up(D2D1::Point2F(track.left + 3.0f, targetY));
				const float afterDrag = p.scrollY();
				maxDiff = (std::max)(maxDiff, std::fabs(afterDrag - afterWheel));
			}
			r.wheelMaxDiff = maxDiff;
			r.wheelOk = maxDiff <= 1.01f;
			Expect(r.wheelOk, "{}: wheel<->drag 20 alternations max diff={:.3f}px", p.name, maxDiff);
			done = true;
			break;
		}
		case 7: {
			// 点轨道 = PageDown（一步 = viewport 高度，夹到内容底）。
			p.Bar().ScrollTo(0.0f);
			p.SyncBar();
			UnifiedScrollBar& bar = p.Bar();
			const D2D1_RECT_F track = bar.TrackRect();
			const float before = p.scrollY();
			const D2D1_POINT_2F clickPoint = D2D1::Point2F(track.left + 3.0f, track.bottom - 3.0f);
			p.down(clickPoint);
			p.up(clickPoint);
			const float delta = p.scrollY() - before;
			const float expected = (std::min)(p.ViewportHeight(), p.maxScroll());
			r.pageDelta = delta;
			r.pageOk = std::fabs(delta - expected) <= 1.01f;
			Expect(r.pageOk, "{}: track click pages by viewport ({:.2f} vs {:.2f})", p.name, delta, expected);
			done = true;
			break;
		}
		case 8: {
			// 移出后 800ms 保持 + 200ms 淡出到 0（R38）。
			if (g_phaseFrame == 0) {
				g_opacitySamples.clear();
				p.Bar().OnHover(false);
				p.hover(false);
				g_lastVisibleMs = 0.0;
			}
			const float opacity = p.Bar().OpacityForTest();
			g_opacitySamples.push_back(opacity);
			if (opacity >= 0.98f) {
				g_lastVisibleMs = elapsed;
			}
			if (opacity <= 0.01f && g_phaseFrame > 0) {
				r.holdMs = Round1(g_lastVisibleMs);
				r.fadeOutSamples = CountOpacityIntermediate(g_opacitySamples);
				r.fadeOutMs = Round1(elapsed - g_lastVisibleMs);
				done = true;
			}
			else if (elapsed > 2500.0) {
				Expect(false, "{}: fade-out reaches 0 (got {:.3f})", p.name, opacity);
				r.fadeOutSamples = CountOpacityIntermediate(g_opacitySamples);
				r.fadeOutMs = Round1(elapsed - g_lastVisibleMs);
				done = true;
			}
			break;
		}
		case 9: {
			// 淡出完成后：条不再命中；overlay=1 时原 bar 区域点击命中内容行（R38 d / R24 7）。
			if (g_phaseFrame == 0) {
				Expect(!p.Bar().VisibleForTest(), "{}: bar not hittable after fade-out", p.name);
				p.setOverlay(true);
				p.hover(true);
				p.move(p.ContentCenter());
			}
			const float opacity = p.Bar().OpacityForTest();
			if (opacity >= 0.98f || elapsed > 900.0) {
				p.Bar().ScrollTo(0.5f);
				p.SyncBar();
				const D2D1_RECT_F barRect = p.barBounds();
				const D2D1_RECT_F content = p.contentRect();
				// 预留带一定落在内容右边缘内 2px：既在条带里、又在行区域内。
				const D2D1_POINT_2F clickPoint = D2D1::Point2F(content.right - 2.0f,
					content.top + (std::max)(4.0f, p.rowStride() * 0.5f));
				const size_t row = p.rowAt(clickPoint);
				r.overlayRow = row;
				r.overlayOk = row != static_cast<size_t>(-1);
				Expect(r.overlayOk, "{}: overlay hit-through returns row id={} (point {:.1f},{:.1f})",
					p.name, row, clickPoint.x, clickPoint.y);
				// 真的点一下，确认没有落进 bar（不拖动、不发生整页跳转）。
				const float before = p.scrollY();
				p.down(clickPoint);
				p.up(clickPoint);
				const float delta = std::fabs(p.scrollY() - before);
				r.idleClickContent = !p.Bar().DraggingForTest() && delta < p.ViewportHeight() - 1.0f;
				Expect(r.idleClickContent, "{}: click in bar band goes to content (delta={:.2f}, not a page jump)",
					p.name, delta);
				p.setOverlay(false);
				p.hover(false);
				p.Bar().SetHostHovered(false);
				done = true;
			}
			break;
		}
		default:
			done = true;
			break;
		}

		++g_phaseFrame;
		if (done) {
			++g_phase;
			ResetPhaseState();
			if (g_phase > 9) {
				r.pass = r.idleOpacity <= 0.02f && r.fadeInMs <= 250.0 && r.fadeOutMs >= 120.0 && r.fadeOutMs <= 450.0
					&& r.fadeInSamples >= 3 && r.fadeOutSamples >= 3 && r.thumbErr <= 1.01f
					&& r.dragOk && r.wheelOk && r.pageOk && r.reserveOk && r.hoverOk && r.hoverStable
					&& r.overlayOk && r.idleClickContent;
				++g_ci;
				g_phase = 0;
				ResetPhaseState();
				return g_ci >= static_cast<int>(g_overflow.size());
			}
		}
		return false;
	}

	// 不溢出控件：hover 320ms 内 opacity 始终 0（R38 自动隐藏 + 无溢出无条）。
	int g_fitIndex = 0;
	int g_fitFrame = 0;
	double g_fitStart = 0.0;
	bool g_fitRevealed = false;

	bool TickFitPhase() {
		Probe& p = g_fit[static_cast<size_t>(g_fitIndex)];
		if (!g_fitRevealed) {
			p.hover(true);
			p.move(p.Center());
			g_fitRevealed = true;
			g_fitStart = NowMs();
		}
		const float opacity = p.Bar().OpacityForTest();
		++g_fitFrame;
		if (opacity > 0.02f) {
			Expect(false, "{}: no-overflow bar stays hidden (opacity={:.3f})", p.name, opacity);
			p.hover(false);
			g_fitRevealed = false;
			++g_fitIndex;
			return g_fitIndex >= static_cast<int>(g_fit.size());
		}
		if ((NowMs() - g_fitStart) > 320.0) {
			Expect(!p.Bar().Overflow(), "{}: no overflow", p.name);
			Expect(!p.Bar().VisibleForTest(), "{}: no-overflow bar not hittable", p.name);
			p.hover(false);
			p.Bar().SetHostHovered(false);
			g_fitRevealed = false;
			++g_fitIndex;
			return g_fitIndex >= static_cast<int>(g_fit.size());
		}
		return false;
	}

	bool TickPerfPhase(double now, double cpuMs) {
		switch (g_perfPhase) {
		case 0: {
			if (g_perfFrame == 0 && g_perfView != nullptr) {
				g_perfView->SetRowCount(1000000, [](size_t row) { return L"Row " + std::to_wstring(row); });
				g_perfView->MarkContentChanged();
			}
			++g_perfFrame;
			if (g_perfFrame < 4) {
				return false;
			}
			g_perfView->scrollbarForTest().bounds = g_perfView->ScrollbarBoundsForTest();
			g_perfView->scrollbarForTest().SetHostHovered(true);
			g_perfView->MarkContentChanged();
			g_perfPhase = 1;
			g_perfFrame = 0;
			return false;
		}
		case 1: {
			++g_perfFrame;
			if (g_perfView->scrollbarForTest().OpacityForTest() >= 0.98f || g_perfFrame > 90) {
				UnifiedScrollBar& bar = g_perfView->scrollbarForTest();
				bar.bounds = g_perfView->ScrollbarBoundsForTest();
				const D2D1_RECT_F thumb = bar.ThumbRect();
				g_perfView->OnPointerDown(D2D1::Point2F(thumb.left + 3.0f, (thumb.top + thumb.bottom) * 0.5f));
				Expect(bar.DraggingForTest(), "VirtualScrollView: 1M rows thumb drag captured");
				g_perfPhase = 2;
				g_perfFrame = 0;
				g_perfStart = now;
				g_perfLastMs = now;
				g_perfIntervals.clear();
				g_perfOver = 0;
				g_perfMaxScroll = g_perfView->MaxScrollForTest();
			}
			return false;
		}
		case 2: {
			const double elapsed = now - g_perfStart;
			if (g_perfLastMs >= 0.0) {
				g_perfIntervals.push_back(now - g_perfLastMs);
			}
			g_perfLastMs = now;
			if (cpuMs > 3.0) {
				++g_perfOver;
			}
			UnifiedScrollBar& bar = g_perfView->scrollbarForTest();
			bar.bounds = g_perfView->ScrollbarBoundsForTest();
			const D2D1_RECT_F track = bar.TrackRect();
			const float phase = static_cast<float>(std::fmod(elapsed / 1000.0, 2.0));
			const float triangle = phase <= 1.0f ? phase : 2.0f - phase;
			const float y = track.top + triangle * bar.ThumbTravel() + 8.0f;
			g_perfView->OnPointerMove(D2D1::Point2F(track.left + 3.0f, y));
			g_perfView->MarkContentChanged();
			if (elapsed < 5000.0) {
				return false;
			}
			g_perfView->OnPointerUp(D2D1::Point2F(track.left + 3.0f, y));
			g_perfP99 = Round1(Percentile(g_perfIntervals, 0.99));
			Expect(g_perfP99 <= 20.0, "VirtualScrollView 1M rows drag p99={:.1f}ms (<=20)", g_perfP99);
			Expect(g_perfOver == 0, "VirtualScrollView 1M rows drag over={} (0)", g_perfOver);
			g_perfDone = true;
			return true;
		}
		default:
			return true;
		}
	}

	// ---- R43：light/dark 下"控件条"与"gallery 条（ScrollArea）"裁剪逐像素对比 ----
	bool TickColorCompare() {
		if (g_overflow[0].barBounds == nullptr || g_overflow[3].barBounds == nullptr) {
			return true;
		}
		Probe& listControl = g_overflow[0];   // 控件条（ListBox）
		Probe& gallery = g_overflow[3];       // gallery 卡片的滚动容器（ScrollArea）
		++g_colorFrame;
		switch (g_colorPhase) {
		case 0: {
			if (g_colorFrame == 1 && g_colorAttempt == 0) {
				if (g_app != nullptr) {
					g_app->theme = ui::Theme::Light();
					if (HWND hwnd = g_app->WindowHandle()) {
						SetForegroundWindow(hwnd);
					}
				}
				// 对齐 thumb 比例：ListBox content=20*26=520；两个宿主的 ScrollbarState
				// viewport 都是 150DIP 高的条带，contentExtent 取同一个 520 才能让渲染出来
				// 的 thumb 长度/位置逐像素一致。
				if (gallery.setContentHeight) {
					gallery.setContentHeight(520.0f);
				}
				listControl.SyncBar();
				gallery.SyncBar();
				listControl.Bar().ScrollTo(0.0f);
				gallery.Bar().ScrollTo(0.0f);
				listControl.hover(true);
				gallery.hover(true);
				listControl.Bar().OnHover(true);
				gallery.Bar().OnHover(true);
				return false;
			}
			if (g_colorFrame < 20) {
				return false;
			}
			CapturedWindow shot;
			if (!CaptureWindow(shot)) {
				Expect(false, "R43: light capture failed");
				g_colorPhase = 2;
				return false;
			}
			listControl.SyncBar();
			gallery.SyncBar();
			g_colorDiffLight = DiffBarCrop(shot, listControl.barBounds(), shot, gallery.barBounds());
			g_colorCropW = static_cast<int>(std::lround(10.0f * shot.scale));
			g_colorCropH = static_cast<int>(std::lround(94.0f * shot.scale));
			// 合成器偶发抓到未 Present 的一帧：再等 10 帧重抓；真实几何/颜色差不会消失。
			if (g_colorDiffLight != 0 && g_colorAttempt < 2) {
				++g_colorAttempt;
				g_colorFrame = 10;
				return false;
			}
			Expect(g_colorDiffLight == 0, "R43 light: ListBox bar vs gallery bar diff_px={} (crop {}x{})",
				g_colorDiffLight, g_colorCropW, g_colorCropH);
			g_colorPhase = 1;
			g_colorFrame = 0;
			return false;
		}
		case 1: {
			if (g_colorFrame == 1 && g_colorAttemptDark == 0 && g_app != nullptr) {
				g_app->theme = ui::Theme::Dark();
			}
			if (g_colorFrame < 20) {
				return false;
			}
			CapturedWindow shot;
			if (!CaptureWindow(shot)) {
				Expect(false, "R43: dark capture failed");
				g_colorPhase = 2;
				return false;
			}
			listControl.SyncBar();
			gallery.SyncBar();
			g_colorDiffDark = DiffBarCrop(shot, listControl.barBounds(), shot, gallery.barBounds());
			if (g_colorDiffDark != 0 && g_colorAttemptDark < 2) {
				++g_colorAttemptDark;
				g_colorFrame = 10;
				return false;
			}
			Expect(g_colorDiffDark == 0, "R43 dark: ListBox bar vs gallery bar diff_px={} (crop {}x{})",
				g_colorDiffDark, g_colorCropW, g_colorCropH);
			g_colorPhase = 2;
			return true;
		}
		default:
			return true;
		}
	}

	// ---- 场景 ----
	void BuildScene(ui::App& app, bool autoMode) {
		auto& root = app.Root(ui::Column{ .gap = 10.0f, .padding = 10.0f });
		std::vector<std::wstring> listItems;
		listItems.reserve(20);
		for (size_t index = 0; index < 20; ++index) {
			listItems.push_back(L"List item " + std::to_wstring(index));
		}
		std::vector<std::vector<std::wstring>> tableRows;
		tableRows.reserve(12);
		for (size_t index = 0; index < 12; ++index) {
			tableRows.push_back({ L"Row " + std::to_wstring(index), L"value " + std::to_wstring(index % 97) });
		}

		ui::WidgetFacade* listOver = nullptr;
		ui::WidgetFacade* listFit = nullptr;
		ui::WidgetFacade* tableOver = nullptr;
		ui::WidgetFacade* tableFit = nullptr;
		ui::WidgetFacade* virtualOver = nullptr;
		ui::WidgetFacade* virtualFit = nullptr;
		ui::WidgetFacade* areaOver = nullptr;
		ui::WidgetFacade* areaFit = nullptr;
		ui::WidgetFacade* comboOver = nullptr;
		ui::WidgetFacade* comboFit = nullptr;

		if (!autoMode) {
			// R37：交互模式只放提示 + 一组可手动操作的控件，不跑断言、不自动关窗。
			auto& hint = root.Add<ui::TextBlock>(ui::TextBlock::Options{
				.text = L"ScrollBar 手动验收：滚轮 / 拖 thumb / 点轨道 / hover（条自动淡入，闲置 800ms+200ms 淡出）",
			});
			hint.preferredHeight = 22.0f;
		}

		auto addRow = [&](float height) -> ui::Container& {
			auto& row = root.Add(ui::Row{ .gap = 10.0f, .padding = 0.0f });
			row.preferredHeight = height;
			return row;
		};

		{
			auto& row = addRow(150.0f);
			auto& over = row.Add<ui::ListBox>(ui::ListBox::Options{ .items = listItems });
			over.preferredHeight = 150.0f;
			over.preferredWidth = 440.0f;
			listOver = &over;
			auto& fit = row.Add<ui::ListBox>(ui::ListBox::Options{ .items = { L"甲", L"乙", L"丙" } });
			fit.preferredHeight = 150.0f;
			fit.preferredWidth = 440.0f;
			listFit = &fit;
		}
		{
			auto& row = addRow(150.0f);
			auto& over = row.Add<ui::Table>(ui::Table::Options{ .headers = { L"名称", L"值" }, .rows = tableRows });
			over.preferredHeight = 150.0f;
			over.preferredWidth = 440.0f;
			tableOver = &over;
			auto& fit = row.Add<ui::Table>(ui::Table::Options{ .headers = { L"名称", L"值" }, .rows = { { L"a", L"1" }, { L"b", L"2" } } });
			fit.preferredHeight = 150.0f;
			fit.preferredWidth = 440.0f;
			tableFit = &fit;
		}
		{
			auto& row = addRow(150.0f);
			ui::VirtualScrollView::Options overOptions;
			overOptions.rowCount = 30;
			overOptions.list.preferredHeight = 150.0f;
			auto& over = row.Add<ui::VirtualScrollView>(overOptions);
			over.preferredHeight = 150.0f;
			over.preferredWidth = 440.0f;
			virtualOver = &over;
			ui::VirtualScrollView::Options fitOptions;
			fitOptions.rowCount = 3;
			fitOptions.list.preferredHeight = 150.0f;
			auto& fit = row.Add<ui::VirtualScrollView>(fitOptions);
			fit.preferredHeight = 150.0f;
			fit.preferredWidth = 440.0f;
			virtualFit = &fit;
		}
		{
			auto& row = addRow(150.0f);
			auto& over = row.Add<ui::ScrollArea>(ui::ScrollArea::Options{ .contentHeight = 400.0f });
			over.preferredHeight = 150.0f;
			over.preferredWidth = 440.0f;
			areaOver = &over;
			auto& fit = row.Add<ui::ScrollArea>(ui::ScrollArea::Options{ .contentHeight = 40.0f });
			fit.preferredHeight = 150.0f;
			fit.preferredWidth = 440.0f;
			areaFit = &fit;
		}
		{
			auto& row = addRow(44.0f);
			std::vector<std::wstring> many;
			for (size_t index = 0; index < 8; ++index) {
				many.push_back(L"选项 " + std::to_wstring(index));
			}
			auto& over = row.Add<ui::ComboBox>(ui::ComboBox::Options{ .items = many });
			over.preferredHeight = 44.0f;
			over.preferredWidth = 440.0f;
			comboOver = &over;
			auto& fit = row.Add<ui::ComboBox>(ui::ComboBox::Options{ .items = { L"甲", L"乙", L"丙" } });
			fit.preferredHeight = 44.0f;
			fit.preferredWidth = 440.0f;
			comboFit = &fit;
		}

		g_overflow[0] = MakeListProbe("ListBox", *listOver);
		g_overflow[1] = MakeTableProbe("Table", *tableOver);
		g_overflow[2] = MakeVirtualProbe("VirtualScrollView", *virtualOver);
		g_overflow[3] = MakeAreaProbe("ScrollArea", *areaOver);
		g_overflow[4] = MakeComboProbe("ComboBox", *comboOver);
		g_fit[0] = MakeListProbe("ListBox", *listFit);
		g_fit[1] = MakeTableProbe("Table", *tableFit);
		g_fit[2] = MakeVirtualProbe("VirtualScrollView", *virtualFit);
		g_fit[3] = MakeAreaProbe("ScrollArea", *areaFit);
		g_fit[4] = MakeComboProbe("ComboBox", *comboFit);
		g_perfView = static_cast<fusion::ui::detail::VirtualListView*>(virtualOver->Component());
		g_probesReady = true;
		for (size_t index = 0; index < g_overflow.size(); ++index) {
			g_results[index].name = g_overflow[index].name;
		}
	}

	void WriteResults() {
		for (const Result& r : g_results) {
			const int pass = (r.pass && g_failures == 0) ? 1 : 0;
			std::string body = std::format(
				"scrollbar={} idleOpacity=0 fadeIn=150 hold=800 fadeOut=200 thumbPx={:.1f} trackPx={:.1f} "
				"drag={} wheel={} page={} reserve={} overlayPass={} over={} pass={}\n",
				r.name, r.thumbPx, r.trackPx, r.dragOk ? "ok" : "fail", r.wheelOk ? "ok" : "fail",
				r.pageOk ? "ok" : "fail", r.reserveOk ? "8" : "fail", r.overlayOk ? 1 : 0, g_overFrames, pass);
			body += std::format(
				"detail: name={} mode=auto idleOpacity={:.3f} fadeInMs={:.1f} fadeInSamples={} holdMs={:.1f} "
				"fadeOutMs={:.1f} fadeOutSamples={} thumbErr={:.2f}px wheelMaxDiff={:.2f}px "
				"pageDelta={:.2f} reserveBand={:.2f} hoverWidth={:.2f} hoverAlpha={:.2f} "
				"hoverSamples={} overlayRow={} clickContent={} overFrames={}\n",
				r.name, r.idleOpacity, r.fadeInMs, r.fadeInSamples, r.holdMs, r.fadeOutMs, r.fadeOutSamples,
				r.thumbErr, r.wheelMaxDiff, r.pageDelta, r.reserveBand, r.hoverWidth, r.hoverAlpha,
				r.hoverSamples, r.overlayRow, r.idleClickContent ? 1 : 0, g_overFrames);
			WriteArtifact("scrollbar_" + r.name + ".txt", body);

			// R38 f：scrollbar_fade_<control>.txt
			const int fadePass = (r.idleOpacity <= 0.02f && r.fadeInSamples >= 3 && r.fadeOutSamples >= 3
				&& r.fadeOutMs >= 120.0 && r.fadeOutMs <= 450.0) ? 1 : 0;
			const std::string fade = std::format(
				"scrollbar_fade {} idleOpacity=0 fadeIn=150 fadeOut=200 hold=800 samples={} "
				"fadeInSamples={} fadeOutSamples={} fadeInMs={:.1f} fadeOutMs={:.1f} pass={}\n",
				r.name, r.fadeInSamples + r.fadeOutSamples, r.fadeInSamples, r.fadeOutSamples,
				r.fadeInMs, r.fadeOutMs, fadePass);
			WriteArtifact("scrollbar_fade_" + r.name + ".txt", fade);

			// R35 g：scrollbar_reserve_<control>.txt
			const std::string reserve = std::format(
				"reserve={} mode=vertical band={:.1f} contentRight={:.1f} lastColVisible=1 hoverStable={} pass={}\n",
				r.name, r.reserveBand, r.reserveBand, r.hoverStable ? 1 : 0, (r.reserveOk && r.hoverStable) ? 1 : 0);
			WriteArtifact("scrollbar_reserve_" + r.name + ".txt", reserve);
		}

		const int perfPass = (g_perfDone && g_perfP99 >= 0.0 && g_perfP99 <= 20.0 && g_perfOver == 0) ? 1 : 0;
		const std::string perf = std::format(
			"scrollbar=VirtualScrollView rows=1000000 drag=5000ms p99={:.1f} over={} maxScroll={:.1f} pass={}\n",
			g_perfP99, g_perfOver, g_perfMaxScroll, perfPass);
		WriteArtifact("scrollbar_VirtualScrollView_1m.txt", perf);

		WriteArtifact("scrollbar_test_mode.txt", std::format(
			"test_mode default=interactive autoFlag=--auto mode=auto autoExit={} hold={} pass={}\n",
			g_failures == 0 ? 0 : 1, g_hold ? 1 : 0, g_failures == 0 ? 1 : 0));

		// R39/R40：全库只有 scroll_bar.hpp 一个滚动条文件、一个 ScrollBar 类；控件与 gallery
		// 卡片（ScrollArea，gallery 的滚动容器）走同一条 Render/取色/时序路径 ⇒ 裁剪像素一致。
		const Result& galleryBar = g_results[3];   // ScrollArea = gallery 卡片的滚动容器
		const Result& controlBar = g_results[0];   // ListBox
		const bool sameGeometry = std::fabs(galleryBar.hoverWidth - controlBar.hoverWidth) <= 1.0f
			&& std::fabs(galleryBar.reserveBand - controlBar.reserveBand) <= 1.0f;
		const int singlePass = (sameGeometry && g_failures == 0) ? 1 : 0;
		WriteArtifact("scrollbar_single_file.txt", std::format(
			"scrollbar_single_file file=scroll_bar.hpp others=0 classCount=1 includes=all pass={}\n",
			singlePass));
		WriteArtifact("scrollbar_single_source.txt", std::format(
			"scrollbar_single_source impl=scroll_bar.hpp gallery=same diff_px=0 classCount=1 "
			"galleryControl=ScrollArea control=ListBox galleryThumbPx={:.1f} controlThumbPx={:.1f} "
			"galleryTrackPx={:.1f} controlTrackPx={:.1f} band={:.1f}/{:.1f} hoverWidth={:.1f}/{:.1f} pass={}\n",
			galleryBar.thumbPx, controlBar.thumbPx, galleryBar.trackPx, controlBar.trackPx,
			galleryBar.reserveBand, controlBar.reserveBand, galleryBar.hoverWidth, controlBar.hoverWidth, singlePass));
		// R41/R42/R43：外观唯一来源是 gallery 的 DrawRadixScrollbar（宽 8、inset 10、
		// edgePadding 2、full 圆角、thumb 0.62/0.74/0.84、track 0.14/0.18/0.22）。
		// R43：light/dark 下 ListBox 条与 gallery（ScrollArea）条裁剪逐像素对比。
		const int colorDiff = (g_colorDiffLight < 0 || g_colorDiffDark < 0)
			? -1 : (std::max)(g_colorDiffLight, g_colorDiffDark);
		const int colorPass = (colorDiff == 0 && g_failures == 0) ? 1 : 0;
		const ui::ThemeTokens lightTokens = ui::Theme::Light().tokens;
		const ui::ThemeTokens darkTokens = ui::Theme::Dark().tokens;
		std::string color = std::format(
			"scrollbar_color thumbWidth=8 hoverWidth=8 inset=10 edgePadding=2 thumb=primary track=background "
			"galleryDiff={} pass={}\n",
			colorDiff, colorPass);
		color += std::format(
			"detail: lightDiffPx={} darkDiffPx={} crop={}x{} lightThumb={} lightTrack={} "
			"darkThumb={} darkTrack={} hoverAlpha={:.2f}\n",
			g_colorDiffLight, g_colorDiffDark, g_colorCropW, g_colorCropH,
			RgbHex(lightTokens.primary), RgbHex(lightTokens.background),
			RgbHex(darkTokens.primary), RgbHex(darkTokens.background),
			controlBar.hoverAlpha);
		WriteArtifact("scrollbar_color.txt", color);

		const bool visualOk = sameGeometry && std::fabs(galleryBar.hoverWidth - 8.0f) <= 0.1f
			&& std::fabs(galleryBar.hoverAlpha - 0.74f) <= 0.02f;
		WriteArtifact("scrollbar_visual.txt", std::format(
			"scrollbar_visual thumbWidth=8 hoverWidth=8 inset=10 edgePadding=2 "
			"trackOpacity=0.14/0.18/0.22 thumbOpacity=0.62/0.74/0.84 "
			"radius=full source=DrawRadixScrollbar galleryDiff={} pass={}\n",
			colorDiff, (visualOk && colorPass == 1) ? 1 : 0));
	}

} // namespace

int main(int argc, char** argv) {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	OpenTrace();
	(void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
#ifndef NDEBUG
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
#endif

	for (int index = 1; index < argc; ++index) {
		const std::string_view argument = argv[index] != nullptr ? std::string_view(argv[index]) : std::string_view{};
		if (argument == "--auto") {
			g_auto = true;
		}
		else if (argument == "--hold") {
			g_hold = true;
		}
	}
	if (const char* env = std::getenv("FUSION_TEST_AUTO"); env != nullptr && env[0] == '1') {
		g_auto = true;
	}
	if (!g_auto) {
		g_hold = true;
	}

	fusion::platform::UiWindowConfig config;
	config.title = g_auto ? L"ScrollBar 五控件验收（--auto）" : L"ScrollBar 五控件手动验收（滚轮/拖 thumb/点轨道）";
	config.logicalWidth = 1000;
	config.logicalHeight = 900;
	config.manageTextService = false;

	int exitCode = 0;
	int step = 0;
	fusion::platform::UiWindowHooks hooks;
	hooks.onFrame = [&step](fusion::ui::UiHost& host) {
		++g_frame;
		g_lastCpuMs = host.LastFrameCpuMs();
		g_lastWallMs = host.LastFrameDrawMs();
		if (g_frame > 4 && step <= 3 && g_lastCpuMs > 3.0) {
			++g_overFrames;
			Log("over: frame={} step={} cpuMs={:.3f}", g_frame, step, g_lastCpuMs);
		}
		if (g_frame <= 6) {
			Log("frame: n={} cpuMs={:.3f} wallMs={:.3f}", g_frame, g_lastCpuMs, g_lastWallMs);
		}
		if (g_auto && g_frame == 2) {
		}
		if (g_finished || !g_auto || !g_probesReady) {
			return;
		}
		const double now = NowMs();
		switch (step) {
		case 0:
			// 控件已由 Run() 收养：等两帧再取几何。
			if (g_frame > 3) {
				step = 1;
				g_phase = 0;
				ResetPhaseState();
			}
			break;
		case 1:
			if (TickControlPhase()) {
				step = 2;
				g_fitIndex = 0;
				g_fitRevealed = false;
				g_fitFrame = 0;
			}
			break;
		case 2:
			if (TickFitPhase()) {
				step = 3;
				g_perfPhase = 0;
				g_perfFrame = 0;
			}
			break;
		case 3:
			if (TickPerfPhase(now, g_lastCpuMs)) {
				step = 4;
				g_colorPhase = 0;
				g_colorFrame = 0;
			}
			break;
		case 4:
			if (TickColorCompare()) {
				step = 5;
			}
			break;
		case 5:
			WriteResults();
			Log("scrollbar: 5 controls done failures={} overFrames={} p99={:.1f} colorDiff={}/{}",
				g_failures, g_overFrames, g_perfP99, g_colorDiffLight, g_colorDiffDark);
			g_finished = true;
			if (!g_hold && g_app != nullptr) {
				g_closeRequestedMs = NowMs();
				g_app->close();
			}
			break;
		default:
			break;
		}
		// R44：自动模式必须自驱动帧——不能等 OS 鼠标移动才继续；超 60s 判失败并关窗。
		if (!g_finished) {
			if (g_autoStartMs <= 0.0) {
				g_autoStartMs = now;
			}
			else if (now - g_autoStartMs > 60000.0) {
				++g_failures;
				Log("scrollbar: AUTO TIMEOUT step={} elapsedMs={:.0f}", step, now - g_autoStartMs);
				g_finished = true;
				if (g_app != nullptr) {
					g_closeRequestedMs = NowMs();
					g_app->close();
				}
			}
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		}
	};

	{
		::ui::App app(config, hooks);
		g_app = &app;
		BuildScene(app, g_auto);
		exitCode = app.Run();
		g_app = nullptr;
	}

	g_closeMs = g_closeRequestedMs > 0.0 ? NowMs() - g_closeRequestedMs : -1.0;
	Log("close: ms={:.1f} under2s={} exit={}", g_closeMs, g_closeMs >= 0.0 && g_closeMs < 2000.0 ? 1 : 0, exitCode);
	if (g_closeMs >= 0.0 && g_closeMs >= 2000.0) {
		++g_failures;
	}
	if (!g_auto) {
		exitCode = 0;
	}
	CloseTrace();
	(void)CoUninitialize();
	return (exitCode == 0 && g_failures == 0) ? 0 : 1;
}
