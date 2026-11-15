#ifndef FUSION_UI_API_TITLE_BAR_HPP
#define FUSION_UI_API_TITLE_BAR_HPP

// ui::TitleBar —— R13：对齐 Win11 原生的 Frameless 标题栏。
//
// 组成（全部由控件组合，**没有**应用层手绘 D2D）：
//   Row（高 = options.height）
//     ├─ CaptionIcon       左上 App 图标（窗口 HICON → D2D 位图）
//     ├─ TextBlock         标题（stretch 吃掉剩余宽度）
//     └─ CaptionButton ×3  最小化 / 最大化 / 关闭（Segoe Fluent Icons 字体图标）
//
// 命中不在这里判（R7/R13.5）：TitleBar 每帧把 icon/三键的**控件实际 bounds**
// 发布给 platform/dwm.hpp，由它统一返回 HTSYSMENU / HTMINBUTTON / HTMAXBUTTON /
// HTCLOSE / HTCAPTION / HTLEFT…。平台再把 NC 鼠标消息转成客户端消息送到控件，
// 所以 hover/press 渐变仍然是控件自己的 UIAnimation 状态机。
//
// R30：只在 WindowFrame::Frameless + customCaption 下可构造。System 的标题栏与
// 三键归 DWM，构造它会 aver::verify 直接失败（不给“先画着再说”留口子）。
//
// 线程契约（R27）：
//   | 操作              | 允许线程 | 同步机制        | 最坏阻塞 |
//   | 构造              | 构造线程（Run 之前） | 结构变更 | 一次 Add |
//   | title 属性        | 任意     | TextBlock 属性 | 一次赋值 |
//   | 三键 OnClick      | 任意     | 原子订阅表      | 一次原子操作 |
//   | 布局发布          | 渲染线程 | seqlock 双槽    | 0 |

#include "platform/dwm.hpp"
#include "platform/icon.hpp"
#include "ui/api/app.hpp"
#include "ui/components/primitives/caption_button.hpp"

#include "utils/aver.hpp"

#include <string>
#include <utility>

namespace ui {

	class TitleBar {
	public:
		struct Options {
			std::wstring title;
			// 0 = 用 app.frame.captionHeightLogical（窗口创建时由平台按系统
			// StandardCaptionHeight 写入）。不要再给 32/36 这类常量默认值。
			float height = 0.0f;
			// <= 0 表示按系统度量 SM_CXSIZE（Win11 100% 常为 46 DIP）。
			float buttonWidth = 0.0f;
		};

		TitleBar(App& app, Container& parent, Options options) {
			const FrameStyle frame = app.frame;
			aver::verify(frame.window == WindowFrame::Frameless,
				"ui::TitleBar 只能在 WindowFrame::Frameless 下构造：System 的标题栏与三键归 DWM（R30）");
			aver::verify(frame.customCaption,
				"ui::TitleBar 要求 Frameless + customCaption=true：否则拖动/双击/边缘命中不归 platform");

			hwnd_ = app.WindowHandle();
			aver::verify(hwnd_ != nullptr,
				"ui::TitleBar 构造时窗口尚未创建：取不到 HICON/DPI/系统度量，无法画原生标题栏");
			const Theme theme = app.theme;
			const float scale = static_cast<float>(fusion::platform::icon::DpiOf(hwnd_)) / 96.0f;
			// R13：标题栏高度只认系统标准 caption 高度（DIP）。options 里没给就用
			// app.frame.captionHeightLogical；它由 App 在窗口创建时按
			// platform::dwm::StandardCaptionHeight（物理）/ dpiScale 写入。
			height_ = options.height > 0.0f ? options.height : frame.captionHeightLogical;
			aver::verify(height_ > 0.0f,
				"ui::TitleBar 拿不到标题栏高度：Frameless 应由平台写入 frame.captionHeightLogical"
				"（system standard caption height），不能退回写死的 32/36");

			// 三键宽度：按系统 SM_CXSIZE，高 DPI 自动缩放（不再写死 138/46）。
			const float buttonWidth = options.buttonWidth > 0.0f
				? options.buttonWidth
				: static_cast<float>(fusion::platform::icon::CaptionButtonPixels(hwnd_)) / scale;
			// 左侧 App 图标：SM_CXSMICON + (SM_CXPADDEDBORDER + 2) 边距。
			const int iconPixels = fusion::platform::icon::SmallIconPixels(hwnd_);
			const int marginPixels = fusion::platform::icon::IconLeftMarginPixels(hwnd_);
			const float iconSlotWidth = (static_cast<float>(marginPixels + iconPixels) / scale) + 8.0f;

			auto& row = parent.Add(Row{ .gap = 0.0f, .padding = 0.0f });
			row.preferredHeight = height_;
			row_ = &row;

			iconWidget = &row.Add<detail::CaptionIconWidget>(detail::CaptionIconWidget::Options{
				.hwnd = hwnd_, .iconPixels = iconPixels, .leftMarginPixels = marginPixels,
				.dpiScale = scale, .width = iconSlotWidth, .height = height_ });
			iconWidget->preferredWidth = iconSlotWidth;
			iconWidget->preferredHeight = height_;

			auto& title = row.Add<TextBlock>({ .text = options.title,
				.fontSize = theme.captionFontSize > 0.0f ? theme.captionFontSize : 12.0f,
				.verticalAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER });
			title.stretch = 1.0f;
			title.preferredHeight = height_;
			titleBlock = &title;

			auto addButton = [&](fusion::ui::detail::CaptionButtonKind kind) -> detail::CaptionButtonWidget& {
				auto& button = row.Add<detail::CaptionButtonWidget>(detail::CaptionButtonWidget::Options{
					.kind = kind, .hwnd = hwnd_, .width = buttonWidth, .height = height_ });
				button.preferredWidth = buttonWidth;
				button.preferredHeight = height_;
				return button;
			};
			minimizeButton = &addButton(fusion::ui::detail::CaptionButtonKind::Minimize);
			maximizeButton = &addButton(fusion::ui::detail::CaptionButtonKind::Maximize);
			closeButton = &addButton(fusion::ui::detail::CaptionButtonKind::Close);

			// 平台读几何前先登记条目（窗口线程、Run 之前；之后只读/写不增删）。
			fusion::platform::dwm::EnsureCaptionLayout(hwnd_);

			// 每个控件渲染时发布一次：读的是**真实 bounds**，不是硬编码。
			auto publish = [this]() { PublishLayout(); };
			iconWidget->SetPublishLayout(publish);
			minimizeButton->SetPublishLayout(publish);
			maximizeButton->SetPublishLayout(publish);
			closeButton->SetPublishLayout(publish);
		}

		TitleBar(const TitleBar&) = delete;
		TitleBar& operator=(const TitleBar&) = delete;

		// 标题：写 = 改 TextBlock（任意线程，属性写只做一次赋值 + 置脏）。
		Property<std::wstring> title = Property<std::wstring>(
			[this]() -> std::wstring {
				return titleBlock ? std::wstring(titleBlock->text) : std::wstring{};
			},
			[this](const std::wstring& value) {
				if (titleBlock) {
					titleBlock->text = value;
				}
			});

		// 三键（窗口动作由应用绑定：app.minimize()/maximize()/close()）。
		TextBlock* titleBlock = nullptr;
		detail::CaptionIconWidget* iconWidget = nullptr;
		detail::CaptionButtonWidget* minimizeButton = nullptr;
		detail::CaptionButtonWidget* maximizeButton = nullptr;
		detail::CaptionButtonWidget* closeButton = nullptr;

		[[nodiscard]] Container* RowContainer() const { return row_; }

	private:
		[[nodiscard]] static fusion::platform::dwm::CaptionRect ToCaptionRect(const D2D1_RECT_F& rect) {
			return fusion::platform::dwm::CaptionRect{ rect.left, rect.top, rect.right, rect.bottom };
		}

		// 渲染线程：把 icon/三键的真实 bounds（客户区 DIP）交给 platform/dwm.hpp。
		void PublishLayout() {
			fusion::platform::dwm::CaptionLayout layout;
			layout.captionHeight = height_;
			if (iconWidget != nullptr && iconWidget->Raw() != nullptr) {
				layout.icon = ToCaptionRect(iconWidget->IconRect());
			}
			if (minimizeButton != nullptr && minimizeButton->Raw() != nullptr) {
				layout.minimize = ToCaptionRect(minimizeButton->Raw()->Bounds());
			}
			if (maximizeButton != nullptr && maximizeButton->Raw() != nullptr) {
				layout.maximize = ToCaptionRect(maximizeButton->Raw()->Bounds());
			}
			if (closeButton != nullptr && closeButton->Raw() != nullptr) {
				layout.close = ToCaptionRect(closeButton->Raw()->Bounds());
			}
			layout.valid = layout.icon.Valid() && layout.close.Valid();
			fusion::platform::dwm::PublishCaptionLayout(hwnd_, layout);
		}

		Container* row_ = nullptr;
		HWND hwnd_ = nullptr;
		float height_ = 0.0f;
	};

} // namespace ui

#endif  // FUSION_UI_API_TITLE_BAR_HPP
