#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_KNOB_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_KNOB_HPP

// Knob：旋钮。

#include "fusion/ui/components/inputs/combobox.hpp"

namespace fusion::ui {
	namespace detail {

		class Knob final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			struct Options {
				Property<std::wstring> label{};
				Property<float> value{ 0.0f };
				Property<D2D1_COLOR_F> surfaceColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> accentColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> outlineColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> textColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<bool> fullCircle{ false };   // 是否画整圈（0..1 环绕）
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height{};
			};

			struct Slots {};
			struct Events { ::ui::Signal<float> input; };

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			Knob(Options& options, Slots&, Events& events, const Context& context)
				: options_(options),
				  events_(events),
				  dwriteFactory_(context.dwriteFactory),
				  label_(options.label),
				  surfaceColor_(options.surfaceColor),
				  accentColor_(options.accentColor),
				  outlineColor_(options.outlineColor),
				  value_(options.value),
				  fullCircle_(options.fullCircle),
				  label(options.label),
				  value(options.value),
				  labelStyle(labelStyle_),
				  valueStyle(valueStyle_),
				  fullCircle(options.fullCircle) {
				onChanged_ = [this](float v) { events_.input.Emit(v); };
				WireProperties();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Knob(std::wstring label, ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor, const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& textColor, float value,
				std::function<void(float)> onChanged)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(storage_->events),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  label_(options_.label),
				  surfaceColor_(options_.surfaceColor),
				  accentColor_(options_.accentColor),
				  outlineColor_(options_.outlineColor),
				  value_(options_.value),
				  fullCircle_(options_.fullCircle),
				  onChanged_(std::move(onChanged)),
				  label(options_.label),
				  value(options_.value),
				  labelStyle(labelStyle_),
				  valueStyle(valueStyle_),
				  fullCircle(options_.fullCircle) {
				options_.label = std::move(label);
				options_.value.StoreSilently(Clamp01(value));
				StoreIfUnset(options_.surfaceColor, surfaceColor);
				StoreIfUnset(options_.accentColor, accentColor);
				StoreIfUnset(options_.outlineColor, outlineColor);
				StoreIfUnset(options_.textColor, textColor);
				ColorizeStyles();
				WireProperties();
			}

		public:
			// 框架引导：format 与主题色由 facade 注入。
			void InitializeLook(ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor) {
				format_ = std::move(format);
				StoreIfUnset(options_.surfaceColor, surfaceColor);
				StoreIfUnset(options_.accentColor, accentColor);
				StoreIfUnset(options_.outlineColor, outlineColor);
				StoreIfUnset(options_.textColor, textColor);
				ColorizeStyles();
			}

		private:
			void ColorizeStyles() {
				const D2D1_COLOR_F color = options_.textColor.Get();
				labelStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), color);
				});
				valueStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), color);
				});
			}

			static void StoreIfUnset(Property<D2D1_COLOR_F>& property, const D2D1_COLOR_F& value) {
				if (property.Get().a <= 0.0f) {
					property.StoreSilently(value);
				}
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || valueAnimation_.IsAnimating(); }

		public:
			// 探针/诊断读取指示线当前补间值（0..1）。
			float ValueAmount() const { return valueAnimation_.Value(); }

		private:

			// 绘制几何的唯一来源：Render 与几何探针都从这里取，
			// 避免"探针量一套、实际画另一套"。
			//
			// 老实现把圆心写死在 top+70、半径写死 36，与槽高无关：
			// 槽高 92 时圆底落在 top+106，正好压进下面 8px 间距里的 6px
			// （Date & time 页压住 ComboBox 就是这个原因）。
			// 现在按槽高反推半径：槽高 = 标签 18 + 上留白 4 + 直径 + 下留白 4。
			// 92 高 → 直径 66（半径 33），圆心 top+55，绘制边界收进槽内。
			static constexpr float kLabelHeight = 18.0f;
			static constexpr float kDialPadding = 4.0f;
			static constexpr float kMaxDialRadius = 36.0f;

			float DialRadius() const {
				const float available = (bounds_.bottom - bounds_.top) - kLabelHeight - kDialPadding * 2.0f;
				return (std::clamp)(available * 0.5f, 8.0f, kMaxDialRadius);
			}

			D2D1_POINT_2F DialCenter() const {
				return D2D1::Point2F(
					(bounds_.left + bounds_.right) * 0.5f,
					bounds_.top + kLabelHeight + kDialPadding + DialRadius());
			}

			D2D1_RECT_F LabelBounds() const {
				return D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + kLabelHeight);
			}

		public:
			D2D1_RECT_F DialBounds() const {
				const D2D1_POINT_2F center = DialCenter();
				const float radius = DialRadius();
				return D2D1::RectF(center.x - radius, center.y - radius, center.x + radius, center.y + radius);
			}

			D2D1_RECT_F ValueBounds() const {
				const D2D1_POINT_2F center = DialCenter();
				return D2D1::RectF(bounds_.left, center.y + DialRadius() + kDialPadding, bounds_.right, bounds_.bottom);
			}

			// 实际会落笔的矩形并集（值文字矩形为空时不并）。
			D2D1_RECT_F PaintBounds() const {
				const D2D1_RECT_F label = LabelBounds();
				const D2D1_RECT_F dial = DialBounds();
				const D2D1_RECT_F value = ValueBounds();
				D2D1_RECT_F result = D2D1::RectF(
					(std::min)(label.left, dial.left), (std::min)(label.top, dial.top),
					(std::max)(label.right, dial.right), (std::max)(label.bottom, dial.bottom));
				if (value.bottom > value.top) {
					result.left = (std::min)(result.left, value.left);
					result.top = (std::min)(result.top, value.top);
					result.right = (std::max)(result.right, value.right);
					result.bottom = (std::max)(result.bottom, value.bottom);
				}
				return result;
			}

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(valueAnimation_, value_);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, labelStyle_->color), label_.Get(), LabelBounds(), &labelStyle_.Get());
				const D2D1_POINT_2F center = DialCenter();
				const float radius = DialRadius();
				context->FillEllipse(D2D1::Ellipse(center, radius, radius), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->DrawEllipse(D2D1::Ellipse(center, radius, radius), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.6f + 0.4f * FocusProgress()), 1.0f + FocusProgress());
				const float value = valueAnimation_.Value();
				constexpr float kPi = 3.1415926f;
				constexpr float kTau = 6.2831853f;
				const float angle = fullCircle_ ? (-kPi * 0.5f + value * kTau) : (kPi * (1.25f + value * 1.5f));
				// 指示线长度随半径缩放，半径缩到 33 时仍保持原来的比例（26/36）。
				const float handleRadius = radius * (26.0f / 36.0f);
				D2D1_POINT_2F handle{ center.x + std::cos(angle) * handleRadius, center.y + std::sin(angle) * handleRadius };
				context->DrawLine(center, handle, PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.7f + 0.15f * HoverProgress() + 0.15f * PressProgress()), 3.0f);
				std::wstringstream ss;
				ss << static_cast<int>(value * 100.0f);
				auto valueText = ss.str();
				const D2D1_RECT_F valueRect = ValueBounds();
				// 值文字只在真的留出了空间时才画；槽高不够时这里是空矩形，
				// 不画（也不会把文字甩到相邻控件上）。
				if (valueRect.bottom > valueRect.top) {
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, valueStyle_->color), valueText, valueRect, &valueStyle_.Get());
				}
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); anchor_ = point; anchorValue_ = value_; }
			void OnPointerMove(D2D1_POINT_2F point) override {
				if (!pressed_) return;
				const float delta = (anchor_.x - point.x + point.y - anchor_.y) * 0.005f;
				ApplyValue(anchorValue_ + delta);
			}
			void OnPointerUp(D2D1_POINT_2F point) override { UIComponent::OnPointerUp(point); }
			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!ContainsPoint(point)) {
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

			void WireProperties() {
				label_.AddOnDirty([this] { MarkContentChanged(); });
				value_.AddOnDirty([this] { SyncValueAnimation(); });
				surfaceColor_.AddOnDirty([this] { MarkContentChanged(); });
				accentColor_.AddOnDirty([this] { MarkContentChanged(); });
				outlineColor_.AddOnDirty([this] { MarkContentChanged(); });
				options_.fullCircle.AddOnDirty([this] { MarkCacheDirty(); });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Events& events_;
			Property<std::wstring>& label_;          // = options_.label
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			Property<D2D1_COLOR_F>& surfaceColor_;   // = options_.surfaceColor
			Property<D2D1_COLOR_F>& accentColor_;    // = options_.accentColor
			Property<D2D1_COLOR_F>& outlineColor_;   // = options_.outlineColor
			TextStyleProperty labelStyle_;
			TextStyleProperty valueStyle_;
			Property<bool>& fullCircle_;             // = options_.fullCircle
			Property<float>& value_;                 // = options_.value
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

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_KNOB_HPP
