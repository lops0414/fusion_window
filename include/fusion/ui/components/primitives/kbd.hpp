#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_KBD_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_KBD_HPP

// Kbd：键盘按键提示（shadcn kbd）。
//
// 规格：h20、px6、圆角 4、muted 底、mono 字体（FontSpec 回退链，不写死 Segoe UI）；
// hover 仅 90ms 颜色/透明度过渡（R23），不参与布局。
//
// 依赖 label.hpp 里的 prims 绘制工具（P0 primitives 公共实现）。

#include "fusion/ui/components/primitives/label.hpp"

namespace fusion::ui {
	namespace detail {

		class Kbd final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			struct Options {
				Property<std::wstring> text{};
				float fontSize = 12.0f;   // 构造期常量
				// a == 0 → 跟随主题（muted / border / mutedForeground）
				Property<D2D1_COLOR_F> background{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> border{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> textColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height{};
			};

			struct Slots {};
			struct Events {};

			static constexpr bool kAcceptsChildren = false;

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Kbd(std::wstring text, ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& background, const D2D1_COLOR_F& border, const D2D1_COLOR_F& textColor)
				: storage_(std::in_place),
				  options_(storage_->options),
				  dwriteFactory_(std::move(dwriteFactory)),
				  text_(options_.text),
				  background_(options_.background),
				  border_(options_.border),
				  text(options_.text),
				  textStyle(textStyle_) {
				options_.text = std::move(text);
				InitializeLook(std::move(format), background, border, textColor);
				WireProperties();
			}

			template <class Context>
			Kbd(Options& options, Slots&, Events&, const Context& context)
				: options_(options),
				  dwriteFactory_(context.dwriteFactory),
				  text_(options.text),
				  background_(options.background),
				  border_(options.border),
				  text(options.text),
				  textStyle(textStyle_) {
				WireProperties();
			}

			// 框架引导：format 与主题色由 facade 解析后注入。
			void InitializeLook(ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& background,
				const D2D1_COLOR_F& border, const D2D1_COLOR_F& textColor) {
				format_ = std::move(format);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor);
				});
				if (options_.background.Get().a <= 0.0f) {
					options_.background.StoreSilently(background);
				}
				if (options_.border.Get().a <= 0.0f) {
					options_.border.StoreSilently(border);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!context || text_.Get().empty() || !format_) {
					return;
				}
				const float hover = HoverProgress();
				// muted 底；hover 加深 4%（只改视觉，几何不变）。
				const D2D1_COLOR_F fill = prims::Mix(background_, textStyle_->color, 0.04f + 0.04f * hover);
				prims::FillRounded(context, bounds_, 4.0f, fill, enabled_ ? 1.0f : 0.55f);
				prims::StrokeRounded(context, bounds_, 4.0f, border_, enabled_ ? 1.0f : 0.45f);
				const D2D1_RECT_F textRect = prims::Inset(bounds_, 6.0f, 0.0f, 6.0f, 0.0f);
				TextStyle style = textStyle_.Get();
				style.horizontalAlign = HorizontalAlign::Center;
				style.verticalAlign = VerticalAlign::Center;
				style.color = prims::WithAlpha(style.color, enabled_ ? 1.0f : 0.55f);
				prims::DrawText(context, dwriteFactory_.Get(), format_.Get(), textRect, text_.Get(), style);
			}

			[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F) const override {
				return CursorKind::Arrow;
			}

			void OnHover(bool hovered) override {
				hovered_ = hovered;
				Animate(hoverAnimation_, hovered ? 1.0f : 0.0f, 0.09);
			}

			Property<std::wstring>& text;
			TextStyleProperty& textStyle;

		private:
			void WireProperties() {
				text_.AddOnDirty([this] { MarkContentChanged(); });
				background_.AddOnDirty([this] { MarkContentChanged(); });
				border_.AddOnDirty([this] { MarkContentChanged(); });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Property<std::wstring>& text_;              // = options_.text
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			Property<D2D1_COLOR_F>& background_;        // = options_.background
			Property<D2D1_COLOR_F>& border_;            // = options_.border
			TextStyleProperty textStyle_;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_KBD_HPP
