#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_SWITCH_TOGGLE_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_SWITCH_TOGGLE_HPP
#include "fusion/ui/components/data/text_layout_cache.hpp"
#include "fusion/ui/core/ui_component.hpp"

// Switch：Radix 风格的开关（轨道 + thumb，accent 表示开启）。

#include "fusion/ui/components/data/common.hpp"
#include "fusion/ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class Switch final : public UIComponent {
		public:
			Switch(std::wstring text,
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
				  checked_(initialValue, [this]() { MarkCacheDirty(); }),
				  onChanged_(std::move(onChanged)),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  text(text_),
				  checked(checked_),
				  textStyle(textStyle_) {
				// 轨道（44x24、圆角 12、1px 描边）是开关的表面；thumb 是指示器，保持原样。
				surface_ = SurfaceStyle::Uniform(1.0f, outlineColor, 12.0f,
					EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || thumbAnimation_.IsAnimating(); }

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(thumbAnimation_, checked_ ? 1.0f : 0.0f);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				const float trackWidth = 44.0f;
				const float trackHeight = 24.0f;
				const D2D1_RECT_F track = D2D1::RectF(bounds_.left, bounds_.top + (bounds_.bottom - bounds_.top - trackHeight) * 0.5f,
					bounds_.left + trackWidth, bounds_.top + (bounds_.bottom - bounds_.top - trackHeight) * 0.5f + trackHeight);
				const float progress = thumbAnimation_.Value();
				// 轨道是开关的表面：底色/描边由 SurfaceStyle 驱动；accent 叠层复用同一几何。
				// thumb（下面的白色圆点）是指示器，不是表面，保持原样。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, track, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_, 1.0f));
				const D2D1_COLOR_F accent = accentColor_.Get();
				FillSurface(context, track, frame, PrepareSharedBrush(context, SharedBrushSlot::Secondary, accent, progress * (0.75f + 0.25f * HoverProgress())));
				auto* outlineBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, outlineColor_, 1.0f);
				DrawSurfaceBorder(context, track, frame.Scaled(1.0f, 1.0f - progress * 0.6f), outlineBrush);
				const float thumbRadius = 9.0f;
				const float travel = trackWidth - trackHeight;
				const D2D1_POINT_2F center = D2D1::Point2F(track.left + trackHeight * 0.5f + travel * progress, (track.top + track.bottom) * 0.5f);
				context->FillEllipse(D2D1::Ellipse(center, thumbRadius, thumbRadius),
					PrepareSharedBrush(context, SharedBrushSlot::Tertiary, MakeColor(1.0f, 1.0f, 1.0f, 1.0f)));
				TextStyle effectiveStyle = textStyle_.Get();
				effectiveStyle.verticalAlign = VerticalAlign::Center;
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, effectiveStyle.color),
					text_.Get(), D2D1::RectF(track.right + 12.0f, bounds_.top, bounds_.right, bounds_.bottom), &effectiveStyle);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				if (pressed_ && !ConsumeClickSuppression() && ContainsPoint(point)) {
					checked_ = !checked_;
					Animate(thumbAnimation_, checked_ ? 1.0f : 0.0f, 0.16);
					if (onChanged_) {
						onChanged_(checked_);
					}
				}
				UIComponent::OnPointerUp(point);
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_SPACE) {
					checked_ = !checked_;
					Animate(thumbAnimation_, checked_ ? 1.0f : 0.0f, 0.16);
					if (onChanged_) {
						onChanged_(checked_);
					}
				}
			}

			Property<std::wstring>& text;
			Property<bool>& checked;
			TextStyleProperty& textStyle;

		private:
			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty accentColor_;
			ColorProperty outlineColor_;
			TextStyleProperty textStyle_;
			Property<bool> checked_;
			UIAnimation thumbAnimation_{};
			std::function<void(bool)> onChanged_;
			// 表面样式（边框/圆角/内边距）；逐边定制入口见 SetSurfaceStyle。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 12.0f,
				EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });

		public:
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_SWITCH_TOGGLE_HPP
