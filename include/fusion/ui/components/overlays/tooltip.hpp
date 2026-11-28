#ifndef FUSION_UI_COMPONENTS_OVERLAYS_TOOLTIP_HPP
#define FUSION_UI_COMPONENTS_OVERLAYS_TOOLTIP_HPP

// Tooltip: hover 400ms delay + 160ms fade-in, Popup lane, follows anchor, Esc closes.
//
// The component itself is the trigger (bounds = trigger rect); the bubble is drawn
// outside those bounds, so the facade must put it in the Popup lane. Only the trigger
// participates in hit testing, so the bubble never blocks content underneath.
// Fade/hover motion uses ui::animate (AnimationRuntime), i.e. the same R23 backend as
// Skeleton; no per-frame manual interpolation and no std::this_thread.

#include "fusion/ui/core/animation.hpp"
#include "fusion/ui/components/primitives/label.hpp"
#include "fusion/ui/detail/popup.hpp"


namespace fusion::ui {
	namespace detail {

		class Tooltip final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			struct Options {
				Property<std::wstring> trigger{ std::wstring(L"悬停查看") };
				Property<std::wstring> text{};
				double delayMs = 400.0;   // 构造期常量
				Size width = 128.0f;      // R62 一等尺寸（Add 时消费）
			};

			struct Slots {};
			struct Events {};

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			Tooltip(Options& options, Slots&, Events&, const Context& context)
				: options_(options),
				  delayMs_(options.delayMs),
				  dwriteFactory_(context.dwriteFactory),
				  trigger_(options.trigger),
				  tip_(options.text),
				  showDriver_([this]() { return showValue_; },
					  [this](float value) {
						  showValue_ = (std::clamp)(value, 0.0f, 1.0f);
						  MarkCacheDirty();
					  }),
				  hoverDriver_([this]() { return hoverValue_; },
					  [this](float value) {
						  hoverValue_ = (std::clamp)(value, 0.0f, 1.0f);
						  MarkCacheDirty();
					  }),
				  trigger(trigger_),
				  tip(tip_) {
				WireProperties();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Tooltip(std::wstring trigger, std::wstring tip, double delayMs, const ::ui::ThemeTokens& tokens,
				ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> format,
				ComPtr<IDWriteTextFormat> tipFormat)
				: storage_(std::in_place),
				  delayMs_(delayMs),
				  tokens_(tokens),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  tipFormat_(std::move(tipFormat)),
				  triggerStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), tokens.mutedForeground), [this]() { MarkContentChanged(); })),
				  tipStyle_(MakeTextStyleProperty(CaptureTextStyle(tipFormat_.Get(), tokens.primaryForeground), [this]() { MarkContentChanged(); })),
				  options_(storage_->options),
				  trigger_(options_.trigger),
				  tip_(options_.text),
				  showDriver_([this]() { return showValue_; },
					  [this](float value) {
						  showValue_ = (std::clamp)(value, 0.0f, 1.0f);
						  MarkCacheDirty();
					  }),
				  hoverDriver_([this]() { return hoverValue_; },
					  [this](float value) {
						  hoverValue_ = (std::clamp)(value, 0.0f, 1.0f);
						  MarkCacheDirty();
					  }),
				  trigger(trigger_),
				  tip(tip_) {
				options_.trigger = std::move(trigger);
				options_.text = std::move(tip);
				WireProperties();
			}

			// 框架引导：tokens 与两个 format 由 facade 注入，派生两个 TextStyle。
			void InitializeLook(const ::ui::ThemeTokens& tokens, ComPtr<IDWriteTextFormat> format,
				ComPtr<IDWriteTextFormat> tipFormat) {
				tokens_ = tokens;
				format_ = std::move(format);
				tipFormat_ = std::move(tipFormat);
				triggerStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), tokens_.mutedForeground);
				});
				tipStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(tipFormat_.Get(), tokens_.primaryForeground);
				});
			}

			[[nodiscard]] bool IsFocusable() const override { return enabled_; }

			// R55：气泡可见期参与"后开在最上"的 Popup lane 排序；不改变 HasOpenPopup
			// 的模态语义（Tooltip 依然不吃指针/不抢焦点）。
			[[nodiscard]] bool PopupOpenForOrder() const override { return showValue_ > 0.001f; }

			[[nodiscard]] bool IsAnimating() const override {
				// Keep frames while the 400ms delay is pending; after that the
				// AnimationRuntime requests frames itself while the fade is running.
				return pending_ || std::fabs(showValue_ - showTarget_) > 0.001f
					|| std::fabs(hoverValue_ - hoverTarget_) > 0.001f;
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!context) {
					return;
				}
				++renderCount_;
				const auto now = std::chrono::steady_clock::now();
				const double elapsed = std::chrono::duration<double, std::milli>(now - hoverStartedAt_).count();
				if (hoverActive_) {
					lastHoverElapsedMs_ = elapsed;
				}
				if (hoverActive_ && pending_ && elapsed >= delayMs_) {
					pending_ = false;
					StartShow(1.0f);
				}

				// Trigger (inside bounds): secondary fill + 1px border + muted text.
				const D2D1_COLOR_F triggerFill = prims::Mix(tokens_.secondary, tokens_.accent, 0.5f + 0.5f * hoverValue_);
				prims::FillRounded(context, bounds_, 6.0f, triggerFill, enabled_ ? 1.0f : 0.55f);
				prims::StrokeRounded(context, bounds_, 6.0f, tokens_.border, enabled_ ? 1.0f : 0.45f);
				TextStyle triggerStyle = triggerStyle_.Get();
				triggerStyle.horizontalAlign = HorizontalAlign::Center;
				triggerStyle.verticalAlign = VerticalAlign::Center;
				triggerStyle.color = prims::WithAlpha(tokens_.mutedForeground, enabled_ ? 1.0f : 0.55f);
				prims::DrawText(context, dwriteFactory_.Get(), format_.Get(), prims::Inset(bounds_, 8.0f, 0.0f, 8.0f, 0.0f),
					trigger_.Get(), triggerStyle);

				if (showValue_ <= 0.001f || tip_.Get().empty()) {
					return;
				}
				const float tipAlpha = showValue_ * (enabled_ ? 1.0f : 0.55f);
				const float textWidth = (std::min)(prims::TextWidth(dwriteFactory_.Get(), tipFormat_.Get(), tip_.Get()), 260.0f);
				const float bubbleWidth = (std::max)(80.0f, textWidth + 24.0f);
				const float bubbleHeight = 28.0f;
				const float centerX = (bounds_.left + bounds_.right) * 0.5f;
				float bubbleTop = bounds_.top - bubbleHeight - 8.0f;
				if (bubbleTop < 2.0f) {
					bubbleTop = bounds_.bottom + 8.0f;
				}
				bubbleTop += (1.0f - showValue_) * 4.0f;
				const float bubbleLeft = centerX - bubbleWidth * 0.5f;
				const D2D1_RECT_F bubble = D2D1::RectF(bubbleLeft, bubbleTop, bubbleLeft + bubbleWidth, bubbleTop + bubbleHeight);
				// R55：气泡与其它弹层同一个表面入口（R47 柔和阴影 + popover 底 + 1px border + 圆角 8）。
				DrawPopupSurface(context, bubble, kPopupSurfaceRadius, tokens_, tipAlpha);
				TextStyle tipStyle = tipStyle_.Get();
				tipStyle.horizontalAlign = HorizontalAlign::Center;
				tipStyle.verticalAlign = VerticalAlign::Center;
				tipStyle.color = prims::WithAlpha(tokens_.foreground, tipAlpha);
				prims::DrawText(context, dwriteFactory_.Get(), tipFormat_.Get(), bubble, tip_.Get(), tipStyle);
			}

			[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F) const override {
				return enabled_ ? CursorKind::Hand : CursorKind::Arrow;
			}

			void OnHover(bool hovered) override {
				if (hovered == hoverActive_) {
					return;
				}
				hoverActive_ = hovered;
				if (hovered) {
					++hoverOns_;
				}
				else {
					++hoverOffs_;
				}
				StartHover(hovered ? 1.0f : 0.0f);
				if (hovered) {
					hoverStartedAt_ = std::chrono::steady_clock::now();
					pending_ = true;
				}
				else {
					pending_ = false;
					if (showValue_ > 0.001f) {
						StartShow(0.0f);
					}
				}
			}

			// The host only dispatches OnPointerHover on WM_MOUSEMOVE (not
			// OnPointerMove), so the hover transition is driven from here too.
			void OnPointerHover(D2D1_POINT_2F point) override {
				const bool inside = ContainsPoint(point);
				if (inside != hoverActive_) {
					OnHover(inside);
				}
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_ESCAPE) {
					hide();
				}
			}

			// Action (R29): hide the bubble immediately (Esc / external control).
			void hide() {
				pending_ = false;
				hoverActive_ = false;
				StartHover(0.0f);
				if (showValue_ > 0.001f) {
					StartShow(0.0f);
				}
			}

			// Action: show the bubble without the hover delay (pre-warm / demo control).
			void showNow() {
				pending_ = false;
				StartShow(1.0f);
			}

			[[nodiscard]] bool Pending() const { return pending_; }
			[[nodiscard]] bool HoverActive() const { return hoverActive_; }
			[[nodiscard]] int RenderCount() const { return renderCount_; }
			[[nodiscard]] int ShowStartCount() const { return showStarts_; }
			[[nodiscard]] int HoverOnCount() const { return hoverOns_; }
			[[nodiscard]] int HoverOffCount() const { return hoverOffs_; }
			[[nodiscard]] double LastHoverElapsedMs() const { return lastHoverElapsedMs_; }
			[[nodiscard]] bool TipVisible() const { return showValue_ > 0.5f; }
			[[nodiscard]] float ShowProgress() const { return showValue_; }

			[[nodiscard]] D2D1_RECT_F BubbleRect() const {
				const float textWidth = (std::min)(prims::TextWidth(dwriteFactory_.Get(), tipFormat_.Get(), tip_.Get()), 260.0f);
				const float bubbleWidth = (std::max)(80.0f, textWidth + 24.0f);
				const float centerX = (bounds_.left + bounds_.right) * 0.5f;
				float top = bounds_.top - 36.0f;
				if (top < 2.0f) {
					top = bounds_.bottom + 8.0f;
				}
				return D2D1::RectF(centerX - bubbleWidth * 0.5f, top, centerX + bubbleWidth * 0.5f, top + 28.0f);
			}

			Property<std::wstring>& trigger;
			Property<std::wstring>& tip;

		private:
			void StartShow(float target) {
				showTarget_ = target;
				if (target > 0.0f) {
					// R55：气泡出现即置顶（后开的气泡压住先开的弹层）。
					BringPopupToFront();
				}
				++showStarts_;
				showAnimation_ = ::ui::animate_for(this, showDriver_,
					{ ::ui::KeyframeOf<float>{ 1.0f, target } },
					{ .duration = 0.16, .easing = ::ui::Easing::EaseOut });
			}

			void StartHover(float target) {
				hoverTarget_ = target;
				hoverAnimationDriver_ = ::ui::animate_for(this, hoverDriver_,
					{ ::ui::KeyframeOf<float>{ 1.0f, target } },
					{ .duration = 0.10, .easing = ::ui::Easing::EaseOut });
			}

			void WireProperties() {
				trigger_.AddOnDirty([this] { MarkContentChanged(); });
				tip_.AddOnDirty([this] { MarkContentChanged(); });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Property<std::wstring>& trigger_;   // = options_.trigger
			Property<std::wstring>& tip_;       // = options_.text
			double delayMs_ = 400.0;
			::ui::ThemeTokens tokens_{};
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ComPtr<IDWriteTextFormat> tipFormat_;
			TextStyleProperty triggerStyle_;
			TextStyleProperty tipStyle_;
			 Property<float&> showDriver_;
			 Property<float&> hoverDriver_;
			::ui::Animation showAnimation_{};
			::ui::Animation hoverAnimationDriver_{};
			std::chrono::steady_clock::time_point hoverStartedAt_{};
			float showValue_ = 0.0f;
			float showTarget_ = 0.0f;
			float hoverValue_ = 0.0f;
			float hoverTarget_ = 0.0f;
			bool pending_ = false;
			bool hoverActive_ = false;
			int renderCount_ = 0;
			int showStarts_ = 0;
			int hoverOns_ = 0;
			int hoverOffs_ = 0;
			double lastHoverElapsedMs_ = -1.0;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_OVERLAYS_TOOLTIP_HPP
