#ifndef FUSION_UI_API_MENU_BAR_HPP
#define FUSION_UI_API_MENU_BAR_HPP

// ui::MenuBar —— 数据驱动菜单条的 facade（facade::MenuBar + 属性/事件）。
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


namespace fusion::ui {

	class MenuBar final
		: public fusion::ui::FacadeBase<MenuBar, fusion::ui::detail::MenuBar, LeafFacade> {
		using Base = fusion::ui::FacadeBase<MenuBar, fusion::ui::detail::MenuBar, LeafFacade>;

	public:
		using Item = fusion::ui::detail::MenuEntry;
		using Options = fusion::ui::detail::MenuBar::Options;
		using Slots = fusion::ui::detail::MenuBar::Slots;
		using Events = fusion::ui::detail::MenuBar::Events;

		// D3.2：句柄上 width/height 只有 WidgetFacade 那一份。
		Property<Size&>& width;    // = WidgetFacade::width
		Property<Size&>& height;   // = WidgetFacade::height

		MenuBar(const facade::WidgetContext& context, Options options)
			: Base(std::move(options), context)
			, width(::ui::WidgetFacade::width)
			, height(::ui::WidgetFacade::height) {
			GetImpl().InitializeLook(
				facade::CreateWidgetTextFormat(context, context.theme.bodyFontSize,
					DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				facade::CreateWidgetTextFormat(context, context.theme.bodyFontSize,
					DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_WORD_WRAPPING_NO_WRAP),
				context.theme.surfaceColor, context.theme.outlineColor,
				context.theme.textColor, context.theme.mutedTextColor);
			InitPreferredHeight(context, 28.0f);
		}

		Connection OnMenuOpened(std::function<void(int)> callback) {
			return EventsRef().opened.Connect(std::move(callback));
		}
		Connection OnMenuClosed(std::function<void(int)> callback) {
			return EventsRef().closed.Connect(std::move(callback));
		}
		Connection OnTriggered(std::function<void(int)> callback) {
			return EventsRef().triggered.Connect(std::move(callback));
		}

		// 常显（persistent=true）：每帧确保"带内激活"，且**不**假装 hover 某个条目。
		// 只在菜单条的空白右端上激活：hoverTop_ 保持 -1，标签常显、无条目高亮；
		// 真实指针进入仍走组件自己的 OnPointerHover（展开/键盘路径不变）。
		void CommitFrame() override {
			if (!this->Options::persistent) {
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

		// command != 0 的叶子项被点击/Enter 时触发（分隔线、禁用项、0 命令不触发）。
		// 数据驱动：读 = 当前项；写 = 整体替换（下一帧生效，任意线程）。
		Property<std::vector<Item>&> items;

		// 只读：菜单当前是否可见（悬停激活或已展开）。
		Property<bool&> active = Property<bool&>([this] {
			const auto* widget = Raw();
			return widget != nullptr && widget->IsActive();
		});

		// R47/R52：band 激活/抑制（任意线程写，下一帧生效）。
		//   menu.bandActive = pointerInsideBand;
		// false = 不画菜单标签、不参与命中、WantsFrameTick=false；
		// true  = 菜单标签 150ms 淡入（动画中途反向从当前进度）。
		// app 按“指针是否在 band 内”写它；关弹层但指针仍在 band 内时保持 true。
		Property<bool&> bandActive;

		// 只读：菜单淡入淡出进度（动画 slot 驱动；标题层据此同步淡出）。
		Property<float&> menuAlpha = Property<float&>([this] {
			const auto* widget = Raw();
			return widget != nullptr ? widget->MenuAlpha() : 0.0f;
		});

	private:
		fusion::ui::detail::MenuBar* Raw() const {
			return static_cast<fusion::ui::detail::MenuBar*>(&const_cast<MenuBar*>(this)->Impl());
		}
	};

} // namespace fusion::ui

#endif  // FUSION_UI_API_MENU_BAR_HPP
