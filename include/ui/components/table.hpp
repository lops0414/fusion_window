#pragma once

// Table：只读表格，列头 + 行，交替底色（Radix Table 的视觉）。

#include "ui/components/toggle_button.hpp"

namespace fusion::ui {
	namespace detail {

		class Table final : public UIComponent {
		public:
			Table(std::vector<std::wstring> headers,
				std::vector<std::vector<std::wstring>> rows,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& mutedTextColor)
				: headers_(std::move(headers)),
				  rows_(std::move(rows)),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  mutedStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), mutedTextColor), [this]() { MarkContentChanged(); })) {
			}

			void Render(ID2D1DeviceContext* context) override {
				if (headers_.empty()) {
					return;
				}
				const float rowHeight = 30.0f;
				const float width = (bounds_.right - bounds_.left) / static_cast<float>(headers_.size());
				context->FillRoundedRectangle(D2D1::RoundedRect(bounds_, 6.0f, 6.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->FillRectangle(D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + rowHeight),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.28f));
				for (size_t column = 0; column < headers_.size(); ++column) {
					const D2D1_RECT_F cell = D2D1::RectF(bounds_.left + width * static_cast<float>(column) + 10.0f, bounds_.top,
						bounds_.left + width * static_cast<float>(column + 1) - 6.0f, bounds_.top + rowHeight);
					TextStyle style = mutedStyle_.Get();
					style.verticalAlign = VerticalAlign::Center;
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, style.color),
						headers_[column], cell, &style);
				}
				for (size_t row = 0; row < rows_.size(); ++row) {
					const float top = bounds_.top + rowHeight * static_cast<float>(row + 1);
					if (top + rowHeight > bounds_.bottom) {
						break;
					}
					if (row % 2 == 1) {
						context->FillRectangle(D2D1::RectF(bounds_.left, top, bounds_.right, top + rowHeight),
							PrepareSharedBrush(context, SharedBrushSlot::Primary, outlineColor_, 0.10f));
					}
					for (size_t column = 0; column < rows_[row].size() && column < headers_.size(); ++column) {
						const D2D1_RECT_F cell = D2D1::RectF(bounds_.left + width * static_cast<float>(column) + 10.0f, top,
							bounds_.left + width * static_cast<float>(column + 1) - 6.0f, top + rowHeight);
						TextStyle style = textStyle_.Get();
						style.verticalAlign = VerticalAlign::Center;
						DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, style.color),
							rows_[row][column], cell, &style);
					}
					context->DrawLine(D2D1::Point2F(bounds_.left, top + rowHeight - 0.5f), D2D1::Point2F(bounds_.right, top + rowHeight - 0.5f),
						PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.5f), 1.0f);
				}
				context->DrawRoundedRectangle(D2D1::RoundedRect(bounds_, 6.0f, 6.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_), 1.0f);
			}

		private:
			std::vector<std::wstring> headers_;
			std::vector<std::vector<std::wstring>> rows_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty outlineColor_;
			TextStyleProperty textStyle_;
			TextStyleProperty mutedStyle_;
		};

	} // namespace detail
} // namespace fusion::ui