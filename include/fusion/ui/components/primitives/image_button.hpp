#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_IMAGE_BUTTON_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_IMAGE_BUTTON_HPP

// ImageButton：带图标位的按钮。

#include "fusion/ui/components/data/image_frame.hpp"
#include "fusion/ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		// 标题栏三键的图标种类（5f-3）：Default 保留原有装饰图标；
		// Minimize/Maximize/Close 只画几何符号，供 ui::TitleBar 组合使用。
		enum class ImageButtonGlyph {
			Default,
			Minimize,
			Maximize,
			Close,
		};

		class ImageButton final : public UIComponent {
		public:
			ImageButton(std::wstring text,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				std::function<void()> onClick,
				ImageButtonGlyph glyph = ImageButtonGlyph::Default)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  horizontalAlign_(HorizontalAlign::Left, [this]() { MarkContentChanged(); }),
				  verticalAlign_(VerticalAlign::Center, [this]() { MarkContentChanged(); }),
				  glyph_(glyph),
				  onClick_(std::move(onClick)),
				  text(text_),
				  textStyle(textStyle_),
				  horizontalAlign(horizontalAlign_),
				  verticalAlign(verticalAlign_) {
				// 表面：旧硬编码是 `RoundedRect(bounds_, 12, 12)` + 1px 描边，文字内边距 6/12。
				// 图标底板、折线与圆点是图标装饰（不是表面），仍按原样硬编码。
				surface_ = SurfaceStyle::Uniform(1.0f, outlineColor, 12.0f,
					EdgeInsets{ 6.0f, 12.0f, 6.0f, 12.0f });
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Hand; }

			void Render(ID2D1DeviceContext* context) override {
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, bounds_, frame,
					PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_,
						1.0f - 0.12f * HoverProgress() - 0.08f * PressProgress()));
				DrawSurfaceBorder(context, bounds_,
					frame.Scaled(1.0f + FocusProgress(), 0.55f + 0.45f * FocusProgress()),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));
				if (glyph_ != ImageButtonGlyph::Default) {
					// 标题栏三键：只在控件内部画几何符号（不引用任何外部手绘 D2D）。
					const float cx = (bounds_.left + bounds_.right) * 0.5f;
					const float cy = (bounds_.top + bounds_.bottom) * 0.5f;
					auto* glyphBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, textStyle_->color);
					if (glyphBrush) {
						switch (glyph_) {
						case ImageButtonGlyph::Minimize:
							context->DrawLine(D2D1::Point2F(cx - 7.0f, cy), D2D1::Point2F(cx + 7.0f, cy), glyphBrush, 1.5f);
							break;
						case ImageButtonGlyph::Maximize:
							context->DrawRoundedRectangle(
								D2D1::RoundedRect(D2D1::RectF(cx - 6.0f, cy - 6.0f, cx + 6.0f, cy + 6.0f), 2.0f, 2.0f),
								glyphBrush, 1.5f);
							break;
						case ImageButtonGlyph::Close:
							context->DrawLine(D2D1::Point2F(cx - 6.0f, cy - 6.0f), D2D1::Point2F(cx + 6.0f, cy + 6.0f), glyphBrush, 1.5f);
							context->DrawLine(D2D1::Point2F(cx - 6.0f, cy + 6.0f), D2D1::Point2F(cx + 6.0f, cy - 6.0f), glyphBrush, 1.5f);
							break;
						default:
							break;
						}
					}
					return;
				}
				// 图标底板是内容装饰，保留原几何；文字区右/上/下由表面内边距推导。
				const D2D1_RECT_F inner = SurfaceViewport(bounds_, frame);
				const D2D1_RECT_F imageRect = D2D1::RectF(bounds_.left + 12.0f, bounds_.top + 8.0f, bounds_.left + 48.0f, bounds_.bottom - 8.0f);
				context->FillRoundedRectangle(D2D1::RoundedRect(imageRect, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, accentColor_, 0.25f));
				auto* accentBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, accentColor_, 0.85f);
				context->DrawLine(D2D1::Point2F(imageRect.left + 8.0f, imageRect.bottom - 10.0f), D2D1::Point2F(imageRect.left + 18.0f, imageRect.top + 16.0f), accentBrush, 2.0f);
				context->DrawLine(D2D1::Point2F(imageRect.left + 18.0f, imageRect.top + 16.0f), D2D1::Point2F(imageRect.right - 8.0f, imageRect.bottom - 12.0f), accentBrush, 2.0f);
				context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(imageRect.right - 12.0f, imageRect.top + 12.0f), 4.0f, 4.0f), accentBrush);
				const D2D1_RECT_F textRect = D2D1::RectF(imageRect.right + 12.0f, inner.top, inner.right, inner.bottom);
				TextStyle effectiveStyle = textStyle_;
				effectiveStyle.horizontalAlign = horizontalAlign_;
				effectiveStyle.verticalAlign = verticalAlign_;
				effectiveStyle.color = textStyle_->color;
				auto* layout = layoutCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), text_.Get(), textRect.right - textRect.left, textRect.bottom - textRect.top, &effectiveStyle);
				auto* styledBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, effectiveStyle.color);
				if (layout) {
					context->DrawTextLayout(D2D1::Point2F(textRect.left, textRect.top), layout, styledBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); }
			void OnPointerUp(D2D1_POINT_2F point) override {
				bool shouldFire = pressed_ && !ConsumeClickSuppression() && ContainsPoint(point);
				UIComponent::OnPointerUp(point);
				if (shouldFire && onClick_) {
					onClick_();
				}
			}
			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if ((key == VK_SPACE || key == VK_RETURN) && onClick_) {
					onClick_();
				}
			}

			Property<std::wstring>& text;
			TextStyleProperty& textStyle;
			Property<HorizontalAlign>& horizontalAlign;
			Property<VerticalAlign>& verticalAlign;

		private:
			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty accentColor_;
			ColorProperty outlineColor_;
			TextStyleProperty textStyle_;
			std::function<void()> onClick_;
			ImageButtonGlyph glyph_ = ImageButtonGlyph::Default;
			Property<HorizontalAlign> horizontalAlign_;
			Property<VerticalAlign> verticalAlign_;
			mutable TextLayoutCache layoutCache_;
			// 表面样式（外框/圆角/内边距）。公开入口见 SetSurfaceStyle。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 12.0f,
				EdgeInsets{ 6.0f, 12.0f, 6.0f, 12.0f });

		public:
			// 逐边/逐角定制入口：控件外框不再硬编码。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};


	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_IMAGE_BUTTON_HPP
