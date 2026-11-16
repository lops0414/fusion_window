#ifndef FUSION_UI_API_FRAMELESS_WINDOW_HPP
#define FUSION_UI_API_FRAMELESS_WINDOW_HPP

// R53：`App` 上的无边框 chrome 装饰器（pipe），自绘三键。
//
//   ui::App app(config, hooks);
//   app.menus = { ... };
//   auto& form = app.Root(ui::Column{...}) | ui::FramelessWindow;
//   form.Add<ui::TextBlock>(...);
//   return app.Run();
//
// 与 ChromeWindow 同形：标题来自 config.title，菜单来自 app.menus（Property），
// band 自动在 content 上方；区别是 WindowFrame::Frameless + ui::TitleBar 自绘
// HICON/标题/E921/E922/E923 三键，命中仍由 platform/dwm.hpp 返回。
//
// 要求的 config：
//   config.frame.frameless = true;
//   config.frame.customCaption = true;
//   config.frame.uiCaptionButtons = true;
//   config.noRedirectionBitmap = true;
// 要求的 hooks（Frameless 的 root 坐标校准，见 examples/ui_frameless.cpp）：
//   hooks.hostViewport = [hwnd] { 返回 (-24,-24, clientW+24, clientH+24) }；
//   不设也能运行，但 TitleBar/三键会按默认 RootViewport 偏移 2DIP。
// 标题/菜单/双态/空白段逻辑与 ChromeWindow 一致。

#include "fusion/ui/api/chrome_window.hpp"
#include "fusion/ui/api/title_bar.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ui {

	namespace detail {
		class FramelessAttachment {
		public:
			FramelessAttachment(App& app, Container& band, Container& content)
				: app_(app), hwnd_(app.WindowHandle()), band_(&band), content_(&content) {
				aver::verify(hwnd_ != nullptr, "FramelessWindow 失败：App 窗口尚未创建");
				const FrameStyle frame = app_.frame;
				aver::verify(frame.window == WindowFrame::Frameless && frame.customCaption
					&& frame.uiCaptionButtons,
					"FramelessWindow 需要 config.frame.frameless/customCaption/uiCaptionButtons=true；"
					"请在 App 构造前设置，并保持 config.noRedirectionBitmap=true");
				Build();
			}

			FramelessAttachment(const FramelessAttachment&) = delete;
			FramelessAttachment& operator=(const FramelessAttachment&) = delete;

			bool OnWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& result) {
				(void)result;
				if (hwnd != hwnd_) {
					return false;
				}
				// Frameless 的三键/图标命中由 TitleBar 发布给 platform/dwm.hpp；
				// 这里只观察指针并驱动 band 双态，绝不吞 NC 消息。
				if (msg == WM_NCMOUSEMOVE || msg == WM_NCMOUSELEAVE || msg == WM_MOUSEMOVE) {
					RECT client{};
					GetClientRect(hwnd, &client);
					const float scale = BandDpiScale(hwnd);
					const float width = static_cast<float>((std::max)(client.right, 1L)) / scale;
					const float buttonWidth = static_cast<float>(GetSystemMetricsForDpi(
						SM_CXSIZE, GetDpiForWindow(hwnd))) / scale;
					const float menuRight = (std::min)(kBandMenuHitRightDip,
						(std::max)(0.0f, width - buttonWidth * 3.0f));
					pointer_.Observe(hwnd, menuRight);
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
				band_->preferredHeight = static_cast<float>(
					fusion::platform::dwm::StandardCaptionHeight(hwnd_)) / BandDpiScale(hwnd_);
				content_->stretch = 1.0f;
				content_->minHeight = 1.0f;
				auto& overlay = band_->Add<Overlay>({});
				overlay.stretch = 1.0f;
				const float captionDip = band_->PreferredHeight();
				titleBar_ = std::make_unique<TitleBar>(app_, overlay, TitleBar::Options{
					.title = std::wstring(app_.title), .height = captionDip, .buttonWidth = 0.0f });
				titleBar_->minimizeButton->OnClick([this] { app_.minimize(); });
				titleBar_->maximizeButton->OnClick([this] { app_.maximize(); });
				titleBar_->closeButton->OnClick([this] { app_.close(); });
				icon_ = titleBar_->iconWidget;
				title_ = titleBar_->titleBlock;
				appliedTitle_ = std::wstring(app_.title);

				auto& menu = overlay.Add<MenuBar>(MenuBar::Options{
					.items = std::vector<MenuBar::Item>(app_.menus) });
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
				const float buttonWidth = static_cast<float>(GetSystemMetricsForDpi(
					SM_CXSIZE, GetDpiForWindow(hwnd_))) / scale;
				const float menuRight = (std::min)(kBandMenuHitRightDip,
					(std::max)(0.0f, width - buttonWidth * 3.0f));
				const D2D1_RECT_F menuRect = D2D1::RectF(0.0f, 0.0f, menuRight, caption);
				if (menuRect.left != appliedMenu_.left || menuRect.right != appliedMenu_.right
					|| menuRect.top != appliedMenu_.top || menuRect.bottom != appliedMenu_.bottom) {
					appliedMenu_ = menuRect;
					menu_->bounds = menuRect;
				}
				FrameStyle frame = app_.frame;
				if (frame.window != WindowFrame::Frameless || !frame.customCaption
					|| !frame.uiCaptionButtons || frame.captionContentRect.left != menuRect.left
					|| frame.captionContentRect.right != menuRect.right
					|| frame.captionContentRect.bottom != menuRect.bottom) {
					frame.window = WindowFrame::Frameless;
					frame.customCaption = true;
					frame.uiCaptionButtons = true;
					frame.captionContentRect = menuRect;
					app_.frame = frame;
				}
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

			App& app_;
			HWND hwnd_ = nullptr;
			Container* band_ = nullptr;
			Container* content_ = nullptr;
			std::unique_ptr<TitleBar> titleBar_;
			MenuBar* menu_ = nullptr;
			CaptionIconWidget* icon_ = nullptr;
			TextBlock* title_ = nullptr;
			BandPointerState pointer_;
			std::atomic<bool> menuOpen_{ false };
			std::atomic<float> lastMenuAlpha_{ 0.0f };
			float lastAppliedAlpha_ = -1.0f;
			D2D1_RECT_F appliedMenu_{};
			std::uint64_t appliedMenusRevision_ = 0;
			std::wstring appliedTitle_;
		};
	} // namespace detail

	struct FramelessWindow {};

	inline Container& operator|(Container& content, FramelessWindow) {
		App* app = content.Owner();
		aver::verify(app != nullptr, "FramelessWindow 只能接在 App::Root(...) 返回的容器上");
		app->ApplyChrome(ChromeMode::Frameless);
		Container::WrapResult wrapped = content.WrapWith(Column{ .gap = 0.0f, .padding = 0.0f });
		auto attachment = std::make_shared<detail::FramelessAttachment>(*app, wrapped.band, wrapped.content);
		app->AddWindowProcHook([attachment](HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
			LRESULT& result) { return attachment->OnWindowProc(hwnd, msg, wParam, lParam, result); });
		app->AddFrameCallback([attachment] { attachment->OnFrame(); });
		return wrapped.content;
	}

	// 允许用户写 `... | ui::FramelessWindow`（不带 `{}`）。
	inline constexpr FramelessWindow FramelessWindow{};

} // namespace ui

#endif  // FUSION_UI_API_FRAMELESS_WINDOW_HPP
