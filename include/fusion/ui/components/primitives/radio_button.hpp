#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_RADIO_BUTTON_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_RADIO_BUTTON_HPP

// RadioButton：共享值的单选项。

#include "fusion/ui/components/primitives/checkbox.hpp"
#include "fusion/ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class RadioButton final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			struct Options {
				Property<std::wstring> text{};
				Property<bool> selected{ false };   // 派生视图值，真正状态在 group
				int value = 0;                     // 本项在 group 里的取值（构造期常量）
				std::shared_ptr<Property<int>> group;
				Property<D2D1_COLOR_F> surfaceColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> accentColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> textColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> outlineColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height{};
			};

			struct Slots {};
			struct Events { ::ui::Signal<int> input; };

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			RadioButton(Options& options, Slots&, Events& events, const Context& context)
				: options_(options),
				  events_(events),
				  dwriteFactory_(context.dwriteFactory),
				  text_(options.text),
				  surfaceColor_(options.surfaceColor),
				  accentColor_(options.accentColor),
				  outlineColor_(options.outlineColor),
				  selectedValue_(options.group ? options.group : std::make_shared<Property<int>>(0)),
				  ownValue_(options.value),
				  selected_(options.selected),
				  text(options.text),
				  selected(options.selected),
				  textStyle(textStyle_) {
				onChanged_ = [this](int v) { events_.input.Emit(v); };
				selected_.StoreSilently(selectedValue_ && selectedValue_->Get() == ownValue_);
				WireProperties();
				SyncSurface();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			RadioButton(std::wstring text, ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& outlineColor, std::shared_ptr<Property<int>> selectedValue,
				int ownValue, std::function<void(int)> onChanged)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(storage_->events),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  text_(options_.text),
				  surfaceColor_(options_.surfaceColor),
				  accentColor_(options_.accentColor),
				  outlineColor_(options_.outlineColor),
				  selectedValue_(std::move(selectedValue)),
				  ownValue_(ownValue),
				  onChanged_(std::move(onChanged)),
				  selected_(options_.selected),
				  text(options_.text),
				  selected(options_.selected),
				  textStyle(textStyle_) {
				options_.text = std::move(text);
				options_.value = ownValue;
				options_.group = selectedValue_;
				StoreIfUnset(options_.surfaceColor, surfaceColor);
				StoreIfUnset(options_.accentColor, accentColor);
				StoreIfUnset(options_.outlineColor, outlineColor);
				selected_.StoreSilently(selectedValue_ && selectedValue_->Get() == ownValue_);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor);
				});
				WireProperties();
				SyncSurface();
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || selectionAnimation_.IsAnimating(); }

			// 探针/诊断读取当前选中圆点补间值（0=未选中，1=选中）。
			float SelectionAmount() const { return selectionAnimation_.Value(); }

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(selectionAnimation_, selected_ ? 1.0f : 0.0f);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				const float cx = bounds_.left + 11.0f;
				const float cy = bounds_.top + 18.0f;
				const D2D1_RECT_F ring = D2D1::RectF(cx - 10.0f, cy - 10.0f, cx + 10.0f, cy + 10.0f);
				TextStyle effectiveStyle = textStyle_.Get();
				effectiveStyle.verticalAlign = VerticalAlign::Center;
				// 表面是 20x20 方框 + 10 圆角（四角半径等于半宽/半高，就是旧实现的那个圆）；
				// 内部 accent 圆点是选中指示器，不是表面，保持原样。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, ring, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_, 1.0f));
				auto* outlineBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f);
				DrawSurfaceBorder(context, ring, frame.Scaled(1.0f + FocusProgress(), 0.55f + 0.45f * FocusProgress()), outlineBrush);
				const float selected = selectionAnimation_.Value();
				if (selected > 0.01f) {
					context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 3.0f + selected * 2.0f, 3.0f + selected * 2.0f), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, accentColor_, 0.5f + 0.3f * selected + 0.2f * HoverProgress()));
				}
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, effectiveStyle.color), text_.Get(), D2D1::RectF(bounds_.left + 30.0f, bounds_.top, bounds_.right, bounds_.bottom), &effectiveStyle);
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); }
			void OnPointerUp(D2D1_POINT_2F point) override {
				if (pressed_ && !ConsumeClickSuppression() && ContainsPoint(point)) {
					ActivateSelection();
				}
				UIComponent::OnPointerUp(point);
			}
			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_SPACE || key == VK_RETURN) {
					ActivateSelection();
				}
			}

			Property<std::wstring>& text;
			Property<bool>& selected;
			TextStyleProperty& textStyle;

		private:
			void SyncSelectionState() {
				const bool isSelected = selectedValue_ && selectedValue_->Get() == ownValue_;
				if (selected_ != isSelected) {
					selected_ = isSelected;
					Animate(selectionAnimation_, isSelected ? 1.0f : 0.0f, 0.16, 0.3, 0.3);
					return;
				}
				MarkCacheDirty();
			}

			void ActivateSelection() {
				const bool wasSelected = selectedValue_ && selectedValue_->Get() == ownValue_;
				if (selectedValue_) {
					(*selectedValue_) = ownValue_;
					if (wasSelected) {
						selectedValue_->Touch();
					}
				}
				if (onChanged_) {
					onChanged_(ownValue_);
				}
			}

		public:
			// 框架引导：format 与主题色由 facade 注入（a == 0 时生效）。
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

			void WireProperties() {
				text_.AddOnDirty([this] { MarkContentChanged(); });
				surfaceColor_.AddOnDirty([this] { MarkContentChanged(); });
				accentColor_.AddOnDirty([this] { MarkContentChanged(); });
				outlineColor_.AddOnDirty([this] { SyncSurface(); MarkContentChanged(); });
			}

			void SyncSurface() {
				surface_ = SurfaceStyle::Uniform(1.0f, options_.outlineColor.Get(), 10.0f,
					EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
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
			Property<std::wstring>& text_;            // = options_.text
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			Property<D2D1_COLOR_F>& surfaceColor_;    // = options_.surfaceColor
			Property<D2D1_COLOR_F>& accentColor_;     // = options_.accentColor
			Property<D2D1_COLOR_F>& outlineColor_;    // = options_.outlineColor
			TextStyleProperty textStyle_;
			std::shared_ptr<Property<int>> selectedValue_;
			int ownValue_ = 0;
			Property<bool>& selected_;   // = options_.selected
			UIAnimation selectionAnimation_{};
			std::function<void(int)> onChanged_;
			// 表面样式（边框/圆角/内边距）；逐边定制入口见 SetSurfaceStyle。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 10.0f,
				EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });

		public:
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};


	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_RADIO_BUTTON_HPP
