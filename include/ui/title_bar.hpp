#pragma once

// ui::TitleBar —— 只用控件组合出来的标题栏（5f-3）。
//
// 组成：一个 ui::Row（高 = options.height）+ TextBlock 标题（stretch）+ 三个
// ImageButton（Minimize/Maximize/Close，glyph 由组件内部绘制）。**没有**任何
// 应用层手绘 D2D：三键是 ImageButton，标题是 TextBlock。
//
// R30：只在 WindowFrame::Frameless + customCaption 下可构造。System 的标题栏与
// 三键归 DWM，构造它会 aver::verify 直接失败（不给“先画着再说”留口子）。
//
// 线程契约（R27）：
//   | 操作              | 允许线程 | 同步机制        | 最坏阻塞 |
//   | 构造              | 构造线程（Run 之前） | 结构变更 | 一次 Add |
//   | title 属性        | 任意     | TextBlock 属性 | 一次赋值 |
//   | 三键 OnClick      | 任意     | 原子订阅表      | 一次原子操作 |
//   | 回调              | 触发线程 | 不持 GUI 锁     | 0 |

#include "ui/app.hpp"

#include "utils/aver.hpp"

#include <string>
#include <utility>

namespace ui {

	class TitleBar {
	public:
		struct Options {
			std::wstring title;
			float height = 32.0f;
			float buttonWidth = 46.0f;
		};

		TitleBar(App& app, Container& parent, Options options) {
			const FrameStyle frame = app.frame;
			aver::verify(frame.window == WindowFrame::Frameless,
				"ui::TitleBar 只能在 WindowFrame::Frameless 下构造：System 的标题栏与三键归 DWM（R30）");
			aver::verify(frame.customCaption,
				"ui::TitleBar 要求 Frameless + customCaption=true：否则拖动/双击/边缘命中不归 platform");

			auto& row = parent.Add(Row{ .gap = 0.0f, .padding = 0.0f });
			row.preferredHeight = options.height;
			row_ = &row;

			auto& title = row.Add<TextBlock>({ .text = options.title, .fontSize = 14.0f });
			title.stretch = 1.0f;
			title.preferredHeight = options.height;
			titleBlock = &title;

			auto addButton = [&](fusion::ui::detail::ImageButtonGlyph glyph) -> ImageButton& {
				auto& button = row.Add<ImageButton>({ .text = L"", .glyph = glyph });
				button.preferredWidth = options.buttonWidth;
				button.preferredHeight = options.height;
				return button;
			};
			minimizeButton = &addButton(fusion::ui::detail::ImageButtonGlyph::Minimize);
			maximizeButton = &addButton(fusion::ui::detail::ImageButtonGlyph::Maximize);
			closeButton = &addButton(fusion::ui::detail::ImageButtonGlyph::Close);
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
		ImageButton* minimizeButton = nullptr;
		ImageButton* maximizeButton = nullptr;
		ImageButton* closeButton = nullptr;

		[[nodiscard]] Container* RowContainer() const { return row_; }

	private:
		Container* row_ = nullptr;
	};

} // namespace ui