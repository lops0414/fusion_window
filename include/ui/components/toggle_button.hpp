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
				  pressedValue_(initialValue, [this]() { MarkDirty(); }),
				  onChanged_(std::move(onChanged)),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  text(text_),
				  pressed(pressedValue_) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || pressAnimation_.IsAnimating(); }

			// 按下进度 0..1（底色 / 描边 / 文字色共用这条曲线）。
			// 逐帧动画探针用它取证；运行期没有别的消费者。
			float ToggleAmount() const {
				return pressAnimation_.Value();
			}

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(pressAnimation_, pressedValue_.Get() ? 1.0f : 0.0f);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				// 0..1 的按下进度：底色、描边、文字色都按同一条曲线过渡，
				// 只改颜色不改几何，不会让静态段重录。
				const float t = (std::clamp)(pressAnimation_.Value(), 0.0f, 1.0f);
				const D2D1_COLOR_F surface = surfaceColor_.Get();
				const D2D1_COLOR_F accent = accentColor_.Get();
				auto mix = [t](const D2D1_COLOR_F& from, const D2D1_COLOR_F& to) {
					return MakeColor(from.r + (to.r - from.r) * t, from.g + (to.g - from.g) * t,
						from.b + (to.b - from.b) * t, from.a + (to.a - from.a) * t);
				};
				context->FillRoundedRectangle(D2D1::RoundedRect(bounds_, 6.0f, 6.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, mix(surface, accent), 1.0f - 0.1f * t));
				context->DrawRoundedRectangle(D2D1::RoundedRect(bounds_, 6.0f, 6.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, mix(outlineColor_.Get(), accent), 0.6f + 0.4f * FocusProgress()), 1.0f);
				TextStyle style = textStyle_.Get();
				style.horizontalAlign = HorizontalAlign::Center;
				style.verticalAlign = VerticalAlign::Center;
				style.color = mix(style.color, MakeColor(1.0f, 1.0f, 1.0f, 1.0f));
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, style.color),
					text_.Get(), bounds_, &style);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				if (pressed_ && PointInRect(bounds_, point)) {
					pressedValue_ = !pressedValue_;
					Animate(pressAnimation_, pressedValue_.Get() ? 1.0f : 0.0f, 0.16, 0.3, 0.3);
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
			UIAnimation pressAnimation_{};
			std::function<void(bool)> onChanged_;
			TextStyleProperty textStyle_;
		};

	} // namespace detail
} // namespace fusion::ui