#ifndef FUSION_UI_COMPONENTS_OVERLAYS_CONTEXT_MENU_HPP
#define FUSION_UI_COMPONENTS_OVERLAYS_CONTEXT_MENU_HPP

// ContextMenu：右键锚点弹出 + 屏幕（视口）边缘翻转。
//
// 复用 detail::overlay::MenuOverlay 的全部行/子菜单/键盘行为，只把锚点改成
// "右键点"并在超出视口右侧/底部时翻转到左/上（shadcn context menu 行为）。

#include "fusion/ui/components/overlays/dropdown_menu.hpp"

#include <functional>
#include <utility>
#include <vector>

namespace fusion::ui::detail::overlay {

	class ContextMenuOverlay final : public MenuOverlay {
	public:
		ContextMenuOverlay(OverlayStyle style, std::vector<MenuItem> items, float width,
			std::function<void(const MenuItem&)> onActivate)
			: MenuOverlay(std::move(style), std::move(items), width, true, std::move(onActivate)) {
		}

		void OpenAtPoint(D2D1_POINT_2F point) {
			SetAnchorPoint(point);
			Open();
		}
	};

} // namespace fusion::ui::detail::overlay

#endif  // FUSION_UI_COMPONENTS_OVERLAYS_CONTEXT_MENU_HPP
