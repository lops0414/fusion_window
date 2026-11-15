#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_SEPARATOR_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_SEPARATOR_HPP

// Separator：1px 分隔线，可选居中标签（Radix Separator）。

#include "ui/components/primitives/badge.hpp"

namespace fusion::ui {
	namespace detail {

		class Separator final : public UIComponent {
		public:
			Separator(ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& mutedTextColor,
				std::wstring label = {})
				: label_(std::move(label), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), mutedTextColor), [this]() { MarkContentChanged(); })),
				  label(label_),
				  textStyle(textStyle_) {
			}

			void Render(ID2D1DeviceContext* context) override {
				const float centerY = (bounds_.top + bounds_.bottom) * 0.5f;
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Primary, outlineColor_);
				if (label_.Get().empty()) {
					context->DrawLine(D2D1::Point2F(bounds_.left, centerY), D2D1::Point2F(bounds_.right, centerY), brush, 1.0f);
					return;
				}
				const float midX = (bounds_.left + bounds_.right) * 0.5f;
				context->DrawLine(D2D1::Point2F(bounds_.left, centerY), D2D1::Point2F(midX - 44.0f, centerY), brush, 1.0f);
				context->DrawLine(D2D1::Point2F(midX + 44.0f, centerY), D2D1::Point2F(bounds_.right, centerY), brush, 1.0f);
				TextStyle effectiveStyle = textStyle_.Get();
				effectiveStyle.horizontalAlign = HorizontalAlign::Center;
				effectiveStyle.verticalAlign = VerticalAlign::Center;
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Secondary, effectiveStyle.color),
					label_.Get(), D2D1::RectF(midX - 44.0f, bounds_.top, midX + 44.0f, bounds_.bottom), &effectiveStyle);
			}

			Property<std::wstring>& label;
			TextStyleProperty& textStyle;

		private:
			Property<std::wstring> label_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty outlineColor_;
			TextStyleProperty textStyle_;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_SEPARATOR_HPP
