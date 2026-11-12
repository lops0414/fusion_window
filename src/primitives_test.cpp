// ui_primitives_test - P0 primitives real-window acceptance (R37/R44).
//
// Components: Label / Kbd / Skeleton / Empty / Alert / Toast / Tooltip / Card /
// Pagination / Breadcrumb.
//
// Default (interactive): window stays open; hover/click/dismiss toast/close alert/
//   paginate/breadcrumb all work; HUD shows live state; no assertions.
// --auto: self-driven frames (RequestRedraw every frame), 60s watchdog; prints
//   `mode=auto ... pass=1` and exits 0.
//   No physical pointer/keyboard injection (R44): pointer events go
//   through host.HandleWin32Message(WM_*) only.
//
// Evidence: artifacts/selftest/primitives_accept.txt + primitives_motion.txt +
// primitives_components.txt + primitives_auto.txt (text only, R12).

#include "platform/ui_window.hpp"
#include "ui/api/app.hpp"
#include "ui/components/data/alert.hpp"
#include "ui/detail/test_mode.hpp"
#include "ui/api/facades_primitives.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

	using Clock = std::chrono::steady_clock;
	using fusion::platform::UiWindowConfig;
	using fusion::platform::UiWindowHooks;
	using fusion::ui::UiHost;

	const Clock::time_point g_start = Clock::now();
	constexpr double kBudgetMs = 3.0;
	constexpr double kWatchdogMs = 60000.0;

	double NowMs() {
		return std::chrono::duration<double, std::milli>(Clock::now() - g_start).count();
	}

	double Round1(double value) {
		return std::round(value * 10.0) / 10.0;
	}

	// ---------------- motion traces (R23: numeric intermediate samples) ----------------
	struct MotionTrace {
		const char* name = "";
		const char* property = "";
		bool active = false;
		double start = 0.0;
		int samples = 0;
		int intermediate = 0;
		float first = 0.0f;
		float last = 0.0f;
		double firstAt = 0.0;
		double lastAt = 0.0;
		bool reachedTarget = false;
		// Infinite loops (Skeleton shimmer) never "reach" the target during the
		// sampling window; they are judged by intermediate samples only.
		bool requireTarget = true;

		void Begin(double now, float value) {
			active = true;
			start = now;
			samples = 0;
			intermediate = 0;
			first = value;
			last = value;
			firstAt = now;
			lastAt = now;
			reachedTarget = value >= 0.99f;
		}

		void Sample(double now, float value) {
			if (!active) {
				return;
			}
			if (samples == 0) {
				first = value;
				firstAt = now;
			}
			last = value;
			lastAt = now;
			++samples;
			if (value > 0.01f && value < 0.99f) {
				++intermediate;
			}
			if (value >= 0.99f) {
				reachedTarget = true;
			}
		}

		void Stop() { active = false; }

		[[nodiscard]] double SpanMs() const { return lastAt - firstAt; }
		[[nodiscard]] bool Pass() const { return intermediate >= 3 && (reachedTarget || !requireTarget); }
	};

	struct Scene {
		ui::Label* label = nullptr;
		ui::Kbd* kbd = nullptr;
		ui::Skeleton* skeleton = nullptr;
		ui::Empty* empty = nullptr;
		std::array<ui::Alert*, 4> alerts{};
		ui::Card* card = nullptr;
		ui::Pagination* pagination = nullptr;
		ui::Breadcrumb* breadcrumb = nullptr;
		ui::Tooltip* tooltip = nullptr;
		ui::Toast* toastTop = nullptr;
		ui::Toast* toastBottom = nullptr;
		ui::Label* hud = nullptr;
	};

	struct State {
		ui::App* app = nullptr;
		HWND hwnd = nullptr;
		UiHost* host = nullptr;
		Scene* scene = nullptr;
		float dpiScale = 1.0f;

		bool autoMode = false;
		bool hold = false;
		bool finished = false;
		bool quitSent = false;
		double quitAt = -1.0;
		double closeMs = -1.0;
		int exitCode = -1;
		int phase = 0;
		double phaseStart = 0.0;
		int phaseFrame = 0;
		double autoStart = -1.0;
		int frameCount = 0;
		bool traceStarted = false;

		// Per-phase sub steps (avoid using the ever-growing frame counter as "first frame").
		bool toastManualStarted = false;
		bool toastManualChecked = false;
		double toastClickAt = 0.0;
		bool tooltipStarted = false;
		double tooltipStart = 0.0;
		bool tooltipEscSent = false;
		int pageStep = 0;
		int crumbStep = 0;
		std::vector<std::string> tooltipLog;
		std::string boundsReport;

		std::vector<std::string> failures;
		int componentReadyCount = 0;
		bool ready = false;
		double readyMs = -1.0;

		int emptyActions = 0;
		int alertClosed = 0;
		int toastClosed = 0;
		int pageChanges = 0;
		int lastPage = 0;
		int crumbClicks = 0;
		int lastCrumb = -1;
		bool labelDisabledToggled = false;
		bool pixelsChecked = false;
		bool pixelKbdOk = false;
		bool pixelCardOk = false;
		bool pixelAlertOk = false;
		bool captureOk = false;

		MotionTrace skeletonTrace{ .name = "Skeleton", .property = "shimmer", .requireTarget = false };
		MotionTrace alertTrace{ "Alert", "appear" };
		MotionTrace toastEnterTrace{ "Toast", "enter" };
		MotionTrace toastExitTrace{ "Toast", "exit" };
		MotionTrace tooltipTrace{ "Tooltip", "show" };
		MotionTrace emptyHoverTrace{ "Empty", "actionHover" };

		int overFrames = 0;
		int perfFrames = 0;
		double peakCpuMs = 0.0;
		double firstFrameCpuMs = 0.0;
		int motionPassTraces = 0;
	};

	State g{};

	LPARAM PackPoint(D2D1_POINT_2F dip) {
		const int x = static_cast<int>(std::lround(dip.x * g.dpiScale));
		const int y = static_cast<int>(std::lround(dip.y * g.dpiScale));
		return MAKELPARAM(static_cast<SHORT>(x), static_cast<SHORT>(y));
	}

	D2D1_POINT_2F CenterOf(const D2D1_RECT_F& rect) {
		return D2D1::Point2F((rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f);
	}

	bool RectValid(const D2D1_RECT_F& rect) {
		return rect.right - rect.left > 1.0f && rect.bottom - rect.top > 1.0f;
	}

	void SendPointerMove(D2D1_POINT_2F dip) {
		if (g.host != nullptr) {
			g.host->HandleWin32Message(g.hwnd, WM_MOUSEMOVE, 0, PackPoint(dip));
		}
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

	void ClickAt(D2D1_POINT_2F dip) {
		SendPointerMove(dip);
		SendPointerDown(dip);
		SendPointerUp(dip);
	}

	bool SendKey(WPARAM key, fusion::ui::KeyModifiers modifiers = {}) {
		return g.host != nullptr && g.host->HandleKeyDown(key, modifiers);
	}

	D2D1_RECT_F BoundsOf(ui::WidgetFacade& facade) {
		const auto* component = facade.Component();
		return component != nullptr ? component->Bounds() : D2D1::RectF();
	}

	// ---------------- R6 capture (PrintWindow(PW_RENDERFULLCONTENT)) ----------------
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

	bool ColorNear(std::uint32_t lhs, std::uint32_t rhs, int tolerance = 12) {
		const auto diff = [tolerance](int a, int b) { return std::abs(a - b) <= tolerance; };
		return diff(static_cast<int>((lhs >> 16) & 0xFF), static_cast<int>((rhs >> 16) & 0xFF))
			&& diff(static_cast<int>((lhs >> 8) & 0xFF), static_cast<int>((rhs >> 8) & 0xFF))
			&& diff(static_cast<int>(lhs & 0xFF), static_cast<int>(rhs & 0xFF));
	}

	// ---------------- scene: same controls in both modes (R37.3) ----------------
	void BuildScene(ui::App& app, Scene& scene) {
		auto& root = app.Root(ui::Column{ .gap = 10.0f, .padding = 16.0f });

		root.Add<ui::Label>({ .text = L"P0 primitives - Label / Kbd / Skeleton / Empty / Alert / Toast / Tooltip / Card / Pagination / Breadcrumb",
			.fontSize = 16.0f });

		auto& identity = root.Add(ui::Row{ .gap = 10.0f, .padding = 0.0f });
		ui::Label& label = identity.Add<ui::Label>({ .text = L"Email address", .htmlFor = L"email", .fontSize = 14.0f });
		label.preferredWidth = 180.0f;
		scene.label = &label;
		ui::Kbd& kbd = identity.Add<ui::Kbd>({ .text = L"Ctrl + K" });
		kbd.preferredWidth = 80.0f;
		scene.kbd = &kbd;
		ui::Label& hud = identity.Add<ui::Label>({ .text = L"HUD", .fontSize = 12.0f });
		hud.preferredWidth = 560.0f;
		scene.hud = &hud;

		auto& skeletonRow = root.Add(ui::Row{ .gap = 10.0f, .padding = 0.0f });
		ui::Skeleton& skeleton = skeletonRow.Add<ui::Skeleton>({ .width = 280.0f, .height = 16.0f, .radius = 6.0f });
		scene.skeleton = &skeleton;
		skeletonRow.Add<ui::Skeleton>({ .width = 180.0f, .height = 16.0f, .radius = 6.0f });
		skeletonRow.Add<ui::Skeleton>({ .width = 120.0f, .height = 16.0f, .radius = 999.0f });

		auto& mainRow = root.Add(ui::Row{ .gap = 12.0f, .padding = 0.0f });
		ui::Empty& empty = mainRow.Add<ui::Empty>({ .title = L"No projects yet",
			.description = L"Create your first project and recent activity will show up here.",
			.actionText = L"New project" });
		empty.preferredWidth = 320.0f;
		empty.preferredHeight = 190.0f;
		scene.empty = &empty;
		ui::Card& card = mainRow.Add<ui::Card>({ .header = L"ACCOUNT OVERVIEW",
			.title = L"Fusion Window",
			.description = L"A card rendered from shadcn tokens: p24, radius 12, 1px border.",
			.content = L"Content slot: colors, radii and spacing come from ThemeTokens; text wraps inside the card and is clipped to its bounds.",
			.footer = L"Footer - updated just now" });
		card.preferredWidth = 540.0f;
		card.preferredHeight = 190.0f;
		scene.card = &card;

		auto& navRow = root.Add(ui::Row{ .gap = 16.0f, .padding = 0.0f });
		ui::Pagination& pagination = navRow.Add<ui::Pagination>({ .current = 1, .totalPages = 10 });
		pagination.preferredWidth = 460.0f;
		scene.pagination = &pagination;
		ui::Breadcrumb& breadcrumb = navRow.Add<ui::Breadcrumb>({ .items = { L"Home", L"Components", L"P0 primitives", L"Pagination" }, .separator = L"/" });
		breadcrumb.preferredWidth = 420.0f;
		scene.breadcrumb = &breadcrumb;

		auto& alertColumn = root.Add(ui::Column{ .gap = 8.0f, .padding = 0.0f });
		const std::array<std::pair<ui::Alert::Variant, std::pair<const wchar_t*, const wchar_t*>>, 4> alertSpecs{ {
			{ ui::Alert::Variant::Info, { L"Information", L"Informational alert uses a neutral token-derived surface." } },
			{ ui::Alert::Variant::Success, { L"Success", L"Operation completed; success is conveyed by icon and neutral accent." } },
			{ ui::Alert::Variant::Warning, { L"Warning", L"Careful: this action may be irreversible." } },
			{ ui::Alert::Variant::Destructive, { L"Error", L"Save failed. Check your network connection and retry." } },
		} };
		for (std::size_t index = 0; index < alertSpecs.size(); ++index) {
			ui::Alert& alert = alertColumn.Add<ui::Alert>({ .title = alertSpecs[index].second.first,
				.description = alertSpecs[index].second.second,
				.variant = alertSpecs[index].first });
			alert.preferredHeight = 60.0f;
			scene.alerts[index] = &alert;
		}

		auto& tipRow = root.Add(ui::Row{ .gap = 12.0f, .padding = 0.0f });
		ui::Tooltip& tooltip = tipRow.Add<ui::Tooltip>({ .trigger = L"Hover for tooltip",
			.text = L"Appears after 400ms, fades in 160ms, Esc closes",
			.delayMs = 400.0,
			.width = 160.0f });
		tooltip.preferredWidth = 160.0f;
		tooltip.preferredHeight = 32.0f;
		scene.tooltip = &tooltip;
		tipRow.Add<ui::Label>({ .text = L"Move the mouse over the trigger for 400ms; the bubble is drawn in the Popup lane and follows its anchor.",
			.fontSize = 12.0f });

		// Toast: top-right / bottom-right stacking via explicit Overlay bounds.
		auto& overlay = root.Add(ui::Overlay{});
		ui::Toast& toastTop = overlay.Add<ui::Toast>({ .title = L"Saved",
			.description = L"Top-right stack - auto-dismiss after 3s - closable",
			.variant = 1,
			.placement = ui::Toast::Placement::TopRight });
		toastTop.bounds = D2D1::RectF(768.0f, 20.0f, 1096.0f, 96.0f);
		scene.toastTop = &toastTop;
		ui::Toast& toastBottom = overlay.Add<ui::Toast>({ .title = L"Sync failed",
			.description = L"Bottom-right stack - destructive semantics - manual close",
			.variant = 2,
			.placement = ui::Toast::Placement::BottomRight });
		toastBottom.bounds = D2D1::RectF(768.0f, 640.0f, 1096.0f, 716.0f);
		scene.toastBottom = &toastBottom;

		empty.OnAction([]() { ++g.emptyActions; });
	}

	void WireCallbacks(Scene& scene) {
		for (std::size_t index = 0; index < scene.alerts.size(); ++index) {
			scene.alerts[index]->OnClose([]() { ++g.alertClosed; });
		}
		scene.toastTop->OnClosed([]() { ++g.toastClosed; });
		scene.toastBottom->OnClosed([]() { ++g.toastClosed; });
		scene.pagination->OnPageChanged([](int page) {
			++g.pageChanges;
			g.lastPage = page;
		});
		scene.breadcrumb->OnItemClicked([](int index) {
			++g.crumbClicks;
			g.lastCrumb = index;
		});
	}

	void Fail(std::string text) {
		g.failures.push_back(std::move(text));
	}

	// ---------------- interactive HUD / hotkeys ----------------
	void RefreshHud() {
		if (g.scene == nullptr || g.scene->hud == nullptr || g.scene->pagination == nullptr) {
			return;
		}
		const double frameMs = g.host != nullptr ? g.host->LastFrameCpuMs() : 0.0;
		g.scene->hud->text = std::format(
			L"page={} crumbs={} tip={} toasts={} frame={:.2f}ms over={} | T theme  R reset  Esc quit",
			static_cast<int>(g.scene->pagination->current),
			g.crumbClicks,
			g.scene->tooltip->TipVisible() ? 1 : 0,
			g.toastClosed,
			Round1(frameMs),
			g.overFrames);
	}

	void InteractiveFrame() {
		static fusion::ui::detail::KeyEdgeWatcher watcher;
		static double lastHud = -1.0;
		if (watcher.Pressed(VK_ESCAPE)) {
			if (g.app != nullptr) {
				g.app->Quit();
			}
			return;
		}
		if (watcher.Pressed('T') && g.app != nullptr) {
			static bool dark = false;
			dark = !dark;
			g.app->theme = dark ? ui::Theme::Dark() : ui::Theme::Light();
		}
		if (watcher.Pressed('R') && g.scene != nullptr) {
			g.scene->pagination->current = 1;
			g.scene->pagination->totalPages = 10;
		}
		if (NowMs() - lastHud > 100.0) {
			lastHud = NowMs();
			RefreshHud();
		}
	}

	// ---------------- --auto state machine ----------------
	bool Watchdog() {
		if (g.autoStart >= 0.0 && NowMs() - g.autoStart > kWatchdogMs) {
			Fail("watchdog 60s");
			if (g.app != nullptr) {
				g.app->Quit();
			}
			g.finished = true;
			return true;
		}
		return false;
	}

	bool AllComponentsReady() {
		if (g.scene == nullptr) {
			return false;
		}
		int count = 0;
		const auto ready = [&count](ui::WidgetFacade* facade) {
			if (facade != nullptr && facade->Component() != nullptr && RectValid(facade->Component()->Bounds())) {
				++count;
			}
		};
		ready(g.scene->label);
		ready(g.scene->kbd);
		ready(g.scene->skeleton);
		ready(g.scene->empty);
		for (auto* alert : g.scene->alerts) {
			ready(alert);
		}
		ready(g.scene->card);
		ready(g.scene->pagination);
		ready(g.scene->breadcrumb);
		ready(g.scene->tooltip);
		ready(g.scene->toastTop);
		ready(g.scene->toastBottom);
		g.componentReadyCount = count;
		// 14 instances = 10 component types (Toast has two instances).
		return count >= 14 && g.frameCount >= 3;
	}

	void GoPhase(int phase, double now) {
		g.phase = phase;
		g.phaseFrame = 0;
		g.phaseStart = now;
	}

	void AdvanceAuto() {
		Scene& scene = *g.scene;
		const double now = NowMs();
		const int tick = g.phaseFrame++;
		switch (g.phase) {
		case 0: {   // ready
			if (!AllComponentsReady()) {
				if (now - g.phaseStart > 3000.0) {
					Fail(std::format("components not ready count={}", g.componentReadyCount));
					GoPhase(9, now);
				}
				return;
			}
			g.ready = true;
			g.readyMs = now;
			// Warm-up: show/hide the tooltip once before steady-state perf
			// measurement so first-layout/animation-track cost is not billed to
			// the acceptance window (R1 first-frame rule).
			scene.tooltip->show();
			GoPhase(10, now);
			return;
		}
		case 10: {
			if (now - g.phaseStart < 260.0) {
				return;
			}
			scene.tooltip->hide();
			GoPhase(11, now);
			return;
		}
		case 11: {
			if (now - g.phaseStart < 180.0) {
				return;
			}
			GoPhase(1, now);
			return;
		}
		case 1: {   // Skeleton shimmer
			g.skeletonTrace.Sample(now, scene.skeleton->ShimmerProgress());
			if (now - g.phaseStart < 320.0) {
				return;
			}
			if (g.skeletonTrace.intermediate < 3) {
				Fail(std::format("Skeleton shimmer intermediate={}", g.skeletonTrace.intermediate));
			}
			if (std::fabs(g.skeletonTrace.last - g.skeletonTrace.first) < 0.01f) {
				Fail("Skeleton shimmer value did not change");
			}
			g.skeletonTrace.Stop();
			GoPhase(2, now);
			return;
		}
		case 2: {   // Empty hover + action click
			const D2D1_RECT_F action = scene.empty->ActionRect();
			if (!RectValid(action)) {
				Fail("Empty ActionRect invalid");
				GoPhase(3, now);
				return;
			}
			if (tick == 0) {
				g.emptyHoverTrace.Begin(now, scene.empty->ActionHoverProgress());
				SendPointerMove(CenterOf(action));
			}
			g.emptyHoverTrace.Sample(now, scene.empty->ActionHoverProgress());
			if (now - g.phaseStart < 140.0) {
				return;
			}
			g.emptyHoverTrace.Sample(now, scene.empty->ActionHoverProgress());
			ClickAt(CenterOf(action));
			if (g.emptyActions != 1) {
				Fail(std::format("Empty OnAction count={} (expected 1)", g.emptyActions));
			}
			GoPhase(3, now);
			return;
		}
		case 3: {   // Alert appear + close
			g.alertTrace.Sample(now, scene.alerts[0]->AppearProgress());
			if (now - g.phaseStart < 220.0) {
				return;
			}
			if (g.alertTrace.intermediate < 3) {
				Fail(std::format("Alert appear intermediate={}", g.alertTrace.intermediate));
			}
			if (g.alertTrace.last < 0.99f) {
				Fail(std::format("Alert appear did not reach 1 (last={:.3f})", g.alertTrace.last));
			}
			g.alertTrace.Stop();
			ClickAt(CenterOf(scene.alerts[0]->CloseRect()));
			if (now - g.phaseStart < 440.0) {
				return;
			}
			if (g.alertClosed != 1) {
				Fail(std::format("Alert close count={} (expected 1)", g.alertClosed));
			}
			if (scene.alerts[0]->Component() != nullptr && scene.alerts[0]->Component()->Visible()) {
				Fail("Alert still visible after close");
			}
			for (std::size_t index = 0; index < scene.alerts.size(); ++index) {
				if (scene.alerts[index]->Component() == nullptr) {
					Fail(std::format("Alert variant missing index={}", index));
				}
			}
			GoPhase(4, now);
			return;
		}
		case 4: {   // Toast enter / manual close / 3s auto dismiss
			g.toastEnterTrace.Sample(now, scene.toastTop->EnterProgress());
			if (!g.toastManualStarted) {
				if (now - g.autoStart < 260.0) {
					return;
				}
				if (g.toastEnterTrace.intermediate < 3) {
					Fail(std::format("Toast enter intermediate={}", g.toastEnterTrace.intermediate));
				}
				g.toastEnterTrace.Stop();
				g.toastExitTrace.Begin(now, scene.toastTop->ExitProgress());
				ClickAt(CenterOf(scene.toastTop->CloseRect()));
				g.toastManualStarted = true;
				g.toastClickAt = now;
				return;
			}
			if (!g.toastManualChecked) {
				g.toastExitTrace.Sample(now, scene.toastTop->ExitProgress());
				if (now - g.toastClickAt < 300.0) {
					return;
				}
				if (!scene.toastTop->Closed()) {
					Fail("Toast manual close did not take effect");
				}
				if (g.toastExitTrace.intermediate < 3) {
					Fail(std::format("Toast exit intermediate={}", g.toastExitTrace.intermediate));
				}
				g.toastExitTrace.Stop();
				g.toastManualChecked = true;
				return;
			}
			if (scene.toastBottom->Closed()) {
				if (g.toastClosed < 2) {
					Fail(std::format("Toast close count={} (expected 2)", g.toastClosed));
				}
				GoPhase(5, now);
				return;
			}
			if (now - g.autoStart > 4500.0) {
				Fail("Toast 3s auto dismiss did not take effect");
				GoPhase(5, now);
			}
			return;
		}
		case 5: {   // Tooltip: 400ms delay + 160ms fade in + Esc
			if (!g.tooltipStarted) {
				// Focus the trigger for Esc dispatch (no click: clicks perturb hover).
				g.host->FocusComponentForTest(scene.tooltip->Component());
				SendPointerMove(CenterOf(BoundsOf(*scene.tooltip)));
				g.tooltipStart = now;
				g.tooltipStarted = true;
				return;
			}
			const double elapsed = now - g.tooltipStart;
			g.tooltipLog.push_back(std::format("t={:.1f} hover={} on={} off={} pending={} show={:.3f} starts={} renders={}",
				Round1(elapsed), scene.tooltip->HoverActive() ? 1 : 0, scene.tooltip->HoverOnCount(),
				scene.tooltip->HoverOffCount(), scene.tooltip->Pending() ? 1 : 0,
				scene.tooltip->ShowProgress(), scene.tooltip->ShowStartCount(), scene.tooltip->RenderCount()));
			if (elapsed > 250.0 && elapsed < 340.0) {
				if (!scene.tooltip->Pending() || scene.tooltip->ShowProgress() > 0.05f) {
					Fail(std::format("Tooltip delay failed pending={} show={:.3f}",
						scene.tooltip->Pending() ? 1 : 0, scene.tooltip->ShowProgress()));
				}
			}
			// Sample from just before the 400ms delay expires so the fade-in itself
			// (0 -> 1 over 160ms) is captured, not just the settled value.
			if (!g.tooltipEscSent && elapsed >= 360.0) {
				if (!g.tooltipTrace.active) {
					g.tooltipTrace.Begin(now, scene.tooltip->ShowProgress());
				}
				g.tooltipTrace.Sample(now, scene.tooltip->ShowProgress());
			}
			if (!g.tooltipEscSent && elapsed >= 820.0) {
				if (g.tooltipTrace.intermediate < 3) {
					Fail(std::format("Tooltip show intermediate={} pending={} hover={} renders={} elapsed={:.1f} show={:.3f} popup={}",
						g.tooltipTrace.intermediate, scene.tooltip->Pending() ? 1 : 0,
						scene.tooltip->HoverActive() ? 1 : 0, scene.tooltip->RenderCount(),
						Round1(scene.tooltip->LastHoverElapsedMs()), scene.tooltip->ShowProgress(),
						scene.tooltip->Component() != nullptr && scene.tooltip->Component()->IsPopupLayer() ? 1 : 0));
				}
				if (!scene.tooltip->TipVisible()) {
					Fail("Tooltip not visible");
				}
				g.tooltipTrace.Stop();
				SendKey(VK_ESCAPE);
				g.tooltipEscSent = true;
				return;
			}
			if (g.tooltipEscSent && elapsed >= 1100.0) {
				if (scene.tooltip->TipVisible()) {
					Fail("Tooltip not closed by Esc");
				}
				SendPointerMove(D2D1::Point2F(4.0f, 4.0f));
				GoPhase(6, now);
			}
			return;
		}
		case 6: {   // Pagination
			switch (g.pageStep) {
			case 0: {
				// current=1 shows pages 1/2/10; page 2 is visible, page 3 is not.
				const D2D1_RECT_F page2 = scene.pagination->RectForPage(2);
				if (!RectValid(page2)) {
					Fail("Pagination page 2 rect invalid");
				}
				else {
					ClickAt(CenterOf(page2));
				}
				g.pageStep = 1;
				return;
			}
			case 1:
				if (now - g.phaseStart < 140.0) {
					return;
				}
				if (static_cast<int>(scene.pagination->current) != 2 || g.pageChanges < 1) {
					Fail(std::format("Pagination page 2 failed current={} changes={}",
						static_cast<int>(scene.pagination->current), g.pageChanges));
				}
				ClickAt(CenterOf(scene.pagination->NextRect()));
				g.pageStep = 2;
				return;
			case 2:
				if (now - g.phaseStart < 260.0) {
					return;
				}
				if (static_cast<int>(scene.pagination->current) != 3) {
					Fail(std::format("Pagination next failed current={}", static_cast<int>(scene.pagination->current)));
				}
				scene.pagination->goTo(1);
				ClickAt(CenterOf(scene.pagination->PrevRect()));
				SendKey(VK_RIGHT);
				g.pageStep = 3;
				return;
			case 3:
				if (now - g.phaseStart < 380.0) {
					return;
				}
				if (static_cast<int>(scene.pagination->current) != 2) {
					Fail(std::format("Pagination keyboard/boundary failed current={}",
						static_cast<int>(scene.pagination->current)));
				}
				if (scene.pagination->EllipsisCount() < 1) {
					Fail("Pagination ellipsis missing");
				}
				GoPhase(7, now);
				return;
			default:
				return;
			}
		}
		case 7: {   // Breadcrumb
			switch (g.crumbStep) {
			case 0: {
				const D2D1_RECT_F item1 = scene.breadcrumb->ItemRect(1);
				if (!RectValid(item1)) {
					Fail("Breadcrumb item 1 rect invalid");
				}
				else {
					ClickAt(CenterOf(item1));
				}
				g.crumbStep = 1;
				return;
			}
			case 1:
				if (now - g.phaseStart < 140.0) {
					return;
				}
				if (g.crumbClicks != 1 || g.lastCrumb != 1) {
					Fail(std::format("Breadcrumb click failed clicks={} last={}", g.crumbClicks, g.lastCrumb));
				}
				ClickAt(CenterOf(scene.breadcrumb->ItemRect(scene.breadcrumb->ItemCount() - 1)));
				g.crumbStep = 2;
				return;
			case 2:
				if (now - g.phaseStart < 260.0) {
					return;
				}
				if (g.crumbClicks != 1) {
					Fail(std::format("Breadcrumb last item should not click clicks={}", g.crumbClicks));
				}
				SendKey(VK_HOME);
				SendKey(VK_RETURN);
				g.crumbStep = 3;
				return;
			case 3:
				if (now - g.phaseStart < 340.0) {
					return;
				}
				if (g.crumbClicks != 2 || g.lastCrumb != 0) {
					Fail(std::format("Breadcrumb keyboard failed clicks={} last={}", g.crumbClicks, g.lastCrumb));
				}
				GoPhase(8, now);
				return;
			default:
				return;
			}
		}
		case 8: {   // property round trips + pixel sampling
			{
				std::string report;
				const auto addBounds = [&report](const char* name, ui::WidgetFacade* facade) {
					const D2D1_RECT_F rect = facade != nullptr ? BoundsOf(*facade) : D2D1::RectF();
					report += std::format("component={} bounds=({:.1f},{:.1f},{:.1f},{:.1f}) valid={}\n",
						name, rect.left, rect.top, rect.right, rect.bottom, RectValid(rect) ? 1 : 0);
				};
				addBounds("Label", scene.label);
				addBounds("Kbd", scene.kbd);
				addBounds("Skeleton", scene.skeleton);
				addBounds("Empty", scene.empty);
				addBounds("Alert.info", scene.alerts[0]);
				addBounds("Alert.success", scene.alerts[1]);
				addBounds("Alert.warning", scene.alerts[2]);
				addBounds("Alert.destructive", scene.alerts[3]);
				addBounds("Card", scene.card);
				addBounds("Pagination", scene.pagination);
				addBounds("Breadcrumb", scene.breadcrumb);
				addBounds("Tooltip", scene.tooltip);
				addBounds("Toast.top", scene.toastTop);
				addBounds("Toast.bottom", scene.toastBottom);
				g.boundsReport = std::move(report);
			}
			scene.label->text = L"Email (required)";
			scene.label->htmlFor = L"email-input";
			if (static_cast<std::wstring>(scene.label->text) != L"Email (required)"
				|| static_cast<std::wstring>(scene.label->htmlFor) != L"email-input") {
				Fail("Label text/htmlFor round trip failed");
			}
			scene.label->disabled = true;
			const bool disabledNow = scene.label->Component() != nullptr && !scene.label->Component()->Enabled();
			scene.label->disabled = false;
			const bool enabledNow = scene.label->Component() != nullptr && scene.label->Component()->Enabled();
			g.labelDisabledToggled = disabledNow && enabledNow;
			if (!g.labelDisabledToggled) {
				Fail("Label disabled did not reach Enabled()");
			}
			scene.kbd->text = L"Ctrl + Shift + K";
			if (static_cast<std::wstring>(scene.kbd->text) != L"Ctrl + Shift + K") {
				Fail("Kbd text round trip failed");
			}
			if (static_cast<std::wstring>(scene.card->title).empty()
				|| static_cast<std::wstring>(scene.card->content).empty()
				|| static_cast<std::wstring>(scene.card->footer).empty()) {
				Fail("Card slots missing");
			}
			CaptureFrame frame;
			g.captureOk = CaptureWindow(g.hwnd, frame);
			if (g.captureOk) {
				const float dpi = g.dpiScale;
				const D2D1_RECT_F kbd = BoundsOf(*scene.kbd);
				const std::uint32_t kbdPixel = SampleAt(frame, D2D1::Point2F(kbd.left + 4.0f, (kbd.top + kbd.bottom) * 0.5f), dpi);
				g.pixelKbdOk = ColorNear(kbdPixel, ColorToRgb(ui::Theme::Light().tokens.muted));
				const D2D1_RECT_F card = BoundsOf(*scene.card);
				const std::uint32_t cardPixel = SampleAt(frame, D2D1::Point2F((card.left + card.right) * 0.5f, card.top), dpi);
				g.pixelCardOk = ColorNear(cardPixel, ColorToRgb(ui::Theme::Light().tokens.border), 24);
				const D2D1_RECT_F alert = BoundsOf(*scene.alerts[3]);
				const std::uint32_t alertPixel = SampleAt(frame, D2D1::Point2F(alert.left + 120.0f, alert.top + 6.0f), dpi);
				const auto palette = fusion::ui::detail::MakeAlertPalette(
					fusion::ui::detail::AlertVariant::Destructive, ui::Theme::Light().tokens);
				g.pixelAlertOk = ColorNear(alertPixel, ColorToRgb(palette.fill), 14);
				g.pixelsChecked = true;
			}
			GoPhase(9, now);
			return;
		}
		case 9: {   // finish
			if (g.quitSent) {
				return;
			}
			g.quitSent = true;
			g.motionPassTraces = 0;
			for (const MotionTrace* trace : { &g.skeletonTrace, &g.alertTrace, &g.toastEnterTrace,
				&g.toastExitTrace, &g.tooltipTrace, &g.emptyHoverTrace }) {
				if (trace->intermediate >= 3) {
					++g.motionPassTraces;
				}
			}
			if (g.motionPassTraces < 3) {
				Fail(std::format("motion traces insufficient traces={}", g.motionPassTraces));
			}
			if (g.componentReadyCount < 14) {
				Fail(std::format("primitives instances={} (expected 14 / 10 types)", g.componentReadyCount));
			}
			if (g.overFrames != 0) {
				Fail(std::format("over={} (peak {:.2f}ms)", g.overFrames, Round1(g.peakCpuMs)));
			}
			g.quitAt = now;
			g.finished = true;
			if (g.app != nullptr) {
				g.app->Quit();
			}
			return;
		}
		default:
			return;
		}
	}

	// ---------------- frame callback ----------------
	void OnFrame(UiHost& host) {
		g.host = &host;
		g.frameCount++;
		if (g.scene == nullptr) {
			return;
		}
		// R44: self-driven frames; does not depend on OS input.
		if (!g.finished) {
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		}

		if (!g.autoMode) {
			InteractiveFrame();
			return;
		}

		if (g.autoStart < 0.0) {
			g.autoStart = NowMs();
			g.phaseStart = g.autoStart;
		}
		if (!g.traceStarted) {
			g.traceStarted = true;
			const double now = NowMs();
			g.skeletonTrace.Begin(now, g.scene->skeleton->ShimmerProgress());
			g.alertTrace.Begin(now, g.scene->alerts[0]->AppearProgress());
			g.toastEnterTrace.Begin(now, g.scene->toastTop->EnterProgress());
		}
		if (Watchdog()) {
			return;
		}
		if (g.finished) {
			return;
		}

		const double frameMs = host.LastFrameCpuMs();
		if (g.frameCount == 1) {
			g.firstFrameCpuMs = frameMs;
		}
		else if (g.phase >= 2 && g.phase < 9) {
			// Steady state only: the first frame plus layout/font-cache warm-up
			// (phase 0/1) is reported separately, matching R1's first-frame rule.
			++g.perfFrames;
			g.peakCpuMs = (std::max)(g.peakCpuMs, frameMs);
			if (frameMs > kBudgetMs) {
				++g.overFrames;
			}
		}

		if (g.frameCount >= 2) {
			g.skeletonTrace.Sample(NowMs(), g.scene->skeleton->ShimmerProgress());
			g.alertTrace.Sample(NowMs(), g.scene->alerts[0]->AppearProgress());
			g.toastEnterTrace.Sample(NowMs(), g.scene->toastTop->EnterProgress());
		}

		AdvanceAuto();
	}

	// ---------------- evidence ----------------
	std::string SourceDir() {
#ifdef FUSION_SOURCE_DIR
		return FUSION_SOURCE_DIR;
#else
		return ".";
#endif
	}

	void WriteAccept(bool pass) {
		std::ofstream out(SourceDir() + "/artifacts/selftest/primitives_accept.txt", std::ios::trunc);
		out << std::format("primitives count=10 autoExit={} motion>=3samples over={} pass={}\n",
			g.exitCode, g.overFrames, pass ? 1 : 0);
	}

	void WriteDetails(bool pass) {
		std::ofstream motion(SourceDir() + "/artifacts/selftest/primitives_motion.txt", std::ios::trunc);
		const auto writeTrace = [&motion](const MotionTrace& trace) {
			motion << std::format("motion={} property={} samples={} intermediate={} span={:.1f}ms "
				"from={:.3f} to={:.3f} reached={} pass={}\n",
				trace.name, trace.property, trace.samples, trace.intermediate, Round1(trace.SpanMs()),
				trace.first, trace.last, trace.reachedTarget ? 1 : 0, trace.Pass() ? 1 : 0);
		};
		writeTrace(g.skeletonTrace);
		writeTrace(g.alertTrace);
		writeTrace(g.toastEnterTrace);
		writeTrace(g.toastExitTrace);
		writeTrace(g.tooltipTrace);
		writeTrace(g.emptyHoverTrace);

		std::ofstream components(SourceDir() + "/artifacts/selftest/primitives_components.txt", std::ios::trunc);
		components << g.boundsReport;
		components << std::format("components=10 instances=14 ready={} labelDisabled={} pixelsChecked={} "
			"kbdPixel={} cardPixel={} alertPixel={} capture={}\n",
			g.componentReadyCount, g.labelDisabledToggled ? 1 : 0, g.pixelsChecked ? 1 : 0,
			g.pixelKbdOk ? 1 : 0, g.pixelCardOk ? 1 : 0, g.pixelAlertOk ? 1 : 0, g.captureOk ? 1 : 0);

		std::ofstream tooltipFile(SourceDir() + "/artifacts/selftest/primitives_tooltip.txt", std::ios::trunc);
		for (const std::string& line : g.tooltipLog) {
			tooltipFile << line << "\n";
		}

		std::ofstream autoFile(SourceDir() + "/artifacts/selftest/primitives_auto.txt", std::ios::trunc);
		autoFile << std::format("mode=auto primitives=10 elapsed={:.1f}ms ready={:.1f}ms motionTraces={} "
			"over={} peak={:.2f}ms first={:.2f}ms close={:.1f}ms exit={} pass={}\n",
			Round1(NowMs() - g.autoStart), Round1(g.readyMs - g.autoStart), g.motionPassTraces,
			g.overFrames, Round1(g.peakCpuMs), Round1(g.firstFrameCpuMs), Round1(g.closeMs), g.exitCode,
			pass ? 1 : 0);
		for (const std::string& failure : g.failures) {
			autoFile << "failure=" << failure << "\n";
		}
	}

} // namespace

int main(int argc, char** argv) {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	const fusion::ui::detail::TestModeOptions testMode = fusion::ui::detail::ParseTestMode(argc, argv);
	g.autoMode = testMode.autoMode;
	g.hold = testMode.hold;

	UiWindowConfig config;
	config.title = g.autoMode
		? L"P0 primitives - R37/R44 acceptance"
		: L"P0 primitives interactive - hover Tooltip / close Toast / paginate / T theme / Esc quit";
	config.logicalWidth = 1120;
	config.logicalHeight = 760;
	config.resizable = true;
	config.showDiagnostics = false;

	UiWindowHooks hooks;
	hooks.onFrame = [](UiHost& host) { OnFrame(host); };

	int exitCode = 0;
	{
		ui::App app(config, hooks);
		Scene scene;
		g.app = &app;
		g.hwnd = app.WindowHandle();
		g.dpiScale = g.hwnd != nullptr ? static_cast<float>(GetDpiForWindow(g.hwnd)) / 96.0f : 1.0f;
		g.scene = &scene;
		BuildScene(app, scene);
		WireCallbacks(scene);
		exitCode = app.Run();
		g.exitCode = exitCode;
		g.closeMs = g.quitAt >= 0.0 ? NowMs() - g.quitAt : -1.0;
		g.scene = nullptr;
		g.app = nullptr;
		g.host = nullptr;
	}

	if (!g.autoMode) {
		return exitCode;
	}

	const bool closeOk = g.hold || (g.closeMs >= 0.0 && g.closeMs < 2000.0);
	const bool pass = g.failures.empty() && g.exitCode == 0 && g.overFrames == 0 && closeOk && g.ready;
	if (!pass && g.failures.empty()) {
		g.failures.push_back(std::format("closeOk={} exit={} over={} ready={}",
			closeOk ? 1 : 0, g.exitCode, g.overFrames, g.ready ? 1 : 0));
	}
	WriteAccept(pass);
	WriteDetails(pass);

	std::printf("mode=auto primitives=10 elapsed=%.1fms ready=%.1fms motion=%d over=%d peak=%.2fms close=%.1fms exit=%d pass=%d\n",
		Round1(NowMs() - g.autoStart), Round1(g.readyMs - g.autoStart), g.motionPassTraces,
		g.overFrames, Round1(g.peakCpuMs), Round1(g.closeMs), g.exitCode, pass ? 1 : 0);
	for (const std::string& failure : g.failures) {
		std::printf("failure=%s\n", failure.c_str());
	}
	return pass ? 0 : 1;
}