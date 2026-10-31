#pragma once

// Badge：Radix 风格的胶囊徽标（accent 浅底 + accent 文字）。

#include "ui/components/switch_toggle.hpp"

namespace fusion::ui {
	namespace detail {

		class Badge final : public UIComponent {
		public:
			Badge(std::wstring text,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& textColor)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  text(text_),
				  textStyle(textStyle_) {
			}

			void Render(ID2D1DeviceContext* context) override {
				const float height = bounds_.bottom - bounds_.top;
				context->FillRoundedRectangle(D2D1::RoundedRect(bounds_, height * 0.5f, height * 0.5f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, accentColor_, 0.12f));
				context->DrawRoundedRectangle(D2D1::RoundedRect(bounds_, height * 0.5f, height * 0.5f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.35f), 1.0f);
				TextStyle effectiveStyle = textStyle_.Get();
				effectiveStyle.horizontalAlign = HorizontalAlign::Center;
				effectiveStyle.verticalAlign = VerticalAlign::Center;
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, accentColor_),
					text_.Get(), bounds_, &effectiveStyle);
			}

			Property<std::wstring>& text;
			TextStyleProperty& textStyle;

		private:
			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty accentColor_;
			TextStyleProperty textStyle_;
		};

	} // namespace detail
} // namespace fusion::ui