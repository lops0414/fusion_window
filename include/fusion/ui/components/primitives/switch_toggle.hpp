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
			// ---- 三件套（R62 / 阶段 3）----
			struct Options {
				Property<std::wstring> text{};
				Property<bool> checked{ false };
				Property<D2D1_COLOR_F> surfaceColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> accentColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> outlineColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height{};
			};

			struct Slots {};
			struct Events { ::ui::Signal<bool> changed; };

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			Switch(Options& options, Slots&, Events& events, const Context& context)
				: options_(options),
				  events_(events),
				  dwriteFactory_(context.dwriteFactory),
				  text_(options.text),
				  surfaceColor_(options.surfaceColor),
				  accentColor_(options.accentColor),
				  outlineColor_(options.outlineColor),
				  checked_(options.checked),
				  text(options.text),
				  checked(options.checked),
				  textStyle(textStyle_) {
				onChanged_ = [this](bool v) { events_.changed.Emit(v); };
				WireProperties();
				SyncSurface();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Switch(std::wstring text, ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& outlineColor, bool initialValue,
				std::function<void(bool)> onChanged)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(storage_->events),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  text_(options_.text),
				  surfaceColor_(options_.surfaceColor),
				  accentColor_(options_.accentColor),
				  outlineColor_(options_.outlineColor),
				  checked_(options_.checked),
				  onChanged_(std::move(onChanged)),
				  text(options_.text),
				  checked(options_.checked),
				  textStyle(textStyle_) {
				options_.text = std::move(text);
				options_.checked.StoreSilently(initialValue);
				StoreIfUnset(options_.surfaceColor, surfaceColor);
				StoreIfUnset(options_.accentColor, accentColor);
				StoreIfUnset(options_.outlineColor, outlineColor);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor);
				});
				WireProperties();
				SyncSurface();
			}

		public:
			void InitializeLook(ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& outlineColor) {
				format_ = std::move(format);
				StoreIfUnset(options_.surfaceColor, surfaceColor);
				StoreIfUnset(options_.accentColor, accentColor);
				StoreIfUnset(options_.outlineColor, outlineColor);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor);
				});
				SyncSurface();
			}

			float ThumbAmount() const { return thumbAnimation_.Value(); }

		private:
			void SyncSurface() {
				surface_ = SurfaceStyle::Uniform(1.0f, options_.outlineColor.Get(), 12.0f,
					EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
			}

			static void StoreIfUnset(Property<D2D1_COLOR_F>& property, const D2D1_COLOR_F& value) {
				if (property.Get().a <= 0.0f) {
					property.StoreSilently(value);
				}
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

		public:
			// 对外名字（必须声明在 options_/textStyle_ 之后）。
			Property<std::wstring>& text;    // = options_.text
			Property<bool>& checked;         // = options_.checked
			TextStyleProperty& textStyle;

		private:
			void WireProperties() {
				text_.AddOnDirty([this] { MarkContentChanged(); });
				surfaceColor_.AddOnDirty([this] { MarkContentChanged(); });
				accentColor_.AddOnDirty([this] { MarkContentChanged(); });
				outlineColor_.AddOnDirty([this] { SyncSurface(); MarkContentChanged(); });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Events& events_;
			Property<std::wstring>& text_;          // = options_.text
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			Property<D2D1_COLOR_F>& surfaceColor_;   // = options_.surfaceColor
			Property<D2D1_COLOR_F>& accentColor_;    // = options_.accentColor
			Property<D2D1_COLOR_F>& outlineColor_;   // = options_.outlineColor
			TextStyleProperty textStyle_;
			Property<bool>& checked_;   // = options_.checked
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
