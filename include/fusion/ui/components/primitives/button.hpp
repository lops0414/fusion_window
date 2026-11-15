#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_BUTTON_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_BUTTON_HPP

// Button：primary/secondary 两种视觉。

#include "fusion/ui/components/data/scroll_surface.hpp"
#include "fusion/ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class Button final : public UIComponent {
		public:
			Button(std::wstring text,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& primaryFillColor,
				const D2D1_COLOR_F& secondaryFillColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				std::function<void()> onClick,
				bool primary)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  primaryFillColor_(MakeColorProperty(primaryFillColor, [this]() { MarkContentChanged(); })),
				  secondaryFillColor_(MakeColorProperty(secondaryFillColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  horizontalAlign_(HorizontalAlign::Center, [this]() { MarkContentChanged(); }),
				  verticalAlign_(VerticalAlign::Center, [this]() { MarkContentChanged(); }),
				  textPaddingX_(14.0f, [this]() { MarkContentChanged(); }),
				  textPaddingY_(6.0f, [this]() { MarkContentChanged(); }),
				  onClick_(std::move(onClick)),
				  primary_(primary),
				  text(text_),
				  textStyle(textStyle_),
				  horizontalAlign(horizontalAlign_),
				  verticalAlign(verticalAlign_),
				  textPaddingX(textPaddingX_),
				  textPaddingY(textPaddingY_) {
				// 以前这里硬编码 `RoundedRect(bounds_, 12, 12)` 与 14/6 内边距；
				// 现在统一成一份 SurfaceStyle（四边同宽同色可跟随属性，见 SyncSurfaceColor）。
				surface_ = SurfaceStyle::Uniform(1.0f, outlineColor, 12.0f,
					EdgeInsets{ 6.0f, 14.0f, 6.0f, 14.0f });
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Hand; }

			// 8b：按钮内容实际尺寸 = 文本排版尺寸 + 内边距 + 1px 边框（不读 preferred）。
			// 布局默认高度仍由 facade 的 InitPreferredHeight 决定，保持 v1 视觉基线；
			// 需要自适应时读 facade.ContentSize()。
			[[nodiscard]] D2D1_SIZE_F ContentSize(float availableWidth) const override {
				(void)availableWidth;
				if (!format_ || text_.Get().empty()) {
					return D2D1::SizeF(0.0f, 0.0f);
				}
				const DWRITE_TEXT_METRICS metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(),
					text_.Get(), &textStyle_.Get(), DWRITE_WORD_WRAPPING_NO_WRAP);
				return D2D1::SizeF(metrics.width + textPaddingX_ * 2.0f + 2.0f,
					metrics.height + textPaddingY_ * 2.0f + 2.0f);
			}

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"scrollbarVisibility", 0.0f);
			}

			void Render(ID2D1DeviceContext* context) override {
				// 表面样式：内边距由 textPadding 属性驱动（属性可随时改），
				// 边框颜色跟随 outlineColor，宽度随焦点加粗。
				SurfaceStyle frame = surface_;
				frame.padding = EdgeInsets{ textPaddingY_, textPaddingX_, textPaddingY_, textPaddingX_ };
				SyncSurfaceColor(frame, outlineColor_);
				const float hover = HoverProgress();
				const float press = PressProgress();
				auto* fill = PrepareSharedBrush(context, SharedBrushSlot::Primary, primary_ ? primaryFillColor_ : secondaryFillColor_, 1.0f - 0.18f * hover - 0.12f * press);
				FillSurface(context, bounds_, frame, fill);
				auto* outlineBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f);
				DrawSurfaceBorder(context, bounds_, frame.Scaled(1.0f + FocusProgress(), 0.55f + 0.45f * FocusProgress()), outlineBrush);
				const D2D1_RECT_F textRect = SurfaceViewport(bounds_, frame);
				TextStyle effectiveStyle = textStyle_;
				effectiveStyle.horizontalAlign = horizontalAlign_;
				effectiveStyle.verticalAlign = verticalAlign_;
				effectiveStyle.color = ApplyBrushOpacity(textStyle_->color, enabled_ ? 1.0f : 0.5f);
				auto* layout = layoutCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), text_.Get(), textRect.right - textRect.left, textRect.bottom - textRect.top, &effectiveStyle);
				auto* styledBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, effectiveStyle.color);
				if (layout) {
					context->DrawTextLayout(D2D1::Point2F(textRect.left, textRect.top), layout, styledBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
			}

			Property<std::wstring>& text;
			TextStyleProperty& textStyle;
			Property<HorizontalAlign>& horizontalAlign;
			Property<VerticalAlign>& verticalAlign;
			Property<float>& textPaddingX;
			Property<float>& textPaddingY;

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				// R15：用未变换的本地坐标判 pressed/click，与 HitTest 的逆变换同步。
				// 8a：拖拽越过阈值后与点击互斥（宿主已 SuppressClickForDrag）。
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

		private:
			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty primaryFillColor_;
			ColorProperty secondaryFillColor_;
			ColorProperty outlineColor_;
			TextStyleProperty textStyle_;
			std::function<void()> onClick_;
			bool primary_ = false;
			Property<HorizontalAlign> horizontalAlign_;
			Property<VerticalAlign> verticalAlign_;
			Property<float> textPaddingX_;
			Property<float> textPaddingY_;
			mutable TextLayoutCache layoutCache_;
			// 表面样式（边框/圆角/内边距）。公开 setter 见 SetSurfaceStyle。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 12.0f,
				EdgeInsets{ 6.0f, 14.0f, 6.0f, 14.0f });

		public:
			// 逐边/逐角定制入口：控件不再硬编码边框。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};


	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_BUTTON_HPP
