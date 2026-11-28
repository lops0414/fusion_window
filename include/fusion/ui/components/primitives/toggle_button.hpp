#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_TOGGLE_BUTTON_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_TOGGLE_BUTTON_HPP

// ToggleButton：可按下/弹起的按钮（Radix Toggle）。

#include "fusion/ui/components/primitives/avatar.hpp"
#include "fusion/ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class ToggleButton final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 4）----
			struct Options {
				Property<std::wstring> text{};
				Property<bool> pressed{ false };
				Property<D2D1_COLOR_F> surfaceColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> accentColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> outlineColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Size width{};
				Size height{};
			};

			struct Slots {};
			struct Events { ::ui::Signal<bool> input; };

			static constexpr bool kAcceptsChildren = true;

			template <class Context>
			ToggleButton(Options& options, Slots&, Events& events, const Context& context)
				: options_(options),
				  events_(events),
				  dwriteFactory_(context.dwriteFactory),
				  text_(options.text),
				  surfaceColor_(options.surfaceColor),
				  accentColor_(options.accentColor),
				  outlineColor_(options.outlineColor),
				  pressedValue_(options.pressed),
				  text(options.text),
				  pressed(options.pressed) {
				onChanged_ = [this](bool v) { events_.input.Emit(v); };
				WireProperties();
				SyncSurface();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			ToggleButton(std::wstring text, ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor, bool initialValue,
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
				  pressedValue_(options_.pressed),
				  onChanged_(std::move(onChanged)),
				  text(options_.text),
				  pressed(options_.pressed) {
				options_.text = std::move(text);
				options_.pressed.StoreSilently(initialValue);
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
				const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor) {
				format_ = std::move(format);
				StoreIfUnset(options_.surfaceColor, surfaceColor);
				StoreIfUnset(options_.accentColor, accentColor);
				StoreIfUnset(options_.outlineColor, outlineColor);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor);
				});
				SyncSurface();
			}

		private:
			void SyncSurface() {
				surface_ = SurfaceStyle::Uniform(1.0f, options_.outlineColor.Get(), 6.0f,
					EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
			}

			void WireProperties() {
				text_.AddOnDirty([this]() { MarkContentChanged(); });
				pressedValue_.AddOnDirty([this]() { MarkDirty(); });
				surfaceColor_.AddOnDirty([this]() { MarkContentChanged(); });
				accentColor_.AddOnDirty([this]() { MarkContentChanged(); });
				outlineColor_.AddOnDirty([this]() { SyncSurface(); MarkContentChanged(); });
			}

			static void StoreIfUnset(Property<D2D1_COLOR_F>& property, const D2D1_COLOR_F& value) {
				if (property.Get().a <= 0.0f) {
					property.StoreSilently(value);
				}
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

		public:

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
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, mix(outlineColor_.Get(), accent));
				FillSurface(context, bounds_, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, mix(surface, accent), 1.0f - 0.1f * t));
				auto* outlineBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f);
				DrawSurfaceBorder(context, bounds_, frame.Scaled(1.0f, 0.6f + 0.4f * FocusProgress()), outlineBrush);
				TextStyle style = textStyle_.Get();
				style.horizontalAlign = HorizontalAlign::Center;
				style.verticalAlign = VerticalAlign::Center;
				style.color = mix(style.color, MakeColor(1.0f, 1.0f, 1.0f, 1.0f));
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, style.color),
					text_.Get(), SurfaceViewport(bounds_, frame), &style);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				if (pressed_ && !ConsumeClickSuppression() && ContainsPoint(point)) {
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
			Property<bool>& pressedValue_;   // = options_.pressed
			UIAnimation pressAnimation_{};
			std::function<void(bool)> onChanged_;
			TextStyleProperty textStyle_;
			// 表面样式（边框/圆角/内边距）；逐边定制入口见 SetSurfaceStyle。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 6.0f,
				EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });

		public:
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_TOGGLE_BUTTON_HPP
