#pragma once

// ui::MenuBar —— 数据驱动菜单条的 facade（detail::MenuBar + 属性/事件）。
//
// 用法（R29：属性用成员、事件用 OnXxx）：
//   auto& menu = overlay.Add<ui::MenuBar>({ .items = {
//       { .text = L"文件(F)", .accelerator = L'F', .children = {
//           { .text = L"新建", .shortcut = L"Ctrl+N", .command = 3001 }, ... } },
//   }});
//   menu.items = ...;                       // 任意线程写，下一帧生效
//   menu.OnMenuOpened([](int index) { ... });
//   menu.OnTriggered([](int command) { ... });
//
// 线程契约（R27）：
//   | 操作            | 允许线程 | 同步机制            | 最坏阻塞 |
//   | items 赋值      | 任意     | 直接替换 + 置脏      | 一次 vector 赋值 |
//   | OnXxx 订阅      | 任意     | 原子订阅表           | 一次原子操作 |
//   | 回调            | 触发线程 | 不持 GUI 锁          | 0 |
//   | 键盘/指针       | 场景线程 | 单线程状态           | 0 |

#include "ui/components/menu_bar.hpp"
#include "ui/widgets.hpp"

#include <string>
#include <utility>
#include <vector>

namespace ui {

	class MenuBar final : public WidgetFacade {
	public:
		using Item = fusion::ui::detail::MenuEntry;

		struct Options {
			std::vector<Item> items;
		};

		MenuBar(const detail::WidgetContext& context, Options options)
			: widget_(std::make_unique<fusion::ui::detail::MenuBar>(
				  std::move(options.items),
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(),
					  context.theme.bodyFontSize, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING,
					  DWRITE_WORD_WRAPPING_NO_WRAP),
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(),
					  context.theme.bodyFontSize, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_TRAILING,
					  DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.surfaceColor,
				  context.theme.outlineColor,
				  context.theme.textColor,
				  context.theme.mutedTextColor,
				  [this](int index, std::wstring_view text) {
					  openedText_.assign(text);
					  onOpened_.Emit(index);
				  },
				  [this](int index) { onClosed_.Emit(index); },
				  [this](int command, std::wstring_view) { onTriggered_.Emit(command); })),
			  items([this]() -> std::vector<Item> {
					  const auto* widget = Raw();
					  return widget ? widget->Items() : std::vector<Item>{};
				  },
				  [this, requestRedraw = context.requestRedraw](const std::vector<Item>& value) {
					  if (auto* widget = Raw()) {
						  widget->SetItems(value);
					  }
					  if (requestRedraw) {
						  requestRedraw();
					  }
				  }) {
			component_ = widget_.get();
			// 菜单条高度 = caption 高度（demo 的 28 逻辑像素）；Overlay 容器也按它开洞。
			InitPreferredHeight(context, 28.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		Connection OnMenuOpened(std::function<void(int)> callback) {
			return onOpened_.Connect(std::move(callback));
		}

		Connection OnMenuClosed(std::function<void(int)> callback) {
			return onClosed_.Connect(std::move(callback));
		}

		// command != 0 的叶子项被点击/Enter 时触发（分隔线、禁用项、0 命令不触发）。
		Connection OnTriggered(std::function<void(int)> callback) {
			return onTriggered_.Connect(std::move(callback));
		}

		// 数据驱动：读 = 当前项；写 = 整体替换（下一帧生效，任意线程）。
		Property<std::vector<Item>> items;

		// 只读：菜单当前是否可见（悬停激活或已展开）。
		Property<bool> active = Property<bool>([this] {
			const auto* widget = Raw();
			return widget != nullptr && widget->IsActive();
		});

		// 只读：菜单淡入淡出进度（动画 slot 驱动；标题层据此同步淡出）。
		Property<float> menuAlpha = Property<float>([this] {
			const auto* widget = Raw();
			return widget != nullptr ? widget->MenuAlpha() : 0.0f;
		});

	private:
		fusion::ui::detail::MenuBar* Raw() const {
			return static_cast<fusion::ui::detail::MenuBar*>(component_);
		}

		std::unique_ptr<fusion::ui::detail::MenuBar> widget_;
		std::wstring openedText_;
		Signal<int> onOpened_;
		Signal<int> onClosed_;
		Signal<int> onTriggered_;
	};

} // namespace ui