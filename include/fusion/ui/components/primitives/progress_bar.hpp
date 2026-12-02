#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_PROGRESS_BAR_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_PROGRESS_BAR_HPP

// ProgressBar：由 UIAnimation 驱动的进度条。

#include "fusion/ui/components/primitives/slider.hpp"
#include "fusion/ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class ProgressBar final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			//  值语义：Options.value 存**目标值**（外部可写、可读回），实际绘制走补间；
			//  写 value → 下一帧动画到新目标（与改造前的 WidgetCell 通路一致）。
			struct Options {
				Property<std::wstring> label{};
				Property<float> value{ 0.0f };
				Property<D2D1_COLOR_F> surfaceColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> accentColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> textColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				UIAnimation* animation = nullptr;   // 外部动画时钟（构造期）
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height{};
			};

			struct Slots {};
			struct Events {};

			static constexpr bool kAcceptsChildren = false;

			// 带外部动画时钟（demo/gallery 的"动态进度条"）：宿主据此持续出帧。
			bool HasExternalFrameDriver() const override { return animation_ != nullptr; }

			template <class Context>
			ProgressBar(Options& options, Slots&, Events&, const Context& context)
				: options_(options),
				  dwriteFactory_(context.dwriteFactory),
				  label_(options.label),
				  surfaceColor_(options.surfaceColor),
				  accentColor_(options.accentColor),
				  animation_(options.animation),
				  label(options.label),
				  textStyle(textStyle_) {
				WireProperties();
				SyncSurface();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			ProgressBar(std::wstring label, ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& textColor,
				UIAnimation* animation)
				: storage_(std::in_place),
				  options_(storage_->options),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  label_(options_.label),
				  surfaceColor_(options_.surfaceColor),
				  accentColor_(options_.accentColor),
				  animation_(animation),
				  label(options_.label),
				  textStyle(textStyle_) {
				options_.label = std::move(label);
				StoreIfUnset(options_.surfaceColor, surfaceColor);
				StoreIfUnset(options_.accentColor, accentColor);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor);
				});
				WireProperties();
				SyncSurface();
			}

			// 框架引导：format 与主题色由 facade 注入。
			void InitializeLook(ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& textColor) {
				format_ = std::move(format);
				StoreIfUnset(options_.surfaceColor, surfaceColor);
				StoreIfUnset(options_.accentColor, accentColor);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor);
				});
				SyncSurface();
			}

			static void StoreIfUnset(Property<D2D1_COLOR_F>& property, const D2D1_COLOR_F& value) {
				if (property.Get().a <= 0.0f) {
					property.StoreSilently(value);
				}
			}

			// 只有"动画在跑"或"还没把最终值画出来"时才需要每帧重绘。
			// 以前恒 true，静态进度条也会每帧重画——页面静止时白烧 CPU，
			// 诊断面板上也永远显示它在重建。
			bool IsDynamic() const override {
				if (animation_) {
					return animation_->IsAnimating()
						|| !NearlyEqual(lastDrawnProgress_, Clamp01(animation_->Value()), 0.0001f);
				}
				return valueAnimation_.IsAnimating()
					|| !NearlyEqual(lastDrawnProgress_, Value(), 0.0001f);
			}
			bool SupportsCachedRendering() const override { return false; }

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(valueAnimation_, Value());
				}
			}

			// 值由宿主每帧推进的三角波驱动（见 UiHost::Render），但这个控件
			// 以前从不自己"要帧"：别的动画控件一动它才跟着动，别的动画一停
			// 它就冻在最后一格上。WantsFrameTick 必须跟 IsDynamic 对齐，
			// 动画才真的每一帧都算数，诊断分子也才会把它记成 #5 直绘。
			bool WantsFrameTick() const override { return IsDynamic(); }

			// 目标值落在 Options.value；绘制走补间（valueAnimation_ 或外部时钟）。
			void SetValue(float value) {
				const float clamped = Clamp01(value);
				if (NearlyEqual(options_.value.Get(), clamped, 0.0001f)) {
					return;
				}
				options_.value.StoreSilently(clamped);
				// 有宿主时钟时做 0.16s 补间；没有动画系统时 Animate 自动退化为直接赋值。
				Animate(valueAnimation_, clamped, 0.16, 0.3, 0.3);
			}

			float Value() const { return Clamp01(options_.value.Get()); }

			void Render(ID2D1DeviceContext* context) override {
				float progress = Clamp01(animation_ ? animation_->Value() : valueAnimation_.Value());
				const int progressPercent = static_cast<int>(progress * 100.0f);
				if (cachedProgressPercent_ != progressPercent) {
					std::wstringstream ss;
					ss << label_.Get() << L"  " << progressPercent << L"%";
					cachedProgressLabel_ = ss.str();
					cachedProgressPercent_ = progressPercent;
				}
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, textStyle_->color), cachedProgressLabel_, D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + 18.0f), &textStyle_.Get());
				D2D1_RECT_F track = D2D1::RectF(bounds_.left, bounds_.top + 20.0f, bounds_.right, bounds_.top + 32.0f);
				// 轨道表面（底色 + 圆角）由 SurfaceStyle 驱动；进度填充条本身仍是硬编码几何。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, surfaceColor_);
				FillSurface(context, track, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				DrawSurfaceBorder(context, track, frame, PrepareSharedBrush(context, SharedBrushSlot::Secondary, surfaceColor_));
				D2D1_RECT_F fill = D2D1::RectF(track.left, track.top, track.left + (track.right - track.left) * progress, track.bottom);
				context->FillRoundedRectangle(D2D1::RoundedRect(fill, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_));
				// 记下画出去的值：动画停了但最终值还没画时，IsDynamic 靠这个再要一帧。
				lastDrawnProgress_ = progress;
			}

			Property<std::wstring>& label;
			TextStyleProperty& textStyle;

		private:
			void WireProperties() {
				label_.AddOnDirty([this] { MarkContentChanged(); });
				surfaceColor_.AddOnDirty([this] { SyncSurface(); MarkContentChanged(); });
				accentColor_.AddOnDirty([this] { MarkContentChanged(); });
			}

			void SyncSurface() {
				surface_ = SurfaceStyle::Uniform(0.0f, options_.surfaceColor.Get(), 8.0f,
					EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Property<std::wstring>& label_;          // = options_.label
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			Property<D2D1_COLOR_F>& surfaceColor_;   // = options_.surfaceColor
			Property<D2D1_COLOR_F>& accentColor_;    // = options_.accentColor
			UIAnimation* animation_ = nullptr;
			UIAnimation valueAnimation_{};
			// 上一帧画出去的进度；-1 表示还没画过。
			mutable float lastDrawnProgress_ = -1.0f;
			TextStyleProperty textStyle_;
			mutable int cachedProgressPercent_ = -1;
			mutable std::wstring cachedProgressLabel_;
			// 轨道表面样式（边框/圆角/内边距）。公开 setter 见 SetSurfaceStyle。
			SurfaceStyle surface_{};

		public:
			// 逐边/逐角定制入口：控件不再硬编码轨道的圆角与边框。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};


	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_PROGRESS_BAR_HPP
