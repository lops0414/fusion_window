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
			// ---- 三件套（R62 / 阶段 4）----
			struct Options {
				Property<D2D1_COLOR_F> background{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> borderColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				float radius = -1.0f;        // < 0 → tokens.radiusLg（由 facade 填）
				float borderWidth = 1.0f;
				float padding = 0.0f;        // 内嵌容器 padding（facade 消费）
				float gap = 0.0f;            // 内嵌容器 gap（facade 消费）
				Size width{};
				Size height{};
			};

			struct Slots {};
			struct Events {};

			static constexpr bool kAcceptsChildren = true;

			template <class Context>
			PanelSurface(Options& options, Slots&, Events&, const Context&)
				: options_(options),
				  background(options.background),
				  borderColor(options.borderColor),
				  radius(options.radius),
				  borderWidth(options.borderWidth) {
				WireProperties();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			PanelSurface(const D2D1_COLOR_F& background, const D2D1_COLOR_F& border,
				float radius, float borderWidth)
				: storage_(std::in_place),
				  options_(storage_->options),
				  background(options_.background),
				  borderColor(options_.borderColor),
				  radius(radius),
				  borderWidth(borderWidth) {
				options_.background.StoreSilently(background);
				options_.borderColor.StoreSilently(border);
				options_.radius = radius;
				options_.borderWidth = borderWidth;
				WireProperties();
			}

		public:
			void InitializeLook(const D2D1_COLOR_F& backgroundDefault, const D2D1_COLOR_F& borderDefault,
				float radiusDefault) {
				if (options_.background.Get().a <= 0.0f) {
					options_.background.StoreSilently(backgroundDefault);
				}
				if (options_.borderColor.Get().a <= 0.0f) {
					options_.borderColor.StoreSilently(borderDefault);
				}
				if (options_.radius < 0.0f) {
					options_.radius = radiusDefault;
					radius = radiusDefault;
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				SurfaceStyle frame = SurfaceStyle::Uniform(borderWidth, borderColor.Get(), radius,
					EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
				FillSurface(context, bounds_, frame,
					PrepareSharedBrush(context, SharedBrushSlot::Primary, background.Get(), 1.0f));
				if (borderWidth > 0.0f) {
					DrawSurfaceBorder(context, bounds_, frame,
						PrepareSharedBrush(context, SharedBrushSlot::Secondary, borderColor.Get(), 1.0f));
				}
			}

		private:
			void WireProperties() {
				background.AddOnDirty([this] { MarkContentChanged(); });
				borderColor.AddOnDirty([this] { MarkContentChanged(); });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;

		public:
			// 外观字段：facade 的属性直接写这三个（background/borderColor 是 Property）。
			Property<D2D1_COLOR_F>& background;    // = options_.background
			Property<D2D1_COLOR_F>& borderColor;   // = options_.borderColor
			float radius = 8.0f;
			float borderWidth = 1.0f;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_PANEL_HPP
