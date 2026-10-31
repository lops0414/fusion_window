#pragma once

// Button：primary/secondary 两种视觉。

#include "ui/components/scroll_area.hpp"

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
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Hand; }

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"scrollbarVisibility", 0.0f);
			}

			void Render(ID2D1DeviceContext* context) override {
				auto rounded = D2D1::RoundedRect(bounds_, 12.0f, 12.0f);
				auto* fill = PrepareSharedBrush(context, SharedBrushSlot::Primary, primary_ ? primaryFillColor_ : secondaryFillColor_, 1.0f - 0.18f * HoverProgress() - 0.12f * PressProgress());
				const float hover = HoverProgress();
				const float press = PressProgress();
				context->FillRoundedRectangle(rounded, fill);
				auto* outlineBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.55f + 0.45f * FocusProgress());
				context->DrawRoundedRectangle(rounded, outlineBrush, 1.0f + FocusProgress());
				const D2D1_RECT_F textRect = D2D1::RectF(bounds_.left + textPaddingX_, bounds_.top + textPaddingY_, bounds_.right - textPaddingX_, bounds_.bottom - textPaddingY_);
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
				bool shouldFire = pressed_ && PointInRect(bounds_, point);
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
		};


	} // namespace detail
} // namespace fusion::ui