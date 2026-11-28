#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_LABEL_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_LABEL_HPP

// Label：表单标签（shadcn label）。
//
// 规格：text + htmlFor 语义；禁用时变灰；hover 90ms 只改视觉（R23）。
// 颜色/圆角/间距全部来自 WidgetContext.tokens（R18/R19），字体走 FontSpec（R16）。
//
// 本文件同时是 P0 primitives 的公共绘制小工具落点（prims 命名空间）：
// Label/Kbd/Skeleton/Empty/Alert/Toast/Tooltip/Card/Pagination/Breadcrumb 共享
// 同一套"圆角填充 / 描边 / 文本测量 / 颜色混合"实现，避免每个控件各写一份。
// 这些工具只做纯绘制，不引入新的状态或布局。

#include "fusion/ui/components/data/text_layout_cache.hpp"
#include "fusion/ui/core/ui_component.hpp"
#include "fusion/ui/theme/theme.hpp"


namespace fusion::ui {
	namespace detail {

		// ------------------------------------------------------------------
		// P0 primitives 共享绘制工具（tokens-only；不硬编码任何颜色/字体）
		// ------------------------------------------------------------------
		namespace prims {

			[[nodiscard]] inline D2D1_COLOR_F Mix(const D2D1_COLOR_F& from, const D2D1_COLOR_F& to, float t) {
				const float amount = (std::clamp)(t, 0.0f, 1.0f);
				return D2D1::ColorF(
					from.r + (to.r - from.r) * amount,
					from.g + (to.g - from.g) * amount,
					from.b + (to.b - from.b) * amount,
					from.a + (to.a - from.a) * amount);
			}

			[[nodiscard]] inline D2D1_COLOR_F WithAlpha(D2D1_COLOR_F color, float alpha) {
				color.a = (std::clamp)(alpha, 0.0f, 1.0f);
				return color;
			}

			[[nodiscard]] inline D2D1_RECT_F Inset(const D2D1_RECT_F& rect, float dx, float dy) {
				return D2D1::RectF(rect.left + dx, rect.top + dy, rect.right - dx, rect.bottom - dy);
			}

			[[nodiscard]] inline D2D1_RECT_F Inset(const D2D1_RECT_F& rect, float left, float top, float right, float bottom) {
				return D2D1::RectF(rect.left + left, rect.top + top, rect.right - right, rect.bottom - bottom);
			}

			inline void FillRounded(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius,
				const D2D1_COLOR_F& color, float alpha = 1.0f, SharedBrushSlot slot = SharedBrushSlot::Primary) {
				if (!context || rect.right <= rect.left || rect.bottom <= rect.top) {
					return;
				}
				const float r = (std::max)(0.0f, radius);
				auto* brush = PrepareSharedBrush(context, slot, color, alpha);
				if (!brush) {
					return;
				}
				if (r > 0.0f) {
					context->FillRoundedRectangle(D2D1::RoundedRect(rect, r, r), brush);
				}
				else {
					context->FillRectangle(rect, brush);
				}
			}

			inline void StrokeRounded(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius,
				const D2D1_COLOR_F& color, float alpha = 1.0f, float width = 1.0f,
				SharedBrushSlot slot = SharedBrushSlot::Secondary) {
				if (!context || rect.right <= rect.left || rect.bottom <= rect.top || width <= 0.0f) {
					return;
				}
				auto* brush = PrepareSharedBrush(context, slot, color, alpha);
				if (!brush) {
					return;
				}
				const float r = (std::max)(0.0f, radius);
				const float half = width * 0.5f;
				const D2D1_RECT_F stroke = D2D1::RectF(rect.left + half, rect.top + half, rect.right - half, rect.bottom - half);
				if (r > 0.0f) {
					context->DrawRoundedRectangle(D2D1::RoundedRect(stroke, (std::max)(0.0f, r - half), (std::max)(0.0f, r - half)),
						brush, width);
				}
				else {
					context->DrawRectangle(stroke, brush, width);
				}
			}

			[[nodiscard]] inline float TextWidth(IDWriteFactory* factory, IDWriteTextFormat* format, std::wstring_view text) {
				return MeasureTextWidth(factory, format, text);
			}

			[[nodiscard]] inline bool HitRect(const D2D1_RECT_F& rect, D2D1_POINT_2F point) {
				return point.x >= rect.left && point.x <= rect.right && point.y >= rect.top && point.y <= rect.bottom;
			}

			[[nodiscard]] inline DWRITE_TEXT_METRICS TextMetrics(IDWriteFactory* factory, IDWriteTextFormat* format,
				std::wstring_view text, float width, DWRITE_WORD_WRAPPING wrapping = DWRITE_WORD_WRAPPING_NO_WRAP,
				const TextStyle* style = nullptr) {
				DWRITE_TEXT_METRICS metrics = MeasureTextMetrics(factory, format, text, style, wrapping);
				(void)width;
				return metrics;
			}

			inline void DrawText(ID2D1DeviceContext* context, IDWriteFactory* factory, IDWriteTextFormat* format,
				const D2D1_RECT_F& rect, std::wstring_view text, const TextStyle& style,
				DWRITE_WORD_WRAPPING wrapping = DWRITE_WORD_WRAPPING_NO_WRAP) {
				if (!context || !format || rect.right <= rect.left || rect.bottom <= rect.top) {
					return;
				}
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, style.color);
				DrawStyledText(context, factory, format, brush, text, rect, &style, {}, wrapping);
			}

			// 把一段文本按可用宽度排版并返回外接高度（用于 Card/Empty/Alert 的纵向堆叠）。
			[[nodiscard]] inline float WrappedTextHeight(IDWriteFactory* factory, IDWriteTextFormat* format,
				std::wstring_view text, float width, const TextStyle& style) {
				if (text.empty() || width <= 0.0f || !factory || !format) {
					return 0.0f;
				}
				auto layout = CreateTextLayout(factory, format, text, width, 4096.0f);
				if (!layout) {
					return 0.0f;
				}
				ApplyTextStyleToLayout(layout.Get(), style, DWRITE_TEXT_RANGE{ 0, static_cast<UINT32>(text.size()) });
				layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
				DWRITE_TEXT_METRICS metrics{};
				layout->GetMetrics(&metrics);
				return metrics.height;
			}
		} // namespace prims

		// ------------------------------------------------------------------
		// Label
		// ------------------------------------------------------------------
		class Label final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			struct Options {
				Property<std::wstring> text{};
				Property<std::wstring> htmlFor{};
				Property<bool> disabled{ false };
				float fontSize = 14.0f;   // 构造期常量
				// a == 0 → 跟随主题（foreground / mutedForeground）
				Property<D2D1_COLOR_F> textColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> disabledColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height{};
			};

			struct Slots {};
			struct Events { ::ui::Signal<> activate; };

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			Label(Options& options, Slots&, Events& events, const Context& context)
				: storage_(std::nullopt),
				  options_(options),
				  events_(events),
				  dwriteFactory_(context.dwriteFactory),
				  text_(options.text),
				  htmlFor_(options.htmlFor),
				  textColor_(options.textColor),
				  disabledColor_(options.disabledColor),
				  text(options.text),
				  htmlFor(options.htmlFor),
				  textStyle(textStyle_) {
				WireProperties();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Label(std::wstring text, std::wstring htmlFor, ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& disabledColor)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(storage_->events),
				  dwriteFactory_(std::move(dwriteFactory)),
				  text_(options_.text),
				  htmlFor_(options_.htmlFor),
				  textColor_(options_.textColor),
				  disabledColor_(options_.disabledColor),
				  text(options_.text),
				  htmlFor(options_.htmlFor),
				  textStyle(textStyle_) {
				options_.text = std::move(text);
				options_.htmlFor = std::move(htmlFor);
				InitializeLook(std::move(format), textColor, disabledColor);
				WireProperties();
			}

			// 框架引导：format 与主题色由 facade 解析后注入。
			void InitializeLook(ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& disabledColor) {
				format_ = std::move(format);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor);
				});
				if (options_.textColor.Get().a <= 0.0f) {
					options_.textColor.StoreSilently(textColor);
				}
				if (options_.disabledColor.Get().a <= 0.0f) {
					options_.disabledColor.StoreSilently(disabledColor);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!context || text_.Get().empty() || !format_) {
					return;
				}
				const float hover = HoverProgress();
				D2D1_COLOR_F color = enabled_ ? textColor_ : disabledColor_;
				// 90ms hover 过渡：只改文字透明度，不动布局（R23）。
				const float alpha = enabled_ ? (0.90f + 0.10f * hover) : 0.55f;
				TextStyle style = textStyle_.Get();
				style.color = prims::WithAlpha(color, alpha);
				style.horizontalAlign = HorizontalAlign::Left;
				style.verticalAlign = VerticalAlign::Center;
				const D2D1_RECT_F textRect = prims::Inset(bounds_, 0.0f, 0.0f, 0.0f, 0.0f);
				prims::DrawText(context, dwriteFactory_.Get(), format_.Get(), textRect, text_.Get(), style);
			}

			[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F) const override {
				return enabled_ && onActivate_ ? CursorKind::Hand : CursorKind::Arrow;
			}

			void OnHover(bool hovered) override {
				hovered_ = hovered;
				Animate(hoverAnimation_, hovered ? 1.0f : 0.0f, 0.09);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				const bool shouldFire = pressed_ && !ConsumeClickSuppression() && enabled_ && ContainsPoint(point) && onActivate_;
				UIComponent::OnPointerUp(point);
				if (shouldFire) {
					onActivate_();
				}
			}

			void SetActivateSink(std::function<void()> sink) { onActivate_ = std::move(sink); }

			Property<std::wstring>& text;
			Property<std::wstring>& htmlFor;
			TextStyleProperty& textStyle;

		private:
			void WireProperties() {
				text_.AddOnDirty([this] { MarkContentChanged(); });
				htmlFor_.AddOnDirty([this] { MarkContentChanged(); });
				options_.disabled.AddOnDirty([this] {
					enabled = !options_.disabled.Get();
					MarkContentChanged();
				});
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Events& events_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			Property<std::wstring>& text_;                 // = options_.text
			Property<std::wstring>& htmlFor_;              // = options_.htmlFor
			Property<D2D1_COLOR_F>& textColor_;            // = options_.textColor
			Property<D2D1_COLOR_F>& disabledColor_;        // = options_.disabledColor
			TextStyleProperty textStyle_;
			std::function<void()> onActivate_;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_LABEL_HPP
