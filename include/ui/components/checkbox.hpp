#pragma once

// Checkbox：复选框。

#include "ui/components/image_button.hpp"

namespace fusion::ui {
	namespace detail {

		class Checkbox final : public UIComponent {
		public:
			Checkbox(std::wstring text,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& outlineColor,
				bool initialValue,
				std::function<void(bool)> onChanged)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  checked_(initialValue, [this]() { SyncCheckAnimation(); }),
				  onChanged_(std::move(onChanged)),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  text(text_),
				  checked(checked_),
				  textStyle(textStyle_) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || checkAnimation_.IsAnimating(); }

			// 探针/诊断读取当前勾选补间值（0=未勾选，1=勾选）。
			float CheckAmount() const { return checkAnimation_.Value(); }

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(checkAnimation_, checked_ ? 1.0f : 0.0f);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				D2D1_RECT_F box = D2D1::RectF(bounds_.left, bounds_.top + 7.0f, bounds_.left + 22.0f, bounds_.top + 29.0f);
				TextStyle effectiveStyle = textStyle_.Get();
				effectiveStyle.verticalAlign = VerticalAlign::Center;
				context->FillRoundedRectangle(D2D1::RoundedRect(box, 6.0f, 6.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->DrawRoundedRectangle(D2D1::RoundedRect(box, 6.0f, 6.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.55f + 0.45f * FocusProgress()), 1.0f + FocusProgress());
				const float check = checkAnimation_.Value();
				if (check > 0.01f) {
					context->FillRoundedRectangle(D2D1::RoundedRect(InflateRect(box, 3.0f), 4.0f, 4.0f), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, accentColor_, 0.45f + 0.35f * check + 0.2f * HoverProgress()));
				}
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, effectiveStyle.color), text_.Get(), D2D1::RectF(box.right + 12.0f, bounds_.top, bounds_.right, bounds_.bottom), &effectiveStyle);
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); }
			void OnPointerUp(D2D1_POINT_2F point) override {
				if (pressed_ && PointInRect(bounds_, point)) {
					// 补间由 checked_ 的属性回调统一启动：点击、键盘、外部
					// `checkbox.checked = ...` 三条路径都必须走同一段渐变。
					checked_ = !checked_;
					if (onChanged_) {
						onChanged_(checked_);
					}
				}
				UIComponent::OnPointerUp(point);
			}
			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_SPACE) {
					checked_ = !checked_;
					if (onChanged_) {
						onChanged_(checked_);
					}
				}
			}

			Property<std::wstring>& text;
			Property<bool>& checked;
			TextStyleProperty& textStyle;

		private:
			// 勾选态唯一的补间入口。0.16s / 0.3 / 0.3 与其它控件统一；
			// 只在"值真的变了"时被 Property 回调调用，补间期间不再标脏。
			void SyncCheckAnimation() {
				Animate(checkAnimation_, checked_ ? 1.0f : 0.0f, 0.16, 0.3, 0.3);
			}

			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty accentColor_;
			ColorProperty outlineColor_;
			TextStyleProperty textStyle_;
			Property<bool> checked_;
			UIAnimation checkAnimation_{};
			std::function<void(bool)> onChanged_;
		};


	} // namespace detail
} // namespace fusion::ui