#ifndef FUSION_UI_COMPONENTS_DATA_CARD_HPP
#define FUSION_UI_COMPONENTS_DATA_CARD_HPP

// Card：五槽位卡片（header / title / description / content / footer）。
//
// 规格（shadcn card）：p24、圆角 12、1px border；槽位内容纵向堆叠，文字按可用宽度
// 换行并裁剪在卡片内（R27/R28）。颜色/间距/圆角全部来自 ThemeTokens。

#include "fusion/ui/components/primitives/label.hpp"

namespace fusion::ui {
	namespace detail {

		class Card final : public UIComponent {
		public:
			Card(std::wstring header,
				std::wstring title,
				std::wstring description,
				std::wstring content,
				std::wstring footer,
				const ::ui::ThemeTokens& tokens,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> headerFormat,
				ComPtr<IDWriteTextFormat> titleFormat,
				ComPtr<IDWriteTextFormat> format)
				: header_(std::move(header), [this]() { MarkContentChanged(); }),
				  title_(std::move(title), [this]() { MarkContentChanged(); }),
				  description_(std::move(description), [this]() { MarkContentChanged(); }),
				  content_(std::move(content), [this]() { MarkContentChanged(); }),
				  footer_(std::move(footer), [this]() { MarkContentChanged(); }),
				  tokens_(tokens),
				  dwriteFactory_(std::move(dwriteFactory)),
				  headerFormat_(std::move(headerFormat)),
				  titleFormat_(std::move(titleFormat)),
				  format_(std::move(format)),
				  headerStyle_(MakeTextStyleProperty(CaptureTextStyle(headerFormat_.Get(), tokens.mutedForeground), [this]() { MarkContentChanged(); })),
				  titleStyle_(MakeTextStyleProperty(CaptureTextStyle(titleFormat_.Get(), tokens.foreground), [this]() { MarkContentChanged(); })),
				  descriptionStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), tokens.mutedForeground), [this]() { MarkContentChanged(); })),
				  contentStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), tokens.foreground), [this]() { MarkContentChanged(); })),
				  footerStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), tokens.mutedForeground), [this]() { MarkContentChanged(); })),
				  header(header_),
				  title(title_),
				  description(description_),
				  content(content_),
				  footer(footer_) {
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!context) {
					return;
				}
				context->PushAxisAlignedClip(bounds_, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				prims::FillRounded(context, bounds_, tokens_.radiusXl, tokens_.card);
				prims::StrokeRounded(context, bounds_, tokens_.radiusXl, tokens_.border);
				const float pad = tokens_.cardPadding;
				const float textLeft = bounds_.left + pad;
				const float textWidth = (std::max)(0.0f, (bounds_.right - bounds_.left) - pad * 2.0f);
				float y = bounds_.top + pad;
				const float bottom = bounds_.bottom - pad;

				const auto drawSlot = [&](const Property<std::wstring>& text, IDWriteTextFormat* format,
					const TextStyle& style, const D2D1_COLOR_F& color, float gapAfter, bool wrap) {
					if (text.Get().empty() || y >= bottom) {
						return;
					}
					const float height = wrap
						? prims::WrappedTextHeight(dwriteFactory_.Get(), format, text.Get(), textWidth, style)
						: prims::TextMetrics(dwriteFactory_.Get(), format, text.Get(), textWidth).height;
					if (height <= 0.0f) {
						return;
					}
					TextStyle drawStyle = style;
					drawStyle.horizontalAlign = HorizontalAlign::Left;
					drawStyle.verticalAlign = VerticalAlign::Top;
					drawStyle.color = color;
					const float clippedHeight = (std::min)(height, (std::max)(0.0f, bottom - y));
					prims::DrawText(context, dwriteFactory_.Get(), format, D2D1::RectF(textLeft, y, textLeft + textWidth, y + clippedHeight),
						text.Get(), drawStyle, wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
					y += clippedHeight + gapAfter;
				};

				drawSlot(header_, headerFormat_.Get(), headerStyle_.Get(), tokens_.mutedForeground, 6.0f, false);
				drawSlot(title_, titleFormat_.Get(), titleStyle_.Get(), tokens_.foreground, 4.0f, false);
				drawSlot(description_, format_.Get(), descriptionStyle_.Get(), tokens_.mutedForeground, 12.0f, true);
				drawSlot(content_, format_.Get(), contentStyle_.Get(), tokens_.foreground, 12.0f, true);
				drawSlot(footer_, format_.Get(), footerStyle_.Get(), tokens_.mutedForeground, 0.0f, true);
				context->PopAxisAlignedClip();
			}

			[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F) const override {
				return CursorKind::Arrow;
			}

			Property<std::wstring>& header;
			Property<std::wstring>& title;
			Property<std::wstring>& description;
			Property<std::wstring>& content;
			Property<std::wstring>& footer;

		private:
			Property<std::wstring> header_;
			Property<std::wstring> title_;
			Property<std::wstring> description_;
			Property<std::wstring> content_;
			Property<std::wstring> footer_;
			::ui::ThemeTokens tokens_{};
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> headerFormat_;
			ComPtr<IDWriteTextFormat> titleFormat_;
			ComPtr<IDWriteTextFormat> format_;
			TextStyleProperty headerStyle_;
			TextStyleProperty titleStyle_;
			TextStyleProperty descriptionStyle_;
			TextStyleProperty contentStyle_;
			TextStyleProperty footerStyle_;
			// Card 是容器型控件：不做 hover/press 状态变化（R23 只要求状态变化有过渡）。
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_CARD_HPP
