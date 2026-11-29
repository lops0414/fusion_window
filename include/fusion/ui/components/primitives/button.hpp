#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_BUTTON_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_BUTTON_HPP

// Button：primary/secondary 两种视觉。

#include "fusion/ui/components/data/scroll_surface.hpp"
#include "fusion/ui/core/surface_style.hpp"

namespace fusion::ui {
	// 按钮变体：构造期决定，属于"外观"，不进布局。
	// （定义在组件层，API 层用 `using ButtonVariant = detail::ButtonVariant;` 转出，
	//   这样组件与 facade 共用同一个类型，不需要 int 中转。）
	enum class ButtonVariant {
		Primary,
		Secondary,
		Outline,
		Ghost,
		Link,
		Destructive,
	};

	namespace detail {

		class Button final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 4）----
			struct Options {
				Property<std::wstring> text{};
				Property<D2D1_COLOR_F> fillColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> outlineColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				// 外观策略（构造期；facade 据此解析调色板）：
				bool primary = false;      // 兼容旧写法
				ButtonVariant variant = ButtonVariant::Secondary;
				float fontSize = 0.0f;     // 0 = 主题 bodyFontSize
				Size width{};
				Size height{};
			};

			struct Slots {};
			struct Events { ::ui::Signal<> click; };

			static constexpr bool kAcceptsChildren = true;

			template <class Context>
			Button(Options& options, Slots&, Events& events, const Context& context)
				: options_(options),
				  events_(events),
				  dwriteFactory_(context.dwriteFactory),
				  text_(options.text),
				  primaryFillColor_(options.fillColor),
				  secondaryFillColor_(options.fillColor),
				  outlineColor_(options.outlineColor),
				  hoverFillColor_(),
				  text(options.text),
				  textStyle(textStyle_),
				  horizontalAlign(horizontalAlign_),
				  verticalAlign(verticalAlign_),
				  textPaddingX(textPaddingX_),
				  textPaddingY(textPaddingY_) {
				onClick_ = [this]() { events_.click.Emit(); };
				WireProperties();
				SyncSurface();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Button(std::wstring text, ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& primaryFillColor,
				const D2D1_COLOR_F& secondaryFillColor, const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor, std::function<void()> onClick, bool primary)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(storage_->events),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  text_(options_.text),
				  primaryFillColor_(options_.fillColor),
				  secondaryFillColor_(options_.fillColor),
				  outlineColor_(options_.outlineColor),
				  hoverFillColor_(),
				  onClick_(std::move(onClick)),
				  primary_(primary),
				  text(options_.text),
				  textStyle(textStyle_),
				  horizontalAlign(horizontalAlign_),
				  verticalAlign(verticalAlign_),
				  textPaddingX(textPaddingX_),
				  textPaddingY(textPaddingY_) {
				options_.text = std::move(text);
				options_.fillColor.StoreSilently(primaryFillColor);
				StoreIfUnset(options_.outlineColor, outlineColor);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor);
				});
				WireProperties();
				SyncSurface();
			}

		public:
			void InitializeLook(ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& fillColor,
				const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& textColor) {
				format_ = std::move(format);
				StoreIfUnset(options_.fillColor, fillColor);
				StoreIfUnset(options_.outlineColor, outlineColor);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor);
				});
				SyncSurface();
			}

		private:
			void SyncSurface() {
				surface_ = SurfaceStyle::Uniform(1.0f, options_.outlineColor.Get(), 12.0f,
					EdgeInsets{ 6.0f, 14.0f, 6.0f, 14.0f });
			}

			void WireProperties() {
				text_.AddOnDirty([this]() { MarkContentChanged(); });
				primaryFillColor_.AddOnDirty([this]() { MarkContentChanged(); });
				secondaryFillColor_.AddOnDirty([this]() { MarkContentChanged(); });
				outlineColor_.AddOnDirty([this]() { SyncSurface(); MarkContentChanged(); });
				hoverFillColor_.AddOnDirty([this]() { MarkContentChanged(); });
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
			Property<D2D1_COLOR_F>& primaryFillColor_;   // = options_.fillColor
			Property<D2D1_COLOR_F>& secondaryFillColor_; // = options_.fillColor（两槽同色）
			Property<D2D1_COLOR_F>& outlineColor_;       // = options_.outlineColor
			Property<D2D1_COLOR_F> hoverFillColor_;

		public:

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Hand; }

			// 8b：按钮内容实际尺寸 = 文本排版尺寸 + 内边距 + 边框占位（不读 preferred）。
			// 布局默认高度仍由 facade 的 InitPreferredHeight 决定，保持 v1 视觉基线；
			// 需要自适应时读 facade.ContentSize()。边框项用占位宽度而不是真实宽度：
			// 无描边变体（Ghost/Link）也要按有描边时算，自动宽度才逐像素一致。
			[[nodiscard]] D2D1_SIZE_F ContentSize(float availableWidth) const override {
				(void)availableWidth;
				if (!format_ || text_.Get().empty()) {
					return D2D1::SizeF(0.0f, 0.0f);
				}
				const DWRITE_TEXT_METRICS metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(),
					text_.Get(), &textStyle_.Get(), DWRITE_WORD_WRAPPING_NO_WRAP);
				const float border = 2.0f * kBorderPlaceholderWidth;
				return D2D1::SizeF(metrics.width + textPaddingX_ * 2.0f + border,
					metrics.height + textPaddingY_ * 2.0f + border);
			}

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"scrollbarVisibility", 0.0f);
			}

			void Render(ID2D1DeviceContext* context) override {
				// 表面样式：内边距由 textPadding 属性驱动（属性可随时改），
				// 边框颜色跟随 outlineColor，宽度随焦点加粗。
				SurfaceStyle frame = surface_;
				frame.padding = EdgeInsets{ textPaddingY_, textPaddingX_, textPaddingY_, textPaddingX_ };
				SyncSurfaceColor(frame, outlineColor_);
				// 无描边变体（Ghost/Link）的边框并不画，但**位置要留着**：SurfaceViewport
				// 把「边框宽度 + 内边距」算成内容内缩，边框宽度一旦变 0，内容区就比有描边的
				// 变体大 1px、文字整体偏左上 1px。这里把边框槽位补成标准宽度、颜色全透明
				// ——画出来看不见，占位与有描边时逐像素一致。
				const bool borderless = !frame.edges[kBorderTop].Draws();
				if (borderless) {
					for (auto& edge : frame.edges) {
						edge.visible = true;
						edge.width = kBorderPlaceholderWidth;
						edge.color = D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f);
					}
				}
				const float hover = HoverProgress();
				const float press = PressProgress();
				const float focus = FocusProgress();
				auto* fill = PrepareSharedBrush(context, SharedBrushSlot::Primary, primary_ ? primaryFillColor_ : secondaryFillColor_, 1.0f - 0.18f * hover - 0.12f * press);
				FillSurface(context, bounds_, frame, fill);
				// 悬停/按下覆盖底：Ghost/Link 这类常态填充透明的变体靠它给出交互反馈；
				// 有底色的变体不设（alpha 0），仍走上面那行的透明度调制，视觉不变。
				const D2D1_COLOR_F hoverFill = hoverFillColor_;
				if (hoverFill.a > 0.0f) {
					const float strength = (std::min)(1.0f, hover + 0.35f * press);
					if (strength > 0.001f) {
						auto* hoverBrush = PrepareSharedBrush(context, SharedBrushSlot::Primary, hoverFill, strength);
						FillSurface(context, bounds_, frame, hoverBrush);
					}
				}
				auto* outlineBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f);
				DrawSurfaceBorder(context, bounds_, frame.Scaled(1.0f + FocusProgress(), 0.55f + 0.45f * FocusProgress()), outlineBrush);
				// 无描边变体（Ghost/Link）没有边框可用作焦点指示，改画一圈独立的 ring。
				// 两个坑都踩过了：
				//   1) 环必须画在 bounds **内侧**——控件绘制被裁剪到自身 bounds，画到外面全被切掉；
				//   2) DrawSurfaceBorder 会用 style 里每边的颜色覆盖传入的 brush 颜色，
				//      所以环色要写进 ringStyle.edges[...].color，光给 brush 不生效。
				// 用 borderless（补占位之前的判定）：上面已经把边框补成透明可见。
				if (borderless && focus > 0.001f) {
					const D2D1_COLOR_F ring = ::fusion::ui::facade::ActiveThemeTokens().ring;
					SurfaceStyle ringStyle = frame;
					for (auto& edge : ringStyle.edges) {
						edge.visible = true;
						edge.width = kFocusRingWidth;
						edge.color = ring;
						edge.color.a *= focus;   // 焦点渐入：与边框变粗同步
					}
					ringStyle.radius = CornerRadius{
						(frame.radius.topLeft > kFocusRingInset) ? frame.radius.topLeft - kFocusRingInset : 0.0f,
						(frame.radius.topRight > kFocusRingInset) ? frame.radius.topRight - kFocusRingInset : 0.0f,
						(frame.radius.bottomRight > kFocusRingInset) ? frame.radius.bottomRight - kFocusRingInset : 0.0f,
						(frame.radius.bottomLeft > kFocusRingInset) ? frame.radius.bottomLeft - kFocusRingInset : 0.0f };
					const D2D1_RECT_F ringRect = D2D1::RectF(bounds_.left + kFocusRingInset, bounds_.top + kFocusRingInset,
						bounds_.right - kFocusRingInset, bounds_.bottom - kFocusRingInset);
					auto* ringBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, ring, 1.0f);
					DrawSurfaceBorder(context, ringRect, ringStyle, ringBrush);
				}
				const D2D1_RECT_F textRect = SurfaceViewport(bounds_, frame);
				TextStyle effectiveStyle = textStyle_;
				effectiveStyle.horizontalAlign = horizontalAlign_;
				effectiveStyle.verticalAlign = verticalAlign_;
				effectiveStyle.color = ApplyBrushOpacity(textStyle_->color, enabled_ ? 1.0f : 0.5f);
				auto* layout = layoutCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), text_.Get(), textRect.right - textRect.left, textRect.bottom - textRect.top, &effectiveStyle);
				auto* styledBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, effectiveStyle.color);
				if (layout) {
					context->DrawTextLayout(D2D1::Point2F(textRect.left, textRect.top), layout, styledBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
					// 下划线（Link 变体）：DWrite 的 run underline 在本机的 CJK 字体上实测
					// 落到布局盒之外、被 DRAW_TEXT_OPTIONS_CLIP 裁掉了（同一份 style 里的
					// 删除线是能出来的），所以自己按首行 baseline 画一条线：横向范围取
					// 排版后的文本盒（m.left / m.width 已经含对齐偏移），纵向取 baseline。
					if (underline_) {
						DWRITE_TEXT_METRICS metrics{};
						DWRITE_LINE_METRICS line{};
						UINT32 lineCount = 0;
						if (SUCCEEDED(layout->GetMetrics(&metrics))
							&& SUCCEEDED(layout->GetLineMetrics(&line, 1, &lineCount)) && lineCount > 0) {
							const float boxWidth = textRect.right - textRect.left;
							const float lineWidth = (std::min)(metrics.width, boxWidth);
							const float x = textRect.left + metrics.left;
							const float y = textRect.top + metrics.top + line.baseline + kUnderlineOffset;
							context->FillRectangle(D2D1::RectF(x, y, x + lineWidth, y + kUnderlineThickness), styledBrush);
						}
					}
				}
			}

			Property<std::wstring>& text;
			TextStyleProperty& textStyle;
			Property<HorizontalAlign>& horizontalAlign;
			Property<VerticalAlign>& verticalAlign;
			Property<float>& textPaddingX;
			Property<float>& textPaddingY;

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				// R15：用未变换的本地坐标判 pressed/click，与 HitTest 的逆变换同步。
				// 8a：拖拽越过阈值后与点击互斥（宿主已 SuppressClickForDrag）。
				bool shouldFire = pressed_ && !ConsumeClickSuppression() && ContainsPoint(point);
				UIComponent::OnPointerUp(point);
				if (shouldFire && onClick_) {
					onClick_();
				}
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if ((key == VK_SPACE || key == VK_RETURN) && onClick_) {
					onClick_();
				}
			}

		private:
			// 无描边变体的焦点环：环画在外框**内侧**（外侧会被控件裁剪掉），
			// kFocusRingInset 是环到外框的距离，kFocusRingWidth 是环的粗细。
			static constexpr float kFocusRingInset = 1.0f;
			static constexpr float kFocusRingWidth = 1.5f;
			// 无描边变体保留的边框占位宽度（DIP）：与有描边变体的标准描边同宽，
			// 保证文字/内容区在所有变体里逐像素对齐。
			static constexpr float kBorderPlaceholderWidth = 1.0f;
			// 自绘下划线的位置/粗细（DIP）：baseline 下方 2.5，留出一点空气感；
			// 粗细 1.0 与 DWrite 的下划线观感一致。
			static constexpr float kUnderlineOffset = 2.5f;
			static constexpr float kUnderlineThickness = 1.0f;


			// 文本下划线（Link 变体）。DWrite 的 run underline 在本机不可见，见 Render。
			bool underline_ = false;
			TextStyleProperty textStyle_;
			std::function<void()> onClick_;
			bool primary_ = false;
			// 阶段 4e 迁移时这四个初值随旧构造一起被删掉了：Property 默认构造 = Left/Top/0，
			// 于是文字贴左上角、内边距为 0（Render 里 frame.padding 取自 textPadding*）。
			// 这里用默认成员初值恢复迁移前的 Center/Center/14/6（两套构造都吃得到）。
			Property<HorizontalAlign> horizontalAlign_{ HorizontalAlign::Center,
				[this]() { MarkContentChanged(); } };
			Property<VerticalAlign> verticalAlign_{ VerticalAlign::Center,
				[this]() { MarkContentChanged(); } };
			Property<float> textPaddingX_{ 14.0f, [this]() { MarkContentChanged(); } };
			Property<float> textPaddingY_{ 6.0f, [this]() { MarkContentChanged(); } };
			mutable TextLayoutCache layoutCache_;
			// 表面样式（边框/圆角/内边距）。公开 setter 见 SetSurfaceStyle。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 12.0f,
				EdgeInsets{ 6.0f, 14.0f, 6.0f, 14.0f });

		public:
			// 逐边/逐角定制入口：控件不再硬编码边框。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }

			// 悬停/按下的覆盖底色：Ghost/Link 这类常态填充透明的变体用它做交互反馈；
			// 传 alpha == 0 的色 = 关掉（恢复"只调制原填充透明度"的老行为）。
			void SetHoverFillColor(const D2D1_COLOR_F& color) { hoverFillColor_ = color; }
			[[nodiscard]] D2D1_COLOR_F HoverFillColor() const { return hoverFillColor_; }

			// 文本下划线（Link 变体常驻）：关掉 = 普通按钮行为。
			void SetTextUnderline(bool on) {
				if (underline_ == on) {
					return;
				}
				underline_ = on;
				MarkContentChanged();
			}
			[[nodiscard]] bool TextUnderline() const { return underline_; }
		};


	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_BUTTON_HPP
