#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_PANEL_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_PANEL_HPP

// PanelSurface：一块可承载子节点的表面（契约 §2.1 的 ui::Panel 底层组件）。
//
// 只负责"画一块带描边的圆角矩形"：子节点由 facade 的内嵌容器排（anchors / 自由定位），
// 本组件不认识子节点，也不参与布局决策 —— 与 `docs/LAYOUT_V7.md` §2 的分层一致。

#include "fusion/ui/core/surface_style.hpp"
#include "fusion/ui/core/ui_component.hpp"

namespace fusion::ui {
	namespace detail {

		class PanelSurface final : public UIComponent {
		public:
			PanelSurface(const D2D1_COLOR_F& background, const D2D1_COLOR_F& border,
				float radius, float borderWidth)
				: background(background), borderColor(border), radius(radius), borderWidth(borderWidth) {}

			void Render(ID2D1DeviceContext* context) override {
				SurfaceStyle frame = SurfaceStyle::Uniform(borderWidth, borderColor, radius,
					EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
				FillSurface(context, bounds_, frame,
					PrepareSharedBrush(context, SharedBrushSlot::Primary, background, 1.0f));
				if (borderWidth > 0.0f) {
					DrawSurfaceBorder(context, bounds_, frame,
						PrepareSharedBrush(context, SharedBrushSlot::Secondary, borderColor, 1.0f));
				}
			}

			// 外观字段：facade 的属性 setter 直接写并 MarkContentChanged()。
			D2D1_COLOR_F background{ 1.0f, 1.0f, 1.0f, 1.0f };
			D2D1_COLOR_F borderColor{ 0.0f, 0.0f, 0.0f, 0.12f };
			float radius = 8.0f;
			float borderWidth = 1.0f;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_PANEL_HPP
