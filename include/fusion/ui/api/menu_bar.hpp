#ifndef FUSION_UI_API_MENU_BAR_HPP
#define FUSION_UI_API_MENU_BAR_HPP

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

#include "fusion/ui/components/overlays/menu_bar.hpp"
#include "fusion/ui/api/widgets.hpp"

#include <string>
#include <utility>
#include <vector>

namespace ui {

	class MenuBar final : public WidgetFacade {
	public:
		using Item = fusion::ui::detail::MenuEntry;

		struct Options {
			std::vector<Item> items;
			// gallery 演示用：菜单条**常显**（不依赖"指针在带内"）。
			// 默认 false = frameless 标题栏原行为（只有指针在带内 / Alt-F10 才淡入），
			// 不改 demo 与窗口标题栏语义。常显只影响"标签可见"，展开/键盘路径完全不变。
			bool persistent = false;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		MenuBar(const detail::WidgetContext& context, Options options)
			: widget_(std::make_unique<fusion::ui::detail::MenuBar>(
				  std::move(options.items),
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context,
					  context.theme.bodyFontSize, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING,
					  DWRITE_WORD_WRAPPING_NO_WRAP),
				  detail::CreateWidgetTextFormat(context,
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
				  }),
			  // R47：band 激活/抑制（Property 形式，不提供 SetBandActive）。
			  bandActive([this] {
					  const auto* widget = Raw();
					  return widget != nullptr && widget->BandActive();
				  },
				  [this, requestRedraw = context.requestRedraw](bool value) {
					  if (auto* widget = Raw()) {
						  widget->bandActive = value;
					  }
					  if (requestRedraw) {
						  requestRedraw();
					  }
				  }) {
			component_ = widget_.get();
			persistent_ = options.persistent;
			// 菜单条高度 = caption 高度（demo 的 28 逻辑像素）；Overlay 容器也按它开洞。
			InitPreferredHeight(context, 28.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		// 常显（persistent=true）：每帧确保"带内激活"，且**不**假装 hover 某个条目。
		// 只在菜单条的空白右端上激活：hoverTop_ 保持 -1，标签常显、无条目高亮；
		// 真实指针进入仍走组件自己的 OnPointerHover（展开/键盘路径不变）。
		void CommitFrame() override {
			if (!persistent_) {
				return;
			}
			auto* widget = Raw();
			if (widget == nullptr || !widget->Visible() || !widget->Enabled()) {
				return;
			}
			if (widget->IsActive() && widget->MenuAlpha() >= 0.999f) {
				return;
			}
			const D2D1_RECT_F bounds = widget->Bounds();
			if (bounds.right - bounds.left <= 4.0f || bounds.bottom - bounds.top <= 1.0f) {
				return;
			}
			// 右端 2DIP：仍在带内（ContainsPoint 真），但不压在任何 top item 上。
			widget->OnPointerHover(D2D1::Point2F(bounds.right - 2.0f,
				(bounds.top + bounds.bottom) * 0.5f));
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

		// R47/R52：band 激活/抑制（任意线程写，下一帧生效）。
		//   menu.bandActive = pointerInsideBand;
		// false = 不画菜单标签、不参与命中、WantsFrameTick=false；
		// true  = 菜单标签 150ms 淡入（动画中途反向从当前进度）。
		// app 按“指针是否在 band 内”写它；关弹层但指针仍在 band 内时保持 true。
		Property<bool> bandActive;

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
		bool persistent_ = false;
		std::wstring openedText_;
		Signal<int> onOpened_;
		Signal<int> onClosed_;
		Signal<int> onTriggered_;
	};

} // namespace ui

#endif  // FUSION_UI_API_MENU_BAR_HPP
