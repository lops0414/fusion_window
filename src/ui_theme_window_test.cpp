// ui_theme_window_test —— R19 阶段 2 真实窗口验收（受控场景，补充 ui_gallery/demo 截图）。
//
// 真实窗口 + 真实点击验证：
//   1) Light → Dark → 自定义 brand 三态切换（按钮/输入/卡片/列表/进度条/滚动条等全部变色）；
//   2) 切换耗时（点击 → 新主题全部生效）< 100ms；切换帧 over=0；
//   3) 纯颜色切换不重排（HitIndexRebuilds 不增）；段/控件命令重录数是颜色生效必需的一次性
//      成本，单独记录；
//   4) 子树作用域：暗色侧栏嵌在亮色窗口，切换只影响子树（侧栏内/外像素由外部探针采样）；
//   5) 对比度（正文/按钮 ≥4.5:1）在窗口进程内复算并打印。
//
// 外部探针 tools/probes/theme_accept.ps1：等 ready → PrintWindow 截图 → 取色 →
// 点按钮触发切换 → 校验耗时/rebuilds → WM_CLOSE。
//
// 输出：FUSION_THEME_WINDOW_TRACE 指定文件；默认 artifacts/selftest/ui_theme_window.txt。

#include "ui/api/app.hpp"
#include "ui/api/facades.hpp"
#include "ui/api/widgets.hpp"

#include "utils/console.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <format>
#include <memory>
#include <string>

#include <windows.h>

namespace {

	double NowMs() {
		using clock = std::chrono::steady_clock;
		static const clock::time_point origin = clock::now();
		return std::chrono::duration<double, std::milli>(clock::now() - origin).count();
	}

	std::ofstream& Trace() {
		static std::ofstream stream = [] {
			std::ofstream file;
			std::string path;
			if (const char* env = std::getenv("FUSION_THEME_WINDOW_TRACE"); env != nullptr && env[0] != '\0') {
				path = env;
			}
#ifdef FUSION_SOURCE_DIR
			else {
				path = std::string(FUSION_SOURCE_DIR) + "/artifacts/selftest/ui_theme_window.txt";
			}
#endif
			if (!path.empty()) {
				std::error_code error;
				std::filesystem::create_directories(std::filesystem::path(path).parent_path(), error);
				file.open(path, std::ios::binary | std::ios::trunc);
			}
			return file;
		}();
		return stream;
	}

	void TraceLine(const std::string& line) {
		utils::console("{}\n", line).wait();
		if (std::ofstream& stream = Trace(); stream.is_open()) {
			stream << line << '\n';
			stream.flush();
		}
	}

	std::string Narrow(const std::wstring& text) {
		if (text.empty()) {
			return {};
		}
		const int length = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
			nullptr, 0, nullptr, nullptr);
		std::string result(static_cast<std::size_t>(length), '\0');
		::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
			result.data(), length, nullptr, nullptr);
		return result;
	}

	int ByteOf(float channel) {
		return static_cast<int>(std::lround(static_cast<double>(channel) * 255.0));
	}

	std::string HexOf(D2D1_COLOR_F color) {
		return std::format("#{:02X}{:02X}{:02X}", ByteOf(color.r), ByteOf(color.g), ByteOf(color.b));
	}

	double Linearize(double channel) {
		return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
	}

	double Luminance(D2D1_COLOR_F color) {
		return 0.2126 * Linearize(static_cast<double>(color.r))
			+ 0.7152 * Linearize(static_cast<double>(color.g))
			+ 0.0722 * Linearize(static_cast<double>(color.b));
	}

	double Contrast(D2D1_COLOR_F foreground, D2D1_COLOR_F background) {
		const double lhs = Luminance(foreground);
		const double rhs = Luminance(background);
		const double lighter = (std::max)(lhs, rhs);
		const double darker = (std::min)(lhs, rhs);
		return (lighter + 0.05) / (darker + 0.05);
	}

	struct SwitchState {
		std::atomic<int> requested{ -1 };
		std::atomic<double> requestMs{ 0.0 };
		std::atomic<bool> pending{ false };
		std::atomic<std::uint64_t> hitAtClick{ 0 };
		std::atomic<int> themeRequest{ 0 };   // 1 Light / 2 Dark / 3 System / 4 Brand
		std::atomic<int> scrollRequest{ 0 };  // 1 25% / 2 50% / 3 100%
		std::uint64_t lastHitIndexRebuilds = 0;
		std::uint64_t currentHitIndexRebuilds = 0;
		std::uint64_t frame = 0;
		ui::Button* button = nullptr;
		ui::Button* sampleButton = nullptr;
		ui::Container* sidebar = nullptr;
		ui::Container* clipScroll = nullptr;
		ui::App* app = nullptr;
		std::wstring lastThemeName;
		bool budgetHooked = false;
		bool readyLogged = false;
		bool switchCheckPending = false;
		std::uint64_t overBeforeSwitchFrame = 0;
		fusion::ui::UiHost* host = nullptr;
	};

} // namespace

int main() {
	const ui::Theme brand = ui::Theme::Light().With({
		.primary = 0x7C3AED,
		.primaryForeground = 0xFFFFFF,
		.radiusMd = 8.0f,
	});

	fusion::platform::UiWindowConfig config;
	config.title = L"Theme · R19 验收";
	config.logicalWidth = 960;
	config.logicalHeight = 720;
	config.resizable = true;
	config.showDiagnostics = true;   // 探针可读 rebuilds；同时证明切换帧 over=0

	auto state = std::make_shared<SwitchState>();

	fusion::platform::UiWindowHooks hooks;
	// R27 回归入口：F5 Light / F6 Dark / F7 System / F8 Brand；
	// F9/F10/F11 把 ScrollView 滚到 25% / 50% / 100%。
	hooks.onMessage = [state](HWND, UINT msg, WPARAM wParam, LPARAM) -> bool {
		if (msg != WM_KEYDOWN) {
			return false;
		}
		bool accepted = true;
		switch (wParam) {
		case VK_F5: state->themeRequest.store(1, std::memory_order_release); break;
		case VK_F6: state->themeRequest.store(2, std::memory_order_release); break;
		case VK_F7: state->themeRequest.store(3, std::memory_order_release); break;
		case VK_F8: state->themeRequest.store(4, std::memory_order_release); break;
		case VK_F9: state->scrollRequest.store(1, std::memory_order_release); break;
		case VK_F10: state->scrollRequest.store(2, std::memory_order_release); break;
		case VK_F11: state->scrollRequest.store(3, std::memory_order_release); break;
		default: accepted = false; break;
		}
		if (accepted) {
			// 请求要先叫醒渲染线程，否则空闲时 onFrame 不跑，请求会一直挂着。
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		}
		return accepted;
	};
	// R27：只统计"切换帧本身"是否超预算（滚动/动画帧的超预算另算，不属于主题切换）。
	// R27：切换帧的 over 在"下一帧帧首"读取（此时上一帧的绘制已完成；
	// onAfterPresent 在部分平台路径不派发，不能依赖）。
	hooks.onFrame = [state](fusion::ui::UiHost& host) {
		if (state->app == nullptr || state->button == nullptr) {
			return;
		}
		state->host = &host;
		if (state->switchCheckPending) {
			state->switchCheckPending = false;
			const std::uint64_t overNow = host.OverBudgetFrameCount();
			TraceLine(std::format("clip: switch-frame overDelta={} overTotal={} cpuMs={:.3f}",
				overNow - state->overBeforeSwitchFrame, overNow, host.LastFrameCpuMs()));
		}
		const auto* component = state->button->Component();
		++state->frame;
		// R27 回归驱动：主题/滚动都投递到帧首（渲染线程），与真实交互同一条路径。
		if (state->clipScroll != nullptr) {
			if (!state->budgetHooked) {
				state->budgetHooked = true;
				host.SetDrawBudgetViolationCallback([](double ms, int rebuilds, int rendered, int segments, double segmentMs, const std::string& ids) {
					TraceLine(std::format("clip: OVER ms={:.3f} rebuilds={} rendered={} segments={} segmentMs={:.3f} ids={}",
						ms, rebuilds, rendered, segments, segmentMs, ids));
				});
			}
			if (const int scroll = state->scrollRequest.exchange(0, std::memory_order_acq_rel); scroll != 0) {
				const float ratio = scroll == 1 ? 0.25f : (scroll == 2 ? 0.5f : 1.0f);
				const float maxScroll = state->clipScroll->MaxScrollY();
				state->clipScroll->scrollOffset = ratio * maxScroll;
				TraceLine(std::format("clip: scroll req={} ratio={:.2f} offset={:.1f} max={:.1f}",
					scroll, ratio, ratio * maxScroll, maxScroll));
			}
			if (const int request = state->themeRequest.exchange(0, std::memory_order_acq_rel); request != 0) {
				if (request == 1) {
					state->app->themeMode = ui::ThemeMode::Light;
				}
				else if (request == 2) {
					state->app->themeMode = ui::ThemeMode::Dark;
				}
				else if (request == 3) {
					state->app->themeMode = ui::ThemeMode::System;
				}
				else if (const auto found = state->app->themes.Find(L"brand")) {
					state->app->theme = *found;
				}
				TraceLine(std::format("clip: theme-req={} pending=1", request));
			}
			const std::wstring applied = static_cast<ui::Theme>(state->app->theme).name;
			if (applied != state->lastThemeName) {
				state->lastThemeName = applied;
				state->switchCheckPending = true;
				state->overBeforeSwitchFrame = host.OverBudgetFrameCount();
				// 走通用 ClipViewport 接口（不再 dynamic_cast 具体滚动控件）：
				// 卡片矩形 = 滚动容器表面 bounds，视口 = 本帧真值裁剪视口。
				const D2D1_RECT_F card = state->clipScroll->Component() != nullptr
					? state->clipScroll->Component()->Bounds()
					: D2D1::RectF();
				const fusion::ui::ClipViewport viewport = state->clipScroll->ClipViewportNow();
				TraceLine(std::format(
					"clip: theme name={} hit={} over={} card={:.1f},{:.1f},{:.1f},{:.1f} viewport={:.1f},{:.1f},{:.1f},{:.1f} maxScroll={:.1f}",
					Narrow(applied), host.HitIndexRebuilds(), host.OverBudgetFrameCount(),
					card.left, card.top, card.right, card.bottom,
					viewport.clip.left, viewport.clip.top, viewport.clip.right, viewport.clip.bottom,
					state->clipScroll->MaxScrollY()));
			}
		}
		const std::uint64_t hit = host.HitIndexRebuilds();
		state->currentHitIndexRebuilds = hit;
		if (hit != state->lastHitIndexRebuilds) {
			TraceLine(std::format("theme-win: hit-index frame={} from={} to={} pendingTheme={}",
				state->frame, state->lastHitIndexRebuilds, hit,
				state->pending.load(std::memory_order_acquire) ? 1 : 0));
			state->lastHitIndexRebuilds = hit;
		}
		if (!state->readyLogged && component != nullptr) {
			const D2D1_RECT_F bounds = component->Bounds();
			if (bounds.right - bounds.left > 20.0f) {
				const HWND hwnd = state->app->WindowHandle();
				const double scale = hwnd != nullptr ? static_cast<double>(GetDpiForWindow(hwnd)) / 96.0 : 1.0;
				RECT client{};
				if (hwnd != nullptr) {
					GetClientRect(hwnd, &client);
				}
				D2D1_RECT_F side{};
				D2D1_RECT_F sample{};
				if (state->sidebar != nullptr) {
					if (const auto* sideComponent = state->sidebar->Component()) {
						side = sideComponent->Bounds();
					}
				}
				if (state->sampleButton != nullptr) {
					if (const auto* sampleComponent = state->sampleButton->Component()) {
						sample = sampleComponent->Bounds();
					}
				}
				TraceLine(std::format(
					"theme-win: ready hwnd={} dpiScale={:.3f} client={}x{} button={:.1f},{:.1f},{:.1f},{:.1f} sample={:.1f},{:.1f},{:.1f},{:.1f} sidebar={:.1f},{:.1f},{:.1f},{:.1f} hitIndexRebuilds={}",
					reinterpret_cast<std::uintptr_t>(hwnd), scale,
					client.right - client.left, client.bottom - client.top,
					bounds.left, bounds.top, bounds.right, bounds.bottom,
					sample.left, sample.top, sample.right, sample.bottom,
					side.left, side.top, side.right, side.bottom, host.HitIndexRebuilds()));
				state->readyLogged = true;
			}
		}
		if (state->pending.load(std::memory_order_acquire)) {
			state->pending.store(false, std::memory_order_release);
			const int phase = state->requested.load(std::memory_order_acquire);
			const ui::Theme applied = state->app->theme;
			const double latency = NowMs() - state->requestMs.load(std::memory_order_acquire);
			TraceLine(std::format(
				"theme-win: apply phase={} name={} latency_ms={:.3f} hitBeforeSwitch={} hitIndexRebuilds={} over={} cpuMs={:.3f} segmentRebuilds={} cacheRebuilds={}",
				phase, Narrow(applied.name), latency,
				state->hitAtClick.load(std::memory_order_acquire), host.HitIndexRebuilds(),
				host.OverBudgetFrameCount(), host.LastFrameCpuMs(),
				host.LastFrameSegmentRebuilds(), host.LastFrameRebuildCountForTest()));
		}
	};

	ui::App app(config, hooks);
	state->app = &app;
	app.themeMode = ui::ThemeMode::Light;
	app.themes.Register(L"brand", brand);

	auto& root = app.Root(ui::Column{ .gap = 12, .padding = 20 });
	[[maybe_unused]] auto& title = root.Add<ui::TextBlock>({ .text = L"R19 主题验收：Light / Dark / brand", .fontSize = 20, .bold = true });
	[[maybe_unused]] auto& subtitle = root.Add<ui::TextBlock>({ .text = L"点击按钮：Light → Dark → brand → Light", .fontSize = 13 });

	{
		auto& row = root.Add(ui::Row{ .gap = 12, .padding = 0 });
		auto& button = row.Add<ui::Button>({ .text = L"切换主题", .primary = true });
		state->button = &button;
		button.OnClick([state] {
			if (state->app == nullptr) {
				return;
			}
			const int phase = state->requested.load(std::memory_order_acquire);
			const int next = phase < 0 ? 0 : (phase + 1) % 3;
			state->requested.store(next, std::memory_order_release);
			state->requestMs.store(NowMs(), std::memory_order_release);
			state->hitAtClick.store(state->currentHitIndexRebuilds, std::memory_order_release);
			state->pending.store(true, std::memory_order_release);
			if (next == 0) {
				state->app->theme = ui::Theme::Dark();
			}
			else if (next == 1) {
				if (const auto found = state->app->themes.Find(L"brand")) {
					state->app->theme = *found;
				}
				else {
					state->app->theme = ui::Theme::Light().With({ .primary = 0x7C3AED });
				}
			}
			else {
				state->app->theme = ui::Theme::Light();
			}
		});
		[[maybe_unused]] auto& input = row.Add<ui::TextInput>({ .placeholder = L"输入框（主题色）" });
		[[maybe_unused]] auto& badge = row.Add<ui::Badge>({ .text = L"Badge" });
		// 采样用按钮：不接收点击/hover，保证截图取到常态填充色。
		auto& sample = row.Add<ui::Button>({ .text = L"样本", .primary = true });
		state->sampleButton = &sample;
	}

	{
		auto& row = root.Add(ui::Row{ .gap = 16, .padding = 0 });
		auto& sidebar = row.Add(ui::ScrollView{ .gap = 8, .padding = 12 });
		sidebar.preferredWidth = 280.0f;
		state->sidebar = &sidebar;
		[[maybe_unused]] auto& sideTitle = sidebar.Add<ui::TextBlock>({ .text = L"暗色侧栏（子树作用域）", .fontSize = 15, .bold = true });
		[[maybe_unused]] auto& sideItem = sidebar.Add<ui::Button>({ .text = L"侧栏按钮" });
		[[maybe_unused]] auto& sideInput = sidebar.Add<ui::TextInput>({ .placeholder = L"侧栏输入" });
		// R19.5：只影响这棵子树；窗口其余部分继续用全局主题。
		sidebar.theme = ui::Theme::Dark();

		auto& content = row.Add(ui::Column{ .gap = 10, .padding = 0 });
		content.stretch = 1.0f;
		auto& progress = content.Add<ui::ProgressBar>({ .label = L"进度条" });
		progress.value = 0.6f;
		[[maybe_unused]] auto& slider = content.Add<ui::Slider>({ .label = L"滑块", .value = 0.35f });
		[[maybe_unused]] auto& check = content.Add<ui::Checkbox>({ .text = L"复选框", .checked = true });
		[[maybe_unused]] auto& toggle = content.Add<ui::Switch>({ .text = L"开关", .checked = true });
		[[maybe_unused]] auto& list = content.Add<ui::ListBox>({ .items = { L"列表项 1", L"列表项 2", L"列表项 3", L"列表项 4" } });
	}

	{
		// R27：可滚动区域（内容远高于视口）。主题切换 × 滚动的组合在这里回归。
		auto& page = root.Add(ui::ScrollView{ .gap = 6, .padding = 8 });
		page.preferredHeight = 60.0f;
		for (int index = 0; index < 5; ++index) {
			[[maybe_unused]] auto& row = page.Add<ui::TextBlock>({
				.text = std::format(L"裁剪回归行 {}：主题切换后内容不得越出 ScrollArea 视口", index),
				.fontSize = 14,
			});
		}
		[[maybe_unused]] auto& tail = page.Add<ui::Button>({ .text = L"内容末行按钮", .primary = true });
		state->clipScroll = &page;
	}

	TraceLine("theme-win: start");
	const int exitCode = app.Run();

	TraceLine(std::format("theme-win: exit code={}", exitCode));
	TraceLine(std::format("theme-win: contrast light body/bg={:.2f} buttonText/button={:.2f} bg={} fg={}",
		Contrast(ui::Theme::Light().tokens.foreground, ui::Theme::Light().tokens.background),
		Contrast(ui::Theme::Light().tokens.primaryForeground, ui::Theme::Light().tokens.primary),
		HexOf(ui::Theme::Light().tokens.background), HexOf(ui::Theme::Light().tokens.foreground)));
	TraceLine(std::format("theme-win: contrast dark body/bg={:.2f} buttonText/button={:.2f} bg={} fg={}",
		Contrast(ui::Theme::Dark().tokens.foreground, ui::Theme::Dark().tokens.background),
		Contrast(ui::Theme::Dark().tokens.primaryForeground, ui::Theme::Dark().tokens.primary),
		HexOf(ui::Theme::Dark().tokens.background), HexOf(ui::Theme::Dark().tokens.foreground)));
	return exitCode;
}