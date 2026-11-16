#ifndef FUSION_UI_API_CHROME_WINDOW_HPP
#define FUSION_UI_API_CHROME_WINDOW_HPP

// R53：`App` 上的可选窗口 chrome 装饰器（pipe）。
//
//   ui::App app(config, hooks);                 // config/hooks 完全自由
//   app.menus = { ... };                        // 菜单唯一来源（Property）
//   auto& form = app.Root(ui::Column{...})
//              | ui::ChromeWindow;              // 空 tag，band 自动在 content 上方
//   form.Add<ui::TextBlock>(...);
//   return app.Run();
//
// ChromeWindow = System + extendIntoClientArea + DWM 三键 + 真实 HICON +
//                标题/菜单二合一 band + 双态（仅菜单区激活）。
//
// 依赖 core 的最小支撑（同 R53）：
//   · Container::WrapWith(bandSpec)：把刚由 App::Root(spec) 返回、children 为空的
//     root 重挂成 Column{ band, content(原 spec) }；
//   · App::AddWindowProcHook/AddFrameCallback：attach-before-Run。
//
// 要求的 config（用户 config 仍可自由加其它字段）：
//   config.frame.frameless = false;
//   config.frame.extendIntoClientArea = true;
//   config.noRedirectionBitmap = true;          // App 的 systemCaptionLayers 正式路径
// 要求的 hooks：无；windowProc/onFrame 仍可自由使用（用户 hook 先执行）。

#include "platform/dwm.hpp"
#include "platform/icon.hpp"
#include "fusion/ui/api/app.hpp"
#include "fusion/ui/components/primitives/caption_button.hpp"
#include "fusion/ui/api/menu_bar.hpp"
#include "fusion/ui/api/widgets.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ui {

	namespace detail {
		constexpr float kBandMenuHitRightDip = 240.0f;
		constexpr float kBandPopupZoneHeightDip = 360.0f;

		// 原生 System caption 的图标/标题几何（同 examples/caption_canvas_window.cpp）。
		struct BandCaptionMetrics {
			UINT dpi = USER_DEFAULT_SCREEN_DPI;
			float scale = 1.0f;
			int iconPixels = 0;
			int iconLeftPixels = 0;
			int titleLeftPixels = 0;
			[[nodiscard]] float IconSizeDip() const { return static_cast<float>(iconPixels) / scale; }
			[[nodiscard]] float IconLeftDip() const { return static_cast<float>(iconLeftPixels) / scale; }
			[[nodiscard]] float TitleGapDip() const {
				return static_cast<float>(titleLeftPixels - iconLeftPixels - iconPixels) / scale;
			}
		};

		inline float BandDpiScale(HWND hwnd) {
			const UINT dpi = hwnd != nullptr ? GetDpiForWindow(hwnd) : USER_DEFAULT_SCREEN_DPI;
			return static_cast<float>(dpi != 0 ? dpi : USER_DEFAULT_SCREEN_DPI) / 96.0f;
		}

		inline BandCaptionMetrics MeasureBandCaption(HWND hwnd) {
			BandCaptionMetrics metrics;
			metrics.dpi = hwnd != nullptr ? GetDpiForWindow(hwnd) : USER_DEFAULT_SCREEN_DPI;
			if (metrics.dpi == 0) {
				metrics.dpi = USER_DEFAULT_SCREEN_DPI;
			}
			metrics.scale = static_cast<float>(metrics.dpi) / 96.0f;
			const int padded = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, metrics.dpi);
			const int frame = GetSystemMetricsForDpi(SM_CXSIZEFRAME, metrics.dpi);
			const int border = (std::max)(1, GetSystemMetricsForDpi(SM_CXBORDER, metrics.dpi));
			metrics.iconPixels = (std::max)(1, GetSystemMetricsForDpi(SM_CXSMICON, metrics.dpi));
			metrics.iconLeftPixels = frame + padded;
			metrics.titleLeftPixels = metrics.iconLeftPixels + metrics.iconPixels + frame + border;
			return metrics;
		}

		// 三键左边界（DIP）。System 用 DWM 实际矩形；Frameless 没有 DWM 三键，用
		// TitleBar 的 SM_CXSIZE 兜底。菜单右端永远夹到这里。
		inline float BandButtonsLeftDip(HWND hwnd, float widthDip) {
			if (hwnd == nullptr) {
				return (std::max)(0.0f, widthDip);
			}
			const float scale = BandDpiScale(hwnd);
			const RECT buttons = fusion::platform::dwm::CaptionButtonBounds(hwnd);
			if (buttons.right > buttons.left && buttons.bottom > buttons.top) {
				RECT windowRect{};
				POINT clientOrigin{ 0, 0 };
				GetWindowRect(hwnd, &windowRect);
				ClientToScreen(hwnd, &clientOrigin);
				const float leftPx = static_cast<float>(buttons.left - (clientOrigin.x - windowRect.left));
				return (std::clamp)(leftPx / scale, 0.0f, widthDip);
			}
			const UINT dpi = GetDpiForWindow(hwnd);
			const float buttonWidth = static_cast<float>(GetSystemMetricsForDpi(SM_CXSIZE, dpi)) / scale;
			return (std::max)(0.0f, widthDip - buttonWidth * 3.0f);
		}

		inline float BandMenuRightDip(HWND hwnd, float widthDip) {
			return (std::min)(kBandMenuHitRightDip, BandButtonsLeftDip(hwnd, widthDip));
		}

		inline LONG BandMenuRightPx(HWND hwnd) {
			RECT client{};
			GetClientRect(hwnd, &client);
			const float scale = BandDpiScale(hwnd);
			const float widthDip = static_cast<float>(client.right) / scale;
			return static_cast<LONG>(BandMenuRightDip(hwnd, widthDip) * scale);
		}

		// 指针观察：只有菜单栏矩形 [0,menuRight) × [0,captionH) 激活 band；
		// [menuRight, buttonsLeft) 空白段仍是 HTCAPTION（可拖），但不激活菜单。
		struct BandPointerState {
			std::atomic<bool> pointerInBand{ false };
			std::atomic<bool> pointerInPopupZone{ false };
			std::atomic<bool> hintInBand{ false };
			std::atomic<bool> hintPopupZone{ false };
			std::atomic<bool> forceTitle{ false };

			void Observe(HWND hwnd, float menuRightDip) {
				POINT pt{};
				if (!GetCursorPos(&pt)) {
					return;
				}
				ScreenToClient(hwnd, &pt);
				const LONG captionPx = static_cast<LONG>(fusion::platform::dwm::StandardCaptionHeight(hwnd));
				const float scale = BandDpiScale(hwnd);
				const LONG menuRightPx = static_cast<LONG>((std::max)(0.0f, menuRightDip) * scale);
				const bool inBand = pt.y >= 0 && pt.y < captionPx && pt.x >= 0 && pt.x < menuRightPx;
				const bool inPopupZone = pt.y >= captionPx && pt.x >= 0 && pt.x < menuRightPx
					&& pt.y < captionPx + static_cast<LONG>(kBandPopupZoneHeightDip * scale);
				if (!inBand && !inPopupZone) {
					forceTitle.store(false, std::memory_order_release);
				}
				pointerInBand.store(inBand, std::memory_order_release);
				pointerInPopupZone.store(inPopupZone, std::memory_order_release);
				const bool bandChanged = inBand != hintInBand.exchange(inBand, std::memory_order_acq_rel);
				const bool zoneChanged = inPopupZone
					!= hintPopupZone.exchange(inPopupZone, std::memory_order_acq_rel);
				if (bandChanged || zoneChanged) {
					fusion::platform::UiWindowLoop::Instance().RequestRedraw();
				}
			}
		};

		// 一个装饰器的共享状态：持有 band/content 指针与窗口状态；由 pipe 创建的
		// shared_ptr 被 App 的 hook 捕获，生命周期 = App 生命周期（attach-before-Run）。
		class ChromeAttachment {
		public:
			ChromeAttachment(App& app, Container& band, Container& content)
				: app_(app), hwnd_(app.WindowHandle()), band_(&band), content_(&content) {
				aver::verify(hwnd_ != nullptr, "ChromeWindow 失败：App 窗口尚未创建");
				Build();
			}

			ChromeAttachment(const ChromeAttachment&) = delete;
			ChromeAttachment& operator=(const ChromeAttachment&) = delete;

			bool OnWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& result) {
				if (hwnd != hwnd_) {
					return false;
				}
				if (msg == WM_NCHITTEST) {
					POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
					ScreenToClient(hwnd, &pt);
					if (!PointInAppIcon(pt)) {
						return false;
					}
					result = HTSYSMENU;
					return true;
				}
				if (msg == WM_NCMOUSEMOVE || msg == WM_NCMOUSELEAVE || msg == WM_MOUSEMOVE) {
					RECT client{};
					GetClientRect(hwnd, &client);
					const float width = static_cast<float>((std::max)(client.right, 1L)) / BandDpiScale(hwnd);
					pointer_.Observe(hwnd, BandMenuRightDip(hwnd, width));
					return false;
				}
				if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && wParam == VK_ESCAPE
					&& menuOpen_.load(std::memory_order_acquire)
					&& pointer_.pointerInBand.load(std::memory_order_acquire)) {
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
				if (msg == WM_ACTIVATE) {
					if (LOWORD(wParam) == WA_INACTIVE) {
						pointer_.forceTitle.store(true, std::memory_order_release);
						fusion::platform::UiWindowLoop::Instance().RequestRedraw();
					}
					else {
						pointer_.forceTitle.store(false, std::memory_order_release);
					}
				}
				return false;
			}

			void OnFrame() {
				if (!menu_ || !title_) {
					return;
				}
				const std::uint64_t menusRevision = app_.MenusRevision();
				if (menusRevision != appliedMenusRevision_) {
					appliedMenusRevision_ = menusRevision;
					menu_->items = std::vector<MenuBar::Item>(app_.menus);
				}
				const std::wstring title = app_.title;
				if (title != appliedTitle_) {
					appliedTitle_ = title;
					title_->text = title;
				}
				SyncWindow();
				UpdateBandState();
			}

		private:
			void Build() {
				// band 是 WrapWith 新建的 Column；内部放一个 stretch=1 的 Overlay，
				// 让标题行与 MenuBar 叠在同一行。
				band_->preferredHeight = static_cast<float>(
					fusion::platform::dwm::StandardCaptionHeight(hwnd_)) / BandDpiScale(hwnd_);
				content_->stretch = 1.0f;
				content_->minHeight = 1.0f;
				auto& overlay = band_->Add<Overlay>({});
				overlay.stretch = 1.0f;

				const float captionDip = band_->PreferredHeight();
				const BandCaptionMetrics metrics = MeasureBandCaption(hwnd_);
				metrics_ = metrics;
				auto& titleRow = overlay.Add<Row>({ .gap = 0.0f, .padding = 0.0f });
				auto& iconLead = titleRow.Add<Spacer>(Spacer::Options{ .width = metrics.IconLeftDip() });
				iconLead_ = &iconLead;
				auto& icon = titleRow.Add<CaptionIconWidget>(CaptionIconWidget::Options{
					.hwnd = hwnd_, .iconPixels = metrics.iconPixels, .leftMarginPixels = 0,
					.dpiScale = metrics.scale, .width = metrics.IconSizeDip(), .height = captionDip });
				icon.preferredWidth = metrics.IconSizeDip();
				icon.preferredHeight = captionDip;
				if (auto* component = icon.Component()) {
					component->enabled = false;
				}
				icon_ = &icon;
				auto& titleGap = titleRow.Add<Spacer>(Spacer::Options{ .width = metrics.TitleGapDip() });
				titleGap_ = &titleGap;
				const auto captionFont = fusion::platform::dwm::QueryCaptionFontMetrics(hwnd_);
				const Theme theme = app_.theme;
				auto& title = titleRow.Add<TextBlock>(TextBlock::Options{
					.text = std::wstring(app_.title),
					.fontSize = captionFont.fontSize - 1.0f,
					.bold = captionFont.weight >= 600,
					.fontFamily = captionFont.face,
					.italic = captionFont.italic,
					.verticalAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					.wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
				title.accentColor = theme.tokens.foreground;
				if (auto* component = title.Component()) {
					component->enabled = false;
				}
				title_ = &title;
				appliedTitle_ = std::wstring(app_.title);

				auto& menu = overlay.Add<MenuBar>(MenuBar::Options{ .items = std::vector<MenuBar::Item>(app_.menus) });
				menu.floatingLane = true;
				menu.popupLane = false;
				menu.OnMenuOpened([this](int) { menuOpen_.store(true, std::memory_order_release); });
				menu.OnMenuClosed([this](int) { menuOpen_.store(false, std::memory_order_release); });
				menu_ = &menu;
				appliedMenusRevision_ = app_.MenusRevision();
				SyncWindow();
			}

			void SyncWindow() {
				if (!menu_) {
					return;
				}
				RECT client{};
				GetClientRect(hwnd_, &client);
				const float scale = BandDpiScale(hwnd_);
				const float width = static_cast<float>((std::max)(client.right, 1L)) / scale;
				const float caption = static_cast<float>(
					fusion::platform::dwm::StandardCaptionHeight(hwnd_)) / scale;
				const float menuRight = BandMenuRightDip(hwnd_, width);
				const D2D1_RECT_F menuRect = D2D1::RectF(0.0f, 0.0f, menuRight, caption);
				if (menuRect.left != appliedMenu_.left || menuRect.right != appliedMenu_.right
					|| menuRect.top != appliedMenu_.top || menuRect.bottom != appliedMenu_.bottom) {
					appliedMenu_ = menuRect;
					menu_->bounds = menuRect;
				}
				FrameStyle frame = app_.frame;
				if (frame.window != WindowFrame::System || !frame.extendIntoClientArea
					|| frame.customCaption || frame.captionContentRect.left != menuRect.left
					|| frame.captionContentRect.right != menuRect.right
					|| frame.captionContentRect.bottom != menuRect.bottom) {
					frame.window = WindowFrame::System;
					frame.extendIntoClientArea = true;
					frame.customCaption = false;
					frame.captionContentRect = menuRect;
					app_.frame = frame;
				}
				const BandCaptionMetrics metrics = MeasureBandCaption(hwnd_);
				if (metrics.iconLeftPixels != metrics_.iconLeftPixels
					|| metrics.iconPixels != metrics_.iconPixels
					|| metrics.titleLeftPixels != metrics_.titleLeftPixels) {
					metrics_ = metrics;
					if (iconLead_) {
						iconLead_->preferredWidth = metrics.IconLeftDip();
					}
					if (icon_) {
						icon_->preferredWidth = metrics.IconSizeDip();
					}
					if (titleGap_) {
						titleGap_->preferredWidth = metrics.TitleGapDip();
					}
				}
				const float captionPx = caption * scale;
				const float iconTopPx = (captionPx - static_cast<float>(metrics.iconPixels)) * 0.5f;
				iconLeftPx_.store(static_cast<float>(metrics.iconLeftPixels), std::memory_order_release);
				iconRightPx_.store(static_cast<float>(metrics.iconLeftPixels + metrics.iconPixels),
					std::memory_order_release);
				iconTopPx_.store(iconTopPx, std::memory_order_release);
				iconBottomPx_.store(iconTopPx + static_cast<float>(metrics.iconPixels),
					std::memory_order_release);
			}

			void UpdateBandState() {
				if (!menu_) {
					return;
				}
				const bool inBand = pointer_.pointerInBand.load(std::memory_order_acquire);
				const bool inPopupZone = pointer_.pointerInPopupZone.load(std::memory_order_acquire);
				const bool popupHoldsBand = inPopupZone && static_cast<bool>(menu_->active);
				bool wanted = inBand || popupHoldsBand;
				if (pointer_.forceTitle.load(std::memory_order_acquire)) {
					wanted = false;
				}
				const bool current = static_cast<bool>(menu_->bandActive);
				const float menuAlpha = (std::clamp)(static_cast<float>(menu_->menuAlpha), 0.0f, 1.0f);
				if (wanted) {
					if (!current) {
						menu_->bandActive = true;
					}
				}
				else if (current) {
					menu_->bandActive = false;
				}
				if (menuAlpha != lastAppliedAlpha_) {
					lastAppliedAlpha_ = menuAlpha;
					const float titleAlpha = 1.0f - menuAlpha;
					if (icon_) {
						icon_->opacity = titleAlpha;
					}
					if (title_) {
						title_->opacity = titleAlpha;
					}
					lastMenuAlpha_.store(menuAlpha, std::memory_order_release);
					fusion::platform::UiWindowLoop::Instance().RequestRedraw();
				}
			}

			[[nodiscard]] bool PointInAppIcon(POINT pt) const {
				if (lastMenuAlpha_.load(std::memory_order_acquire) > 0.5f) {
					return false;
				}
				const float left = iconLeftPx_.load(std::memory_order_acquire);
				const float right = iconRightPx_.load(std::memory_order_acquire);
				const float top = iconTopPx_.load(std::memory_order_acquire);
				const float bottom = iconBottomPx_.load(std::memory_order_acquire);
				if (right <= left || bottom <= top) {
					return false;
				}
				return static_cast<float>(pt.x) >= left && static_cast<float>(pt.x) < right
					&& static_cast<float>(pt.y) >= top && static_cast<float>(pt.y) < bottom;
			}

			App& app_;
			HWND hwnd_ = nullptr;
			Container* band_ = nullptr;
			Container* content_ = nullptr;
			MenuBar* menu_ = nullptr;
			CaptionIconWidget* icon_ = nullptr;
			TextBlock* title_ = nullptr;
			Spacer* iconLead_ = nullptr;
			Spacer* titleGap_ = nullptr;
			BandCaptionMetrics metrics_{};
			BandPointerState pointer_;
			std::atomic<bool> menuOpen_{ false };
			std::atomic<float> lastMenuAlpha_{ 0.0f };
			float lastAppliedAlpha_ = -1.0f;
			D2D1_RECT_F appliedMenu_{};
			std::uint64_t appliedMenusRevision_ = 0;
			std::wstring appliedTitle_;
			std::atomic<float> iconLeftPx_{ 0.0f };
			std::atomic<float> iconRightPx_{ 0.0f };
			std::atomic<float> iconTopPx_{ 0.0f };
			std::atomic<float> iconBottomPx_{ 0.0f };
		};
	} // namespace detail

	// R53：空 tag。标题来自 config.title，菜单来自 app.menus。
	struct ChromeWindow {};

	// `app.Root(spec) | ui::ChromeWindow`：band 自动在 content 上方，返回 content
	//（与 app.Root 一样是 Container&，可继续 .Add<T>()）。
	inline Container& operator|(Container& content, ChromeWindow) {
		App* app = content.Owner();
		aver::verify(app != nullptr, "ChromeWindow 只能接在 App::Root(...) 返回的容器上");
		app->ApplyChrome(ChromeMode::System);
		Container::WrapResult wrapped = content.WrapWith(Column{ .gap = 0.0f, .padding = 0.0f });
		auto attachment = std::make_shared<detail::ChromeAttachment>(*app, wrapped.band, wrapped.content);
		app->AddWindowProcHook([attachment](HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
			LRESULT& result) { return attachment->OnWindowProc(hwnd, msg, wParam, lParam, result); });
		app->AddFrameCallback([attachment] { attachment->OnFrame(); });
		return wrapped.content;
	}

	// 允许用户写 `... | ui::ChromeWindow`（不带 `{}`）：tag 类型 + 同名 constexpr 变量。
	// 类型名在普通查找里被变量隐藏，但 operator| 的声明在变量之前已完成类型解析。
	inline constexpr ChromeWindow ChromeWindow{};

} // namespace ui

#endif  // FUSION_UI_API_CHROME_WINDOW_HPP
