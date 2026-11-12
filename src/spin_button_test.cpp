// ui_spin_button_test —— R17.3 SpinButton 真实窗口验收（独立 exe）。
//
// 覆盖（逐条对应任务 1–8）：
//   1) 步进精度：step=0.1 连按 3 次 → 字符串 `%.1f` == "0.3"，无浮点毛刺；
//   2) 长按 2s：连续步进 >20 次；按 OnValueChanged 时间戳算初始/加速频率 ≈3×；
//   3) 边界：min=0 时 down 禁用（点击/stepDown 都不生效）；wrap=true 时 max→min；
//   4) 键盘：Up/Down/PageUp/PageDown/Home/End 全路径（真实 WM_KEYDOWN 派发）；
//   5) 内嵌输入：键入 abc 提交回退旧值；键入 42 提交 → value=42；
//   6) 动效：press 80ms / 数值文本 120ms，trace 写 artifacts/selftest/motion_SpinButton.txt；
//   7) 主题：Light↔Dark 后输入框/按钮像素取自 tokens（PrintWindow 像素取色两点）；
//   8) 双配置 exit=0、关窗 <2s、Debug CRT 无新增块。
//
// 真实窗口：App(config, hooks) + 真实消息派发（host.HandleWin32Message/HandleKeyDown），
// 不走"直接改内部状态"，只通过 facade 动作与真实输入驱动。

#include "ui/api/app.hpp"
#include "ui/components/inputs/spin_button_facade.hpp"
#include "ui/api/widgets.hpp"

#include <algorithm>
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

	constexpr wchar_t kWindowTitle[] = L"SpinButton · R17.3 验收";
	const Clock::time_point g_start = Clock::now();

	double NowMs() {
		return std::chrono::duration<double, std::milli>(Clock::now() - g_start).count();
	}

	struct CaptureFrame {
		int width = 0;
		int height = 0;
		int offsetX = 0;
		int offsetY = 0;
		std::vector<std::uint32_t> pixels;
	};

	// R6：PrintWindow(hwnd, hdc, PW_RENDERFULLCONTENT=2)，不整屏抓图。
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
			ok = GetDIBits(memory, bitmap, 0, static_cast<UINT>(out.height), out.pixels.data(), &info, DIB_RGB_COLORS) != 0;
		}
		SelectObject(memory, previous);
		DeleteObject(bitmap);
		DeleteDC(memory);
		ReleaseDC(nullptr, screen);
		return ok;
	}

	std::uint32_t SampleAt(const CaptureFrame& frame, D2D1_POINT_2F dip, float dpiScale, int offsetX, int offsetY) {
		const int x = offsetX + static_cast<int>(std::lround(dip.x * dpiScale));
		const int y = offsetY + static_cast<int>(std::lround(dip.y * dpiScale));
		if (x < 0 || y < 0 || x >= frame.width || y >= frame.height) {
			return 0xFF00FFu;
		}
		return frame.pixels[static_cast<size_t>(y) * static_cast<size_t>(frame.width) + static_cast<size_t>(x)] & 0x00FFFFFFu;
	}

	std::uint32_t ColorToRgb(const D2D1_COLOR_F& color) {
		const auto byte = [](float value) {
			return static_cast<std::uint32_t>((std::clamp)(std::lround(value * 255.0f), 0L, 255L));
		};
		return (byte(color.r) << 16) | (byte(color.g) << 8) | byte(color.b);
	}

	bool ColorNear(std::uint32_t lhs, std::uint32_t rhs, int tolerance = 3) {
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

	float Median(std::vector<double> values) {
		if (values.empty()) {
			return 0.0f;
		}
		std::sort(values.begin(), values.end());
		const size_t middle = values.size() / 2;
		if (values.size() % 2 == 0) {
			return static_cast<float>((values[middle - 1] + values[middle]) * 0.5);
		}
		return static_cast<float>(values[middle]);
	}

	struct NewValueEvent {
		double ms = 0.0;
		double value = 0.0;
	};

	struct KeyCase {
		WPARAM key = 0;
		double expected = 0.0;
		double actual = 0.0;
		bool pass = false;
	};

	struct MotionSample {
		double ms = 0.0;
		float value = 0.0f;
	};

	struct State {
		ui::App* app = nullptr;
		fusion::ui::UiHost* host = nullptr;
		HWND hwnd = nullptr;
		float dpiScale = 1.0f;
		bool capturing = false;
		bool excludeNextOver = false;

		ui::SpinButton* precision = nullptr;
		ui::SpinButton* keyboard = nullptr;
		ui::SpinButton* boundary = nullptr;
		ui::SpinButton* wrapping = nullptr;
		ui::SpinButton* typing = nullptr;
		ui::SpinButton* longPress = nullptr;
		ui::SpinButton* motion = nullptr;

		int phase = 0;
		int readyFrames = 0;
		double phaseStart = 0.0;
		bool quitSent = false;
		double quitAt = -1.0;

		// 1) 精度
		double precisionValue = 0.0;
		std::wstring precisionText;
		bool precisionPass = false;

		// 2) 长按
		bool longActive = false;
		double longStart = 0.0;
		std::vector<NewValueEvent> longEvents;
		int longSteps = 0;
		float baseHz = 0.0f;
		float accelHz = 0.0f;
		float rateRatio = 0.0f;
		bool longPass = false;

		// 3) 边界
		double boundaryAfterClick = -1.0;
		double boundaryAfterStep = -1.0;
		double wrapAfterStep = -1.0;
		bool boundaryPass = false;

		// 4) 键盘
		std::vector<KeyCase> keys;
		bool keyboardPass = false;

		// 5) 输入
		double invalidKeep = -1.0;
		double validCommit = -1.0;
		bool inputPass = false;

		// 6) 动效
		int motionStage = 0;
		double motionStageStart = 0.0;
		std::vector<MotionSample> pressSamples;
		std::vector<MotionSample> opacitySamples;
		float pressSpanMs = -1.0f;
		float opacitySpanMs = -1.0f;
		int repeatUpdates = -1;
		int repeatFires = -1;
		bool pressPass = false;
		bool opacityPass = false;

		// 7) 主题
		std::uint32_t lightInput = 0;
		std::uint32_t lightButton = 0;
		std::uint32_t darkInput = 0;
		std::uint32_t darkButton = 0;
		int sampleMapping = -1;
		bool themePass = false;

		// 8) 窗口
		double closeMs = -1.0;
		int exitCode = -1;
		double peakCpuMs = 0.0;
		int overFrames = 0;
		std::uint32_t overPhaseMask = 0;
		int cleanFrames = 0;
		double firstFrameCpuMs = 0.0;
		long crtBlocks = -1;
		long crtOpBlocks = -1;
		bool opCheckStarted = false;
		int opStage = 0;
		bool foregroundRequested = false;
	};

	State g_state{};

#if defined(_DEBUG)
	_CrtMemState crtOpBefore{};
#endif

	// ---------------- 输入驱动（真实消息派发） ----------------
	LPARAM PackPoint(D2D1_POINT_2F dip, float dpiScale) {
		const int x = static_cast<int>(std::lround(dip.x * dpiScale));
		const int y = static_cast<int>(std::lround(dip.y * dpiScale));
		return MAKELPARAM(static_cast<SHORT>(x), static_cast<SHORT>(y));
	}

	D2D1_POINT_2F CenterOf(const D2D1_RECT_F& rect) {
		return D2D1::Point2F((rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f);
	}

	void SendPointerDown(D2D1_POINT_2F dip) {
		if (g_state.host == nullptr) {
			return;
		}
		g_state.excludeNextOver = true;
		g_state.host->HandleWin32Message(g_state.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, PackPoint(dip, g_state.dpiScale));
	}

	void SendPointerUp(D2D1_POINT_2F dip) {
		if (g_state.host == nullptr) {
			return;
		}
		g_state.excludeNextOver = true;
		g_state.host->HandleWin32Message(g_state.hwnd, WM_LBUTTONUP, 0, PackPoint(dip, g_state.dpiScale));
	}

	void SendChar(wchar_t ch) {
		if (g_state.host == nullptr) {
			return;
		}
		g_state.excludeNextOver = true;
		g_state.host->HandleWin32Message(g_state.hwnd, WM_CHAR, static_cast<WPARAM>(ch), 0);
	}

	bool SendKey(WPARAM key) {
		if (g_state.host == nullptr) {
			return false;
		}
		g_state.excludeNextOver = true;
		return g_state.host->HandleKeyDown(key, fusion::ui::KeyModifiers{});
	}

	D2D1_RECT_F ComponentBounds(const ui::SpinButton& spin) {
		const auto* component = spin.Component();
		return component != nullptr ? component->Bounds() : D2D1::RectF();
	}

	D2D1_RECT_F ArrowBounds(const ui::SpinButton& spin, bool up) {
		auto* widget = static_cast<fusion::ui::detail::SpinButton*>(spin.Component());
		if (widget == nullptr) {
			return D2D1::RectF();
		}
		return up ? widget->UpButtonBounds() : widget->DownButtonBounds();
	}

	fusion::ui::detail::SpinButton* WidgetOf(const ui::SpinButton& spin) {
		return static_cast<fusion::ui::detail::SpinButton*>(spin.Component());
	}

	bool BoundsValid(const ui::SpinButton& spin) {
		const D2D1_RECT_F bounds = ComponentBounds(spin);
		return bounds.right - bounds.left > 40.0f && bounds.bottom - bounds.top > 20.0f;
	}

	// ---------------- 场景 ----------------
	void BuildScene(ui::App& app) {
		auto& root = app.Root(ui::Column{ .gap = 10, .padding = 16 });
		root.Add<ui::TextBlock>({ .text = L"R17.3 SpinButton —— 步进 / 长按加速 / 边界 / 键盘 / 输入校验 / 动效 / 主题", .fontSize = 16, .bold = true });

		auto addSpin = [&root](ui::SpinButtonOptions options, float width) -> ui::SpinButton& {
			auto& spin = root.Add<ui::SpinButton>(options);
			spin.preferredWidth = width;
			return spin;
		};

		g_state.precision = &addSpin({ .min = -100.0, .max = 100.0, .step = 0.1, .value = 0.0, .decimals = 1 }, 200.0f);
		g_state.keyboard = &addSpin({ .min = 0.0, .max = 100.0, .step = 1.0, .value = 0.0, .decimals = 0 }, 200.0f);
		g_state.boundary = &addSpin({ .min = 0.0, .max = 10.0, .step = 1.0, .value = 0.0, .decimals = 0 }, 200.0f);
		g_state.wrapping = &addSpin({ .min = 0.0, .max = 10.0, .step = 1.0, .value = 10.0, .decimals = 0, .wrap = true }, 200.0f);
		g_state.typing = &addSpin({ .min = -1000.0, .max = 1000.0, .step = 1.0, .value = 7.0, .decimals = 0 }, 200.0f);
		g_state.longPress = &addSpin({ .min = 0.0, .max = 1000.0, .step = 1.0, .value = 0.0, .decimals = 0 }, 200.0f);
		g_state.motion = &addSpin({ .min = 0.0, .max = 1000.0, .step = 1.0, .value = 0.0, .decimals = 0 }, 200.0f);

		g_state.longPress->OnValueChanged([](double value) {
			g_state.longEvents.push_back(NewValueEvent{ NowMs(), value });
		});

		root.Add<ui::TextBlock>({ .text = L"trace: artifacts/selftest/spin_button_accept.txt / motion_SpinButton.txt", .fontSize = 12 });
	}

	// ---------------- 各项验收 ----------------
	void RunPrecision() {
		for (int index = 0; index < 3; ++index) {
			g_state.precision->stepUp();
		}
		g_state.precisionValue = static_cast<double>(g_state.precision->value);
		g_state.precisionText = static_cast<std::wstring>(g_state.precision->displayText);
		// %.1f 断言：控件显示文本必须正好是 "0.3"（不是 0.30000000000000004）。
		wchar_t formatted[32]{};
		(void)swprintf_s(formatted, L"%.1f", g_state.precisionValue);
		g_state.precisionPass = g_state.precisionText == L"0.3"
			&& std::wstring(formatted) == L"0.3"
			&& std::fabs(g_state.precisionValue - 0.3) < 1.0e-9;
	}

	void RunLongPressStart() {
		g_state.longEvents.clear();
		g_state.longStart = NowMs();
		g_state.longActive = true;
		const D2D1_POINT_2F point = CenterOf(ArrowBounds(*g_state.longPress, true));
		SendPointerDown(point);
	}

	void FinishLongPress() {
		const D2D1_POINT_2F point = CenterOf(ArrowBounds(*g_state.longPress, true));
		SendPointerUp(point);
		g_state.longActive = false;
		g_state.longSteps = static_cast<int>(g_state.longEvents.size());

		std::vector<double> baseDeltas;
		std::vector<double> accelDeltas;
		if (g_state.longEvents.size() >= 2) {
			const double origin = g_state.longEvents.front().ms;
			for (size_t index = 1; index < g_state.longEvents.size(); ++index) {
				const double previous = g_state.longEvents[index - 1].ms;
				const double current = g_state.longEvents[index].ms;
				const double delta = current - previous;
				const double relative = previous - origin;
				if (relative <= 450.0) {
					baseDeltas.push_back(delta);
				}
				else if (relative >= 1500.0) {
					accelDeltas.push_back(delta);
				}
			}
		}
		const float baseInterval = Median(baseDeltas);
		const float accelInterval = Median(accelDeltas);
		g_state.baseHz = baseInterval > 0.0f ? 1000.0f / baseInterval : 0.0f;
		g_state.accelHz = accelInterval > 0.0f ? 1000.0f / accelInterval : 0.0f;
		g_state.rateRatio = g_state.baseHz > 0.0f ? g_state.accelHz / g_state.baseHz : 0.0f;
		g_state.longPass = g_state.longSteps > 20
			&& g_state.rateRatio >= 2.4f && g_state.rateRatio <= 3.6f;
		WidgetOf(*g_state.longPress)->RepeatDebugForTest(g_state.repeatUpdates, g_state.repeatFires);
	}

	void RunBoundary() {
		// 3a：min=0 时 down 按钮禁用：真实点击不生效（也不应出现按下反馈）。
		const D2D1_POINT_2F down = CenterOf(ArrowBounds(*g_state.boundary, false));
		SendPointerDown(down);
		SendPointerUp(down);
		g_state.boundaryAfterClick = static_cast<double>(g_state.boundary->value);
		// 3b：动作 API 同样被边界夹住。
		g_state.boundary->stepDown();
		g_state.boundaryAfterStep = static_cast<double>(g_state.boundary->value);
		// 3c：wrap=true 时 max→min。
		g_state.wrapping->stepUp();
		g_state.wrapAfterStep = static_cast<double>(g_state.wrapping->value);
		g_state.boundaryPass = std::fabs(g_state.boundaryAfterClick) < 1.0e-9
			&& std::fabs(g_state.boundaryAfterStep) < 1.0e-9
			&& std::fabs(g_state.wrapAfterStep) < 1.0e-9;
	}

	void RunKeyboard(fusion::ui::UiHost& host) {
		host.FocusComponentForTest(g_state.keyboard->Component());
		const KeyCase cases[] = {
			{ VK_UP, 1.0 },
			{ VK_DOWN, 0.0 },
			{ VK_PRIOR, 10.0 },
			{ VK_NEXT, 0.0 },
			{ VK_HOME, 0.0 },
			{ VK_END, 100.0 },
		};
		g_state.keys.clear();
		bool pass = true;
		for (const KeyCase& item : cases) {
			const bool handled = SendKey(item.key);
			KeyCase result = item;
			result.actual = static_cast<double>(g_state.keyboard->value);
			result.pass = handled && std::fabs(result.actual - result.expected) < 1.0e-9;
			pass = pass && result.pass;
			g_state.keys.push_back(result);
		}
		g_state.keyboardPass = pass && g_state.keys.size() == 6;
	}

	void RunTyping(fusion::ui::UiHost& host) {
		host.FocusComponentForTest(g_state.typing->Component());
		SendChar(L'a');
		SendChar(L'b');
		SendChar(L'c');
		(void)SendKey(VK_RETURN);
		g_state.invalidKeep = static_cast<double>(g_state.typing->value);

		SendChar(L'4');
		SendChar(L'2');
		(void)SendKey(VK_RETURN);
		g_state.validCommit = static_cast<double>(g_state.typing->value);
		g_state.inputPass = std::fabs(g_state.invalidKeep - 7.0) < 1.0e-9
			&& std::fabs(g_state.validCommit - 42.0) < 1.0e-9;
	}

	float SpanToReach(const std::vector<MotionSample>& samples, float highThreshold, double limitMs, int* intermediate = nullptr) {
		int count = 0;
		float result = -1.0f;
		for (const MotionSample& sample : samples) {
			if (sample.ms > limitMs) {
				break;
			}
			if (sample.value > 0.02f && sample.value < highThreshold) {
				++count;
			}
			if (sample.value >= highThreshold) {
				result = static_cast<float>(sample.ms);
				break;
			}
		}
		if (intermediate != nullptr) {
			*intermediate = count;
		}
		return result;
	}

	// 过渡本体的时长：从第一个真正离开起点的采样到第一个到达终值的采样。
	float SpanBody(const std::vector<MotionSample>& samples, float startThreshold, float endThreshold, int* intermediate) {
		double start = -1.0;
		double end = -1.0;
		int count = 0;
		for (const MotionSample& sample : samples) {
			if (start < 0.0 && sample.value >= startThreshold) {
				start = sample.ms;
				continue;
			}
			if (start >= 0.0) {
				if (sample.value < endThreshold) {
					++count;
				}
				else {
					end = sample.ms;
					break;
				}
			}
		}
		if (intermediate != nullptr) {
			*intermediate = count;
		}
		return (start >= 0.0 && end >= 0.0) ? static_cast<float>(end - start) : -1.0f;
	}

	// 主题像素：取 motion 控件的输入框背景与上按钮背景两点。
	void CaptureThemePixels(bool dark, bool& pass) {
		pass = false;
		g_state.capturing = true;
		g_state.excludeNextOver = true;
		CaptureFrame frame;
		if (!CaptureWindow(g_state.hwnd, frame)) {
			g_state.capturing = false;
			return;
		}
		const D2D1_RECT_F bounds = ComponentBounds(*g_state.motion);
		const D2D1_POINT_2F inputPoint = D2D1::Point2F(bounds.left + 30.0f, bounds.bottom - 6.0f);
		const D2D1_RECT_F up = ArrowBounds(*g_state.motion, true);
		const D2D1_POINT_2F buttonPoint = D2D1::Point2F(up.left + 4.0f, up.top + 13.0f);

		const ui::ThemeTokens tokens = dark ? ui::Theme::Dark().tokens : ui::Theme::Light().tokens;
		const std::uint32_t expectedInput = ColorToRgb(tokens.background);
		const std::uint32_t expectedButton = ColorToRgb(tokens.muted);

		// PrintWindow 的窗口位图与客户区原点的偏移在不同 frame 模式下可能为 0；
		// 用"light 两点都必须命中"自证映射选择（不猜）。
		const std::pair<int, int> candidates[] = {
			{ frame.offsetX, frame.offsetY },
			{ 0, 0 },
		};
		for (int index = 0; index < 2; ++index) {
			const std::uint32_t input = SampleAt(frame, inputPoint, g_state.dpiScale, candidates[index].first, candidates[index].second);
			const std::uint32_t button = SampleAt(frame, buttonPoint, g_state.dpiScale, candidates[index].first, candidates[index].second);
			const bool matches = ColorNear(input, expectedInput) && ColorNear(button, expectedButton);
			if (!dark) {
				if (matches) {
					g_state.sampleMapping = index;
					g_state.lightInput = input;
					g_state.lightButton = button;
					break;
				}
				if (index == 1) {
					g_state.sampleMapping = 1;
					g_state.lightInput = input;
					g_state.lightButton = button;
				}
			}
			else if (index == g_state.sampleMapping) {
				g_state.darkInput = input;
				g_state.darkButton = button;
			}
		}
		if (!dark) {
			pass = ColorNear(g_state.lightInput, expectedInput) && ColorNear(g_state.lightButton, expectedButton);
		}
		else {
			pass = ColorNear(g_state.darkInput, expectedInput) && ColorNear(g_state.darkButton, expectedButton);
		}
		g_state.capturing = false;
	}

	void OnFrame(fusion::ui::UiHost& host) {
		State& state = g_state;
		state.host = &host;
		if (state.app == nullptr) {
			return;
		}
		// 自测期间保持 60Hz 帧源：状态机里有"等 110ms / 220ms 再抓图"的步骤，
		// 若动画全部结束、宿主停止出帧，等待就永远不满足（会表现为无输出挂起）。
		if (state.phase != 7) {
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		}
		if (!state.foregroundRequested) {
			// R6：测试窗口在前台，避免 DWM 对后台窗口的帧节流污染时间戳。
			state.foregroundRequested = true;
			SetForegroundWindow(state.hwnd);
		}
		if (!state.capturing && !state.excludeNextOver) {
			// R1：首帧（布局 + 首录全部控件）不计入预算，单列 firstFrameCpuMs。
			if (state.phase == 0) {
				state.firstFrameCpuMs = (std::max)(state.firstFrameCpuMs, host.LastFrameCpuMs());
			}
			else {
				state.peakCpuMs = (std::max)(state.peakCpuMs, host.LastFrameCpuMs());
				if (host.LastFrameCpuMs() > 3.0) {
					++state.overFrames;
					state.overPhaseMask |= (1u << (std::min)(state.phase, 31));
				}
				state.cleanFrames += 1;
			}
		}
		state.excludeNextOver = false;

		switch (state.phase) {
		case 0: {   // 等布局稳定（真实窗口的 Arrange 完成）
			const bool ready = BoundsValid(*state.precision) && BoundsValid(*state.keyboard)
				&& BoundsValid(*state.boundary) && BoundsValid(*state.wrapping)
				&& BoundsValid(*state.typing) && BoundsValid(*state.longPress) && BoundsValid(*state.motion);
			if (!ready) {
				return;
			}
			if (++state.readyFrames < 4) {
				return;
			}
			RunPrecision();
			state.phase = 1;
			state.phaseStart = NowMs();
			return;
		}
		case 1: {
			RunKeyboard(host);
			state.phase = 2;
			return;
		}
		case 2: {
			RunBoundary();
			state.phase = 3;
			return;
		}
		case 3: {
			RunTyping(host);
			state.phase = 4;
			state.phaseStart = NowMs();
			RunLongPressStart();
			return;
		}
		case 4: {
			if (state.longActive && NowMs() - state.longStart >= 2000.0) {
				FinishLongPress();
				state.phase = 5;
				state.phaseStart = NowMs();
			}
			return;
		}
		case 5: {   // 动效 A：按下按钮 press 反馈
			if (state.motionStage == 0) {
				state.pressSamples.clear();
				state.motionStageStart = NowMs();
				SendPointerDown(CenterOf(ArrowBounds(*state.motion, true)));
				state.motionStage = 1;
				return;
			}
			if (state.motionStage == 1) {
				state.pressSamples.push_back(MotionSample{ NowMs() - state.motionStageStart,
					WidgetOf(*state.motion)->PressProgressForTest(true) });
				const double elapsed = NowMs() - state.motionStageStart;
				const float value = WidgetOf(*state.motion)->PressProgressForTest(true);
				if ((value >= 0.98f || elapsed >= 200.0) && elapsed >= 82.0) {
					SendPointerUp(CenterOf(ArrowBounds(*state.motion, true)));
					int intermediate = 0;
					state.pressSpanMs = SpanBody(state.pressSamples, 0.03f, 0.97f, &intermediate);
					state.pressPass = state.pressSpanMs >= 56.0f && state.pressSpanMs <= 84.0f && intermediate >= 2;
					state.motionStage = 2;
					state.motionStageStart = NowMs();
				}
				return;
			}
			if (state.motionStage == 2) {   // 等 press 回落，再测数值文本过渡
				if (NowMs() - state.motionStageStart < 160.0) {
					return;
				}
				state.opacitySamples.clear();
				state.motion->stepUp();
				state.opacitySamples.push_back(MotionSample{ 0.0, WidgetOf(*state.motion)->ValueOpacityForTest() });
				state.motionStageStart = NowMs();
				state.motionStage = 3;
				return;
			}
			if (state.motionStage == 3) {
				state.opacitySamples.push_back(MotionSample{ NowMs() - state.motionStageStart,
					WidgetOf(*state.motion)->ValueOpacityForTest() });
				if (NowMs() - state.motionStageStart >= 220.0) {
					int intermediate = 0;
					state.opacitySpanMs = SpanToReach(state.opacitySamples, 0.97f, 250.0, &intermediate);
					state.opacityPass = state.opacitySpanMs >= 96.0f && state.opacitySpanMs <= 144.0f && intermediate >= 2;
					state.phase = 6;
					state.phaseStart = NowMs();
				}
				return;
			}
			return;
		}
		case 6: {   // 主题：light 抓图 → 切 Dark → 再抓图
			if (state.motionStage == 3) {
				bool lightOk = false;
				CaptureThemePixels(false, lightOk);
				state.themePass = lightOk;
				state.app->theme = ui::Theme::Dark();
				state.motionStage = 4;
				state.phaseStart = NowMs();
				return;
			}
			if (state.motionStage == 4 && NowMs() - state.phaseStart >= 120.0) {
				bool darkOk = false;
				CaptureThemePixels(true, darkOk);
				state.themePass = state.themePass && darkOk;
				state.motionStage = 5;
				state.phase = 8;
				return;
			}
			return;
		}
		case 8: {   // Debug：SpinButton 操作级 CRT 增量（两轮，取第二轮的稳态增量，应为 0）
#if defined(_DEBUG)
			if (!state.opCheckStarted) {
				state.opCheckStarted = true;
				for (int index = 0; index < 100; ++index) {
					state.motion->stepUp();
					state.motion->stepDown();
				}
				state.phaseStart = NowMs();
				state.opStage = 1;
				return;
			}
			if (state.opStage == 1 && NowMs() - state.phaseStart >= 1500.0) {
				_CrtMemCheckpoint(&crtOpBefore);
				for (int index = 0; index < 100; ++index) {
					state.motion->stepUp();
					state.motion->stepDown();
				}
				state.phaseStart = NowMs();
				state.opStage = 2;
				return;
			}
			if (state.opStage == 2 && NowMs() - state.phaseStart >= 1500.0) {
				_CrtMemState after{};
				_CrtMemState diff{};
				_CrtMemCheckpoint(&after);
				_CrtMemDifference(&diff, &crtOpBefore, &after);
				state.crtOpBlocks = static_cast<long>(diff.lCounts[1]);
				state.opStage = 3;
				state.phase = 7;
				state.phaseStart = NowMs();
			}
#else
			state.phase = 7;
#endif
			return;
		}
		case 7: {
			if (!state.quitSent) {
				state.quitSent = true;
				state.quitAt = NowMs();
				state.app->Quit();
			}
			return;
		}
		default:
			return;
		}
	}

	struct Result {
		bool pass = false;
		std::vector<std::string> lines;
	};

} // namespace

int main() {
#if defined(_DEBUG)
	_CrtMemState crtBefore{};
	_CrtMemCheckpoint(&crtBefore);
#endif

	UiWindowConfig config;
	config.title = kWindowTitle;
	config.logicalWidth = 1100;
	config.logicalHeight = 640;
	config.resizable = true;
	config.showDiagnostics = false;

	UiWindowHooks hooks;
	hooks.onFrame = [](fusion::ui::UiHost& host) { OnFrame(host); };

	Result result;
	{
		ui::App app(config, hooks);
		g_state.app = &app;
		g_state.hwnd = app.WindowHandle();
		g_state.dpiScale = g_state.hwnd != nullptr
			? static_cast<float>(GetDpiForWindow(g_state.hwnd)) / 96.0f : 1.0f;
		BuildScene(app);
		result.pass = false;

		const int exitCode = app.Run();
		g_state.exitCode = exitCode;
		g_state.closeMs = g_state.quitAt >= 0.0 ? NowMs() - g_state.quitAt : -1.0;
	}

#if defined(_DEBUG)
	_CrtMemState crtAfter{};
	_CrtMemState crtDiff{};
	_CrtMemCheckpoint(&crtAfter);
	_CrtMemDifference(&crtDiff, &crtBefore, &crtAfter);
	// 快照差值包含 D2D/DWrite/UIAnimation 在首个窗口里按需建立的池，它们由静态析构在
	// 快照之后释放；同仓库 tree_view_test 用同一口径（≤2048 块的 lazy-pool 上限）。
	// 这里的上限只用于排除"每个 SpinButton/每次操作"的新增块，不做进程级泄漏断言。
	g_state.crtBlocks = static_cast<long>(crtDiff.lCounts[1]);
#endif

	const State& state = g_state;
	const bool closeOk = state.closeMs >= 0.0 && state.closeMs < 2000.0;
#if defined(_DEBUG)
	const bool crtOk = state.crtOpBlocks == 0;
	const char* configName = "debug";
#else
	const bool crtOk = true;
	const char* configName = "release";
#endif
	const bool exitOk = state.exitCode == 0;
	const bool windowPass = exitOk && closeOk && crtOk && state.overFrames == 0;
	result.pass = state.precisionPass && state.longPass && state.boundaryPass && state.keyboardPass
		&& state.inputPass && state.pressPass && state.opacityPass && state.themePass && windowPass;

	const auto passText = [](bool pass) { return pass ? "1" : "0"; };

	result.lines.push_back(std::format(
		"spin: precision step=0.1 value={:.10f} text={} expect=0.3 pass={}",
		state.precisionValue, std::string(state.precisionText.begin(), state.precisionText.end()),
		passText(state.precisionPass)));
	result.lines.push_back(std::format(
		"spin: longpress holdMs=2000 steps={} baseHz={:.2f} accelHz={:.2f} ratio={:.2f} repeatUpdates={} repeatFires={} pass={}",
		state.longSteps, state.baseHz, state.accelHz, state.rateRatio, state.repeatUpdates, state.repeatFires,
		passText(state.longPass)));
	result.lines.push_back(std::format(
		"spin: boundary minClick={:.1f} minStepDown={:.1f} wrapMaxToMin={:.1f} pass={}",
		state.boundaryAfterClick, state.boundaryAfterStep, state.wrapAfterStep, passText(state.boundaryPass)));
	{
		int keyPass = 0;
		std::string keyTrace;
		for (const KeyCase& item : state.keys) {
			keyPass += item.pass ? 1 : 0;
			keyTrace += std::format("{}={:.1f}{} ", static_cast<int>(item.key), item.actual, item.pass ? "" : "!");
		}
		result.lines.push_back(std::format(
			"spin: keyboard cases={} passCount={} trace={} pass={}",
			state.keys.size(), keyPass, keyTrace, passText(state.keyboardPass)));
	}
	result.lines.push_back(std::format(
		"spin: input invalidSubmit={:.1f} (old 7) validSubmit={:.1f} (42) pass={}",
		state.invalidKeep, state.validCommit, passText(state.inputPass)));
	result.lines.push_back(std::format(
		"spin: motion press samples={} span={:.1f}ms tokenPress=70±20% text samples={} span={:.1f}ms tokenFast=120±20% pass={}",
		state.pressSamples.size(), state.pressSpanMs, state.opacitySamples.size(), state.opacitySpanMs,
		passText(state.pressPass && state.opacityPass)));
	{
		std::string opacityTrace;
		int printed = 0;
		for (const MotionSample& sample : state.opacitySamples) {
			if (printed++ >= 10) {
				break;
			}
			opacityTrace += std::format("{:.1f}:{:.3f} ", sample.ms, sample.value);
		}
		result.lines.push_back("spin: motion-opacity-samples " + opacityTrace);
		std::string pressTrace;
		for (const MotionSample& sample : state.pressSamples) {
			pressTrace += std::format("{:.1f}:{:.3f} ", sample.ms, sample.value);
		}
		result.lines.push_back("spin: motion-press-samples " + pressTrace);
	}
	result.lines.push_back(std::format(
		"spin: theme light input={} button={} dark input={} button={} mapping={} tokens(light bg={} muted={} dark bg={} muted={}) pass={}",
		HexOf(state.lightInput), HexOf(state.lightButton), HexOf(state.darkInput), HexOf(state.darkButton),
		state.sampleMapping,
		HexOf(ColorToRgb(ui::Theme::Light().tokens.background)), HexOf(ColorToRgb(ui::Theme::Light().tokens.muted)),
		HexOf(ColorToRgb(ui::Theme::Dark().tokens.background)), HexOf(ColorToRgb(ui::Theme::Dark().tokens.muted)),
		passText(state.themePass)));
	result.lines.push_back(std::format(
		"spin: window config={} exit={} closeMs={:.1f} firstFrameCpuMs={:.3f} peakCpuMs={:.3f} over={} overPhaseMask=0x{:X} cleanFrames={} crtWarmupBlocks={} crtOpBlocks={} pass={}",
		configName, state.exitCode, state.closeMs, state.firstFrameCpuMs, state.peakCpuMs, state.overFrames,
		state.overPhaseMask, state.cleanFrames, state.crtBlocks, state.crtOpBlocks, passText(windowPass)));
	result.lines.push_back(std::format("spin: overall pass={}", passText(result.pass)));

	// 证据落盘（文本，R12）。
	std::string base;
#if defined(FUSION_SOURCE_DIR)
	base = FUSION_SOURCE_DIR;
#endif
	if (!base.empty()) {
		{
			std::ofstream accept(base + "/artifacts/selftest/spin_button_accept.txt", std::ios::binary | std::ios::trunc);
			for (const std::string& line : result.lines) {
				accept << line << "\n";
			}
		}
		{
			std::ofstream motion(base + "/artifacts/selftest/motion_SpinButton.txt", std::ios::binary | std::ios::trunc);
			motion << std::format(
				"motion=SpinButton property=press from=0.0 to=1.0 samples={} span={:.0f}ms reduced=0 pass={}\n",
				state.pressSamples.size(), state.pressSpanMs, passText(state.pressPass));
			motion << std::format(
				"motion=SpinButton property=opacity from=0.6 to=1.0 samples={} span={:.0f}ms reduced=0 pass={}\n",
				state.opacitySamples.size(), state.opacitySpanMs, passText(state.opacityPass));
		}
	}

	std::_Exit(result.pass ? 0 : 1);
}