#ifndef FUSION_UI_COMPONENTS_OVERLAYS_CONTEXT_MENU_HPP
#define FUSION_UI_COMPONENTS_OVERLAYS_CONTEXT_MENU_HPP

// ContextMenu：右键锚点弹出 + 屏幕（视口）边缘翻转。
//
// 复用 detail::overlay::MenuOverlay 的全部行/子菜单/键盘行为，只把锚点改成
// "右键点"并在超出视口右侧/底部时翻转到左/上（shadcn context menu 行为）。

#include "fusion/ui/components/overlays/dropdown_menu.hpp"


namespace fusion::ui::detail::overlay {

	class ContextMenuOverlay final : public MenuOverlay {
	public:
		// 右键菜单没有 anchor（用 OpenAtPoint 给位置），所以自己的 Options 少一个字段。
		struct Options {
			std::vector<MenuItem> items;
			Size width = 240.0f;
			D2D1_SIZE_F viewport{ 960.0f, 680.0f };
		};

		using Slots = MenuOverlay::Slots;
		using Events = MenuOverlay::Events;

		static constexpr bool kAcceptsChildren = true;

		template <class Context>
		ContextMenuOverlay(Options& options, Slots& slots, Events& events, const Context& context)
			: MenuOverlay(Translate(options), slots, events, context) {
		}

		ContextMenuOverlay(OverlayStyle style, std::vector<MenuItem> items, float width,
			std::function<void(const MenuItem&)> onActivate)
			: MenuOverlay(std::move(style), std::move(items), width, true, std::move(onActivate)) {
		}

		static MenuOverlay::Options Translate(const Options& options) {
			MenuOverlay::Options menu;
			menu.items = options.items;
			menu.width = options.width;
			menu.viewport = options.viewport;
			menu.contextMode = true;
			return menu;
		}

		void OpenAtPoint(D2D1_POINT_2F point) {
			SetAnchorPoint(point);
			Open();
		}
	};

} // namespace fusion::ui::detail::overlay

#endif  // FUSION_UI_COMPONENTS_OVERLAYS_CONTEXT_MENU_HPP
