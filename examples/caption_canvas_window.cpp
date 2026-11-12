// ============================================================================
// examples/caption_canvas_window.cpp —— 标题+菜单 band + DWM 三键 + 一个 Canvas
// 复制本文件 → CMakeLists 加一行 target（照抄 ui_caption_canvas）→ 改两处常量：
// ① kAppTitle = band 标题；② MenuItems() = File/Edit/View 及其 flyout 子项。
// 形态（R52）：System+extendIntoClientArea，客户区 y=0；一行 band：图标 16DIP →
// 标题 → File/Edit/View（贴左）；三键由 DWM 画；整条带可拖（HTCAPTION）。
// 内容区只有一个 Canvas（band 背景/图标/标题也画在它上面）；默认静态（R48）。
// 不吞 NC 消息（R51）。坑位与逐条对应见 docs/TEMPLATE_CAPTION_CANVAS.md。
// ============================================================================
#include "ui/app.hpp"
#include "ui/canvas.hpp"
#include "ui/menu_bar.hpp"
#include "ui/widgets.hpp"
#include <algorithm>
#include <atomic>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace {
	constexpr wchar_t kAppTitle[] = L"Caption Canvas";
	constexpr wchar_t kIconGlyph[] = L"\uE7C3";   // Fluent Icons/MDL2 的 Page 图标
	constexpr float kIconSize = 16.0f;            // 应用图标 16DIP（R52）
	constexpr float kContentWidth = 960.0f;       // 内容区目标宽（DIP）
	constexpr float kContentHeight = 600.0f;      // 内容区目标高（DIP）
	constexpr double kWindowScale = 0.75;         // 1280×801 的 0.75 倍
	constexpr float kMenuHitRight = 240.0f;       // captionContentRect：菜单项命中带右端
	constexpr int kMenuCommandExit = 1003;

	std::vector<ui::MenuBar::Item> MenuItems() {
		using Item = ui::MenuBar::Item;
		return {
			Item{ .text = L"File", .accelerator = L'F', .children = {
				Item{ .text = L"New Window", .shortcut = L"Ctrl+N", .command = 1001 },
				Item{ .text = L"Open...", .shortcut = L"Ctrl+O", .command = 1002 },
				Item{ .separator = true },
				Item{ .text = L"Exit", .shortcut = L"Alt+F4", .command = kMenuCommandExit } } },
			Item{ .text = L"Edit", .accelerator = L'E', .children = {
				Item{ .text = L"Undo", .shortcut = L"Ctrl+Z", .command = 2001 },
				Item{ .text = L"Redo", .shortcut = L"Ctrl+Y", .command = 2002 },
				Item{ .separator = true },
				Item{ .text = L"Preferences...", .command = 2003 } } },
			Item{ .text = L"View", .accelerator = L'V', .children = {
				Item{ .text = L"Show Grid", .checked = true, .command = 3001 },
				Item{ .text = L"Zoom In", .shortcut = L"Ctrl++", .command = 3002 },
				Item{ .text = L"Zoom Out", .shortcut = L"Ctrl+-", .command = 3003 } } },
		};
	}
	D2D1_COLOR_F Mix(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b, float t) {
		const float k = (std::clamp)(t, 0.0f, 1.0f);
		return D2D1::ColorF(a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k,
			a.b + (b.b - a.b) * k, a.a + (b.a - a.a) * k);
	}
	D2D1_COLOR_F WithAlpha(D2D1_COLOR_F color, float alpha) {
		color.a = (std::clamp)(alpha, 0.0f, 1.0f);
		return color;
	}
	void FillVerticalGradient(ui::CanvasRenderingContext2D& ctx, const D2D1_RECT_F& rect,
		const D2D1_COLOR_F& top, const D2D1_COLOR_F& bottom, int steps) {
		const float height = rect.bottom - rect.top;
		for (int i = 0; i < steps; ++i) {
			const float t0 = static_cast<float>(i) / steps, t1 = static_cast<float>(i + 1) / steps;
			ctx.fillStyle = Mix(top, bottom, (t0 + t1) * 0.5f);
			ctx.fillRect(rect.left, rect.top + height * t0, rect.right - rect.left,
				height * (t1 - t0) + 0.5f);
		}
	}
	void DrawCanvasScene(ui::Canvas& canvas, float width, float height, float caption,
		const ui::ThemeTokens& tokens, const std::wstring& captionFace) {
		ui::CanvasRenderingContext2D& ctx = canvas.ctx;
		ctx.reset();
		ctx.fillStyle = tokens.background; ctx.fillRect(0.0f, 0.0f, width, height);
		const float contentTop = caption;
		ctx.fillStyle = tokens.background; ctx.fillRect(0.0f, 0.0f, width, caption);
		ctx.fillStyle = tokens.border; ctx.fillRect(0.0f, caption - 1.0f, width, 1.0f);
		if (!captionFace.empty()) {
			ctx.textBaseline = std::wstring(L"middle");
			ctx.font = std::format(L"16px Segoe Fluent Icons");
			ctx.fillStyle = tokens.foreground;
			ctx.fillText(kIconGlyph, 2.0f, caption * 0.5f);
			ctx.font = std::format(L"11px {}", captionFace);
			ctx.fillText(kAppTitle, 26.0f, caption * 0.5f);
			ctx.textBaseline = std::wstring(L"alphabetic");
		}
		FillVerticalGradient(ctx, D2D1::RectF(0.0f, contentTop, width, height), tokens.muted,
			tokens.background, 64);
		auto grid = [&](float step, const D2D1_COLOR_F& color) {
			ctx.strokeStyle = color;
			ctx.beginPath();
			for (float x = 0.0f; x <= width; x += step) { ctx.moveTo(x, contentTop); ctx.lineTo(x, height); }
			for (float y = contentTop; y <= height; y += step) { ctx.moveTo(0.0f, y); ctx.lineTo(width, y); }
			ctx.stroke();
		};
		ctx.lineWidth = 1.0f;
		grid(32.0f, WithAlpha(tokens.border, 0.85f));
		grid(160.0f, WithAlpha(tokens.ring, 0.28f));
		const float contentHeight = (std::max)(1.0f, height - contentTop);
		const float cx = width * 0.34f, cy = contentTop + contentHeight * 0.46f;
		const float radius = (std::min)(width, contentHeight) * 0.20f;
		ctx.globalAlpha = 0.62f;
		ctx.fillStyle = tokens.primary;
		ctx.beginPath(); ctx.roundRect(cx - radius, cy - radius, radius * 2.0f, radius * 2.0f, radius); ctx.fill();
		const float cardWidth = (std::min)(360.0f, width * 0.34f);
		const float cardHeight = (std::min)(210.0f, contentHeight * 0.34f);
		const float cardLeft = width * 0.44f, cardTop = contentTop + contentHeight * 0.32f;
		ctx.fillStyle = tokens.ring;
		ctx.beginPath(); ctx.roundRect(cardLeft, cardTop, cardWidth, cardHeight, 18.0f); ctx.fill();
		ctx.globalAlpha = 1.0f;
		ctx.lineWidth = 2.0f;
		ctx.strokeStyle = WithAlpha(tokens.foreground, 0.55f);
		ctx.beginPath(); ctx.roundRect(cx - radius, cy - radius, radius * 2.0f, radius * 2.0f, radius); ctx.stroke();
		ctx.beginPath(); ctx.roundRect(cardLeft, cardTop, cardWidth, cardHeight, 18.0f); ctx.stroke();
		if (captionFace.empty() || contentHeight < 60.0f) { return; }
		ctx.textBaseline = std::wstring(L"bottom");
		ctx.font = std::format(L"13px {}", captionFace);
		ctx.fillStyle = WithAlpha(tokens.foreground, 0.72f);
		ctx.fillText(std::format(L"Canvas {:.0f}x{:.0f} · System frame · DWM caption buttons · static",
			width, contentHeight), 20.0f, height - 16.0f);
	}
	struct TemplateState {
		ui::App* app = nullptr;
		HWND hwnd = nullptr;
		ui::TextBlock* icon = nullptr;
		ui::TextBlock* title = nullptr;
		ui::MenuBar* menu = nullptr; ui::Canvas* canvas = nullptr;
		std::wstring captionFace;
		std::atomic<float> iconLeftPx{ 0.0f }, iconRightPx{ 0.0f }, iconBottomPx{ 0.0f };
		float drawnWidth = 0.0f, drawnHeight = 0.0f, drawnCaption = 0.0f;
		float appliedWidth = 0.0f, appliedHeight = 0.0f;
	};
	float ButtonsLeftDip(HWND hwnd, float widthDip) {
		const UINT dpi = GetDpiForWindow(hwnd);
		const float scale = dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
		const RECT buttons = fusion::platform::dwm::CaptionButtonBounds(hwnd);
		if (buttons.right > buttons.left && buttons.bottom > buttons.top) {
			RECT windowRect{}; POINT clientOrigin{ 0, 0 };
			GetWindowRect(hwnd, &windowRect); ClientToScreen(hwnd, &clientOrigin);
			const float leftPx = static_cast<float>(buttons.left - (clientOrigin.x - windowRect.left));
			return (std::clamp)(leftPx / scale, 0.0f, widthDip);
		}
		const float buttonWidth = static_cast<float>(GetSystemMetricsForDpi(SM_CXSIZE, dpi)) / scale;
		return (std::max)(0.0f, widthDip - buttonWidth * 3.0f);
	}
	bool PointInAppIcon(const TemplateState& state, HWND hwnd, POINT pt) {
		const float left = state.iconLeftPx.load(std::memory_order_acquire);
		const float right = state.iconRightPx.load(std::memory_order_acquire);
		const float bottom = state.iconBottomPx.load(std::memory_order_acquire);
		if (right <= left || bottom <= 0.0f || static_cast<float>(pt.x) < left
			|| static_cast<float>(pt.x) >= right || pt.y < 0 || static_cast<float>(pt.y) >= bottom) {
			return false;
		}
		RECT client{}; GetClientRect(hwnd, &client);
		const float scale = static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f;
		return static_cast<float>(pt.x)
			< ButtonsLeftDip(hwnd, static_cast<float>(client.right) / scale) * scale;
	}
	void SyncWindow(TemplateState& state) {
		if (!state.app || !state.hwnd || !state.menu || !state.canvas) { return; }
		RECT client{};
		GetClientRect(state.hwnd, &client);
		const UINT dpi = GetDpiForWindow(state.hwnd);
		const float scale = dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
		const float width = static_cast<float>((std::max)(client.right, 1L)) / scale;
		const float height = static_cast<float>((std::max)(client.bottom, 1L)) / scale;
		const float caption =
			static_cast<float>(fusion::platform::dwm::StandardCaptionHeight(state.hwnd)) / scale;
		const float buttonsLeft = ButtonsLeftDip(state.hwnd, width);
		if (width != state.appliedWidth || height != state.appliedHeight) {
			state.appliedWidth = width;
			state.appliedHeight = height;
			state.canvas->bounds = D2D1::RectF(0.0f, 0.0f, width, height);
		}
		ui::FrameStyle frame = state.app->frame;
		const D2D1_RECT_F menuHit(0.0f, 0.0f, (std::min)(kMenuHitRight, buttonsLeft), caption);
		const D2D1_RECT_F old = frame.captionContentRect;
		if (frame.window != ui::WindowFrame::System || !frame.extendIntoClientArea
			|| old.left != menuHit.left || old.right != menuHit.right || old.bottom != menuHit.bottom) {
			frame.window = ui::WindowFrame::System;
			frame.extendIntoClientArea = true;
			frame.customCaption = false;
			frame.captionContentRect = menuHit;
			state.app->frame = frame;
		}
		if (const auto* iconComponent = state.icon->Component()) {
			const D2D1_RECT_F iconBounds = iconComponent->Bounds();
			if (iconBounds.right > iconBounds.left) {
				state.iconLeftPx.store(iconBounds.left * scale, std::memory_order_release);
				state.iconRightPx.store(iconBounds.right * scale, std::memory_order_release);
				state.iconBottomPx.store(iconBounds.bottom * scale, std::memory_order_release);
			}
		}
		if (width != state.drawnWidth || height != state.drawnHeight || caption != state.drawnCaption) {
			state.drawnWidth = width;
			state.drawnHeight = height;
			state.drawnCaption = caption;
			const ui::Theme currentTheme = state.app->theme;
			DrawCanvasScene(*state.canvas, width, height, caption, currentTheme.tokens, state.captionFace);
		}
	}
} // namespace

int main() {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	const ui::Theme theme = ui::Theme::Light();
	fusion::platform::UiWindowConfig config{};
	config.title = kAppTitle;
	config.className = L"FusionCaptionCanvasTemplate";
	config.logicalWidth = static_cast<int>(kContentWidth);
	config.logicalHeight = static_cast<int>(kContentHeight);
	config.resizable = true;
	config.clearColor = theme.tokens.background;
	config.manageTextService = true;
	config.frame.frameless = false;              // System + 扩展帧：DWM 画三键（R7）
	config.frame.extendIntoClientArea = true; 	config.frame.customCaption = false;
	config.frame.captionHeightLogical =
		static_cast<float>(fusion::platform::dwm::StandardCaptionHeight(nullptr));
	config.captionHeight = config.frame.captionHeightLogical;   // 平台 NC 命中带兜底
	const UINT systemDpi = GetDpiForSystem();
	const float systemScale = systemDpi > 0 ? static_cast<float>(systemDpi) / 96.0f : 1.0f;
	config.captionButtonsWidth =
		3.0f * static_cast<float>(GetSystemMetricsForDpi(SM_CXSIZE, systemDpi)) / systemScale;
	config.noRedirectionBitmap = false;
	TemplateState state;
	fusion::platform::UiWindowHooks hooks{};
	hooks.onFrame = [&state](fusion::ui::UiHost&) { SyncWindow(state); };   // 无常驻帧（R48）
	hooks.windowProc = [&state](HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
		LRESULT& result) -> bool {
		(void)wParam;
		if (msg == WM_CREATE) {
			SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
				SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
			result = 0;
			return true;
		}
		if (msg != WM_NCHITTEST) { return false; }
		POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		ScreenToClient(hwnd, &pt);
		if (!PointInAppIcon(state, hwnd, pt)) { return false; }
		result = HTSYSMENU;
		return true;
	};
	ui::App app(config, hooks);   // App 拥有场景：Root()/Add<T>() 可用
	state.app = &app; state.hwnd = app.WindowHandle();
	aver::verify(state.hwnd != nullptr, "模板失败：窗口没有创建出来");
	const auto captionFont = fusion::platform::dwm::QueryCaptionFontMetrics(state.hwnd);
	state.captionFace = captionFont.face;
	const float captionDip =
		static_cast<float>(fusion::platform::dwm::StandardCaptionHeight(state.hwnd))
		/ (static_cast<float>(GetDpiForWindow(state.hwnd)) / 96.0f);
	const UINT windowDpi = GetDpiForWindow(state.hwnd); const float dpiScale = static_cast<float>(windowDpi) / 96.0f;
	const int frameX = GetSystemMetricsForDpi(SM_CXSIZEFRAME, windowDpi)
		+ GetSystemMetricsForDpi(SM_CXPADDEDBORDER, windowDpi);
	const int frameY = GetSystemMetricsForDpi(SM_CYSIZEFRAME, windowDpi)
		+ GetSystemMetricsForDpi(SM_CXPADDEDBORDER, windowDpi);
	RECT work{};
	aver::verify(SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0) != FALSE,
		"模板失败：取不到工作区，无法按 0.75 倍居中放置窗口");
	const int outerWidth = static_cast<int>(kContentWidth * dpiScale) + frameX * 2;
	const int outerHeight = static_cast<int>((kContentHeight + captionDip) * dpiScale) + frameY;
	SetWindowPos(state.hwnd, nullptr,
		work.left + ((work.right - work.left) - outerWidth) / 2,
		work.top + ((work.bottom - work.top) - outerHeight) / 2,
		outerWidth, outerHeight, SWP_NOZORDER | SWP_NOACTIVATE);
	SetWindowPos(state.hwnd, nullptr, 0, 0, 0, 0,
		SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
	auto& root = app.Root(ui::Column{ .gap = 0, .padding = 2 });
	auto& band = root.Add(ui::Row{ .gap = 4, .padding = 0 });
	band.preferredHeight = captionDip;
	auto& icon = band.Add<ui::TextBlock>({
		.text = kIconGlyph,
		.font = ui::FontSpec{ .families = { L"Segoe Fluent Icons", L"Segoe MDL2 Assets" }, .size = kIconSize },
		.verticalAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
		.wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
	icon.preferredWidth = kIconSize; icon.accentColor = theme.tokens.foreground;
	if (auto* iconComponent = icon.Component()) { iconComponent->enabled = false; }
	state.icon = &icon;
	auto& title = band.Add<ui::TextBlock>({
		.text = kAppTitle, .fontSize = captionFont.fontSize - 1.0f, .bold = captionFont.weight >= 600,
		.fontFamily = captionFont.face, .italic = captionFont.italic,
		.verticalAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
	title.accentColor = theme.tokens.foreground;
	if (auto* titleComponent = title.Component()) { titleComponent->enabled = false; }
	state.title = &title;
	auto& menu = band.Add<ui::MenuBar>({ .items = MenuItems() });
	menu.preferredWidth = 300.0f; menu.preferredHeight = captionDip;
	menu.floatingLane = true; menu.popupLane = true;
	menu.OnTriggered([&app](int command) { if (command == kMenuCommandExit) { app.Quit(); } });
	state.menu = &menu;
	auto& content = root.Add(ui::Overlay{});
	content.stretch = 1.0f; 	content.minHeight = 1.0f;
	auto& canvas = content.Add<ui::Canvas>({ .width = kContentWidth, .height = kContentHeight,
		.mode = ui::CanvasMode::Composited });
	canvas.bounds = D2D1::RectF(0.0f, 0.0f, kContentWidth, kContentHeight + captionDip);
	state.canvas = &canvas;
	SyncWindow(state);
	aver::verify(state.drawnWidth > 0.0f && state.drawnHeight > 0.0f,
		"模板失败：内容区尺寸是 0，Canvas 没有可画的空间");
	return app.Run();
}
