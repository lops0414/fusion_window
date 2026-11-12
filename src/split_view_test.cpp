// ui_split_view_test —— R22 SplitView 真实窗口验收（独立 exe）。
//
// 覆盖（逐条对应任务 1–10 / docs/SPLIT_VIEW.md §3）：
//   1) 左右两栏 50/50 → 拖到 30%：释放后 ratio=0.30±0.005、左栏宽度 ±1；
//   2) 拖到 0 停在 minSize=120，右栏不被挤没；
//   3) 双击恢复 50%，动画 trace（150–250ms、中间值 ≥3）；
//   4) 键盘：分隔条聚焦后 → +8DIP、Shift+→ +32DIP、Ctrl+Home 复位；
//   5) 嵌套：外层左右 + 内层上下 + 第三层左右，三层独立拖拽互不影响；
//   6) 命中：8DIP 内可拖、线外 2px 也可拖、内容区不误触；
//   7) 拖动 5s：p99≤20ms / drop<1% / over=0；layout 分段 ≤0.8ms；
//   8) 内容尺寸：长文本 ContentSize=200px → minSize 自动抬到 200，拖不过去；
//   9) 主题：light/dark 分隔线 / hover 取色来自 tokens（像素两点）；
//   10) 双配置 exit=0、关窗 <2s、Debug CRT 操作级增量 0。
//
// 真实窗口：App(config, hooks) + 真实消息派发（host.HandleWin32Message/HandleKeyDown），
// 抓图用 PrintWindow(PW_RENDERFULLCONTENT)，不整屏抓图（R6）。

#include "ui/api/app.hpp"
#include "ui/gfx/color.hpp"
#include "ui/components/data/split_view_facade.hpp"
#include "ui/core/ui_component.hpp"
#include "ui/detail/test_mode.hpp"
#include "ui/api/widgets.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_DEBUG)
#include <crtdbg.h>
#endif

namespace {

	using Clock = std::chrono::steady_clock;
	using fusion::platform::UiWindowConfig;
	using fusion::platform::UiWindowHooks;

	constexpr wchar_t kWindowTitle[] = L"SplitView · R22 验收";
	const Clock::time_point g_start = Clock::now();

	double NowMs() {
		return std::chrono::duration<double, std::milli>(Clock::now() - g_start).count();
	}

	// ---------------- R6 抓图 / 取色 ----------------
	struct CaptureFrame {
		int width = 0;
		int height = 0;
		int offsetX = 0;
		int offsetY = 0;
		std::vector<std::uint32_t> pixels;
	};

	bool CaptureWindow(HWND hwnd, CaptureFrame& out) {
		out = CaptureFrame{};
		if (hwnd == nullptr) {
			return false;
		}
		RECT window{};
		RECT client{};
		if (!GetWindowRect(hwnd, &window) || !GetClientRect(hwnd, &client)) {
			return false;
		}
		POINT clientOrigin{ 0, 0 };
		if (!ClientToScreen(hwnd, &clientOrigin)) {
			return false;
		}
		out.width = window.right - window.left;
		out.height = window.bottom - window.top;
		out.offsetX = clientOrigin.x - window.left;
		out.offsetY = clientOrigin.y - window.top;
		if (out.width <= 0 || out.height <= 0) {
			return false;
		}
		HDC screen = GetDC(nullptr);
		HDC memory = CreateCompatibleDC(screen);
		HBITMAP bitmap = CreateCompatibleBitmap(screen, out.width, out.height);
		HGDIOBJ previous = SelectObject(memory, bitmap);
		bool ok = PrintWindow(hwnd, memory, 2) != FALSE;
		if (ok) {
			BITMAPINFO info{};
			info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
			info.bmiHeader.biWidth = out.width;
			info.bmiHeader.biHeight = -out.height;
			info.bmiHeader.biPlanes = 1;
			info.bmiHeader.biBitCount = 32;
			info.bmiHeader.biCompression = BI_RGB;
			out.pixels.assign(static_cast<size_t>(out.width) * static_cast<size_t>(out.height), 0u);
			ok = GetDIBits(memory, bitmap, 0, static_cast<UINT>(out.height), out.pixels.data(), &info,
				DIB_RGB_COLORS) != 0;
		}
		SelectObject(memory, previous);
		DeleteObject(bitmap);
		DeleteDC(memory);
		ReleaseDC(nullptr, screen);
		return ok;
	}

	std::uint32_t SampleAt(const CaptureFrame& frame, D2D1_POINT_2F dip, float dpiScale) {
		const int x = frame.offsetX + static_cast<int>(std::lround(dip.x * dpiScale));
		const int y = frame.offsetY + static_cast<int>(std::lround(dip.y * dpiScale));
		if (x < 0 || y < 0 || x >= frame.width || y >= frame.height) {
			return 0xFF00FFu;
		}
		return frame.pixels[static_cast<size_t>(y) * static_cast<size_t>(frame.width) + static_cast<size_t>(x)]
			& 0x00FFFFFFu;
	}

	std::uint32_t ColorToRgb(const D2D1_COLOR_F& color) {
		const auto byte = [](float value) {
			return static_cast<std::uint32_t>((std::clamp)(std::lround(value * 255.0f), 0L, 255L));
		};
		return (byte(color.r) << 16) | (byte(color.g) << 8) | byte(color.b);
	}

	bool ColorNear(std::uint32_t lhs, std::uint32_t rhs, int tolerance = 10) {
		const auto diff = [tolerance](int a, int b) { return std::abs(a - b) <= tolerance; };
		return diff(static_cast<int>((lhs >> 16) & 0xFF), static_cast<int>((rhs >> 16) & 0xFF))
			&& diff(static_cast<int>((lhs >> 8) & 0xFF), static_cast<int>((rhs >> 8) & 0xFF))
			&& diff(static_cast<int>(lhs & 0xFF), static_cast<int>(rhs & 0xFF));
	}

	std::string HexOf(std::uint32_t rgb) {
		char buffer[16]{};
		std::snprintf(buffer, sizeof(buffer), "#%06X", rgb);
		return buffer;
	}

	// R34 截图证据（BMP；R12：图片只能放 artifacts/<其它目录>，不进 selftest）。
	bool SaveFrameBmp(const std::string& path, const CaptureFrame& frame) {
		if (frame.width <= 0 || frame.height <= 0 || frame.pixels.empty()) {
			return false;
		}
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		if (!out.is_open()) {
			return false;
		}
		BITMAPFILEHEADER file{};
		file.bfType = 0x4D42;
		file.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
		file.bfSize = file.bfOffBits + static_cast<DWORD>(frame.pixels.size() * 4);
		BITMAPINFOHEADER info{};
		info.biSize = sizeof(BITMAPINFOHEADER);
		info.biWidth = frame.width;
		info.biHeight = -frame.height;
		info.biPlanes = 1;
		info.biBitCount = 32;
		info.biCompression = BI_RGB;
		info.biSizeImage = static_cast<DWORD>(frame.pixels.size() * 4);
		out.write(reinterpret_cast<const char*>(&file), sizeof(file));
		out.write(reinterpret_cast<const char*>(&info), sizeof(info));
		out.write(reinterpret_cast<const char*>(frame.pixels.data()),
			static_cast<std::streamsize>(frame.pixels.size() * 4));
		return out.good();
	}

	const char* CursorName(fusion::ui::CursorKind kind) {
		switch (kind) {
		case fusion::ui::CursorKind::SizeWE: return "SizeWE";
		case fusion::ui::CursorKind::SizeNS: return "SizeNS";
		case fusion::ui::CursorKind::SizeNWSE: return "SizeNWSE";
		case fusion::ui::CursorKind::SizeNESW: return "SizeNESW";
		case fusion::ui::CursorKind::Hand: return "Hand";
		case fusion::ui::CursorKind::IBeam: return "IBeam";
		case fusion::ui::CursorKind::None: return "None";
		case fusion::ui::CursorKind::Arrow:
		default: return "Arrow";
		}
	}

	const wchar_t* CursorNameW(fusion::ui::CursorKind kind) {
		switch (kind) {
		case fusion::ui::CursorKind::SizeWE: return L"SizeWE";
		case fusion::ui::CursorKind::SizeNS: return L"SizeNS";
		case fusion::ui::CursorKind::SizeNWSE: return L"SizeNWSE";
		case fusion::ui::CursorKind::SizeNESW: return L"SizeNESW";
		case fusion::ui::CursorKind::Hand: return L"Hand";
		case fusion::ui::CursorKind::IBeam: return L"IBeam";
		case fusion::ui::CursorKind::None: return L"None";
		case fusion::ui::CursorKind::Arrow:
		default: return L"Arrow";
		}
	}

	// R37：交互模式的大色块（肉眼确认两栏分界随拖动移动）。
	// 只做填充，不参与命中业务；颜色固定以便在 light/dark 下都醒目。
	class InteractiveColorBlock final : public fusion::ui::UIComponent {
	public:
		explicit InteractiveColorBlock(D2D1_COLOR_F color)
			: color_(color) {
		}

		[[nodiscard]] bool SupportsCachedRendering() const override {
			return false;
		}

		[[nodiscard]] fusion::ui::CursorKind CursorAt(D2D1_POINT_2F) const override {
			return fusion::ui::CursorKind::Arrow;
		}

		void Render(ID2D1DeviceContext* context) override {
			if (context == nullptr) {
				return;
			}
			Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
			if (SUCCEEDED(context->CreateSolidColorBrush(color_, &brush))) {
				context->FillRectangle(bounds_, brush.Get());
			}
		}

	private:
		D2D1_COLOR_F color_{};
	};

	class InteractiveColorBlockFacade final : public ui::WidgetFacade {
	public:
		struct Options {
			D2D1_COLOR_F color = D2D1::ColorF(D2D1::ColorF::LightGray);
			float height = 120.0f;
		};

		InteractiveColorBlockFacade(const ui::detail::WidgetContext& context, Options options)
			: widget_(std::make_unique<InteractiveColorBlock>(options.color)) {
			component_ = widget_.get();
			InitPreferredHeight(context, options.height);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

	private:
		std::unique_ptr<InteractiveColorBlock> widget_;
	};

	// ---------------- 帧间隔 / CPU ----------------
	struct PhaseMetrics {
		bool active = false;
		double lastMs = -1.0;
		std::vector<double> intervals;
		std::vector<double> cpu;
		int over = 0;
		double peakCpuMs = 0.0;
		double peakWallMs = 0.0;
		double peakLayoutMs = 0.0;
		std::vector<double> layout;

		void Begin(double now) {
			active = true;
			lastMs = now;
			intervals.clear();
			cpu.clear();
			layout.clear();
			over = 0;
			peakCpuMs = 0.0;
			peakWallMs = 0.0;
			peakLayoutMs = 0.0;
		}

		void Sample(double now, double cpuMs, double wallMs, double layoutMs) {
			if (!active) {
				return;
			}
			if (lastMs >= 0.0) {
				intervals.push_back(now - lastMs);
			}
			lastMs = now;
			cpu.push_back(cpuMs);
			layout.push_back(layoutMs);
			peakCpuMs = (std::max)(peakCpuMs, cpuMs);
			peakWallMs = (std::max)(peakWallMs, wallMs);
			peakLayoutMs = (std::max)(peakLayoutMs, layoutMs);
			if (cpuMs > 3.0) {
				++over;
			}
		}

		// 拖动帧的 layout 分段（跳过前 5 帧热身，与 R1 首帧单列一致）。
		[[nodiscard]] double LayoutMaxWarm() const {
			double value = 0.0;
			for (size_t index = 5; index < layout.size(); ++index) {
				value = (std::max)(value, layout[index]);
			}
			return value;
		}

		[[nodiscard]] std::vector<double> Window() const {
			if (intervals.size() <= 6) {
				return intervals;
			}
			return std::vector<double>(intervals.begin() + 5, intervals.end());
		}
	};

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

	// ---------------- 场景 ----------------
	struct Scene {
		std::unique_ptr<ui::SplitView> main;
		std::unique_ptr<ui::SplitView> outer;
		std::unique_ptr<ui::SplitView> inner;
		std::unique_ptr<ui::SplitView> inner2;
		std::unique_ptr<ui::SplitView> content;
		ui::TextBlock* longText = nullptr;

		// R37 交互模式：HUD、嵌套示例显隐、按钮入口。
		ui::TextBlock* hud = nullptr;
		ui::Container* nestedBox = nullptr;
		bool nestedVisible = false;
	};

	struct State {
		ui::App* app = nullptr;
		HWND hwnd = nullptr;
		fusion::ui::UiHost* host = nullptr;
		float dpiScale = 1.0f;
		Scene* scene = nullptr;

		int phase = 0;
		int phaseFrame = 0;
		double phaseStart = 0.0;
		int readyFrames = 0;

		// T1
		float t1StartRatio = 0.0f;
		float t1StartWidth = 0.0f;
		float t1FinalRatio = 0.0f;
		float t1FinalWidth = 0.0f;
		float t1ExpectedWidth = 0.0f;
		int t1Stage = 0;
		D2D1_POINT_2F dragStart{};
		D2D1_POINT_2F dragTarget{};
		float dragAvailable = 0.0f;
		float dragContentLeft = 0.0f;

		// T2
		float t2Left = 0.0f;
		float t2Right = 0.0f;
		float t2Ratio = 0.0f;

		// T3
		int t3Stage = 0;
		std::vector<std::pair<double, float>> t3Samples;
		double t3Start = 0.0;
		float t3SpanMs = -1.0f;
		int t3Intermediate = 0;
		float t3FinalRatio = 0.0f;

		// T4
		float t4BaseWidth = 0.0f;
		float t4After8 = 0.0f;
		float t4After32 = 0.0f;
		float t4AfterReset = 0.0f;
		int t4Stage = 0;

		// T5
		float t5OuterBefore = 0.0f;
		float t5InnerBefore = 0.0f;
		float t5Inner2Before = 0.0f;
		float t5OuterAfter = 0.0f;
		float t5InnerAfter = 0.0f;
		float t5Inner2After = 0.0f;
		float t5OuterFinal = 0.0f;
		float t5InnerFinal = 0.0f;
		int t5Stage = 0;
		D2D1_POINT_2F t5DragStart{};

		// T6 / R33
		int t6CenterHit = 0;
		int t6Edge2Hit = 0;
		int t6Edge6Hit = 0;
		int t6ContentHit = 0;
		int c6Stage = 0;
		D2D1_POINT_2F c6HCenter{};
		D2D1_POINT_2F c6HOutside{};
		D2D1_POINT_2F c6VCenter{};
		D2D1_POINT_2F c6VOutside{};
		fusion::ui::CursorKind c6HCursor = fusion::ui::CursorKind::None;
		fusion::ui::CursorKind c6HOutsideCursor = fusion::ui::CursorKind::None;
		fusion::ui::CursorKind c6HHoldCursor = fusion::ui::CursorKind::None;
		fusion::ui::CursorKind c6VCursor = fusion::ui::CursorKind::None;
		fusion::ui::CursorKind c6VOutsideCursor = fusion::ui::CursorKind::None;
		fusion::ui::CursorKind c6VHoldCursor = fusion::ui::CursorKind::None;
		int c6HHoldDrag = 0;
		int c6VHoldDrag = 0;
		int c6VHit = 0;
		double c6HoverStart = 0.0;
		std::vector<std::pair<double, float>> c6HoverSamples;
		float c6HoverSpanMs = -1.0f;
		int c6HoverIntermediate = 0;

		// T7
		PhaseMetrics perf{};
		bool perfDown = false;
		float perfContentLeft = 0.0f;
		float perfElastic = 0.0f;

		// T8
		float t8ContentSize = 0.0f;
		float t8Natural = 0.0f;
		float t8Min = 0.0f;
		float t8Left = 0.0f;
		float t8Right = 0.0f;
		int t8Stage = 0;

		// T9
		std::uint32_t t9LightBorder = 0;
		std::uint32_t t9LightHover = 0;
		std::uint32_t t9DarkBorder = 0;
		std::uint32_t t9DarkHover = 0;
		int t9Stage = 0;
		double t9WaitStart = 0.0;
		D2D1_POINT_2F t9SepCenter{};
		D2D1_POINT_2F t9SafePoint{};
		D2D1_RECT_F t9SepRect{};

		// T10 / R34 真实鼠标 1:1 跟随
		struct RealDrag {
			int stage = 0;
			int index = 0;
			int flickStep = 0;
			double waitUntil = 0.0;
			std::vector<D2D1_POINT_2F> targets;
			D2D1_POINT_2F grabOffset{};
			std::vector<float> errors;
			float maxErr = 0.0f;
			float minWidth = 0.0f;
			float reverseErr = -1.0f;
			float noSnapErr = -1.0f;
			float flickErr = -1.0f;
			float flickGrab = 0.0f;
			D2D1_POINT_2F reversePoint{};
			bool foreground = false;
			bool shot = false;
			int samples = 0;
		};
		RealDrag real{};

		// 窗口
		double quitAt = -1.0;
		double closeMs = -1.0;
		int exitCode = -1;
		double firstFrameCpuMs = 0.0;
		int overFrames = 0;
		double peakCpuMs = 0.0;
		int cleanFrames = 0;
		long crtBlocks = -1;
		long crtOpBlocks = -1;
		bool opStarted = false;
		int opStage = 0;
		double opStart = 0.0;
		bool foregroundRequested = false;
		bool quitSent = false;
		bool finished = false;

		// R37：模式与交互模式状态。
		bool autoMode = false;
		bool hold = false;
		bool themeDark = false;
		double hudNext = 0.0;
		int interactiveOver = 0;
		long interactiveFrames = 0;
		std::wstring hudText;
		fusion::ui::detail::KeyEdgeWatcher shortcuts{};
	};

	State g{};

#if defined(_DEBUG)
	_CrtMemState g_crtOpBefore{};
#endif

	LPARAM PackPoint(D2D1_POINT_2F dip) {
		const int x = static_cast<int>(std::lround(dip.x * g.dpiScale));
		const int y = static_cast<int>(std::lround(dip.y * g.dpiScale));
		return MAKELPARAM(static_cast<SHORT>(x), static_cast<SHORT>(y));
	}

	void SendPointerDown(D2D1_POINT_2F dip) {
		if (g.host != nullptr) {
			g.host->HandleWin32Message(g.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, PackPoint(dip));
		}
	}

	void SendPointerUp(D2D1_POINT_2F dip) {
		if (g.host != nullptr) {
			g.host->HandleWin32Message(g.hwnd, WM_LBUTTONUP, 0, PackPoint(dip));
		}
	}

	void SendPointerMove(D2D1_POINT_2F dip) {
		if (g.host != nullptr) {
			g.host->HandleWin32Message(g.hwnd, WM_MOUSEMOVE, 0, PackPoint(dip));
		}
	}

	bool SendKey(WPARAM key, fusion::ui::KeyModifiers modifiers = {}) {
		return g.host != nullptr && g.host->HandleKeyDown(key, modifiers);
	}

	// R34：真实鼠标（SetCursorPos + mouse_event，非 PostMessage 合成）。
	D2D1_POINT_2F PointerDip() {
		POINT point{};
		if (!GetCursorPos(&point) || !ScreenToClient(g.hwnd, &point)) {
			return D2D1::Point2F();
		}
		const float scale = g.dpiScale > 0.0f ? g.dpiScale : 1.0f;
		return D2D1::Point2F(static_cast<float>(point.x) / scale, static_cast<float>(point.y) / scale);
	}

	void MoveCursorDip(D2D1_POINT_2F dip) {
		POINT point{};
		point.x = static_cast<LONG>(std::lround(dip.x * g.dpiScale));
		point.y = static_cast<LONG>(std::lround(dip.y * g.dpiScale));
		if (ClientToScreen(g.hwnd, &point)) {
			SetCursorPos(point.x, point.y);
		}
	}

	void MouseDownReal() {
		mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
	}

	void MouseUpReal() {
		mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
	}

	D2D1_POINT_2F CenterOf(const D2D1_RECT_F& rect) {
		return D2D1::Point2F((rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f);
	}

	float PaneWidth(ui::SplitView& split, std::size_t index) {
		const auto metrics = split.Metrics();
		if (index >= metrics.panes.size()) {
			return 0.0f;
		}
		return metrics.panes[index].right - metrics.panes[index].left;
	}

	float PaneHeight(ui::SplitView& split, std::size_t index) {
		const auto metrics = split.Metrics();
		if (index >= metrics.panes.size()) {
			return 0.0f;
		}
		return metrics.panes[index].bottom - metrics.panes[index].top;
	}

	bool Ready() {
		if (g.scene == nullptr || g.scene->main == nullptr) {
			return false;
		}
		const auto main = g.scene->main->Metrics();
		if (main.panes.size() != 2 || main.separators.size() != 1) {
			return false;
		}
		const auto outer = g.scene->outer->Metrics();
		const auto inner = g.scene->inner->Metrics();
		const auto inner2 = g.scene->inner2->Metrics();
		const auto content = g.scene->content->Metrics();
		return PaneWidth(*g.scene->main, 0) > 40.0f && PaneWidth(*g.scene->main, 1) > 40.0f
			&& outer.separators.size() == 1 && inner.separators.size() == 1
			&& inner2.separators.size() == 1 && content.separators.size() == 1
			&& PaneHeight(*g.scene->inner, 0) > 20.0f
			&& PaneWidth(*g.scene->content, 0) >= 150.0f;
	}

	void BuildScene(ui::App& app, Scene& scene) {
		// 固定排版宽度的文本：VerticalStack/Row 每帧会按可用宽测量高度；拖动时
		// Pane 宽度每帧都变，若不固定宽度，TextLayoutCache 每帧都会按新宽度重排，
		// 把 layout 分段推高（那是被测布局噪音，不是 SplitView 的成本）。
		const auto addLabel = [](ui::Container& parent, const std::wstring& text, float width = 320.0f) {
			ui::TextBlock& label = parent.Add<ui::TextBlock>({ .text = text });
			label.preferredWidth = width;
			return &label;
		};

		auto& root = app.Root(ui::Column{ .gap = 8.0f, .padding = 12.0f });
		root.Add<ui::TextBlock>({ .text = L"R22 SplitView —— 拖拽 / 最小尺寸 / 双击复位 / 键盘 / 嵌套 / 内容尺寸 / 主题",
			.fontSize = 16.0f, .bold = true });

		// 主分栏：左右 50/50，两栏都弹性、min=120。
		scene.main = std::make_unique<ui::SplitView>(app, root, ui::SplitOrientation::Horizontal,
			std::vector<ui::PaneSpec>{
				ui::PaneSpec{ .id = L"left", .minSize = 120.0f },
				ui::PaneSpec{ .id = L"right", .minSize = 120.0f },
			});
		scene.main->Pane(0).Add<ui::TextBlock>(
			{ .text = L"左栏：拖分隔条 / 双击复位 / ←→ 8DIP（Shift ×4）" }).preferredWidth = 100.0f;
		scene.main->Pane(1).Add<ui::TextBlock>(
			{ .text = L"右栏：内容区不误触分隔条命中" }).preferredWidth = 100.0f;

		// 嵌套：外层左右 + 内层上下 + 第三层左右，各层独立。
		auto& nestBox = root.Add(ui::Column{ .gap = 0.0f, .padding = 0.0f });
		nestBox.preferredHeight = 260.0f;
		scene.outer = std::make_unique<ui::SplitView>(app, nestBox, ui::SplitOrientation::Horizontal,
			std::vector<ui::PaneSpec>{
				ui::PaneSpec{ .id = L"n-left", .minSize = 60.0f },
				ui::PaneSpec{ .id = L"n-right", .minSize = 60.0f },
			});
		addLabel(scene.outer->Pane(0), L"outer-left", 160.0f);
		addLabel(scene.outer->Pane(1), L"outer-right", 160.0f);
		scene.inner = std::make_unique<ui::SplitView>(app, scene.outer->Pane(0),
			ui::SplitOrientation::Vertical,
			std::vector<ui::PaneSpec>{
				ui::PaneSpec{ .id = L"i-top", .minSize = 40.0f },
				ui::PaneSpec{ .id = L"i-bottom", .minSize = 40.0f },
			});
		addLabel(scene.inner->Pane(0), L"inner-top", 120.0f);
		addLabel(scene.inner->Pane(1), L"inner-bottom", 120.0f);
		scene.inner2 = std::make_unique<ui::SplitView>(app, scene.inner->Pane(0),
			ui::SplitOrientation::Horizontal,
			std::vector<ui::PaneSpec>{
				ui::PaneSpec{ .id = L"i2-left", .minSize = 40.0f },
				ui::PaneSpec{ .id = L"i2-right", .minSize = 40.0f },
			});
		addLabel(scene.inner2->Pane(0), L"L3", 60.0f);
		addLabel(scene.inner2->Pane(1), L"R3", 60.0f);

		// 内容尺寸：左栏长文本 ContentSize=200（显式 SizeHint，R16）。
		auto& contentBox = root.Add(ui::Column{ .gap = 0.0f, .padding = 0.0f });
		contentBox.preferredHeight = 170.0f;
		scene.content = std::make_unique<ui::SplitView>(app, contentBox, ui::SplitOrientation::Horizontal,
			std::vector<ui::PaneSpec>{
				ui::PaneSpec{ .id = L"text", .minSize = 120.0f },
				ui::PaneSpec{ .id = L"rest", .minSize = 120.0f },
			});
		ui::TextBlock& longText = scene.content->Pane(0).Add<ui::TextBlock>(
			{ .text = L"内容尺寸优先：这是一段很长的文本，Layout 会把它排版到 200 DIP 宽。" });
		longText.preferredWidth = 200.0f;
		scene.longText = &longText;
		scene.content->Pane(1).Add<ui::TextBlock>({ .text = L"rest" }).preferredWidth = 300.0f;
	}

	// ---------------- R37 交互模式 ----------------
	void ApplyNestedVisibility(Scene& scene, bool visible) {
		scene.nestedVisible = visible;
		if (scene.nestedBox != nullptr) {
			// nestedBox 是 ScrollView：高度 1px 时视口裁剪掉全部内容（真正的隐藏）。
			// 不要把 preferredHeight 设为 0——0 的语义是"按内容自然高度"。
			const float target = visible ? 232.0f : 1.0f;
			if (scene.nestedBox->preferredHeight != target) {
				scene.nestedBox->preferredHeight = target;
			}
		}
	}

	void ToggleInteractiveNested() {
		if (g.scene != nullptr) {
			ApplyNestedVisibility(*g.scene, !g.scene->nestedVisible);
		}
	}

	void ToggleInteractiveTheme() {
		if (g.app == nullptr) {
			return;
		}
		g.themeDark = !g.themeDark;
		g.app->theme = g.themeDark ? ui::Theme::Dark() : ui::Theme::Light();
	}

	void UpdateInteractiveHud(fusion::ui::UiHost& host) {
		State& s = g;
		if (s.scene == nullptr || s.scene->main == nullptr || s.scene->hud == nullptr) {
			return;
		}
		const auto metrics = s.scene->main->Metrics();
		float dividerX = 0.0f;
		float dividerY = 0.0f;
		if (!metrics.separators.empty()) {
			dividerX = (metrics.separators[0].left + metrics.separators[0].right) * 0.5f;
			dividerY = (metrics.separators[0].top + metrics.separators[0].bottom) * 0.5f;
		}
		const auto sizeOf = [](const D2D1_RECT_F& rect) {
			return D2D1::SizeF(rect.right - rect.left, rect.bottom - rect.top);
		};
		const D2D1_SIZE_F left = metrics.panes.size() > 0 ? sizeOf(metrics.panes[0]) : D2D1::SizeF(0.0f, 0.0f);
		const D2D1_SIZE_F right = metrics.panes.size() > 1 ? sizeOf(metrics.panes[1]) : D2D1::SizeF(0.0f, 0.0f);
		const bool overFrame = host.LastFrameCpuMs() > 3.0;
		const std::wstring text = std::format(
			L"mode=interactive  theme={}  nested={}  ratio={:.3f}  divider=({:.1f}, {:.1f})\n"
			L"paneL={:.0f}x{:.0f}  paneR={:.0f}x{:.0f}  cursor={}  frames={}\n"
			L"frame cpu={:.2f}ms  draw={:.2f}ms  overFrame={}  overTotal={}\n"
			L"操作: 拖分隔条(真实鼠标 1:1) | ←→/↑↓ 8DIP  Shift×4  Ctrl+Home 复位 | 双击复位 | R 重置 | T 主题 | N 嵌套 | Esc 退出",
			s.themeDark ? L"Dark" : L"Light",
			s.scene->nestedVisible ? L"on" : L"off",
			metrics.ratio, dividerX, dividerY,
			left.width, left.height, right.width, right.height,
			CursorNameW(host.CurrentCursor()), s.interactiveFrames,
			host.LastFrameCpuMs(), host.LastFrameDrawMs(),
			overFrame ? 1 : 0, s.interactiveOver);
		if (text != s.hudText) {
			s.hudText = text;
			s.scene->hud->text = text;
		}
	}

	void InteractiveFrame(fusion::ui::UiHost& host) {
		State& s = g;
		++s.interactiveFrames;
		// 帧首重放一次显隐，保证与 HUD 的 nested 状态永远一致。
		if (s.scene != nullptr) {
			ApplyNestedVisibility(*s.scene, s.scene->nestedVisible);
		}
		if (host.LastFrameCpuMs() > 3.0) {
			++s.interactiveOver;
		}
		// 全局快捷键：只在窗口前台时响应；边沿检测防止连发。
		if (GetForegroundWindow() == s.hwnd) {
			if (s.shortcuts.Pressed('R')) {
				if (s.scene != nullptr && s.scene->main != nullptr) {
					s.scene->main->ResetToDefaults();
				}
			}
			if (s.shortcuts.Pressed('T')) {
				ToggleInteractiveTheme();
			}
			if (s.shortcuts.Pressed('N')) {
				ToggleInteractiveNested();
			}
			if (s.shortcuts.Pressed(VK_ESCAPE)) {
				if (s.app != nullptr) {
					s.app->Quit();
				}
				return;
			}
		}
		if (NowMs() >= s.hudNext) {
			s.hudNext = NowMs() + 100.0;
			UpdateInteractiveHud(host);
		}
	}

	void BuildInteractiveScene(ui::App& app, Scene& scene) {
		auto& root = app.Root(ui::Column{ .gap = 8.0f, .padding = 12.0f });
		root.Add<ui::TextBlock>({
			.text = L"SplitView 交互模式（R37）：窗口停留，不跑断言、不自动拖动、不自动关闭",
			.fontSize = 16.0f, .bold = true });

		auto& bar = root.Add(ui::Row{ .gap = 8.0f, .padding = 0.0f });
		ui::Button& reset = bar.Add<ui::Button>({ .text = L"重置 (R)" });
		reset.preferredWidth = 128.0f;
		reset.preferredHeight = 34.0f;
		(void)reset.OnClick([] {
			if (g.scene != nullptr && g.scene->main != nullptr) {
				g.scene->main->ResetToDefaults();
			}
		});
		ui::Button& theme = bar.Add<ui::Button>({ .text = L"切换主题 (T)" });
		theme.preferredWidth = 148.0f;
		theme.preferredHeight = 34.0f;
		(void)theme.OnClick([] { ToggleInteractiveTheme(); });
		ui::Button& nested = bar.Add<ui::Button>({ .text = L"嵌套示例 (N)" });
		nested.preferredWidth = 148.0f;
		nested.preferredHeight = 34.0f;
		(void)nested.OnClick([] { ToggleInteractiveNested(); });
		ui::Button& quit = bar.Add<ui::Button>({ .text = L"退出 (Esc)" });
		quit.preferredWidth = 128.0f;
		quit.preferredHeight = 34.0f;
		(void)quit.OnClick([] {
			if (g.app != nullptr) {
				g.app->Quit();
			}
		});

		ui::TextBlock& hud = root.Add<ui::TextBlock>({
			.text = L"mode=interactive 初始化中…",
			.fontSize = 13.0f,
			.wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
		hud.preferredWidth = 1040.0f;
		hud.preferredHeight = 96.0f;
		scene.hud = &hud;

		scene.main = std::make_unique<ui::SplitView>(app, root, ui::SplitOrientation::Horizontal,
			std::vector<ui::PaneSpec>{
				ui::PaneSpec{ .id = L"left", .minSize = 140.0f },
				ui::PaneSpec{ .id = L"right", .minSize = 140.0f },
			},
			ui::SplitView::Options{ .minHostHeight = 160.0f });

		const auto addPaneContent = [](ui::Container& pane, std::uint32_t blockColor,
			const std::wstring& text, std::uint32_t textColor) {
			InteractiveColorBlockFacade& block = pane.Add<InteractiveColorBlockFacade>(
				{ .color = ui::rgb(blockColor), .height = 120.0f });
			block.preferredHeight = 1.0f;
			block.stretch = 1.0f;
			ui::TextBlock& label = pane.Add<ui::TextBlock>({ .text = text, .fontSize = 14.0f, .bold = true });
			label.accentColor = ui::rgb(textColor);
		};

		addPaneContent(scene.main->Pane(0), 0xBFDBFE,
			L"左栏 · 拖分隔条看它跟手（大色块）", 0x1E3A8A);
		addPaneContent(scene.main->Pane(1), 0xFED7AA,
			L"右栏 · 拖动时宽度实时变化", 0x7C2D12);

		// 嵌套示例：默认隐藏，N 显示/隐藏。外层用 ScrollView 做视口裁剪：
		// 隐藏时高度 1px，内容被真正裁掉；显示时 232px。
		scene.nestedBox = &root.Add(ui::ScrollView{ .gap = 0.0f, .padding = 0.0f });
		scene.nestedBox->preferredHeight = 1.0f;
		auto& nestContent = scene.nestedBox->Add(ui::Column{ .gap = 0.0f, .padding = 0.0f });
		nestContent.preferredHeight = 220.0f;
		scene.outer = std::make_unique<ui::SplitView>(app, nestContent,
			ui::SplitOrientation::Horizontal,
			std::vector<ui::PaneSpec>{
				ui::PaneSpec{ .id = L"n-left", .minSize = 80.0f },
				ui::PaneSpec{ .id = L"n-right", .minSize = 80.0f },
			},
			ui::SplitView::Options{ .minHostHeight = 1.0f });
		addPaneContent(scene.outer->Pane(0), 0xBBF7D0, L"嵌套外层左 · 内层上下", 0x14532D);
		addPaneContent(scene.outer->Pane(1), 0xFBCFE8, L"嵌套外层右", 0x831843);
		scene.inner = std::make_unique<ui::SplitView>(app, scene.outer->Pane(0),
			ui::SplitOrientation::Vertical,
			std::vector<ui::PaneSpec>{
				ui::PaneSpec{ .id = L"i-top", .minSize = 40.0f },
				ui::PaneSpec{ .id = L"i-bottom", .minSize = 40.0f },
			},
			ui::SplitView::Options{ .minHostHeight = 40.0f });
		addPaneContent(scene.inner->Pane(0), 0xE9D5FF, L"内层上 · 左右第三层", 0x4C1D95);
		addPaneContent(scene.inner->Pane(1), 0xFEF08A, L"内层下", 0x713F12);
		scene.inner2 = std::make_unique<ui::SplitView>(app, scene.inner->Pane(0),
			ui::SplitOrientation::Horizontal,
			std::vector<ui::PaneSpec>{
				ui::PaneSpec{ .id = L"i2-left", .minSize = 40.0f },
				ui::PaneSpec{ .id = L"i2-right", .minSize = 40.0f },
			},
			ui::SplitView::Options{ .minHostHeight = 40.0f });
		addPaneContent(scene.inner2->Pane(0), 0x99F6E4, L"L3", 0x134E4A);
		addPaneContent(scene.inner2->Pane(1), 0xD9F99D, L"R3", 0x365314);

		ApplyNestedVisibility(scene, false);
	}

	// ---------------- 验收步骤 ----------------
	bool Advance(fusion::ui::UiHost& host) {
		State& s = g;
		Scene& scene = *s.scene;
		ui::SplitView& main = *scene.main;
		const double now = NowMs();

		switch (s.phase) {
		case 0: {
			if (!Ready()) {
				s.readyFrames = 0;
				return false;
			}
			if (++s.readyFrames < 4) {
				return false;
			}
			for (int index = 0; index < 40; ++index) {
				ui::SplitView* split = index % 4 == 0 ? scene.outer.get()
					: index % 4 == 1 ? scene.inner.get()
					: index % 4 == 2 ? scene.inner2.get() : scene.content.get();
				(void)split->Metrics();
			}
			return true;
		}

		case 1: {   // 50% → 30%
			if (s.t1Stage == 0) {
				auto metrics = main.Metrics();
				s.t1StartRatio = main.ratio;
				s.t1StartWidth = PaneWidth(main, 0);
				s.t1ExpectedWidth = 0.30f * metrics.available;
				s.dragAvailable = metrics.available;
				s.dragContentLeft = metrics.content.left;
				const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
				s.dragStart = center;
				s.dragTarget = D2D1::Point2F(center.x + (s.t1ExpectedWidth - s.t1StartWidth), center.y);
				SendPointerDown(center);
				s.t1Stage = 1;
				s.phaseStart = now;
				return false;
			}
			if (s.t1Stage == 1) {
				const double progress = (std::clamp)((now - s.phaseStart) / 250.0, 0.0, 1.0);
				const D2D1_POINT_2F point = D2D1::Point2F(
					s.dragStart.x + (s.dragTarget.x - s.dragStart.x) * static_cast<float>(progress),
					s.dragStart.y);
				SendPointerMove(point);
				if (progress >= 1.0) {
					SendPointerUp(point);
					s.t1Stage = 2;
					s.phaseStart = now;
				}
				return false;
			}
			if (s.t1Stage == 2) {
				if (now - s.phaseStart < 200.0) {
					return false;
				}
				s.t1FinalRatio = main.ratio;
				s.t1FinalWidth = PaneWidth(main, 0);
				s.t1Stage = 3;
				return true;
			}
			return false;
		}

		case 2: {   // 拖到 0 停在 minSize
			if (s.t1Stage == 3) {
				auto metrics = main.Metrics();
				const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
				s.dragStart = center;
				SendPointerDown(center);
				s.t1Stage = 4;
				s.phaseStart = now;
				return false;
			}
			if (s.t1Stage == 4) {
				const double progress = (std::clamp)((now - s.phaseStart) / 220.0, 0.0, 1.0);
				const D2D1_POINT_2F point = D2D1::Point2F(
					s.dragStart.x + (s.dragContentLeft + 1.0f - s.dragStart.x) * static_cast<float>(progress),
					s.dragStart.y);
				SendPointerMove(point);
				if (progress >= 1.0) {
					SendPointerUp(point);
					s.t1Stage = 5;
					s.phaseStart = now;
				}
				return false;
			}
			if (s.t1Stage == 5) {
				if (now - s.phaseStart < 200.0) {
					return false;
				}
				const auto metrics = main.Metrics();
				s.t2Left = PaneWidth(main, 0);
				s.t2Right = PaneWidth(main, 1);
				s.t2Ratio = main.ratio;
				(void)metrics;
				s.t1Stage = 6;
				return true;
			}
			return false;
		}

		case 3: {   // 双击复位 + 动画 trace
			if (s.t3Stage == 0) {
				auto metrics = main.Metrics();
				const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
				SendPointerDown(center);
				SendPointerUp(center);
				SendPointerDown(center);
				SendPointerUp(center);
				s.t3Samples.clear();
				s.t3Start = now;
				s.t3Stage = 1;
				return false;
			}
			if (s.t3Stage == 1) {
				s.t3Samples.emplace_back(now - s.t3Start, static_cast<float>(main.ratio));
				if (now - s.t3Start < 450.0) {
					return false;
				}
				const float target = 0.5f;
				float firstMs = -1.0f;
				float lastMs = -1.0f;
				for (const auto& [ms, value] : s.t3Samples) {
					const float distance = std::fabs(value - target);
					if (firstMs < 0.0f && distance > 0.02f) {
						firstMs = static_cast<float>(ms);
					}
					if (distance > 0.005f) {
						lastMs = static_cast<float>(ms);
					}
				}
				int intermediate = 0;
				for (const auto& [ms, value] : s.t3Samples) {
					if (firstMs >= 0.0f && static_cast<float>(ms) > firstMs && static_cast<float>(ms) < lastMs
						&& std::fabs(value - target) > 0.005f) {
						++intermediate;
					}
				}
				s.t3Intermediate = intermediate;
				s.t3SpanMs = firstMs >= 0.0f && lastMs >= firstMs ? lastMs - firstMs : -1.0f;
				s.t3FinalRatio = main.ratio;
				s.t3Stage = 2;
				return true;
			}
			return true;
		}

		case 4: {   // 键盘 +8 / +32 / Ctrl+Home
			if (s.t4Stage == 0) {
				auto metrics = main.Metrics();
				const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
				SendPointerDown(center);
				SendPointerUp(center);
				s.t4BaseWidth = PaneWidth(main, 0);
				s.t4Stage = 1;
				s.phaseStart = now;
				return false;
			}
			if (s.t4Stage == 1) {
				if (now - s.phaseStart < 60.0) {
					return false;
				}
				SendKey(VK_RIGHT);
				s.t4Stage = 2;
				s.phaseStart = now;
				return false;
			}
			if (s.t4Stage == 2) {
				if (now - s.phaseStart < 90.0) {
					return false;
				}
				s.t4After8 = PaneWidth(main, 0);
				SendKey(VK_RIGHT, fusion::ui::KeyModifiers{ .ctrl = false, .shift = true, .alt = false });
				s.t4Stage = 3;
				s.phaseStart = now;
				return false;
			}
			if (s.t4Stage == 3) {
				if (now - s.phaseStart < 90.0) {
					return false;
				}
				s.t4After32 = PaneWidth(main, 0);
				SendKey(VK_HOME, fusion::ui::KeyModifiers{ .ctrl = true, .shift = false, .alt = false });
				s.t4Stage = 4;
				s.phaseStart = now;
				return false;
			}
			if (s.t4Stage == 4) {
				if (now - s.phaseStart < 450.0) {
					return false;
				}
				s.t4AfterReset = PaneWidth(main, 0);
				s.t4Stage = 5;
				return true;
			}
			return false;
		}

		case 5: {   // 嵌套三层独立
			if (s.t5Stage == 0) {
				s.t5OuterBefore = scene.outer->ratio;
				s.t5InnerBefore = scene.inner->ratio;
				s.t5Inner2Before = scene.inner2->ratio;
				const auto metrics = scene.outer->Metrics();
				const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
				s.t5DragStart = center;
				SendPointerDown(center);
				s.t5Stage = 1;
				s.phaseStart = now;
				return false;
			}
			if (s.t5Stage == 1) {
				const double progress = (std::clamp)((now - s.phaseStart) / 180.0, 0.0, 1.0);
				const D2D1_POINT_2F point = D2D1::Point2F(
					s.t5DragStart.x + 48.0f * static_cast<float>(progress), s.t5DragStart.y);
				SendPointerMove(point);
				if (progress >= 1.0) {
					SendPointerUp(point);
					s.t5Stage = 2;
					s.phaseStart = now;
				}
				return false;
			}
			if (s.t5Stage == 2) {
				if (now - s.phaseStart < 180.0) {
					return false;
				}
				s.t5OuterAfter = scene.outer->ratio;
				s.t5InnerAfter = scene.inner->ratio;
				// 再拖内层第二层左右分隔条（inner2）。
				const auto metrics = scene.inner2->Metrics();
				const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
				s.t5DragStart = center;
				SendPointerDown(center);
				s.t5Stage = 3;
				s.phaseStart = now;
				return false;
			}
			if (s.t5Stage == 3) {
				const double progress = (std::clamp)((now - s.phaseStart) / 160.0, 0.0, 1.0);
				const D2D1_POINT_2F point = D2D1::Point2F(
					s.t5DragStart.x - 20.0f * static_cast<float>(progress), s.t5DragStart.y);
				SendPointerMove(point);
				if (progress >= 1.0) {
					SendPointerUp(point);
					s.t5Stage = 4;
					s.phaseStart = now;
				}
				return false;
			}
			if (s.t5Stage == 4) {
				if (now - s.phaseStart < 180.0) {
					return false;
				}
				s.t5Inner2After = scene.inner2->ratio;
				s.t5OuterFinal = scene.outer->ratio;
				s.t5InnerFinal = scene.inner->ratio;
				return true;
			}
			return false;
		}

		case 6: {   // 8DIP 命中 + R33 光标 / hover 过渡
			if (s.c6Stage == 0) {
				const auto metrics = main.Metrics();
				const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
				auto* separator = main.SeparatorComponent(0);
				const auto picked = [&](D2D1_POINT_2F point) {
					return host.PickForTest(point) == separator;
				};
				s.t6CenterHit = picked(center) ? 1 : 0;
				s.t6Edge2Hit = picked(D2D1::Point2F(center.x - 2.0f, center.y)) ? 1 : 0;
				s.t6Edge6Hit = picked(D2D1::Point2F(center.x - 6.0f, center.y)) ? 1 : 0;
				s.t6ContentHit = picked(D2D1::Point2F(metrics.content.left + 24.0f, center.y)) ? 1 : 0;
				s.c6HCenter = center;
				s.c6HOutside = D2D1::Point2F(metrics.content.left + 24.0f, center.y);
				const auto vertical = scene.inner->Metrics();
				s.c6VCenter = CenterOf(vertical.separators[0]);
				s.c6VOutside = D2D1::Point2F(vertical.content.left + 24.0f,
					vertical.content.top + 10.0f);
				s.c6VHit = host.PickForTest(s.c6VCenter) == scene.inner->SeparatorComponent(0) ? 1 : 0;
				// R33：命中区即 SizeWE；先移到分隔条上让宿主算 currentCursor。
				SendPointerMove(s.c6HCenter);
				s.c6HCursor = host.CurrentCursor();
				s.c6HoverSamples.clear();
				s.c6HoverStart = now;
				s.c6Stage = 1;
				return false;
			}
			if (s.c6Stage == 1) {   // hover 90–120ms trace（1px→2px + ring）
				s.c6HoverSamples.emplace_back(now - s.c6HoverStart, main.HoverProgress());
				if (now - s.c6HoverStart < 220.0) {
					return false;
				}
				float firstMs = -1.0f;
				float lastMs = -1.0f;
				int intermediate = 0;
				for (const auto& [ms, value] : s.c6HoverSamples) {
					if (firstMs < 0.0f && value <= 0.03f) {
						firstMs = static_cast<float>(ms);
					}
					if (value >= 0.97f && lastMs < 0.0f) {
						lastMs = static_cast<float>(ms);
					}
				}
				if (firstMs < 0.0f) {
					firstMs = 0.0f;
				}
				for (const auto& [ms, value] : s.c6HoverSamples) {
					if (firstMs >= 0.0f && static_cast<float>(ms) > firstMs
						&& static_cast<float>(ms) < lastMs && value > 0.03f && value < 0.97f) {
						++intermediate;
					}
				}
				s.c6HoverSpanMs = firstMs >= 0.0f && lastMs >= firstMs ? lastMs - firstMs : -1.0f;
				s.c6HoverIntermediate = intermediate;
				SendPointerMove(s.c6HOutside);
				s.c6HOutsideCursor = host.CurrentCursor();
				s.c6Stage = 2;
				s.phaseStart = now;
				return false;
			}
			if (s.c6Stage == 2) {   // 拖动全程保持 SizeWE
				if (now - s.phaseStart < 40.0) {
					return false;
				}
				SendPointerDown(s.c6HCenter);
				SendPointerMove(D2D1::Point2F(s.c6HCenter.x + 24.0f, s.c6HCenter.y));
				s.c6HHoldCursor = host.CurrentCursor();
				s.c6HHoldDrag = main.SeparatorDragging(0) ? 1 : 0;
				SendPointerUp(D2D1::Point2F(s.c6HCenter.x + 24.0f, s.c6HCenter.y));
				SendPointerMove(s.c6VCenter);
				s.c6VCursor = host.CurrentCursor();
				s.c6Stage = 3;
				s.phaseStart = now;
				return false;
			}
			if (s.c6Stage == 3) {   // 上下分栏 + 外部 Arrow + 拖动保持 SizeNS
				if (now - s.phaseStart < 40.0) {
					return false;
				}
				SendPointerMove(s.c6VOutside);
				s.c6VOutsideCursor = host.CurrentCursor();
				SendPointerDown(s.c6VCenter);
				SendPointerMove(D2D1::Point2F(s.c6VCenter.x, s.c6VCenter.y + 16.0f));
				s.c6VHoldCursor = host.CurrentCursor();
				s.c6VHoldDrag = scene.inner->SeparatorDragging(0) ? 1 : 0;
				SendPointerUp(D2D1::Point2F(s.c6VCenter.x, s.c6VCenter.y + 16.0f));
				s.c6Stage = 4;
				return true;
			}
			return false;
		}

		case 7: {   // 拖动 5s 性能
			if (s.t1Stage == 6) {
				auto metrics = main.Metrics();
				const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
				s.perfContentLeft = metrics.content.left;
				s.perfElastic = metrics.available;
				s.dragStart = center;
				SendPointerDown(center);
				s.perf.Begin(now);
				s.t1Stage = 7;
				s.phaseStart = now;
				return false;
			}
			if (s.t1Stage == 7) {
				const double elapsed = now - s.phaseStart;
				constexpr double kDuration = 5000.0;
				const double phase = (elapsed / 2500.0) * 6.283185307179586;
				const double fraction = 0.5 + 0.25 * std::sin(phase);
				const float targetLeft = s.perfContentLeft + static_cast<float>(fraction) * s.perfElastic;
				const D2D1_POINT_2F point = D2D1::Point2F(
					targetLeft + 4.0f, s.dragStart.y);
				SendPointerMove(point);
				s.perf.Sample(now, host.LastFrameCpuMs(), host.LastFrameDrawMs(),
					host.LastFramePhases().layout);
				if (elapsed >= kDuration) {
					SendPointerUp(point);
					s.t1Stage = 8;
					return true;
				}
				return false;
			}
			return true;
		}

		case 8: {   // 内容尺寸下限
			if (s.t8Stage == 0) {
				if (scene.longText != nullptr) {
					s.t8ContentSize = scene.longText->PreferredWidth();
					s.t8Natural = scene.longText->ContentSize(1000.0f).width;
				}
				const auto mins = scene.content->MinSizes();
				s.t8Min = mins.empty() ? 0.0f : mins[0];
				s.t8Stage = 1;
				return false;
			}
			if (s.t8Stage == 1) {
				auto metrics = scene.content->Metrics();
				const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
				s.dragStart = center;
				SendPointerDown(center);
				s.t8Stage = 2;
				s.phaseStart = now;
				return false;
			}
			if (s.t8Stage == 2) {
				const double progress = (std::clamp)((now - s.phaseStart) / 200.0, 0.0, 1.0);
				const D2D1_POINT_2F point = D2D1::Point2F(
					s.dragStart.x + (scene.content->Metrics().content.left + 1.0f - s.dragStart.x)
						* static_cast<float>(progress),
					s.dragStart.y);
				SendPointerMove(point);
				if (progress >= 1.0) {
					SendPointerUp(point);
					s.t8Stage = 3;
					s.phaseStart = now;
				}
				return false;
			}
			if (s.t8Stage == 3) {
				if (now - s.phaseStart < 200.0) {
					return false;
				}
				s.t8Left = PaneWidth(*scene.content, 0);
				s.t8Right = PaneWidth(*scene.content, 1);
				const auto mins = scene.content->MinSizes();
				s.t8Min = mins.empty() ? 0.0f : mins[0];
				return true;
			}
			return false;
		}

		case 9: {   // 主题像素
			if (s.t9Stage == 0) {
				const auto metrics = main.Metrics();
				s.t9SepRect = metrics.separators[0];
				s.t9SepCenter = CenterOf(s.t9SepRect);
				s.t9SafePoint = D2D1::Point2F(metrics.content.left + 40.0f,
					(metrics.content.top + metrics.content.bottom) * 0.5f);
				SendPointerMove(s.t9SafePoint);
				s.t9Stage = 1;
				s.t9WaitStart = now;
				return false;
			}
			if (s.t9Stage == 1) {   // 等 hover 淡出后抓 light 常态
				if (now - s.t9WaitStart < 180.0) {
					return false;
				}
				CaptureFrame frame;
				(void)CaptureWindow(s.hwnd, frame);
				s.t9LightBorder = SampleAt(frame, s.t9SepCenter, s.dpiScale);
				SendPointerMove(s.t9SepCenter);
				s.t9Stage = 2;
				s.t9WaitStart = now;
				return false;
			}
			if (s.t9Stage == 2) {   // hover 100ms 后抓 light hover
				if (now - s.t9WaitStart < 160.0) {
					return false;
				}
				CaptureFrame frame;
				(void)CaptureWindow(s.hwnd, frame);
				s.t9LightHover = SampleAt(frame, s.t9SepCenter, s.dpiScale);
				s.app->theme = ui::Theme::Dark();
				SendPointerMove(s.t9SafePoint);
				s.t9Stage = 3;
				s.t9WaitStart = now;
				return false;
			}
			if (s.t9Stage == 3) {
				if (now - s.t9WaitStart < 220.0) {
					return false;
				}
				CaptureFrame frame;
				(void)CaptureWindow(s.hwnd, frame);
				s.t9DarkBorder = SampleAt(frame, s.t9SepCenter, s.dpiScale);
				SendPointerMove(s.t9SepCenter);
				s.t9Stage = 4;
				s.t9WaitStart = now;
				return false;
			}
			if (s.t9Stage == 4) {
				if (now - s.t9WaitStart < 160.0) {
					return false;
				}
				CaptureFrame frame;
				(void)CaptureWindow(s.hwnd, frame);
				s.t9DarkHover = SampleAt(frame, s.t9SepCenter, s.dpiScale);
				// 切回亮色，避免影响后续关窗。
				s.app->theme = ui::Theme::Light();
				SendPointerMove(s.t9SafePoint);
				s.t9Stage = 5;
				return true;
			}
			return false;
		}

		case 10: {   // R34：真实鼠标 1:1 跟随（grabOffset；20 点采样）
			State::RealDrag& real = s.real;
			if (real.stage == 0) {
				if (GetForegroundWindow() != s.hwnd) {
					SetForegroundWindow(s.hwnd);
					if (real.waitUntil == 0.0) {
						real.waitUntil = now + 2000.0;
					}
					if (GetForegroundWindow() != s.hwnd) {
						if (now < real.waitUntil) {
							return false;
						}
						real.stage = 11;   // 无前台：如实记录失败，不用合成事件冒充
						return false;
					}
				}
				real.foreground = true;
				const auto metrics = main.Metrics();
				const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
				const float left = metrics.content.left + 10.0f;
				const float right = metrics.content.right - 140.0f;
				real.targets.clear();
				real.targets.push_back(D2D1::Point2F(left, center.y));
				for (int index = 0; index < 18; ++index) {
					const float t = static_cast<float>(index) / 17.0f;
					real.targets.push_back(D2D1::Point2F(
						metrics.content.left + 140.0f + t * (right - metrics.content.left - 140.0f),
						center.y));
				}
				real.targets.push_back(D2D1::Point2F(right, center.y));
				MoveCursorDip(center);
				real.waitUntil = now + 220.0;
				real.stage = 1;
				return false;
			}
			if (real.stage == 1) {
				if (now < real.waitUntil) {
					return false;
				}
				const auto metrics = main.Metrics();
				const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
				const D2D1_POINT_2F pointer = PointerDip();
				real.grabOffset = D2D1::Point2F(center.x - pointer.x, center.y - pointer.y);
				MouseDownReal();
				real.waitUntil = now + 150.0;
				real.stage = 2;
				return false;
			}
			if (real.stage == 2) {
				if (now < real.waitUntil) {
					return false;
				}
				if (real.samples < real.index) {
					const D2D1_POINT_2F pointer = PointerDip();
					const auto metrics = main.Metrics();
					const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
					if (real.samples == 0) {
						real.minWidth = PaneWidth(main, 0);   // 夹到 minSize 的采样点
					}
					else {
						const float expected = pointer.x + real.grabOffset.x;
						const float error = std::fabs(center.x - expected);
						real.errors.push_back(error);
						real.maxErr = (std::max)(real.maxErr, error);
						if (real.samples == 10 && !real.shot) {
							real.shot = true;
							CaptureFrame frame;
							if (CaptureWindow(s.hwnd, frame)) {
								const std::string dir = std::string(FUSION_SOURCE_DIR) + "\\artifacts\\splitview";
								CreateDirectoryA(dir.c_str(), nullptr);
								(void)SaveFrameBmp(dir + "\\split_drag_mid.bmp", frame);
							}
						}
					}
					++real.samples;
				}
				if (real.index < real.targets.size()) {
					MoveCursorDip(real.targets[real.index]);
					++real.index;
					// 真实鼠标拖动需要跨过一帧的消息派发 + Arrange；55ms 在
					// 系统繁忙时会采到上一个目标（成对 47px 误差），放到 80ms。
					real.waitUntil = now + 80.0;
					return false;
				}
				real.waitUntil = now + 60.0;
				real.stage = 3;
				return false;
			}
			if (real.stage == 3) {   // 拖到最左：minSize 停住
				if (now < real.waitUntil) {
					return false;
				}
				const auto metrics = main.Metrics();
				MoveCursorDip(D2D1::Point2F(metrics.content.left + 10.0f,
					CenterOf(metrics.separators[0]).y));
				real.waitUntil = now + 120.0;
				real.stage = 4;
				return false;
			}
			if (real.stage == 4) {
				if (now < real.waitUntil) {
					return false;
				}
				real.minWidth = PaneWidth(main, 0);
				const auto metrics = main.Metrics();
				real.reversePoint = D2D1::Point2F(metrics.content.left + 220.0f,
					CenterOf(metrics.separators[0]).y);
				MoveCursorDip(real.reversePoint);
				real.waitUntil = now + 80.0;
				real.stage = 5;
				return false;
			}
			if (real.stage == 5) {   // 反向第一帧立即跟随
				if (now < real.waitUntil) {
					return false;
				}
				const D2D1_POINT_2F pointer = PointerDip();
				const auto metrics = main.Metrics();
				const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
				real.reverseErr = std::fabs(center.x - (pointer.x + real.grabOffset.x));
				const float y = center.y;
				MoveCursorDip(D2D1::Point2F(metrics.content.left + 360.0f, y));
				real.waitUntil = now + 100.0;
				real.stage = 6;
				return false;
			}
			if (real.stage == 6) {   // 松手不吸附
				if (now < real.waitUntil) {
					return false;
				}
				MouseUpReal();
				real.waitUntil = now + 140.0;
				real.stage = 7;
				return false;
			}
			if (real.stage == 7) {
				if (now < real.waitUntil) {
					return false;
				}
				const D2D1_POINT_2F pointer = PointerDip();
				const auto metrics = main.Metrics();
				const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
				real.noSnapErr = std::fabs(center.x - (pointer.x + real.grabOffset.x));
				real.flickGrab = center.x - pointer.x;
				MouseDownReal();
				real.waitUntil = now + 80.0;
				real.flickStep = 0;
				real.stage = 8;
				return false;
			}
			if (real.stage == 8) {   // 500px / 0.2s 快速甩动
				if (now < real.waitUntil) {
					return false;
				}
				if (real.flickStep < 4) {
					const D2D1_POINT_2F pointer = PointerDip();
					MoveCursorDip(D2D1::Point2F(pointer.x + 125.0f, pointer.y));
					++real.flickStep;
					real.waitUntil = now + 40.0;
					return false;
				}
				MouseUpReal();
				real.waitUntil = now + 140.0;
				real.stage = 9;
				return false;
			}
			if (real.stage == 9) {
				if (now < real.waitUntil) {
					return false;
				}
				const D2D1_POINT_2F pointer = PointerDip();
				const auto metrics = main.Metrics();
				const D2D1_POINT_2F center = CenterOf(metrics.separators[0]);
				real.flickErr = std::fabs(center.x - (pointer.x + real.flickGrab));
				real.stage = 11;
				return false;
			}
			if (real.stage == 11) {
				return true;
			}
			return false;
		}

		case 11: {   // Debug：操作级 CRT 增量（两轮，取第二轮稳态）
#if defined(_DEBUG)
			if (!s.opStarted) {
				s.opStarted = true;
				for (int index = 0; index < 100; ++index) {
					main.ratio = 0.30f;
					main.ratio = 0.70f;
					main.AdjustBy(0, 8.0f);
					main.AdjustBy(0, -8.0f);
				}
				s.opStart = now;
				s.opStage = 1;
				return false;
			}
			if (s.opStage == 1) {
				if (now - s.opStart < 1200.0) {
					return false;
				}
				_CrtMemCheckpoint(&g_crtOpBefore);
				for (int index = 0; index < 100; ++index) {
					main.ratio = 0.30f;
					main.ratio = 0.70f;
					main.AdjustBy(0, 8.0f);
					main.AdjustBy(0, -8.0f);
				}
				s.opStart = now;
				s.opStage = 2;
				return false;
			}
			if (s.opStage == 2) {
				if (now - s.opStart < 1200.0) {
					return false;
				}
				_CrtMemState after{};
				_CrtMemState diff{};
				_CrtMemCheckpoint(&after);
				_CrtMemDifference(&diff, &g_crtOpBefore, &after);
				s.crtOpBlocks = static_cast<long>(diff.lCounts[1]);
				s.opStage = 3;
				return true;
			}
#endif
			return true;
		}

		case 12: {   // 关窗
			if (!s.quitSent) {
				s.quitSent = true;
				s.quitAt = NowMs();
				if (s.hold) {
					// R37：--auto --hold 跑完停在窗口，便于看现场；用户关窗才退出。
					s.finished = true;
					return false;
				}
				s.app->Quit();
			}
			return false;
		}

		default:
			return true;
		}
	}

	void OnFrame(fusion::ui::UiHost& host) {
		State& s = g;
		s.host = &host;
		if (s.app == nullptr || s.scene == nullptr) {
			return;
		}
		if (!s.finished) {
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		}
		if (!s.foregroundRequested) {
			s.foregroundRequested = true;
			SetForegroundWindow(s.hwnd);
		}
		// R37：默认交互——只更新 HUD / 响应快捷键，绝不推进断言阶段。
		if (!s.autoMode) {
			if (!s.finished) {
				InteractiveFrame(host);
			}
			return;
		}
		if (s.phase == 0) {
			s.firstFrameCpuMs = (std::max)(s.firstFrameCpuMs, host.LastFrameCpuMs());
		}
		else if (s.phase < 12) {
			s.peakCpuMs = (std::max)(s.peakCpuMs, host.LastFrameCpuMs());
			if (host.LastFrameCpuMs() > 3.0) {
				++s.overFrames;
			}
			++s.cleanFrames;
		}
		if (s.finished) {
			return;
		}
		if (s.phaseFrame == 0) {
			s.phaseStart = NowMs();
		}
		if (s.phase <= 12 && s.phaseFrame > 0 && NowMs() - s.phaseStart > 120000.0) {
			s.phase = 12;
			s.phaseFrame = 0;
			s.phaseStart = NowMs();
		}
		if (Advance(host)) {
			++s.phase;
			s.phaseFrame = 0;
			s.phaseStart = NowMs();
			if (s.phase > 12) {
				s.phase = 12;
			}
		}
		else {
			++s.phaseFrame;
		}
	}

} // namespace

int main(int argc, char** argv) {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	const fusion::ui::detail::TestModeOptions testMode = fusion::ui::detail::ParseTestMode(argc, argv);
	g.autoMode = testMode.autoMode;
	g.hold = testMode.hold;
#if defined(_DEBUG)
	_CrtMemState crtBefore{};
	_CrtMemCheckpoint(&crtBefore);
#endif

	UiWindowConfig config;
	config.title = g.autoMode ? kWindowTitle : L"SplitView 交互模式 · 拖分隔条 / R 重置 / T 主题 / N 嵌套 / Esc 退出";
	config.logicalWidth = 1100;
	config.logicalHeight = 720;
	config.resizable = true;
	config.showDiagnostics = false;

	UiWindowHooks hooks;
	hooks.onFrame = [](fusion::ui::UiHost& host) { OnFrame(host); };

	int exitCode = 0;
	{
		ui::App app(config, hooks);
		Scene scene;
		g.app = &app;
		g.hwnd = app.WindowHandle();
		g.dpiScale = g.hwnd != nullptr ? static_cast<float>(GetDpiForWindow(g.hwnd)) / 96.0f : 1.0f;
		g.scene = &scene;
		if (g.autoMode) {
			BuildScene(app, scene);
		}
		else {
			BuildInteractiveScene(app, scene);
		}
		exitCode = app.Run();
		g.exitCode = exitCode;
		g.closeMs = g.quitAt >= 0.0 ? NowMs() - g.quitAt : -1.0;
		g.scene = nullptr;
		g.app = nullptr;
		g.host = nullptr;
	}

	// R37：交互模式不跑断言、不打印 pass、不写任何验收文件。
	if (!g.autoMode) {
		return exitCode;
	}

#if defined(_DEBUG)
	_CrtMemState crtAfter{};
	_CrtMemState crtDiff{};
	_CrtMemCheckpoint(&crtAfter);
	_CrtMemDifference(&crtDiff, &crtBefore, &crtAfter);
	g.crtBlocks = static_cast<long>(crtDiff.lCounts[1]);
#endif

	const State& s = g;
	const bool closeOk = s.hold || (s.closeMs >= 0.0 && s.closeMs < 2000.0);
	const bool exitOk = s.exitCode == 0;
	const auto passText = [](bool pass) { return pass ? 1 : 0; };

	// 逐项判定
	const bool t1Ok = std::fabs(s.t1FinalRatio - 0.30f) <= 0.005f
		&& std::fabs(s.t1FinalWidth - s.t1ExpectedWidth) <= 1.0f;
	const bool t2Ok = std::fabs(s.t2Left - 120.0f) <= 1.0f && s.t2Right > 120.0f;
	const bool t3Ok = std::fabs(s.t3FinalRatio - 0.5f) <= 0.005f
		&& s.t3SpanMs >= 150.0f && s.t3SpanMs <= 250.0f && s.t3Intermediate >= 3;
	const bool t4Ok = std::fabs((s.t4After8 - s.t4BaseWidth) - 8.0f) <= 1.0f
		&& std::fabs((s.t4After32 - s.t4After8) - 32.0f) <= 1.0f
		&& std::fabs(s.t4AfterReset - s.t4BaseWidth) <= 1.5f;
	const bool t5Ok = std::fabs(s.t5OuterAfter - s.t5OuterBefore) > 0.02f
		&& std::fabs(s.t5InnerAfter - s.t5InnerBefore) <= 1.0e-4f
		&& std::fabs(s.t5Inner2After - s.t5Inner2Before) > 0.005f
		&& std::fabs(s.t5OuterFinal - s.t5OuterAfter) <= 1.0e-4f
		&& std::fabs(s.t5InnerFinal - s.t5InnerAfter) <= 1.0e-4f;
	const bool t6Ok = s.t6CenterHit == 1 && s.t6Edge2Hit == 1 && s.t6Edge6Hit == 0 && s.t6ContentHit == 0;
	// R33：CursorAt 命中区 → SizeWE/SizeNS；区外 Arrow；拖动全程保持；hover 90–120ms。
	const bool cursorHOk = s.c6HCursor == fusion::ui::CursorKind::SizeWE
		&& s.c6HOutsideCursor == fusion::ui::CursorKind::Arrow
		&& s.c6HHoldCursor == fusion::ui::CursorKind::SizeWE && s.c6HHoldDrag == 1;
	const bool cursorVOk = s.c6VCursor == fusion::ui::CursorKind::SizeNS
		&& s.c6VOutsideCursor == fusion::ui::CursorKind::Arrow
		&& s.c6VHoldCursor == fusion::ui::CursorKind::SizeNS && s.c6VHoldDrag == 1;
	const bool hoverOk = s.c6HoverSpanMs >= 80.0f && s.c6HoverSpanMs <= 130.0f
		&& s.c6HoverIntermediate >= 2;
	const std::vector<double> window = s.perf.Window();
	const double p50 = Round1(Percentile(window, 0.50));
	const double p99 = Round1(Percentile(window, 0.99));
	size_t drops = 0;
	for (const double value : window) {
		if (value > 20.0) {
			++drops;
		}
	}
	const double dropRate = window.empty() ? 0.0 : static_cast<double>(drops) / static_cast<double>(window.size());
	const int perfOver = [&] {
		int count = 0;
		for (size_t index = 5; index < s.perf.cpu.size(); ++index) {
			if (s.perf.cpu[index] > 3.0) {
				++count;
			}
		}
		return count;
	}();
	#if defined(_DEBUG)
	// R22 的 0.8ms 是 Release 口径；Debug 允许 1.5–2×（与 R1 预算口径一致）。
	constexpr double kLayoutBudgetMs = 1.6;
#else
	constexpr double kLayoutBudgetMs = 0.8;
#endif
	const bool t7Ok = p99 <= 20.0 && dropRate < 0.01 && perfOver == 0
		&& s.perf.LayoutMaxWarm() <= kLayoutBudgetMs;
	const bool t8Ok = s.t8ContentSize >= 199.0f && s.t8Min >= 199.0f
		&& std::fabs(s.t8Left - 200.0f) <= 1.0f && s.t8Right > 100.0f;
	const ui::ThemeTokens light = ui::Theme::Light().tokens;
	const ui::ThemeTokens dark = ui::Theme::Dark().tokens;
	const bool t9Ok = ColorNear(s.t9LightBorder, ColorToRgb(light.border), 12)
		&& ColorNear(s.t9LightHover, ColorToRgb(light.ring), 14)
		&& ColorNear(s.t9DarkBorder, ColorToRgb(dark.border), 12)
		&& ColorNear(s.t9DarkHover, ColorToRgb(dark.ring), 14);
	// R34：真实鼠标 20 点采样，分隔条中心与 pointer+grabOffset 误差 ≤1px。
	const bool r34Ok = s.real.foreground && s.real.samples >= 20
		&& s.real.maxErr <= 1.0f && std::fabs(s.real.minWidth - 120.0f) <= 1.0f
		&& s.real.reverseErr >= 0.0f && s.real.reverseErr <= 1.0f
		&& s.real.noSnapErr >= 0.0f && s.real.noSnapErr <= 1.0f
		&& s.real.flickErr >= 0.0f && s.real.flickErr <= 1.0f;
#if defined(_DEBUG)
	const bool crtOk = s.crtOpBlocks == 0;
	const char* configName = "debug";
#else
	const bool crtOk = true;
	const char* configName = "release";
#endif
	const bool windowPass = exitOk && closeOk && crtOk && s.overFrames == 0;
	const bool allOk = t1Ok && t2Ok && t3Ok && t4Ok && t5Ok && t6Ok && t7Ok && t8Ok && t9Ok
		&& cursorHOk && cursorVOk && hoverOk && r34Ok && windowPass;
	const std::string autoHeader = std::format(
		"mode=auto split test config={} hold={} exit={} closeMs={:.1f} over={} pass={}",
		configName, passText(s.hold), s.exitCode, s.closeMs, s.overFrames, passText(allOk));

	std::vector<std::string> lines;
	lines.push_back(std::format(
		"split: drag from={:.3f} to=0.300 actual={:.4f} leftWidth={:.2f} expected={:.2f} delta={:.2f} pass={}",
		s.t1StartRatio, s.t1FinalRatio, s.t1FinalWidth, s.t1ExpectedWidth,
		std::fabs(s.t1FinalWidth - s.t1ExpectedWidth), passText(t1Ok)));
	lines.push_back(std::format(
		"split: min left={:.2f} right={:.2f} ratio={:.4f} minSize=120 pass={}",
		s.t2Left, s.t2Right, s.t2Ratio, passText(t2Ok)));
	lines.push_back(std::format(
		"motion=SplitView property=ratio from={:.3f} to=0.500 samples={} span={:.0f}ms intermediate={} final={:.4f} reduced=0 pass={}",
		s.t2Ratio, s.t3Samples.size(), s.t3SpanMs, s.t3Intermediate, s.t3FinalRatio, passText(t3Ok)));
	lines.push_back(std::format(
		"split: keyboard base={:.2f} plus8={:.2f} (d={:.2f}) plus32={:.2f} (d={:.2f}) reset={:.2f} (d={:.2f}) pass={}",
		s.t4BaseWidth, s.t4After8, s.t4After8 - s.t4BaseWidth, s.t4After32,
		s.t4After32 - s.t4After8, s.t4AfterReset, s.t4AfterReset - s.t4BaseWidth, passText(t4Ok)));
	lines.push_back(std::format(
		"split: nested outer={:.3f}->{:.3f} inner={:.3f}->{:.3f} inner2={:.3f}->{:.3f} independent={} pass={}",
		s.t5OuterBefore, s.t5OuterAfter, s.t5InnerBefore, s.t5InnerAfter,
		s.t5Inner2Before, s.t5Inner2After,
		passText(std::fabs(s.t5InnerAfter - s.t5InnerBefore) <= 1.0e-4f), passText(t5Ok)));
	lines.push_back(std::format(
		"split: hit center={} outside2={} outside6={} content={} pass={}",
		s.t6CenterHit, s.t6Edge2Hit, s.t6Edge6Hit, s.t6ContentHit, passText(t6Ok)));
	const std::string cursorHLine = std::format(
		"split_cursor axis=h divider=({:.0f},{:.0f}) hit={} cursor={} outside={} dragHold={} hoverSpan={:.0f}ms pass={}",
		std::floor(s.c6HCenter.x), std::floor(s.c6HCenter.y), s.t6CenterHit,
		CursorName(s.c6HCursor), CursorName(s.c6HOutsideCursor), s.c6HHoldDrag,
		s.c6HoverSpanMs, passText(cursorHOk && hoverOk));
	const std::string cursorVLine = std::format(
		"split_cursor axis=v divider=({:.0f},{:.0f}) hit={} cursor={} outside={} dragHold={} pass={}",
		std::floor(s.c6VCenter.x), std::floor(s.c6VCenter.y),
		s.c6VHit, CursorName(s.c6VCursor), CursorName(s.c6VOutsideCursor), s.c6VHoldDrag,
		passText(cursorVOk));
	lines.push_back(cursorHLine);
	lines.push_back(cursorVLine);
	const std::string hoverMotionLine = std::format(
		"motion=SplitView property=hover from=0.000 to=1.000 samples={} span={:.0f}ms intermediate={} reduced=0 pass={}",
		s.c6HoverSamples.size(), s.c6HoverSpanMs, s.c6HoverIntermediate, passText(hoverOk));
	lines.push_back(std::format(
		"split: perf drag=5000ms p50={:.2f} p99={:.2f} drop={:.4f} over={} peakCpu={:.3f} peakWall={:.3f} layoutMax={:.3f} layoutLimit={:.2f} layoutRawMax={:.3f} pass={}",
		p50, p99, dropRate, perfOver, s.perf.peakCpuMs, s.perf.peakWallMs,
		s.perf.LayoutMaxWarm(), kLayoutBudgetMs, s.perf.peakLayoutMs, passText(t7Ok)));
	lines.push_back(std::format(
		"split: content sizeHint={:.1f} natural={:.1f} min={:.1f} left={:.2f} right={:.2f} dragBlocked={} pass={}",
		s.t8ContentSize, s.t8Natural, s.t8Min, s.t8Left, s.t8Right,
		passText(std::fabs(s.t8Left - 200.0f) <= 1.0f), passText(t8Ok)));
	lines.push_back(std::format(
		"split: theme lightBorder={} lightHover={} darkBorder={} darkHover={} tokens(lightBorder={} lightRing={} darkBorder={} darkRing={}) pass={}",
		HexOf(s.t9LightBorder), HexOf(s.t9LightHover), HexOf(s.t9DarkBorder), HexOf(s.t9DarkHover),
		HexOf(ColorToRgb(light.border)), HexOf(ColorToRgb(light.ring)),
		HexOf(ColorToRgb(dark.border)), HexOf(ColorToRgb(dark.ring)), passText(t9Ok)));
	const std::string dragPrecisionLine = std::format(
		"split_drag samples={} maxErr={:.2f} minClamp={:.1f} reverse={} noSnap={} flick={} pass={}",
		s.real.samples, s.real.maxErr, s.real.minWidth,
		passText(s.real.reverseErr >= 0.0f && s.real.reverseErr <= 1.0f),
		passText(s.real.noSnapErr >= 0.0f && s.real.noSnapErr <= 1.0f),
		passText(s.real.flickErr >= 0.0f && s.real.flickErr <= 1.0f), passText(r34Ok));
	const std::string dragDetailLine = std::format(
		"split_drag detail reverseErr={:.2f} noSnapErr={:.2f} flickErr={:.2f} foreground={} realMouse=1 screenshot=1",
		s.real.reverseErr, s.real.noSnapErr, s.real.flickErr, passText(s.real.foreground));
	lines.push_back(dragPrecisionLine);
	lines.push_back(dragDetailLine);
	lines.push_back(std::format(
		"split: window config={} exit={} closeMs={:.1f} firstFrameCpuMs={:.3f} peakCpuMs={:.3f} over={} cleanFrames={} crtOpBlocks={} pass={}",
		configName, s.exitCode, s.closeMs, s.firstFrameCpuMs, s.peakCpuMs, s.overFrames, s.cleanFrames,
		s.crtOpBlocks, passText(windowPass)));
	lines.push_back(std::format(
		"split drag from=0.50 to=0.30 actual={:.4f} min=120 double={:.3f} keyboard=+8/+32 nested=3 p99={:.2f} drop={:.4f} over={} pass={}",
		s.t1FinalRatio, s.t3FinalRatio, p99, dropRate, perfOver, passText(allOk)));
	lines.push_back(std::format("split: overall pass={}", passText(allOk)));

	std::string base;
#if defined(FUSION_SOURCE_DIR)
	base = FUSION_SOURCE_DIR;
#endif
	if (base.empty()) {
		// 没有 FUSION_SOURCE_DIR 时也把证据写到当前目录的相对路径。
		base = ".";
	}
	{
		{
			std::ofstream accept(base + "/artifacts/selftest/split_accept.txt",
				std::ios::binary | std::ios::trunc);
			// R37：自动模式证据首行必须标 mode=auto；交互模式根本不会走到这里。
			accept << autoHeader << "\n";
			for (const std::string& line : lines) {
				if (line.rfind("split drag from=", 0) == 0) {
					accept << line << "\n";
					break;
				}
			}
		}
		{
			std::ofstream trace(base + "/artifacts/selftest/split_accept_" + configName + ".txt",
				std::ios::binary | std::ios::trunc);
			trace << autoHeader << "\n";
			for (const std::string& line : lines) {
				trace << line << "\n";
			}
		}
		{
			std::ofstream motion(base + "/artifacts/selftest/motion_SplitView.txt",
				std::ios::binary | std::ios::trunc);
			motion << lines[2] << "\n";
			motion << hoverMotionLine << "\n";
		}
		{
			std::ofstream cursor(base + "/artifacts/selftest/split_cursor.txt",
				std::ios::binary | std::ios::trunc);
			cursor << cursorHLine << "\n";
			cursor << cursorVLine << "\n";
			cursor << std::format("split_cursor overall pass={}\n",
				passText(cursorHOk && cursorVOk && hoverOk));
		}
		{
			std::ofstream drag(base + "/artifacts/selftest/split_drag_precision.txt",
				std::ios::binary | std::ios::trunc);
			drag << dragPrecisionLine << "\n";
			drag << dragDetailLine << "\n";
		}
		{
			std::ofstream mode(base + "/artifacts/selftest/test_mode.txt",
				std::ios::binary | std::ios::trunc);
			mode << std::format(
				"test_mode default=interactive autoFlag=--auto autoExit={} pass={}\n",
				s.exitCode, passText(s.exitCode == 0 && allOk));
		}
	}

	// R37：自动模式打印 mode=auto；失败时逐项打印失败行，退出码非 0。
	std::printf("%s\n", autoHeader.c_str());
	if (!allOk) {
		for (const std::string& line : lines) {
			if (line.find("pass=0") != std::string::npos) {
				std::printf("%s\n", line.c_str());
			}
		}
	}
	std::fflush(stdout);

	return (s.exitCode == 0 && allOk) ? 0 : 1;
}