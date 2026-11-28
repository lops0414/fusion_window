#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_AVATAR_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_AVATAR_HPP

// Avatar：圆形头像，用首字母占位（Radix Avatar）。

#include "fusion/ui/components/primitives/spinner.hpp"

namespace fusion::ui {
	namespace detail {

		class Avatar final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			struct Options {
				Property<std::wstring> initials{};
				float fontSize = 0.0f;   // 0 = 主题默认（构造期常量）
				bool bold = false;
				Property<D2D1_COLOR_F> accentColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> surfaceColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> textColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height{};
			};

			struct Slots {};
			struct Events {};

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			Avatar(Options& options, Slots&, Events&, const Context& context)
				: options_(options),
				  dwriteFactory_(context.dwriteFactory),
				  initials_(options.initials),
				  accentColor_(options.accentColor),
				  surfaceColor_(options.surfaceColor),
				  initials(options.initials),
				  textStyle(textStyle_) {
				WireProperties();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Avatar(std::wstring initials, ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& surfaceColor, const D2D1_COLOR_F& textColor)
				: storage_(std::in_place),
				  options_(storage_->options),
				  dwriteFactory_(std::move(dwriteFactory)),
				  initials_(options_.initials),
				  accentColor_(options_.accentColor),
				  surfaceColor_(options_.surfaceColor),
				  initials(options_.initials),
				  textStyle(textStyle_) {
				options_.initials = std::move(initials);
				InitializeLook(std::move(format), accentColor, surfaceColor, textColor);
				WireProperties();
			}

			void InitializeLook(ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& surfaceColor, const D2D1_COLOR_F& textColor) {
				format_ = std::move(format);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor);
				});
				if (options_.accentColor.Get().a <= 0.0f) {
					options_.accentColor.StoreSilently(accentColor);
				}
				if (options_.surfaceColor.Get().a <= 0.0f) {
					options_.surfaceColor.StoreSilently(surfaceColor);
				}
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

		private:
			void WireProperties() {
				initials_.AddOnDirty([this] { MarkContentChanged(); });
				accentColor_.AddOnDirty([this] { MarkContentChanged(); });
				surfaceColor_.AddOnDirty([this] { MarkContentChanged(); });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Property<std::wstring>& initials_;   // = options_.initials
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			Property<D2D1_COLOR_F>& accentColor_;    // = options_.accentColor
			Property<D2D1_COLOR_F>& surfaceColor_;   // = options_.surfaceColor
			TextStyleProperty textStyle_;

		public:
			// 对外名字：必须声明在 options_/textStyle_ **之后**（引用只能绑到已构造对象）。
			Property<std::wstring>& initials;   // = options_.initials
			TextStyleProperty& textStyle;       // = textStyle_
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_AVATAR_HPP
