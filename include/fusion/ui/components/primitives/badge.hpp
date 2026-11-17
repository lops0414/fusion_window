#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_BADGE_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_BADGE_HPP

// Badge：Radix 风格的胶囊徽标（accent 浅底 + accent 文字）。

#include "fusion/ui/components/data/text_layout_cache.hpp"
#include "fusion/ui/components/primitives/switch_toggle.hpp"
#include "fusion/ui/core/surface_style.hpp"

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
				// 胶囊徽标：1px 描边、颜色跟随 accentColor；圆角半径由半高决定（见 Render）。
				surface_ = SurfaceStyle::Uniform(1.0f, accentColor, 12.0f,
					EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
			}

			void Render(ID2D1DeviceContext* context) override {
				const float height = bounds_.bottom - bounds_.top;
				const float pill = height * 0.5f;
				// 胶囊语义：圆角半径始终取半高（旧实现也是 height * 0.5），
				// 这样默认外观不依赖调用方传进来的高度；边框宽度/内边距仍由 SurfaceStyle 管。
				SurfaceStyle frame = surface_;
				frame.radius = CornerRadius{ pill, pill, pill, pill };
				SyncSurfaceColor(frame, accentColor_);
				FillSurface(context, bounds_, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, accentColor_, 0.12f));
				auto* outlineBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 1.0f);
				DrawSurfaceBorder(context, bounds_, frame.Scaled(1.0f, 0.35f), outlineBrush);
				TextStyle effectiveStyle = textStyle_.Get();
				effectiveStyle.horizontalAlign = HorizontalAlign::Center;
				effectiveStyle.verticalAlign = VerticalAlign::Center;
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, accentColor_),
					text_.Get(), SurfaceViewport(bounds_, frame), &effectiveStyle);
			}

			// 内容尺寸：胶囊 = 文本宽 + 左右留白 24，高 >= 22（Flow/Grid 测量要用）。
			[[nodiscard]] D2D1_SIZE_F ContentSize(float width) const override {
				const std::wstring& content = text_.Get();
				if (!dwriteFactory_ || !format_ || content.empty()) {
					return D2D1::SizeF(0.0f, 0.0f);
				}
				const float layoutWidth = width > 0.0f ? width : 4096.0f;
				auto* layout = measureCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), content,
					layoutWidth, 4096.0f, &textStyle_.Get(), {},
					DWRITE_WORD_WRAPPING_NO_WRAP);
				if (layout == nullptr) {
					return D2D1::SizeF(0.0f, 0.0f);
				}
				DWRITE_TEXT_METRICS metrics{};
				if (FAILED(layout->GetMetrics(&metrics))) {
					return D2D1::SizeF(0.0f, 0.0f);
				}
				return D2D1::SizeF(metrics.widthIncludingTrailingWhitespace + 24.0f,
					(std::max)(22.0f, metrics.height));
			}

			Property<std::wstring>& text;
			TextStyleProperty& textStyle;

		private:
			mutable TextLayoutCache measureCache_;
			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty accentColor_;
			TextStyleProperty textStyle_;
			// 表面样式（边框/圆角/内边距）；逐边定制入口见 SetSurfaceStyle。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 12.0f,
				EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });

		public:
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_BADGE_HPP
