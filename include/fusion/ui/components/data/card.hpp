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
			// ---- 三件套（R62 / 阶段 4：Component 的第一个样板）----
			struct Options {
				Property<std::wstring> header{};
				Property<std::wstring> title{};
				Property<std::wstring> description{};
				Property<std::wstring> content{};
				Property<std::wstring> footer{};
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height{};
			};

			struct Slots {};
			struct Events {};

			static constexpr bool kAcceptsChildren = true;

			template <class Context>
			Card(Options& options, Slots&, Events&, const Context& context)
				: options_(options),
				  dwriteFactory_(context.dwriteFactory),
				  header_(options.header),
				  title_(options.title),
				  description_(options.description),
				  content_(options.content),
				  footer_(options.footer),
				  header(options.header),
				  title(options.title),
				  description(options.description),
				  content(options.content),
				  footer(options.footer) {
				WireProperties();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Card(std::wstring header, std::wstring title, std::wstring description,
				std::wstring content, std::wstring footer, const ::ui::ThemeTokens& tokens,
				ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> headerFormat,
				ComPtr<IDWriteTextFormat> titleFormat, ComPtr<IDWriteTextFormat> format)
				: storage_(std::in_place),
				  options_(storage_->options),
				  tokens_(tokens),
				  dwriteFactory_(std::move(dwriteFactory)),
				  headerFormat_(std::move(headerFormat)),
				  titleFormat_(std::move(titleFormat)),
				  format_(std::move(format)),
				  header_(options_.header),
				  title_(options_.title),
				  description_(options_.description),
				  content_(options_.content),
				  footer_(options_.footer),
				  header(options_.header),
				  title(options_.title),
				  description(options_.description),
				  content(options_.content),
				  footer(options_.footer) {
				options_.header = std::move(header);
				options_.title = std::move(title);
				options_.description = std::move(description);
				options_.content = std::move(content);
				options_.footer = std::move(footer);
				SyncStyles();
				WireProperties();
			}

		public:
			// 框架引导：主题令牌与三个 format 由 facade 注入。
			void InitializeLook(const ::ui::ThemeTokens& tokens, ComPtr<IDWriteTextFormat> headerFormat,
				ComPtr<IDWriteTextFormat> titleFormat, ComPtr<IDWriteTextFormat> format) {
				tokens_ = tokens;
				headerFormat_ = std::move(headerFormat);
				titleFormat_ = std::move(titleFormat);
				format_ = std::move(format);
				SyncStyles();
			}

		private:
			void SyncStyles() {
				headerStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(headerFormat_.Get(), tokens_.mutedForeground);
				});
				titleStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(titleFormat_.Get(), tokens_.foreground);
				});
				descriptionStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), tokens_.mutedForeground);
				});
				contentStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), tokens_.foreground);
				});
				footerStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), tokens_.mutedForeground);
				});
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

		public:
			// 对外名字（必须声明在 options_/样式之后）。
			Property<std::wstring>& header;   // = options_.header
			Property<std::wstring>& title;
			Property<std::wstring>& description;
			Property<std::wstring>& content;
			Property<std::wstring>& footer;

		private:
			void WireProperties() {
				header_.AddOnDirty([this] { MarkContentChanged(); });
				title_.AddOnDirty([this] { MarkContentChanged(); });
				description_.AddOnDirty([this] { MarkContentChanged(); });
				content_.AddOnDirty([this] { MarkContentChanged(); });
				footer_.AddOnDirty([this] { MarkContentChanged(); });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Property<std::wstring>& header_;   // = options_.header
			Property<std::wstring>& title_;   // = options_.title
			Property<std::wstring>& description_;   // = options_.description
			Property<std::wstring>& content_;   // = options_.content
			Property<std::wstring>& footer_;   // = options_.footer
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
