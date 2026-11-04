#pragma once

// Knob：旋钮。

#include "ui/components/combo_box.hpp"

namespace fusion::ui {
	namespace detail {

		class Knob final : public UIComponent {
		public:
			Knob(std::wstring label,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				float value,
				std::function<void(float)> onChanged)
				: label_(std::move(label), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  value_(Clamp01(value), [this]() { SyncValueAnimation(); }),
				  onChanged_(std::move(onChanged)),
				  labelStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  valueStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  fullCircle_(false, [this]() { MarkCacheDirty(); }),
				  label(label_),
				  value(value_),
				  labelStyle(labelStyle_),
				  valueStyle(valueStyle_),
				  fullCircle(fullCircle_) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || valueAnimation_.IsAnimating(); }

			// 探针/诊断读取指示线当前补间值（0..1）。
			float ValueAmount() const { return valueAnimation_.Value(); }

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(valueAnimation_, value_);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, labelStyle_->color), label_.Get(), D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + 18.0f), &labelStyle_.Get());
				D2D1_POINT_2F center{ (bounds_.left + bounds_.right) * 0.5f, bounds_.top + 70.0f };
				const float radius = 36.0f;
				context->FillEllipse(D2D1::Ellipse(center, radius, radius), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->DrawEllipse(D2D1::Ellipse(center, radius, radius), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.6f + 0.4f * FocusProgress()), 1.0f + FocusProgress());
				const float value = valueAnimation_.Value();
				constexpr float kPi = 3.1415926f;
				constexpr float kTau = 6.2831853f;
				const float angle = fullCircle_ ? (-kPi * 0.5f + value * kTau) : (kPi * (1.25f + value * 1.5f));
				D2D1_POINT_2F handle{ center.x + std::cos(angle) * 26.0f, center.y + std::sin(angle) * 26.0f };
				context->DrawLine(center, handle, PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.7f + 0.15f * HoverProgress() + 0.15f * PressProgress()), 3.0f);
				std::wstringstream ss;
				ss << static_cast<int>(value * 100.0f);
				auto valueText = ss.str();
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, valueStyle_->color), valueText, D2D1::RectF(bounds_.left, center.y + 42.0f, bounds_.right, bounds_.bottom), &valueStyle_.Get());
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); anchor_ = point; anchorValue_ = value_; }
			void OnPointerMove(D2D1_POINT_2F point) override {
				if (!pressed_) return;
				const float delta = (anchor_.x - point.x + point.y - anchor_.y) * 0.005f;
				ApplyValue(anchorValue_ + delta);
			}
			void OnPointerUp(D2D1_POINT_2F point) override { UIComponent::OnPointerUp(point); }
			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!PointInRect(bounds_, point)) {
					return false;
				}
				ApplyValue(value_ + (delta > 0 ? 0.04f : -0.04f));
				return true;
			}
			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_LEFT || key == VK_DOWN) ApplyValue(value_ - 0.03f);
				if (key == VK_RIGHT || key == VK_UP) ApplyValue(value_ + 0.03f);
			}

		public:
			void ApplyValue(float value) {
				// 补间由 value_ 的属性回调启动：拖拽、滚轮、键盘和外部
				// `knob.value = ...` 都走同一段 0.16s 渐变。
				value_ = Clamp01(value);
				if (onChanged_) onChanged_(value_);
			}

		public:
			Property<std::wstring>& label;
			Property<float>& value;
			TextStyleProperty& labelStyle;
			TextStyleProperty& valueStyle;
			Property<bool>& fullCircle;

		private:
			// 值变化唯一的补间入口。0.16s / 0.3 / 0.3 与其它控件统一；
			// 只在值真的变了时被 Property 回调调用，补间期间不再标脏。
			void SyncValueAnimation() {
				Animate(valueAnimation_, value_, 0.16, 0.3, 0.3);
			}

			Property<std::wstring> label_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty accentColor_;
			ColorProperty outlineColor_;
			TextStyleProperty labelStyle_;
			TextStyleProperty valueStyle_;
			Property<bool> fullCircle_;
			Property<float> value_{};
			UIAnimation valueAnimation_{};
			D2D1_POINT_2F anchor_{ 0.0f, 0.0f };
			float anchorValue_ = 0.0f;
			std::function<void(float)> onChanged_;
		};

		inline D2D1_RECT_F UnionRect(const D2D1_RECT_F& a, const D2D1_RECT_F& b) {
			return D2D1::RectF((std::min)(a.left, b.left), (std::min)(a.top, b.top), (std::max)(a.right, b.right), (std::max)(a.bottom, b.bottom));
		}


	} // namespace detail
} // namespace fusion::ui