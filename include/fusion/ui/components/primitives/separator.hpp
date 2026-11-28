#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_SEPARATOR_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_SEPARATOR_HPP

// Separator：1px 分隔线，可选居中标签（Radix Separator）。

#include "fusion/ui/components/primitives/badge.hpp"

namespace fusion::ui {
	namespace detail {

		class Separator final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）：Options 是唯一存储，构造期常量保持裸值 ----
			struct Options {
				Property<std::wstring> label{};
				// a == 0 → 跟随主题 border 色。
				Property<D2D1_COLOR_F> outlineColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Size width{};    // R62 一等尺寸
				Size height{};
			};

			struct Slots {};
			struct Events {};

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			Separator(Options& options, Slots&, Events&, const Context& context)
				: options_(options),
				  label_(options.label),
				  dwriteFactory_(context.dwriteFactory),
				  outlineColor_(options.outlineColor),
				  textStyle_(),
				  label(options.label),
				  textStyle(textStyle_) {
				WireProperties();
			}

			// 框架引导（facade 构造后立刻调一次）：format 依赖 WidgetContext 的 FontRegistry。
			void InitializeLook(ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& mutedTextColor) {
				format_ = std::move(format);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), mutedTextColor);
				});
				if (options_.outlineColor.Get().a <= 0.0f) {
					options_.outlineColor.StoreSilently(outlineColor);
				}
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

		private:
			void WireProperties() {
				label_.AddOnDirty([this] { MarkContentChanged(); });
				options_.outlineColor.AddOnDirty([this] { MarkContentChanged(); });
			}

			Options& options_;
			Property<std::wstring>& label_;      // = options_.label
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			Property<D2D1_COLOR_F>& outlineColor_;   // = options_.outlineColor
			TextStyleProperty textStyle_;   // 派生：format + mutedForeground 合成

		public:
			// 对外名字（与改造前同形）。
			Property<std::wstring>& label;      // = options_.label
			TextStyleProperty& textStyle;       // = textStyle_
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_SEPARATOR_HPP
