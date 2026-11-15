#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_AVATAR_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_AVATAR_HPP

// Avatar：圆形头像，用首字母占位（Radix Avatar）。

#include "ui/components/primitives/spinner.hpp"

namespace fusion::ui {
	namespace detail {

		class Avatar final : public UIComponent {
		public:
			Avatar(std::wstring initials,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& textColor)
				: initials_(std::move(initials), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  initials(initials_),
				  textStyle(textStyle_) {
			}

			void Render(ID2D1DeviceContext* context) override {
				const float size = (std::min)(bounds_.right - bounds_.left, bounds_.bottom - bounds_.top);
				const float radius = size * 0.5f;
				const D2D1_POINT_2F center = D2D1::Point2F(bounds_.left + radius, bounds_.top + radius);
				context->FillEllipse(D2D1::Ellipse(center, radius, radius), PrepareSharedBrush(context, SharedBrushSlot::Primary, accentColor_, 0.16f));
				context->DrawEllipse(D2D1::Ellipse(center, radius - 0.5f, radius - 0.5f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.45f), 1.0f);
				TextStyle style = textStyle_.Get();
				style.horizontalAlign = HorizontalAlign::Center;
				style.verticalAlign = VerticalAlign::Center;
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, accentColor_),
					initials_.Get(), D2D1::RectF(bounds_.left, bounds_.top, bounds_.left + size, bounds_.top + size), &style);
			}

			Property<std::wstring>& initials;
			TextStyleProperty& textStyle;

		private:
			Property<std::wstring> initials_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty accentColor_;
			ColorProperty surfaceColor_;
			TextStyleProperty textStyle_;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_AVATAR_HPP
