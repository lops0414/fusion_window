#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_KBD_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_KBD_HPP

// Kbd：键盘按键提示（shadcn kbd）。
//
// 规格：h20、px6、圆角 4、muted 底、mono 字体（FontSpec 回退链，不写死 Segoe UI）；
// hover 仅 90ms 颜色/透明度过渡（R23），不参与布局。
//
// 依赖 label.hpp 里的 prims 绘制工具（P0 primitives 公共实现）。

#include "fusion/ui/components/primitives/label.hpp"

namespace fusion::ui {
	namespace detail {

		class Kbd final : public UIComponent {
		public:
			Kbd(std::wstring text,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& background,
				const D2D1_COLOR_F& border,
				const D2D1_COLOR_F& textColor)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  background_(MakeColorProperty(background, [this]() { MarkContentChanged(); })),
				  border_(MakeColorProperty(border, [this]() { MarkContentChanged(); })),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  text(text_),
				  textStyle(textStyle_) {
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!context || text_.Get().empty() || !format_) {
					return;
				}
				const float hover = HoverProgress();
				// muted 底；hover 加深 4%（只改视觉，几何不变）。
				const D2D1_COLOR_F fill = prims::Mix(background_, textStyle_->color, 0.04f + 0.04f * hover);
				prims::FillRounded(context, bounds_, 4.0f, fill, enabled_ ? 1.0f : 0.55f);
				prims::StrokeRounded(context, bounds_, 4.0f, border_, enabled_ ? 1.0f : 0.45f);
				const D2D1_RECT_F textRect = prims::Inset(bounds_, 6.0f, 0.0f, 6.0f, 0.0f);
				TextStyle style = textStyle_.Get();
				style.horizontalAlign = HorizontalAlign::Center;
				style.verticalAlign = VerticalAlign::Center;
				style.color = prims::WithAlpha(style.color, enabled_ ? 1.0f : 0.55f);
				prims::DrawText(context, dwriteFactory_.Get(), format_.Get(), textRect, text_.Get(), style);
			}

			[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F) const override {
				return CursorKind::Arrow;
			}

			void OnHover(bool hovered) override {
				hovered_ = hovered;
				Animate(hoverAnimation_, hovered ? 1.0f : 0.0f, 0.09);
			}

			Property<std::wstring>& text;
			TextStyleProperty& textStyle;

		private:
			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty background_;
			ColorProperty border_;
			TextStyleProperty textStyle_;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_KBD_HPP
