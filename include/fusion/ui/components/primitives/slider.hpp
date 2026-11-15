#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_SLIDER_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_SLIDER_HPP

// Slider：连续值滑杆。

#include "fusion/ui/components/primitives/radio_button.hpp"
#include "fusion/ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class Slider final : public UIComponent {
		public:
			Slider(std::wstring label,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& outlineColor,
				float initialValue,
				std::function<void(float)> onChanged)
				: label_(std::move(label), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  value_(Clamp01(initialValue), [this]() { SyncValueAnimation(); }),
				  onChanged_(std::move(onChanged)),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  label(label_),
				  value(value_),
				  textStyle(textStyle_) {
				// 轨道原来是硬编码 `RoundedRect(track, 8, 8)` 填充 + 1px 描边；
				// 现在统一成一份 SurfaceStyle（四边同宽同色，描边颜色跟随 outlineColor）。
				surface_ = SurfaceStyle::Uniform(1.0f, outlineColor, 8.0f, EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || valueAnimation_.IsAnimating(); }

			// 探针/诊断读取填充条当前补间值（0..1）。
			float ValueAmount() const { return valueAnimation_.Value(); }

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(valueAnimation_, value_);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, textStyle_->color), label_.Get(), D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + 18.0f), &textStyle_.Get());
				D2D1_RECT_F track = TrackBounds();
				// 轨道是滑杆唯一的"表面"：底色/描边/圆角由 SurfaceStyle 驱动；
				// 填充条与滑块（thumb）仍是硬编码几何，数值一字不改。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, track, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				const float value = valueAnimation_.Value();
				D2D1_RECT_F fill = D2D1::RectF(track.left, track.top, track.left + (track.right - track.left) * value, track.bottom);
				context->FillRoundedRectangle(D2D1::RoundedRect(fill, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_));
				DrawSurfaceBorder(context, track, frame.Scaled(1.0f + FocusProgress(), 0.45f + 0.55f * FocusProgress()),
					PrepareSharedBrush(context, SharedBrushSlot::Tertiary, outlineColor_, 1.0f));
				float handleX = fill.right;
				const float handleRadius = 7.0f + HoverProgress() + PressProgress();
				context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(handleX, (track.top + track.bottom) * 0.5f), handleRadius, handleRadius), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, outlineColor_));
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); UpdateValue(point); }
			void OnPointerMove(D2D1_POINT_2F point) override { if (pressed_) UpdateValue(point); }
			void OnPointerUp(D2D1_POINT_2F point) override { if (pressed_) UpdateValue(point); UIComponent::OnPointerUp(point); }
			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!ContainsPoint(point)) {
					return false;
				}
				ApplyValue(value_ + (delta > 0 ? 0.03f : -0.03f));
				return true;
			}
			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_LEFT || key == VK_DOWN) ApplyValue(value_ - 0.02f);
				if (key == VK_RIGHT || key == VK_UP) ApplyValue(value_ + 0.02f);
			}

		private:
			D2D1_RECT_F TrackBounds() const {
				if (!trackBoundsValid_
					|| !detail::NearlyEqual(cachedTrackBoundsHost_.left, bounds_.left, 0.01f)
					|| !detail::NearlyEqual(cachedTrackBoundsHost_.top, bounds_.top, 0.01f)
					|| !detail::NearlyEqual(cachedTrackBoundsHost_.right, bounds_.right, 0.01f)
					|| !detail::NearlyEqual(cachedTrackBoundsHost_.bottom, bounds_.bottom, 0.01f)) {
					cachedTrackBoundsHost_ = bounds_;
					cachedTrackBounds_ = D2D1::RectF(bounds_.left, bounds_.top + 20.0f, bounds_.right, bounds_.top + 32.0f);
					trackBoundsValid_ = true;
				}
				return cachedTrackBounds_;
			}
			void UpdateValue(D2D1_POINT_2F point) {
				D2D1_RECT_F track = TrackBounds();
				float width = (std::max)(1.0f, track.right - track.left);
				ApplyValue((point.x - track.left) / width);
			}
			void ApplyValue(float value) {
				// 补间由 value_ 的属性回调启动：拖拽、滚轮、键盘和外部
				// `slider.value = ...` 都走同一段 0.16s 渐变。
				value_ = Clamp01(value);
				if (onChanged_) onChanged_(value_);
			}

			// 值变化唯一的补间入口。0.16s / 0.3 / 0.3 与其它控件统一。
			void SyncValueAnimation() {
				Animate(valueAnimation_, value_, 0.16, 0.3, 0.3);
			}

			// 公开属性（与 Knob 一致）：值可以直接写，写进去会走上面的补间。
			public:
			Property<std::wstring>& label;
			Property<float>& value;
			TextStyleProperty& textStyle;

			private:
			Property<std::wstring> label_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty accentColor_;
			ColorProperty outlineColor_;
			TextStyleProperty textStyle_;
			Property<float> value_{};
			UIAnimation valueAnimation_{};
			mutable bool trackBoundsValid_ = false;
			mutable D2D1_RECT_F cachedTrackBoundsHost_{ D2D1::RectF() };
			mutable D2D1_RECT_F cachedTrackBounds_{ D2D1::RectF() };
			std::function<void(float)> onChanged_;
			// 轨道表面样式（边框/圆角/内边距）。公开 setter 见 SetSurfaceStyle。
			SurfaceStyle surface_{};

		public:
			// 逐边/逐角定制入口：控件不再硬编码轨道的圆角与边框。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};


	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_SLIDER_HPP
