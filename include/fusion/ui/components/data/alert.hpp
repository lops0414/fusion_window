#ifndef FUSION_UI_COMPONENTS_DATA_ALERT_HPP
#define FUSION_UI_COMPONENTS_DATA_ALERT_HPP

// Alert：四语义提示条（shadcn alert：info / success / warning / destructive）。
//
// 规格：variant 标题/描述 + 关闭按钮；出现 120ms 淡入（R23 AnimateSlot），
// 关闭 120ms 淡出后隐藏。颜色只从 ThemeTokens 派生（R18：禁止 #RRGGBB）。
// 说明：ThemeTokens 没有 success/warning 角色，因此这两个语义用 token 混合出的
// 中性/警示色 + 不同图标形状表达，绝不引入写死颜色。

#include "fusion/ui/components/primitives/label.hpp"

namespace fusion::ui {
	namespace detail {

		enum class AlertVariant {
			Info = 0,
			Success = 1,
			Warning = 2,
			Destructive = 3,
		};

		[[nodiscard]] inline const wchar_t* AlertVariantName(AlertVariant variant) {
			switch (variant) {
			case AlertVariant::Info: return L"info";
			case AlertVariant::Success: return L"success";
			case AlertVariant::Warning: return L"warning";
			case AlertVariant::Destructive: return L"destructive";
			}
			return L"info";
		}

		struct AlertPalette {
			D2D1_COLOR_F accent{};
			D2D1_COLOR_F fill{};
			D2D1_COLOR_F border{};
			D2D1_COLOR_F title{};
			D2D1_COLOR_F description{};
		};

		[[nodiscard]] inline AlertPalette MakeAlertPalette(AlertVariant variant, const ::ui::ThemeTokens& tokens) {
			AlertPalette palette;
			palette.description = tokens.mutedForeground;
			switch (variant) {
			case AlertVariant::Success: {
				palette.accent = prims::Mix(tokens.primary, tokens.mutedForeground, 0.55f);
				palette.fill = prims::Mix(palette.accent, tokens.background, 0.94f);
				palette.border = prims::Mix(palette.accent, tokens.border, 0.45f);
				palette.title = tokens.foreground;
				break;
			}
			case AlertVariant::Warning: {
				palette.accent = prims::Mix(tokens.destructive, tokens.mutedForeground, 0.55f);
				palette.fill = prims::Mix(palette.accent, tokens.background, 0.93f);
				palette.border = prims::Mix(palette.accent, tokens.border, 0.40f);
				palette.title = tokens.foreground;
				break;
			}
			case AlertVariant::Destructive: {
				palette.accent = tokens.destructive;
				palette.fill = prims::Mix(tokens.destructive, tokens.background, 0.93f);
				palette.border = prims::Mix(tokens.destructive, tokens.border, 0.30f);
				palette.title = tokens.destructive;
				palette.description = prims::Mix(tokens.destructive, tokens.foreground, 0.25f);
				break;
			}
			case AlertVariant::Info:
			default: {
				palette.accent = tokens.primary;
				palette.fill = prims::Mix(tokens.primary, tokens.background, 0.955f);
				palette.border = prims::Mix(tokens.primary, tokens.border, 0.30f);
				palette.title = tokens.foreground;
				break;
			}
			}
			return palette;
		}

		class Alert final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			struct Options {
				Property<std::wstring> title{};
				Property<std::wstring> description{};
				Property<AlertVariant> variant{ AlertVariant::Info };
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height{};
			};

			struct Slots {};
			struct Events { ::ui::Signal<> close; };

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			Alert(Options& options, Slots&, Events& events, const Context& context)
				: storage_(std::nullopt),
				  options_(options),
				  events_(events),
				  dwriteFactory_(context.dwriteFactory),
				  title_(options.title),
				  description_(options.description),
				  variant_(options.variant),
				  title(options.title),
				  description(options.description),
				  variant(options.variant) {
				// 关闭按钮 → Events 信号（旧构造是由 facade 传 std::function 进来）。
				onClose_ = [this]() { events_.close.Emit(); };
				WireProperties();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Alert(std::wstring title, std::wstring description, AlertVariant variant,
				const ::ui::ThemeTokens& tokens, ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> titleFormat, ComPtr<IDWriteTextFormat> format,
				std::function<void()> onClose)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(storage_->events),
				  tokens_(tokens),
				  dwriteFactory_(std::move(dwriteFactory)),
				  titleFormat_(std::move(titleFormat)),
				  format_(std::move(format)),
				  title_(options_.title),
				  description_(options_.description),
				  variant_(options_.variant),
				  title(options_.title),
				  description(options_.description),
				  variant(options_.variant),
				  onClose_(std::move(onClose)) {
				options_.title = std::move(title);
				options_.description = std::move(description);
				options_.variant.StoreSilently(variant);
				titleStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(titleFormat_.Get(), tokens.foreground);
				});
				descriptionStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), tokens.mutedForeground);
				});
				WireProperties();
			}

			// 框架引导：tokens 与两个 format 由 facade 注入，派生两个 TextStyle。
			void InitializeLook(const ::ui::ThemeTokens& tokens, ComPtr<IDWriteTextFormat> titleFormat,
				ComPtr<IDWriteTextFormat> format) {
				tokens_ = tokens;
				titleFormat_ = std::move(titleFormat);
				format_ = std::move(format);
				titleStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(titleFormat_.Get(), tokens_.foreground);
				});
				descriptionStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), tokens_.mutedForeground);
				});
			}

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"appear", 0.0f);
				RegisterAnimationSlot(L"close", 0.0f);
				RegisterAnimationSlot(L"closeHover", 0.0f);
				AnimateSlot(L"appear", 1.0f, 0.12);
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!context || closed_) {
					return;
				}
				const AlertPalette palette = MakeAlertPalette(variant_.Get(), tokens_);
				const float appear = AnimationSlotValue(L"appear", 1.0f);
				const float closing = AnimationSlotValue(L"close", 0.0f);
				const float alpha = appear * (1.0f - closing);
				if (closing >= 0.999f) {
					FinishClose();
					return;
				}
				context->PushAxisAlignedClip(bounds_, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				prims::FillRounded(context, bounds_, 8.0f, palette.fill, alpha);
				prims::StrokeRounded(context, bounds_, 8.0f, palette.border, alpha);
				const float pad = 16.0f;
				const D2D1_RECT_F iconRect = D2D1::RectF(bounds_.left + pad, bounds_.top + pad, bounds_.left + pad + 20.0f, bounds_.top + pad + 20.0f);
				DrawIcon(context, iconRect, palette.accent, alpha);
				const float textLeft = iconRect.right + 12.0f;
				const float textRight = bounds_.right - pad - 24.0f;
				float y = bounds_.top + pad;
				const float titleHeight = title_.Get().empty() ? 0.0f
					: prims::TextMetrics(dwriteFactory_.Get(), titleFormat_.Get(), title_.Get(), (std::max)(0.0f, textRight - textLeft)).height;
				if (titleHeight > 0.0f) {
					TextStyle style = titleStyle_.Get();
					style.horizontalAlign = HorizontalAlign::Left;
					style.verticalAlign = VerticalAlign::Top;
					style.color = prims::WithAlpha(palette.title, alpha);
					prims::DrawText(context, dwriteFactory_.Get(), titleFormat_.Get(),
						D2D1::RectF(textLeft, y, textRight, y + titleHeight), title_.Get(), style);
					y += titleHeight + 2.0f;
				}
				if (!description_.Get().empty()) {
					const float descriptionHeight = prims::WrappedTextHeight(dwriteFactory_.Get(), format_.Get(),
						description_.Get(), (std::max)(0.0f, textRight - textLeft), descriptionStyle_.Get());
					if (descriptionHeight > 0.0f) {
						TextStyle style = descriptionStyle_.Get();
						style.horizontalAlign = HorizontalAlign::Left;
						style.verticalAlign = VerticalAlign::Top;
						style.color = prims::WithAlpha(palette.description, alpha);
						prims::DrawText(context, dwriteFactory_.Get(), format_.Get(),
							D2D1::RectF(textLeft, y, textRight, y + descriptionHeight), description_.Get(), style, DWRITE_WORD_WRAPPING_WRAP);
					}
				}
				// 关闭按钮：右上角 24×24 命中区，hover 90ms。
				const D2D1_RECT_F closeRect = CloseRect();
				const float hover = AnimationSlotValue(L"closeHover", 0.0f);
				if (hover > 0.001f) {
					prims::FillRounded(context, closeRect, 4.0f, palette.accent, 0.10f * hover * alpha);
				}
				auto* closeBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
					prims::WithAlpha(palette.description, alpha * (0.75f + 0.25f * hover)));
				const float cx = (closeRect.left + closeRect.right) * 0.5f;
				const float cy = (closeRect.top + closeRect.bottom) * 0.5f;
				context->DrawLine(D2D1::Point2F(cx - 4.0f, cy - 4.0f), D2D1::Point2F(cx + 4.0f, cy + 4.0f), closeBrush, 1.2f);
				context->DrawLine(D2D1::Point2F(cx + 4.0f, cy - 4.0f), D2D1::Point2F(cx - 4.0f, cy + 4.0f), closeBrush, 1.2f);
				context->PopAxisAlignedClip();
			}

			[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F point) const override {
				return prims::HitRect(CloseRect(), LocalPoint(point)) ? CursorKind::Hand : CursorKind::Arrow;
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				const bool over = prims::HitRect(CloseRect(), LocalPoint(point));
				if (over != closeHovered_) {
					closeHovered_ = over;
					AnimateSlot(L"closeHover", over ? 1.0f : 0.0f, 0.09);
				}
			}

			void OnPointerHover(D2D1_POINT_2F point) override {
				OnPointerMove(point);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				const bool shouldClose = pressed_ && !ConsumeClickSuppression() && prims::HitRect(CloseRect(), LocalPoint(point));
				UIComponent::OnPointerUp(point);
				if (shouldClose) {
					close();
				}
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_ESCAPE) {
					close();
				}
			}

			// 动作（R29 边界）：开始 120ms 关闭过渡；渲染在过渡结束后真正隐藏并回调。
			void close() {
				if (closed_ || closing_) {
					return;
				}
				closing_ = true;
				AnimateSlot(L"close", 1.0f, 0.12);
				if (AnimationSlotValue(L"close", 0.0f) >= 0.999f) {
					FinishClose();
				}
			}

			[[nodiscard]] bool Closing() const { return closing_; }

			[[nodiscard]] D2D1_RECT_F CloseRect() const {
				return D2D1::RectF(bounds_.right - 32.0f, bounds_.top + 8.0f, bounds_.right - 8.0f, bounds_.top + 32.0f);
			}

			Property<std::wstring>& title;
			Property<std::wstring>& description;
			Property<AlertVariant>& variant;

		private:
			void FinishClose() {
				if (closed_) {
					return;
				}
				closed_ = true;
				visible = false;
				if (onClose_) {
					onClose_();
				}
			}

			void DrawIcon(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, const D2D1_COLOR_F& color, float alpha) {
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, prims::WithAlpha(color, alpha));
				const float cx = (rect.left + rect.right) * 0.5f;
				const float cy = (rect.top + rect.bottom) * 0.5f;
				switch (variant_.Get()) {
				case AlertVariant::Success: {
					context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 9.0f, 9.0f), brush, 1.4f);
					context->DrawLine(D2D1::Point2F(cx - 4.0f, cy), D2D1::Point2F(cx - 1.0f, cy + 3.0f), brush, 1.6f);
					context->DrawLine(D2D1::Point2F(cx - 1.0f, cy + 3.0f), D2D1::Point2F(cx + 4.5f, cy - 3.5f), brush, 1.6f);
					break;
				}
				case AlertVariant::Warning: {
					const D2D1_POINT_2F a{ cx, rect.top + 1.0f };
					const D2D1_POINT_2F b{ rect.right - 1.0f, rect.bottom - 2.0f };
					const D2D1_POINT_2F c{ rect.left + 1.0f, rect.bottom - 2.0f };
					context->DrawLine(a, b, brush, 1.4f);
					context->DrawLine(b, c, brush, 1.4f);
					context->DrawLine(c, a, brush, 1.4f);
					context->DrawLine(D2D1::Point2F(cx, cy - 2.0f), D2D1::Point2F(cx, cy + 2.0f), brush, 1.4f);
					context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 5.0f), 0.9f, 0.9f), brush);
					break;
				}
				case AlertVariant::Destructive: {
					context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 9.0f, 9.0f), brush, 1.4f);
					context->DrawLine(D2D1::Point2F(cx - 3.5f, cy - 3.5f), D2D1::Point2F(cx + 3.5f, cy + 3.5f), brush, 1.5f);
					context->DrawLine(D2D1::Point2F(cx + 3.5f, cy - 3.5f), D2D1::Point2F(cx - 3.5f, cy + 3.5f), brush, 1.5f);
					break;
				}
				case AlertVariant::Info:
				default: {
					context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 9.0f, 9.0f), brush, 1.4f);
					context->DrawLine(D2D1::Point2F(cx, cy - 1.0f), D2D1::Point2F(cx, cy + 4.0f), brush, 1.5f);
					context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy - 4.5f), 0.9f, 0.9f), brush);
					break;
				}
				}
			}

			void WireProperties() {
				title_.AddOnDirty([this] { MarkContentChanged(); });
				description_.AddOnDirty([this] { MarkContentChanged(); });
				variant_.AddOnDirty([this] { MarkContentChanged(); });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Events& events_;
			Property<std::wstring>& title_;          // = options_.title
			Property<std::wstring>& description_;    // = options_.description
			Property<AlertVariant>& variant_;        // = options_.variant
			::ui::ThemeTokens tokens_{};
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> titleFormat_;
			ComPtr<IDWriteTextFormat> format_;
			TextStyleProperty titleStyle_;
			TextStyleProperty descriptionStyle_;
			std::function<void()> onClose_;
			bool closeHovered_ = false;
			bool closing_ = false;
			bool closed_ = false;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_ALERT_HPP
