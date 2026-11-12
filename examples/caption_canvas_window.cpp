// ============================================================================
// examples/caption_canvas_window.cpp —— 标题+菜单 band + DWM 三键 + 一个 Canvas
// 复制本文件 → CMakeLists 加一行 target（照抄 ui_caption_canvas）→ 改两处常量：
// ① kAppTitle = band 标题；② MenuItems() = File/Edit/View 及其 flyout 子项。
//
// 形态（R7/R35/R46/R47/R52）：
//   · WindowFrame::System + extendIntoClientArea：客户区从窗口顶端 y=0 开始；
//   · 一条 band（高 = StandardCaptionHeight）同时承载两种外观：
//       标题态：真实 HICON 应用图标（SM_CXSMICON）+ 标题，位置由系统度量推导，
//               与同 DPI 的 System 原生 caption 一致（非字体 glyph、不写死 8/12）；
//       菜单态：File/Edit/View 从 band 左端 x=0 贴左，图标+标题整体淡出；
//   · 指针进入**菜单栏矩形**（y∈[0,captionH]，x∈[0,menuRight)）→ 交叉淡入淡出 150ms；
//     menuRight..三键之间的空白段不激活菜单，指针进空白段 = 离开 band → 回标题态；
//     关弹层但指针仍在菜单区 → 保持菜单态；
//     Esc 只关弹层（指针在带内仍菜单态）；窗口失焦才强制回标题态。
//   · 三键仍由 DWM 画、系统处理点击；band 视觉右端止于 CaptionButtonBounds().left；
//   · 内容区只有 y∈[captionH, clientH] 的 Canvas（默认静态，R48）。
//
// band 在 System 扩展帧下是**非客户区**：真实指针移动只来 WM_NCMOUSEMOVE /
// WM_NCMOUSELEAVE（客户区才是 WM_MOUSEMOVE）。hooks.windowProc 观察这三条消息，
// 用 GetCursorPos 读真实位置（平台会合成 NC move 去驱动 DWM，不能拿 lParam 判带内），
// 只写原子；帧首 onFrame 再落成 MenuBar.bandActive，并把图标/标题 opacity 设成
// 1 - menuAlpha（两者永远同一个 alpha）。NC 消息一律不吞（R51）。
// 坑位与逐条对应见 docs/TEMPLATE_CAPTION_CANVAS.md。
// ============================================================================
#include "ui/api/app.hpp"
#include "ui/gfx/canvas.hpp"
#include "ui/components/primitives/caption_button.hpp"
#include "ui/api/menu_bar.hpp"
#include "ui/api/widgets.hpp"
#include "utils/console.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <format>
#include <fstream>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

namespace {
	constexpr wchar_t kAppTitle[] = L"Caption Canvas";
	constexpr float kContentWidth = 960.0f;       // 内容区目标宽（DIP）= 1280 的 0.75
	constexpr float kContentHeight = 600.0f;      // 内容区目标高（DIP）= 800 的 0.75
	constexpr float kMenuHitRight = 240.0f;       // captionContentRect / MenuBar 命中带右端
	constexpr float kPopupZoneHeight = 360.0f;    // 指针进弹层后保持菜单态的最大纵向范围
	constexpr int kMenuCommandExit = 1003;

	// 应用图标：优先 exe 资源（RT_GROUP_ICON #1），没有就系统 IDI_APPLICATION。
	// 不画字体 glyph：系统原生 caption 用的是 HICON，模板也必须用 HICON（R13）。
	struct LoadedIcon {
		HICON handle = nullptr;
		bool owned = false;   // LoadImage 返回的是私有图标，需要 DestroyIcon；共享图标不能销毁。
		~LoadedIcon() {
			if (owned && handle != nullptr) {
				DestroyIcon(handle);
			}
		}
	};

	LoadedIcon LoadApplicationIcon(UINT dpi) {
		LoadedIcon loaded;
		HINSTANCE instance = GetModuleHandleW(nullptr);
		const int pixels = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
		// 1) 按目标 DPI 从 exe 的图标资源加载（有资源时得到清晰的小图标）。
		loaded.handle = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1),
			IMAGE_ICON, pixels, pixels, LR_DEFAULTCOLOR));
		if (loaded.handle != nullptr) {
			loaded.owned = true;
			return loaded;
		}
		// 2) 资源存在但不支持 LoadImage 的尺寸时，退回 LoadIcon。
		loaded.handle = LoadIconW(instance, MAKEINTRESOURCEW(1));
		if (loaded.handle != nullptr) {
			return loaded;
		}
		// 3) 本 exe 没有图标资源：用系统应用程序图标兜底（仍是真的 HICON）。
		loaded.handle = LoadIconW(nullptr, IDI_APPLICATION);
		return loaded;
	}

	// 原生 System caption 的图标/标题几何（全部由系统度量推导，不写死 8/12）。
	// 基准：同一 DPI 下 build\Release\ui_menu_test.exe（默认 ui::App，System 原生 caption）。
	// 192 DPI 实测（截取 DWMWA_EXTENDED_FRAME_BOUNDS 的屏幕像素）：
	//   · 客户端原点比窗口可见左边右 2px；原生图标内容左边 = 15px（可见左边），
	//     即客户端内 iconLeft = 13px = SM_CXSIZEFRAME(5) + SM_CXPADDEDBORDER(8)；
	//     （96 DPI 下同一公式 = 4 + 4 = 8px，正是经典 Win32 caption 的左边距。）
	//   · 标题首个墨迹 = 54px（可见左边），客户端内标题框 = 51px =
	//     iconLeft + SM_CXSMICON(32) + SM_CXSIZEFRAME(5) + SM_CXBORDER(1)，再由字体
	//     自身 1px 左 bearing 落到 54。
	// 注意：PrintWindow 在扩展帧窗口上会把位图原点放在 WindowRect（比可见左边多 11px），
	// 直接用它的 x 会得到 26/65 的假数字；验收必须用 EXTENDED_FRAME_BOUNDS 的屏幕像素。
	struct CaptionMetrics {
		UINT dpi = USER_DEFAULT_SCREEN_DPI;
		float scale = 1.0f;
		int iconPixels = 0;
		int iconLeftPixels = 0;
		int titleLeftPixels = 0;
		[[nodiscard]] float IconSizeDip() const { return static_cast<float>(iconPixels) / scale; }
		[[nodiscard]] float IconLeftDip() const { return static_cast<float>(iconLeftPixels) / scale; }
		[[nodiscard]] float TitleLeftDip() const { return static_cast<float>(titleLeftPixels) / scale; }
		[[nodiscard]] float TitleGapDip() const {
			return static_cast<float>(titleLeftPixels - iconLeftPixels - iconPixels) / scale;
		}
	};

	CaptionMetrics MeasureCaption(HWND hwnd) {
		CaptionMetrics metrics;
		metrics.dpi = GetDpiForWindow(hwnd);
		if (metrics.dpi == 0) {
			metrics.dpi = USER_DEFAULT_SCREEN_DPI;
		}
		metrics.scale = static_cast<float>(metrics.dpi) / 96.0f;
		const int padded = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, metrics.dpi);
		const int frame = GetSystemMetricsForDpi(SM_CXSIZEFRAME, metrics.dpi);
		const int border = (std::max)(1, GetSystemMetricsForDpi(SM_CXBORDER, metrics.dpi));
		metrics.iconPixels = (std::max)(1, GetSystemMetricsForDpi(SM_CXSMICON, metrics.dpi));
		// 经典 Win32 caption：图标左边距 = 尺寸边框 + 额外边框（Win11 192dpi = 13px）。
		metrics.iconLeftPixels = frame + padded;
		metrics.titleLeftPixels = metrics.iconLeftPixels + metrics.iconPixels + frame + border;
		return metrics;
	}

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
	// Canvas 的 bounds 从 captionH 开始；这里所有坐标都是**内容区本地坐标**
	// （0,0 = 客户区 (0, captionH)），band 不在这个 Canvas 上。
	void DrawCanvasScene(ui::Canvas& canvas, float width, float height,
		const ui::ThemeTokens& tokens, const std::wstring& captionFace) {
		ui::CanvasRenderingContext2D& ctx = canvas.ctx;
		ctx.reset();
		const float contentWidth = (std::max)(1.0f, width);
		const float contentHeight = (std::max)(1.0f, height);
		ctx.fillStyle = tokens.background;
		ctx.fillRect(0.0f, 0.0f, contentWidth, contentHeight);
		// band 与内容的 1px 分隔线：内容区第一行像素。
		ctx.fillStyle = tokens.border;
		ctx.fillRect(0.0f, 0.0f, contentWidth, 1.0f);
		FillVerticalGradient(ctx, D2D1::RectF(0.0f, 1.0f, contentWidth, contentHeight), tokens.muted,
			tokens.background, 64);
		auto grid = [&](float step, const D2D1_COLOR_F& color) {
			ctx.strokeStyle = color;
			ctx.beginPath();
			for (float x = 0.0f; x <= contentWidth; x += step) {
				ctx.moveTo(x, 1.0f); ctx.lineTo(x, contentHeight);
			}
			for (float y = 1.0f; y <= contentHeight; y += step) {
				ctx.moveTo(0.0f, y); ctx.lineTo(contentWidth, y);
			}
			ctx.stroke();
		};
		ctx.lineWidth = 1.0f;
		grid(32.0f, WithAlpha(tokens.border, 0.85f));
		grid(160.0f, WithAlpha(tokens.ring, 0.28f));
		const float cx = contentWidth * 0.34f, cy = contentHeight * 0.46f;
		const float radius = (std::min)(contentWidth, contentHeight) * 0.20f;
		ctx.globalAlpha = 0.62f;
		ctx.fillStyle = tokens.primary;
		ctx.beginPath(); ctx.roundRect(cx - radius, cy - radius, radius * 2.0f, radius * 2.0f, radius); ctx.fill();
		const float cardWidth = (std::min)(360.0f, contentWidth * 0.34f);
		const float cardHeight = (std::min)(210.0f, contentHeight * 0.34f);
		const float cardLeft = contentWidth * 0.44f, cardTop = contentHeight * 0.32f;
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
			contentWidth, contentHeight), 20.0f, contentHeight - 16.0f);
	}
	// 可选数值 trace（R45）：FUSION_TEMPLATE_BAND_TRACE=<path> 时逐帧记录
	// band 状态与交叉淡入淡出的 alpha，供 artifacts/selftest 的模板验收引用。
	std::ostream* BandTraceStream() {
		static std::ofstream stream = [] {
			std::ofstream file;
			if (const char* path = std::getenv("FUSION_TEMPLATE_BAND_TRACE")) {
				file.open(path, std::ios::binary | std::ios::trunc);
			}
			return file;
		}();
		return stream.is_open() ? &stream : nullptr;
	}
	struct TemplateState {
		ui::App* app = nullptr;
		HWND hwnd = nullptr;
		ui::detail::CaptionIconWidget* icon = nullptr;
		ui::TextBlock* title = nullptr;
		ui::Spacer* iconLead = nullptr;
		ui::Spacer* titleGap = nullptr;
		ui::MenuBar* menu = nullptr;
		ui::Canvas* canvas = nullptr;
		std::wstring captionFace;
		CaptionMetrics metrics{};
		// 图标命中区（物理像素，UI 线程读）。
		std::atomic<float> iconLeftPx{ 0.0f }, iconRightPx{ 0.0f };
		std::atomic<float> iconTopPx{ 0.0f }, iconBottomPx{ 0.0f };
		// windowProc 观察到的真实指针几何（UI 线程写、帧首读）。
		std::atomic<bool> pointerInBand{ false };
		std::atomic<bool> pointerInPopupZone{ false };
		std::atomic<bool> hintInBand{ false };
		std::atomic<bool> hintPopupZone{ false };
		// 失焦后的“强制标题态”闩锁：直到指针离开 band 才清除。
		std::atomic<bool> forceTitle{ false };
		// 弹层是否打开（MenuBar 的 OnMenuOpened/OnMenuClosed），Esc 走“点同一项关闭”
		// 而不是让 MenuBar 的键盘路径 DeactivateBand（那会把 band 也退回标题态）。
		std::atomic<bool> menuOpen{ false };
		// onFrame 用的只读镜像。
		std::atomic<float> lastMenuAlpha{ 0.0f };
		float lastAppliedAlpha = -1.0f;
		float drawnWidth = 0.0f, drawnHeight = 0.0f, drawnCaption = 0.0f;
		D2D1_RECT_F appliedMenu{};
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
	// 三键左边界（物理像素）。与 platform 的 overDwmButtons 同一条公式：
	// 三键区永远优先于 band（R14），band 的菜单命中/视觉右端都夹到这里。
	LONG CaptionButtonsLeftPx(HWND hwnd) {
		RECT client{}; GetClientRect(hwnd, &client);
		const UINT dpi = GetDpiForWindow(hwnd);
		const LONG buttonWidth = GetSystemMetricsForDpi(SM_CXSIZE, dpi);
		return client.right - buttonWidth * 3;
	}
	bool PointInAppIcon(const TemplateState& state, POINT pt) {
		// 只有标题态图标才可见/可点；菜单态同一位置是 File/Edit/View 的左侧内边距。
		if (state.lastMenuAlpha.load(std::memory_order_acquire) > 0.5f) { return false; }
		const float left = state.iconLeftPx.load(std::memory_order_acquire);
		const float right = state.iconRightPx.load(std::memory_order_acquire);
		const float top = state.iconTopPx.load(std::memory_order_acquire);
		const float bottom = state.iconBottomPx.load(std::memory_order_acquire);
		if (right <= left || bottom <= top) { return false; }
		return static_cast<float>(pt.x) >= left && static_cast<float>(pt.x) < right
			&& static_cast<float>(pt.y) >= top && static_cast<float>(pt.y) < bottom;
	}
	// windowProc：观察 NC/客户区鼠标消息，只把“真实指针在哪”写进原子。
	// 不能用 lParam 判带内：平台会用合成 NC move 去驱动 DWM 三键（R51），
	// 也不能吞 NC 消息（否则三键 hover 淡出停在中值，R51）。
	void ObservePointer(TemplateState& state, HWND hwnd) {
		POINT pt{};
		if (!GetCursorPos(&pt)) { return; }
		ScreenToClient(hwnd, &pt);
		const LONG captionPx = static_cast<LONG>(fusion::platform::dwm::StandardCaptionHeight(hwnd));
		const LONG buttonsLeft = CaptionButtonsLeftPx(hwnd);
		const UINT dpi = GetDpiForWindow(hwnd);
		const float scale = dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
		const LONG menuRightPx = static_cast<LONG>(
			(std::min)(kMenuHitRight, static_cast<float>(buttonsLeft) / scale) * scale);
		// 只有菜单栏矩形（= captionContentRect = menuRect）才激活菜单态；
		// [menuRight, buttonsLeft) 的空白段仍是 HTCAPTION（可拖），但不画菜单、
		// 不置 bandActive、不请求帧。指针从菜单区移到空白段按“离开 band”处理。
		const bool inBand = pt.y >= 0 && pt.y < captionPx && pt.x >= 0 && pt.x < menuRightPx;
		const bool inPopupZone = pt.y >= captionPx && pt.x >= 0 && pt.x < menuRightPx
			&& pt.y < captionPx + static_cast<LONG>(kPopupZoneHeight * scale);
		// 指针真的离开 band（也没进弹层区）才解除 Esc/失焦闩锁。
		if (!inBand && !inPopupZone) { state.forceTitle.store(false, std::memory_order_release); }
		state.pointerInBand.store(inBand, std::memory_order_release);
		state.pointerInPopupZone.store(inPopupZone, std::memory_order_release);
		const bool bandChanged = inBand != state.hintInBand.exchange(inBand, std::memory_order_acq_rel);
		const bool zoneChanged = inPopupZone
			!= state.hintPopupZone.exchange(inPopupZone, std::memory_order_acq_rel);
		if (bandChanged || zoneChanged) {
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		}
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
		const float menuRight = (std::min)(kMenuHitRight, buttonsLeft);
		const D2D1_RECT_F menuRect = D2D1::RectF(0.0f, 0.0f, menuRight, caption);
		// 图标/标题几何：与 System 原生 caption 同一套系统度量（见 MeasureCaption）。
		// 命中区直接用同一组物理像素，避免布局取整与像素测量对不上。
		const CaptionMetrics metrics = MeasureCaption(state.hwnd);
		if (metrics.iconLeftPixels != state.metrics.iconLeftPixels
			|| metrics.iconPixels != state.metrics.iconPixels
			|| metrics.titleLeftPixels != state.metrics.titleLeftPixels) {
			state.metrics = metrics;
			if (state.iconLead) { state.iconLead->preferredWidth = metrics.IconLeftDip(); }
			if (state.icon) { state.icon->preferredWidth = metrics.IconSizeDip(); }
			if (state.titleGap) { state.titleGap->preferredWidth = metrics.TitleGapDip(); }
		}
		if (std::ostream* stream = BandTraceStream()) {
			static D2D1_RECT_F tracedBounds = D2D1::RectF(-1.0f, -1.0f, -1.0f, -1.0f);
			const auto* raw = state.icon ? state.icon->Raw() : nullptr;
			const D2D1_RECT_F ib = raw ? raw->Bounds() : D2D1::RectF();
			if (raw != nullptr && (ib.left != tracedBounds.left || ib.top != tracedBounds.top
				|| ib.right != tracedBounds.right || ib.bottom != tracedBounds.bottom)) {
				tracedBounds = ib;
				const D2D1_RECT_F ir = raw->IconRect();
				utils::console(*stream,
					"icon_geom dpi={} iconPx={} iconLeftPx={} titleLeftPx={} bounds=({:.1f},{:.1f})-({:.1f},{:.1f}) iconRect=({:.1f},{:.1f})-({:.1f},{:.1f})\n",
					metrics.dpi, metrics.iconPixels, metrics.iconLeftPixels, metrics.titleLeftPixels,
					ib.left, ib.top, ib.right, ib.bottom, ir.left, ir.top, ir.right, ir.bottom);
			}
		}
		const float captionPx = caption * scale;
		const float iconTopPx = (captionPx - static_cast<float>(metrics.iconPixels)) * 0.5f;
		state.iconLeftPx.store(static_cast<float>(metrics.iconLeftPixels), std::memory_order_release);
		state.iconRightPx.store(static_cast<float>(metrics.iconLeftPixels + metrics.iconPixels),
			std::memory_order_release);
		state.iconTopPx.store(iconTopPx, std::memory_order_release);
		state.iconBottomPx.store(iconTopPx + static_cast<float>(metrics.iconPixels),
			std::memory_order_release);
		// MenuBar 显式 bounds：左上角贴 band 左端（菜单态 File/Edit/View 贴左），
		// 右端夹到三键左界。宽/DPI/带高变化时才写（bounds 会请求重排）。
		if (menuRect.left != state.appliedMenu.left || menuRect.right != state.appliedMenu.right
			|| menuRect.top != state.appliedMenu.top || menuRect.bottom != state.appliedMenu.bottom) {
			state.appliedMenu = menuRect;
			state.menu->bounds = menuRect;
		}
		ui::FrameStyle frame = state.app->frame;
		const D2D1_RECT_F old = frame.captionContentRect;
		if (frame.window != ui::WindowFrame::System || !frame.extendIntoClientArea
			|| old.left != menuRect.left || old.right != menuRect.right
			|| old.bottom != menuRect.bottom) {
			frame.window = ui::WindowFrame::System;
			frame.extendIntoClientArea = true;
			frame.customCaption = false;
			frame.captionContentRect = menuRect;
			state.app->frame = frame;
		}
		if (auto* canvasComponent = static_cast<fusion::ui::UIComponent*>(state.canvas->ctx.canvas)) {
			const D2D1_RECT_F wanted = D2D1::RectF(0.0f, caption, width, height);
			const D2D1_RECT_F now = canvasComponent->Bounds();
			if (now.left != wanted.left || now.top != wanted.top
				|| now.right != wanted.right || now.bottom != wanted.bottom) {
				canvasComponent->bounds = wanted;
			}
		}
		if (width != state.drawnWidth || height != state.drawnHeight || caption != state.drawnCaption) {
			state.drawnWidth = width;
			state.drawnHeight = height;
			state.drawnCaption = caption;
			// Canvas 由父 Overlay 布局拉伸到 caption 以下（overlay 自身就在 band 下面），
			// 不再手写 canvas.bounds：显式 bounds 在 Layer/Overlay 组合下会被布局忽略，
			// 结果是画布原点回到 (0,0) 把 band 盖住。上面已经直接写真正的组件 bounds，
			// 这里只负责重画内容。
			const ui::Theme currentTheme = state.app->theme;
			DrawCanvasScene(*state.canvas, width, (std::max)(1.0f, height - caption),
				currentTheme.tokens, state.captionFace);
		}
	}
	// 帧首：把指针几何 + MenuBar 当前 active 落成 bandActive，并用**同一个**
	// alpha 驱动图标与标题（R46 #4：二者是一个整体，绝不能脱节）。
	void UpdateBandState(TemplateState& state) {
		if (!state.menu) { return; }
		const bool inBand = state.pointerInBand.load(std::memory_order_acquire);
		const bool inPopupZone = state.pointerInPopupZone.load(std::memory_order_acquire);
		// 弹层打开时指针会在 band 下方操作菜单项：只要 MenuBar 仍 active（弹层没关、
		// 指针还在弹层上）就保持菜单态；R47 的“关弹层但指针在 band 内保持菜单态”
		// 由 inBand 分支覆盖。
		const bool popupHoldsBand = inPopupZone && static_cast<bool>(state.menu->active);
		bool wanted = inBand || popupHoldsBand;
		if (state.forceTitle.load(std::memory_order_acquire)) { wanted = false; }
		const bool current = static_cast<bool>(state.menu->bandActive);
		const float menuAlpha = (std::clamp)(static_cast<float>(state.menu->menuAlpha), 0.0f, 1.0f);
		if (wanted) {
			// 进场只由 app 开一次门：进场帧的指针输入先到、此时 bandActive 还是 false，
			// MenuBar 自己的 hover 不会同时再开一条 menuAlpha 动画。
			if (!current) { state.menu->bandActive = true; }
		}
		else if (current) {
			// 离场由 app 直接关门：不依赖宿主一定补上 OnHover(false)（指针从 band
			// 直接进三键时平台走的是 NC 三键分支，宿主可能收不到 hover 离开）。
			state.menu->bandActive = false;
		}
		if (menuAlpha != state.lastAppliedAlpha) {
			state.lastAppliedAlpha = menuAlpha;
			const float titleAlpha = 1.0f - menuAlpha;
			if (state.icon) { state.icon->opacity = titleAlpha; }
			if (state.title) { state.title->opacity = titleAlpha; }
			state.lastMenuAlpha.store(menuAlpha, std::memory_order_release);
			// 动画最后一帧的 alpha 可能刚由 CommitFrame 泵到终值：这里再要一帧，
			// 保证终值精确落到 1/0（否则会停在上一帧的 0.97 / 0.03）。
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		}
		if (std::ostream* stream = BandTraceStream()) {
			static float tracedAlpha = -1.0f;
			static bool tracedBand = false;
			const bool bandActive = static_cast<bool>(state.menu->bandActive);
			if (menuAlpha != tracedAlpha || bandActive != tracedBand) {
				tracedAlpha = menuAlpha;
				tracedBand = bandActive;
				utils::console(*stream,
					"band_state t={} inBand={} bandActive={} menuAlpha={:.4f} titleAlpha={:.4f}\n",
					GetTickCount64(), inBand ? 1 : 0, bandActive ? 1 : 0, menuAlpha, 1.0f - menuAlpha);
			}
		}
	}
} // namespace

int main() {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	const ui::Theme theme = ui::Theme::Light();
	fusion::platform::UiWindowConfig config{};
	config.title = kAppTitle;
	config.className = L"FusionCaptionCanvasTemplate";
	// 默认窗口 = 1280×800 的 0.75 倍：内容 960×600，建窗后居中（不最大化）。
	config.logicalWidth = static_cast<int>(kContentWidth);
	config.logicalHeight = static_cast<int>(kContentHeight);
	config.resizable = true;
	// 取证钩子（R6：测试脚本不许自己最大化，只能由应用侧启动参数决定）：
	// FUSION_TEMPLATE_MAXIMIZED=1 时以最大化状态启动，用于验证标题左边界不随窗口状态变化。
	const bool startMaximized = [] {
		const char* value = std::getenv("FUSION_TEMPLATE_MAXIMIZED");
		return value != nullptr && value[0] == '1';
	}();
	config.startMaximized = startMaximized;
	config.clearColor = theme.tokens.background;
	config.manageTextService = true;
	config.frame.frameless = false;              // System + 扩展帧：DWM 画三键（R7）
	config.frame.extendIntoClientArea = true;
	config.frame.customCaption = false;
	config.frame.captionHeightLogical =
		static_cast<float>(fusion::platform::dwm::StandardCaptionHeight(nullptr));
	config.captionHeight = config.frame.captionHeightLogical;   // 平台 NC 命中带兜底
	const UINT systemDpi = GetDpiForSystem();
	const float systemScale = systemDpi > 0 ? static_cast<float>(systemDpi) / 96.0f : 1.0f;
	config.captionButtonsWidth =
		3.0f * static_cast<float>(GetSystemMetricsForDpi(SM_CXSIZE, systemDpi)) / systemScale;
	// 真实应用图标：从 exe 图标资源加载（没有资源就 IDI_APPLICATION），
	// 交给 App 写进 WM_SETICON；band 里用 HICON→D2D 位图绘制（不是字体 glyph）。
	LoadedIcon appIcon = LoadApplicationIcon(systemDpi);
	aver::verify(appIcon.handle != nullptr, "模板失败：既没有 exe 图标资源，也取不到 IDI_APPLICATION");
	config.iconSmall = appIcon.handle;
	config.iconBig = appIcon.handle;
	// 正式路径不需要重定向位图：DWM 直接合成，三键由 protectDwmCaptionButtons 擦透明保住。
	config.noRedirectionBitmap = true;
	TemplateState state;
	fusion::platform::UiWindowHooks hooks{};
	hooks.onFrame = [&state](fusion::ui::UiHost&) { SyncWindow(state); UpdateBandState(state); };
	hooks.windowProc = [&state](HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
		LRESULT& result) -> bool {
		if (msg == WM_CREATE) {
			SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
				SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
			result = 0;
			return true;
		}
		if (msg == WM_NCHITTEST) {
			POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
			ScreenToClient(hwnd, &pt);
			if (!PointInAppIcon(state, pt)) { return false; }
			result = HTSYSMENU;
			return true;
		}
		// band 在 System 扩展帧下是 NC：观察 NC move/leave + 客户区 move，绝不吞消息（R51）。
		if (msg == WM_NCMOUSEMOVE || msg == WM_NCMOUSELEAVE || msg == WM_MOUSEMOVE) {
			ObservePointer(state, hwnd);
			return false;
		}
		// R47：Esc 只关弹层。指针仍在 band 内时**不能**让 MenuBar 的键盘 Esc 路径走
		// DeactivateBand（它会把 band 一并退回标题态）。这里消费 Esc，改成“点一下
		// 当前指针下的顶层菜单项”——MenuBar 对已展开项是 Close()（保持菜单态）。
		// 指针不在 band 内时交回宿主：Esc 关弹层并回标题态（R47 的离开带语义）。
		if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && wParam == VK_ESCAPE
			&& state.menuOpen.load(std::memory_order_acquire)
			&& state.pointerInBand.load(std::memory_order_acquire)) {
			POINT pt{};
			if (GetCursorPos(&pt) && ScreenToClient(hwnd, &pt)) {
				const LPARAM xy = MAKELPARAM(pt.x, pt.y);
				PostMessageW(hwnd, WM_MOUSEMOVE, 0, xy);
				PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, xy);
				PostMessageW(hwnd, WM_LBUTTONUP, 0, xy);
			}
			result = 0;
			return true;
		}
		// R47：只有窗口失焦才强制回标题态；重新激活后由指针位置重新判定。
		if (msg == WM_ACTIVATE) {
			if (LOWORD(wParam) == WA_INACTIVE) {
				state.forceTitle.store(true, std::memory_order_release);
				fusion::platform::UiWindowLoop::Instance().RequestRedraw();
			}
			else if (LOWORD(wParam) != WA_INACTIVE) {
				state.forceTitle.store(false, std::memory_order_release);
			}
		}
		return false;
	};
	ui::App app(config, hooks);   // App 拥有场景：Root()/Add<T>() 可用
	state.app = &app; state.hwnd = app.WindowHandle();
	aver::verify(state.hwnd != nullptr, "模板失败：窗口没有创建出来");
	const auto captionFont = fusion::platform::dwm::QueryCaptionFontMetrics(state.hwnd);
	state.captionFace = captionFont.face;
	const float captionDip =
		static_cast<float>(fusion::platform::dwm::StandardCaptionHeight(state.hwnd))
		/ (static_cast<float>(GetDpiForWindow(state.hwnd)) / 96.0f);
	const UINT windowDpi = GetDpiForWindow(state.hwnd);
	const float dpiScale = static_cast<float>(windowDpi) / 96.0f;
	const int frameX = GetSystemMetricsForDpi(SM_CXSIZEFRAME, windowDpi)
		+ GetSystemMetricsForDpi(SM_CXPADDEDBORDER, windowDpi);
	const int frameY = GetSystemMetricsForDpi(SM_CYSIZEFRAME, windowDpi)
		+ GetSystemMetricsForDpi(SM_CXPADDEDBORDER, windowDpi);
	RECT work{};
	aver::verify(SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0) != FALSE,
		"模板失败：取不到工作区，无法按 0.75 倍居中放置窗口");
	const int outerWidth = static_cast<int>(kContentWidth * dpiScale) + frameX * 2;
	const int outerHeight = static_cast<int>((kContentHeight + captionDip) * dpiScale) + frameY;
	if (!startMaximized) {
		SetWindowPos(state.hwnd, nullptr,
			work.left + ((work.right - work.left) - outerWidth) / 2,
			work.top + ((work.bottom - work.top) - outerHeight) / 2,
			outerWidth, outerHeight, SWP_NOZORDER | SWP_NOACTIVATE);
	}
	SetWindowPos(state.hwnd, nullptr, 0, 0, 0, 0,
		SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
	// band = Overlay：标题行（图标+标题）与 MenuBar 共用同一行、同一基线；
	// MenuBar 用显式 bounds 从 x=0 贴左（菜单态），标题行只负责标题态的图标/标题。
	auto& root = app.Root(ui::Column{ .gap = 0, .padding = 2 });
	auto& band = root.Add(ui::Overlay{});
	band.preferredHeight = captionDip;
	// 标题态： [图标左空] [HICON 图标 16DIP] [图标→文字空] [标题]
	// 三段宽度全部由 MeasureCaption 按系统度量算（与 System 原生 caption 同位置），
	// 不使用 Row.padding：padding 会同时缩上下，导致 16DIP 图标在 28DIP band 里被挤歪。
	const CaptionMetrics captionMetrics = MeasureCaption(state.hwnd);
	state.metrics = captionMetrics;
	auto& titleRow = band.Add(ui::Row{ .gap = 0.0f, .padding = 0.0f });
	auto& iconLead = titleRow.Add<ui::Spacer>({ .width = captionMetrics.IconLeftDip() });
	auto& icon = titleRow.Add<ui::detail::CaptionIconWidget>(ui::detail::CaptionIconWidget::Options{
		.hwnd = state.hwnd, .iconPixels = captionMetrics.iconPixels, .leftMarginPixels = 0,
		.dpiScale = captionMetrics.scale, .width = captionMetrics.IconSizeDip(),
		.height = captionDip });
	icon.preferredWidth = captionMetrics.IconSizeDip();
	icon.preferredHeight = captionDip;
	if (auto* iconComponent = icon.Component()) { iconComponent->enabled = false; }
	state.icon = &icon;
	state.iconLead = &iconLead;
	auto& titleGap = titleRow.Add<ui::Spacer>({ .width = captionMetrics.TitleGapDip() });
	state.titleGap = &titleGap;
	auto& title = titleRow.Add<ui::TextBlock>({
		.text = kAppTitle, .fontSize = captionFont.fontSize - 1.0f, .bold = captionFont.weight >= 600,
		.fontFamily = captionFont.face, .italic = captionFont.italic,
		.verticalAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
	title.accentColor = theme.tokens.foreground;
	if (auto* titleComponent = title.Component()) { titleComponent->enabled = false; }
	state.title = &title;
	auto& menu = band.Add<ui::MenuBar>({ .items = MenuItems() });
	// MenuBar 放 Floating lane：不参与卡片裁剪（band 在客户区顶端，弹层也能越出卡片）；
	// **不设 popupLane**：Popup lane 的控件在弹层关闭时不会被 AcknowledgeDraw 清
	// dirty，宿主每帧都判定"有脏控件"→ 60fps 空转（R48 红线，实测 3s CPU 172–344ms）。
	// 本模板没有诊断浮层，Floating lane 已经压在正文之上；弹层由 MenuBar 自己画。
	menu.floatingLane = true; menu.popupLane = false;
	menu.OnTriggered([&app](int command) { if (command == kMenuCommandExit) { app.Quit(); } });
	menu.OnMenuOpened([&state](int) { state.menuOpen.store(true, std::memory_order_release); });
	menu.OnMenuClosed([&state](int) { state.menuOpen.store(false, std::memory_order_release); });
	state.menu = &menu;
	// 起始必须是标题态：MenuBar.bandActive=false（不画菜单、不命中、不要帧）。
	state.appliedMenu = D2D1::RectF(0.0f, 0.0f, (std::min)(kMenuHitRight,
		ButtonsLeftDip(state.hwnd, kContentWidth)), captionDip);
	menu.bounds = state.appliedMenu;
	menu.bandActive = false;
	auto& content = root.Add(ui::Overlay{});
	content.stretch = 1.0f; content.minHeight = 1.0f;
	auto& canvas = content.Add<ui::Canvas>({ .width = kContentWidth, .height = kContentHeight,
		.mode = ui::CanvasMode::Composited });
	state.canvas = &canvas;
	SyncWindow(state);
	aver::verify(state.drawnWidth > 0.0f && state.drawnHeight > 0.0f,
		"模板失败：内容区尺寸是 0，Canvas 没有可画的空间");
	return app.Run();
}