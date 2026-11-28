#ifndef FUSION_UI_COMPONENTS_OVERLAYS_TOAST_HPP
#define FUSION_UI_COMPONENTS_OVERLAYS_TOAST_HPP

// Toast：右下 / 右上堆叠通知（shadcn sonner 风格）。
//
// 规格：进入 / 退出各 160ms（R23 AnimateSlot）、3s 自动消失、可手动关闭；
// 位置由外层 Overlay 的显式 bounds 决定（堆叠 = 多个 Toast 的 bounds 依次上移），
// 动画只改视觉（透明度 + 8px 位移），不动布局。

#include "fusion/ui/components/primitives/label.hpp"


namespace fusion::ui {
	namespace detail {

		enum class ToastPlacement {
			BottomRight = 0,
			TopRight = 1,
		};

		class Toast final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			struct Options {
				Property<std::wstring> title{};
				Property<std::wstring> description{};
				Property<int> variant{ 0 };
				ToastPlacement placement = ToastPlacement::BottomRight;   // 构造期常量
				double autoDismissMs = 3000.0;
				Size width = 320.0f;    // R62 一等尺寸（Add 时消费）
			};

			struct Slots {};
			struct Events { ::ui::Signal<> closed; };

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			Toast(Options& options, Slots&, Events& events, const Context& context)
				: storage_(std::nullopt),
				  options_(options),
				  events_(events),
				  placement_(options.placement),
				  autoDismissMs_(options.autoDismissMs),
				  dwriteFactory_(context.dwriteFactory),
				  title_(options.title),
				  description_(options.description),
				  variant_(options.variant),
				  title(options.title),
				  description(options.description),
				  variant(options.variant) {
				onClosed_ = [this]() { events_.closed.Emit(); };
				WireProperties();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Toast(std::wstring title, std::wstring description, int variant, ToastPlacement placement,
				double autoDismissMs, const ::ui::ThemeTokens& tokens, ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> titleFormat, ComPtr<IDWriteTextFormat> format,
				std::function<void()> onClosed)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(storage_->events),
				  placement_(placement),
				  autoDismissMs_(autoDismissMs),
				  tokens_(tokens),
				  dwriteFactory_(std::move(dwriteFactory)),
				  titleFormat_(std::move(titleFormat)),
				  format_(std::move(format)),
				  onClosed_(std::move(onClosed)),
				  title_(options_.title),
				  description_(options_.description),
				  variant_(options_.variant),
				  title(options_.title),
				  description(options_.description),
				  variant(options_.variant) {
				options_.title = std::move(title);
				options_.description = std::move(description);
				options_.variant.StoreSilently(variant);
				titleStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(titleFormat_.Get(), tokens.foreground);
				});
				descriptionStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), tokens.mutedForeground);
				});
				WireProperties();
			}

			void InitializeLook(const ::ui::ThemeTokens& tokens, ComPtr<IDWriteTextFormat> titleFormat,
				ComPtr<IDWriteTextFormat> format) {
				tokens_ = tokens;
				titleFormat_ = std::move(titleFormat);
				format_ = std::move(format);
				titleStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(titleFormat_.Get(), tokens_.foreground);
				});
				descriptionStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), tokens_.mutedForeground);
				});
			}

			// 常驻排帧：3s 自动消失的计时器需要帧；关闭过渡也需要。
			[[nodiscard]] bool IsAnimating() const override { return !closed_; }
			[[nodiscard]] bool IsDynamic() const override { return true; }
			[[nodiscard]] bool SupportsCachedRendering() const override { return false; }

			[[nodiscard]] bool IsFocusable() const override { return !closed_ && enabled_; }

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"enter", 0.0f);
				RegisterAnimationSlot(L"exit", 0.0f);
				RegisterAnimationSlot(L"closeHover", 0.0f);
				AnimateSlot(L"enter", 1.0f, 0.16);
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!context || closed_) {
					return;
				}
				const auto now = std::chrono::steady_clock::now();
				if (!timerStarted_) {
					timerStarted_ = true;
					startedAt_ = now;
				}
				if (!dismissing_ && autoDismissMs_ > 0.0
					&& std::chrono::duration<double, std::milli>(now - startedAt_).count() >= autoDismissMs_) {
					dismiss();
				}
				const float enter = AnimationSlotValue(L"enter", 1.0f);
				const float exit = AnimationSlotValue(L"exit", 0.0f);
				const float alpha = enter * (1.0f - exit);
				if (exit >= 0.999f) {
					FinishClose();
					return;
				}
				const float slide = (1.0f - enter) * 8.0f + exit * 8.0f;
				const float direction = placement_ == ToastPlacement::TopRight ? -1.0f : 1.0f;
				const float offset = slide * direction;
				const D2D1_RECT_F rect = D2D1::RectF(bounds_.left, bounds_.top + offset, bounds_.right, bounds_.bottom + offset);
				context->PushAxisAlignedClip(D2D1::RectF((std::min)(bounds_.left, rect.left), (std::min)(bounds_.top, rect.top),
					(std::max)(bounds_.right, rect.right), (std::max)(bounds_.bottom, rect.bottom) + 8.0f),
					D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				const ::ui::ThemeTokens& tokens = tokens_;
				D2D1_COLOR_F accent = tokens.primary;
				if (variant_.Get() == 1) {
					accent = prims::Mix(tokens.primary, tokens.mutedForeground, 0.55f);
				}
				else if (variant_.Get() == 2) {
					accent = tokens.destructive;
				}
				prims::FillRounded(context, rect, 8.0f, tokens.popover, alpha);
				prims::StrokeRounded(context, rect, 8.0f, tokens.border, alpha);
				// 左侧 3px 语义条。
				const D2D1_RECT_F bar = D2D1::RectF(rect.left + 12.0f, rect.top + 12.0f, rect.left + 15.0f, rect.bottom - 12.0f);
				prims::FillRounded(context, bar, 1.5f, accent, alpha * 0.9f);
				const float textLeft = rect.left + 26.0f;
				const float textRight = rect.right - 14.0f - 22.0f;
				float y = rect.top + 12.0f;
				const float titleHeight = title_.Get().empty() ? 0.0f
					: prims::TextMetrics(dwriteFactory_.Get(), titleFormat_.Get(), title_.Get(), (std::max)(0.0f, textRight - textLeft)).height;
				if (titleHeight > 0.0f) {
					TextStyle style = titleStyle_.Get();
					style.horizontalAlign = HorizontalAlign::Left;
					style.verticalAlign = VerticalAlign::Top;
					style.color = prims::WithAlpha(tokens.foreground, alpha);
					prims::DrawText(context, dwriteFactory_.Get(), titleFormat_.Get(),
						D2D1::RectF(textLeft, y, textRight, y + titleHeight), title_.Get(), style);
					y += titleHeight + 2.0f;
				}
				if (!description_.Get().empty()) {
					const float descriptionHeight = prims::WrappedTextHeight(dwriteFactory_.Get(), format_.Get(),
						description_.Get(), (std::max)(0.0f, textRight - textLeft), descriptionStyle_.Get());
					if (descriptionHeight > 0.0f) {
						TextStyle style = descriptionStyle_.Get();
						style.horizontalAlign = HorizontalAlign::Left;
						style.verticalAlign = VerticalAlign::Top;
						style.color = prims::WithAlpha(tokens.mutedForeground, alpha);
						prims::DrawText(context, dwriteFactory_.Get(), format_.Get(),
							D2D1::RectF(textLeft, y, textRight, y + descriptionHeight), description_.Get(), style, DWRITE_WORD_WRAPPING_WRAP);
					}
				}
				const D2D1_RECT_F closeRect = CloseRect();
				const float hover = AnimationSlotValue(L"closeHover", 0.0f);
				if (hover > 0.001f) {
					prims::FillRounded(context, closeRect, 4.0f, tokens.foreground, 0.08f * hover * alpha);
				}
				auto* closeBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
					prims::WithAlpha(tokens.mutedForeground, alpha * (0.70f + 0.30f * hover)));
				const float cx = (closeRect.left + closeRect.right) * 0.5f;
				const float cy = (closeRect.top + closeRect.bottom) * 0.5f;
				context->DrawLine(D2D1::Point2F(cx - 3.5f, cy - 3.5f), D2D1::Point2F(cx + 3.5f, cy + 3.5f), closeBrush, 1.2f);
				context->DrawLine(D2D1::Point2F(cx + 3.5f, cy - 3.5f), D2D1::Point2F(cx - 3.5f, cy + 3.5f), closeBrush, 1.2f);
				context->PopAxisAlignedClip();
			}

			[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F point) const override {
				if (!closed_ && prims::HitRect(CloseRect(), LocalPoint(point))) {
					return CursorKind::Hand;
				}
				return CursorKind::Arrow;
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				const bool over = !closed_ && prims::HitRect(CloseRect(), LocalPoint(point));
				if (over != closeHovered_) {
					closeHovered_ = over;
					AnimateSlot(L"closeHover", over ? 1.0f : 0.0f, 0.09);
				}
			}

			void OnPointerHover(D2D1_POINT_2F point) override {
				OnPointerMove(point);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				const bool shouldClose = pressed_ && !ConsumeClickSuppression() && !closed_
					&& prims::HitRect(CloseRect(), LocalPoint(point));
				UIComponent::OnPointerUp(point);
				if (shouldClose) {
					dismiss();
				}
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_ESCAPE) {
					dismiss();
				}
			}

			// 动作（R29）：开始 160ms 退出过渡；结束后隐藏并回调一次。
			void dismiss() {
				if (closed_ || dismissing_) {
					return;
				}
				dismissing_ = true;
				AnimateSlot(L"exit", 1.0f, 0.16);
				if (AnimationSlotValue(L"exit", 0.0f) >= 0.999f) {
					FinishClose();
				}
			}

			[[nodiscard]] bool Dismissing() const { return dismissing_; }
			[[nodiscard]] bool Closed() const { return closed_; }
			[[nodiscard]] int DismissCount() const { return dismissCount_; }
			[[nodiscard]] float EnterProgress() const { return AnimationSlotValue(L"enter", 1.0f); }
			[[nodiscard]] float ExitProgress() const { return AnimationSlotValue(L"exit", 0.0f); }

			[[nodiscard]] D2D1_RECT_F CloseRect() const {
				return D2D1::RectF(bounds_.right - 34.0f, bounds_.top + 8.0f, bounds_.right - 10.0f, bounds_.top + 32.0f);
			}

			Property<std::wstring>& title;
			Property<std::wstring>& description;
			Property<int>& variant;

		private:
			void FinishClose() {
				if (closed_) {
					return;
				}
				closed_ = true;
				++dismissCount_;
				visible = false;
				if (onClosed_) {
					onClosed_();
				}
			}

			void WireProperties() {
				title_.AddOnDirty([this] { MarkContentChanged(); });
				description_.AddOnDirty([this] { MarkContentChanged(); });
				variant_.AddOnDirty([this] { MarkContentChanged(); });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Events& events_;
			Property<std::wstring>& title_;          // = options_.title
			Property<std::wstring>& description_;    // = options_.description
			Property<int>& variant_;                 // = options_.variant
			ToastPlacement placement_ = ToastPlacement::BottomRight;
			double autoDismissMs_ = 3000.0;
			::ui::ThemeTokens tokens_{};
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> titleFormat_;
			ComPtr<IDWriteTextFormat> format_;
			TextStyleProperty titleStyle_;
			TextStyleProperty descriptionStyle_;
			std::function<void()> onClosed_;
			std::chrono::steady_clock::time_point startedAt_{};
			bool timerStarted_ = false;
			bool closeHovered_ = false;
			bool dismissing_ = false;
			bool closed_ = false;
			int dismissCount_ = 0;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_OVERLAYS_TOAST_HPP
