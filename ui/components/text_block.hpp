#pragma once

// TextBlock：分段文本、对齐、换行。

#include "ui/components/text_layout_cache.hpp"

namespace fusion::ui {
	namespace detail {

		class TextBlock final : public UIComponent {
		public:
			TextBlock(std::wstring text, ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& color, bool dynamicText = false)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				dwriteFactory_(std::move(dwriteFactory)),
				format_(std::move(format)),
				textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), color), [this]() { MarkContentChanged(); })),
				styledRanges_(MakeStyledRangesProperty({}, [this]() { MarkContentChanged(); })),
				dynamicText_(dynamicText),
				text(text_),
				textStyle(textStyle_),
				styledRanges(styledRanges_) {
			}

			bool IsDynamic() const override {
				return dynamicText_;
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!visible_ || !format_) {
					return;
				}
				auto* layout = layoutCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), text_.Get(), bounds_.right - bounds_.left, bounds_.bottom - bounds_.top, &textStyle_.Get(), styledRanges_.Get());
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Primary, textStyle_->color);
				if (layout) {
					context->DrawTextLayout(D2D1::Point2F(bounds_.left, bounds_.top), layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
			}

			Property<std::wstring>& text;
			TextStyleProperty& textStyle;
			StyledRangesProperty& styledRanges;

		private:
			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			TextStyleProperty textStyle_;
			StyledRangesProperty styledRanges_;
			bool dynamicText_ = false;
			mutable TextLayoutCache layoutCache_;
		};


	} // namespace detail
} // namespace fusion::ui