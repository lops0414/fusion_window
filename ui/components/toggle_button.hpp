#pragma once

// ToggleButton：可按下/弹起的按钮（Radix Toggle）。

#include "ui/components/avatar.hpp"

namespace fusion::ui {
	namespace detail {

		class ToggleButton final : public UIComponent {
		public:
			ToggleButton(std::wstring text,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				bool initialValue,
				std::function<void(bool)> onChanged)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  pressedValue_(initialValue, [this]() { MarkCacheDirty(); }),
				  onChanged_(std::move(onChanged)),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  text(text_),
				  pressed(pressedValue_) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }

			void Render(ID2D1DeviceContext* context) override {
				const bool active = pressedValue_.Get();
				context->FillRoundedRectangle(D2D1::RoundedRect(bounds_, 6.0f, 6.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, active ? accentColor_ : surfaceColor_, active ? 0.9f : 1.0f));
				context->DrawRoundedRectangle(D2D1::RoundedRect(bounds_, 6.0f, 6.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, active ? accentColor_ : outlineColor_, 0.6f + 0.4f * FocusProgress()), 1.0f);
				TextStyle style = textStyle_.Get();
				style.horizontalAlign = HorizontalAlign::Center;
				style.verticalAlign = VerticalAlign::Center;
				if (active) {
					style.color = MakeColor(1.0f, 1.0f, 1.0f, 1.0f);
				}
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, style.color),
					text_.Get(), bounds_, &style);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				if (pressed_ && PointInRect(bounds_, point)) {
					pressedValue_ = !pressedValue_;
					if (onChanged_) {
						onChanged_(pressedValue_.Get());
					}
				}
				UIComponent::OnPointerUp(point);
			}

			CursorKind CursorAt(D2D1_POINT_2F) const override { return CursorKind::Hand; }

			Property<std::wstring>& text;
			Property<bool>& pressed;

		private:
			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty accentColor_;
			ColorProperty outlineColor_;
			Property<bool> pressedValue_;
			std::function<void(bool)> onChanged_;
			TextStyleProperty textStyle_;
		};

	} // namespace detail
} // namespace fusion::ui