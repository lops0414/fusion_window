#ifndef FUSION_UI_COMPONENTS_DATA_EMPTY_STATE_HPP
#define FUSION_UI_COMPONENTS_DATA_EMPTY_STATE_HPP

// Empty：空状态（shadcn empty state）。
//
// 规格：图标 + 标题 + 描述 + 可选 Action 按钮，整体居中；Action 可点击/键盘触发；
// 出现 120ms 淡入、hover 100ms（R23），全部走 AnimateSlot，不动布局。

#include "fusion/ui/components/primitives/label.hpp"

namespace fusion::ui {
	namespace detail {

		class EmptyState final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			struct Options {
				Property<std::wstring> title{ std::wstring(L"暂无内容") };
				Property<std::wstring> description{};
				Property<std::wstring> actionText{};
				// 6 个主题色：a == 0 时由 facade 注入当前 tokens
				Property<D2D1_COLOR_F> foreground{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> mutedForeground{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> muted{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> border{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> primary{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> primaryForeground{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height{};
			};

			struct Slots {};
			struct Events { ::ui::Signal<> action; };

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			EmptyState(Options& options, Slots&, Events& events, const Context& context)
				: options_(options),
				  events_(events),
				  dwriteFactory_(context.dwriteFactory),
				  title_(options.title),
				  description_(options.description),
				  actionText_(options.actionText),
				  foreground_(options.foreground),
				  mutedForeground_(options.mutedForeground),
				  muted_(options.muted),
				  border_(options.border),
				  primary_(options.primary),
				  primaryForeground_(options.primaryForeground),
				  title(options.title),
				  description(options.description),
				  actionText(options.actionText) {
				WireProperties();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			EmptyState(std::wstring title, std::wstring description, std::wstring actionText,
				ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> titleFormat,
				ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& foreground,
				const D2D1_COLOR_F& mutedForeground, const D2D1_COLOR_F& muted,
				const D2D1_COLOR_F& border, const D2D1_COLOR_F& primary,
				const D2D1_COLOR_F& primaryForeground)
				: storage_(std::in_place),
				  titleFormat_(std::move(titleFormat)),
				  format_(std::move(format)),
				  options_(storage_->options),
				  events_(storage_->events),
				  dwriteFactory_(std::move(dwriteFactory)),
				  title_(options_.title),
				  description_(options_.description),
				  actionText_(options_.actionText),
				  foreground_(options_.foreground),
				  mutedForeground_(options_.mutedForeground),
				  muted_(options_.muted),
				  border_(options_.border),
				  primary_(options_.primary),
				  primaryForeground_(options_.primaryForeground),
				  title(options_.title),
				  description(options_.description),
				  actionText(options_.actionText) {
				options_.title = std::move(title);
				options_.description = std::move(description);
				options_.actionText = std::move(actionText);
				StoreIfUnset(options_.foreground, foreground);
				StoreIfUnset(options_.mutedForeground, mutedForeground);
				StoreIfUnset(options_.muted, muted);
				StoreIfUnset(options_.border, border);
				StoreIfUnset(options_.primary, primary);
				StoreIfUnset(options_.primaryForeground, primaryForeground);
				WireProperties();
			}

			// 框架引导：两个 format 由 facade 解析后注入（首个构造参数已含主题色）。
			void InitializeLook(ComPtr<IDWriteTextFormat> titleFormat, ComPtr<IDWriteTextFormat> format) {
				titleFormat_ = std::move(titleFormat);
				format_ = std::move(format);
			}

			static void StoreIfUnset(Property<D2D1_COLOR_F>& property, const D2D1_COLOR_F& value) {
				if (property.Get().a <= 0.0f) {
					property.StoreSilently(value);
				}
			}

			[[nodiscard]] bool IsFocusable() const override {
				return !actionText_.Get().empty() && enabled_;
			}

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"appear", 0.0f);
				RegisterAnimationSlot(L"actionHover", 0.0f);
				AnimateSlot(L"appear", 1.0f, 0.12);
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!context) {
					return;
				}
				context->PushAxisAlignedClip(bounds_, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				const Layout layout = ComputeLayout();
				const float appear = AnimationSlotValue(L"appear", 1.0f);
				const float alpha = enabled_ ? appear : appear * 0.55f;

				// 图标：muted 圆 + 内嵌"收件盘"线条（纯矢量，不依赖图标字体）。
				const float centerX = (bounds_.left + bounds_.right) * 0.5f;
				const D2D1_RECT_F iconRect = D2D1::RectF(centerX - layout.iconSize * 0.5f, layout.y,
					centerX + layout.iconSize * 0.5f, layout.y + layout.iconSize);
				prims::FillRounded(context, iconRect, layout.iconSize * 0.5f, muted_, alpha);
				prims::StrokeRounded(context, iconRect, layout.iconSize * 0.5f, border_, alpha);
				{
					auto* glyph = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, mutedForeground_, alpha);
					const float left = iconRect.left + 11.0f;
					const float right = iconRect.right - 11.0f;
					const float top = iconRect.top + 13.0f;
					const float bottom = iconRect.bottom - 12.0f;
					context->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left, top, right, bottom), 2.0f, 2.0f), glyph, 1.0f);
					context->DrawLine(D2D1::Point2F(left, bottom - 5.0f), D2D1::Point2F(left + 4.0f, bottom - 5.0f), glyph, 1.0f);
					context->DrawLine(D2D1::Point2F(right - 4.0f, bottom - 5.0f), D2D1::Point2F(right, bottom - 5.0f), glyph, 1.0f);
				}

				if (layout.titleHeight > 0.0f) {
					const D2D1_RECT_F rect = D2D1::RectF(centerX - layout.contentWidth * 0.5f, layout.titleTop,
						centerX + layout.contentWidth * 0.5f, layout.titleTop + layout.titleHeight);
					TextStyle style = titleStyle_.Get();
					style.horizontalAlign = HorizontalAlign::Center;
					style.verticalAlign = VerticalAlign::Top;
					style.color = prims::WithAlpha(foreground_, alpha);
					prims::DrawText(context, dwriteFactory_.Get(), titleFormat_.Get(), rect, title_.Get(), style);
				}
				if (layout.descriptionHeight > 0.0f) {
					const D2D1_RECT_F rect = D2D1::RectF(centerX - layout.contentWidth * 0.5f, layout.descriptionTop,
						centerX + layout.contentWidth * 0.5f, layout.descriptionTop + layout.descriptionHeight);
					TextStyle style = descriptionStyle_.Get();
					style.horizontalAlign = HorizontalAlign::Center;
					style.verticalAlign = VerticalAlign::Top;
					style.color = prims::WithAlpha(mutedForeground_, alpha);
					prims::DrawText(context, dwriteFactory_.Get(), format_.Get(), rect, description_.Get(), style, DWRITE_WORD_WRAPPING_WRAP);
				}
				if (layout.actionHeight > 0.0f) {
					const float hover = AnimationSlotValue(L"actionHover", 0.0f);
					prims::FillRounded(context, layout.action, 6.0f, primary_, alpha * (0.90f + 0.10f * hover));
					TextStyle style = actionStyle_.Get();
					style.horizontalAlign = HorizontalAlign::Center;
					style.verticalAlign = VerticalAlign::Center;
					style.color = prims::WithAlpha(primaryForeground_, alpha);
					prims::DrawText(context, dwriteFactory_.Get(), format_.Get(), layout.action, actionText_.Get(), style);
				}
				context->PopAxisAlignedClip();
			}

			[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F point) const override {
				if (IsFocusable() && prims::HitRect(ActionRect(), LocalPoint(point))) {
					return CursorKind::Hand;
				}
				return CursorKind::Arrow;
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				if (!IsFocusable()) {
					return;
				}
				const bool over = prims::HitRect(ActionRect(), LocalPoint(point));
				if (over != actionHovered_) {
					actionHovered_ = over;
					AnimateSlot(L"actionHover", over ? 1.0f : 0.0f, 0.10);
				}
			}

			// 宿主每次 WM_MOUSEMOVE 只派发 OnPointerHover（不派发 OnPointerMove），
			// 所以悬停过渡必须挂在这里；OnPointerMove 保留给捕获/拖拽路径。
			void OnPointerHover(D2D1_POINT_2F point) override {
				OnPointerMove(point);
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				actionPressed_ = IsFocusable() && prims::HitRect(ActionRect(), LocalPoint(point));
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				const bool shouldFire = actionPressed_ && !ConsumeClickSuppression() && IsFocusable()
					&& prims::HitRect(ActionRect(), LocalPoint(point));
				UIComponent::OnPointerUp(point);
				actionPressed_ = false;
				if (shouldFire && onAction_) {
					onAction_();
				}
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if ((key == VK_SPACE || key == VK_RETURN) && IsFocusable() && onAction_) {
					onAction_();
				}
			}

			void SetActionSink(std::function<void()> sink) { onAction_ = std::move(sink); }

			[[nodiscard]] D2D1_RECT_F ActionRect() const {
				return ComputeLayout().action;
			}

			Property<std::wstring>& title;
			Property<std::wstring>& description;
			Property<std::wstring>& actionText;

		private:
			void WireProperties() {
				title_.AddOnDirty([this] { MarkContentChanged(); });
				description_.AddOnDirty([this] { MarkContentChanged(); });
				actionText_.AddOnDirty([this] { MarkContentChanged(); });
				foreground_.AddOnDirty([this] { MarkContentChanged(); });
				mutedForeground_.AddOnDirty([this] { MarkContentChanged(); });
				muted_.AddOnDirty([this] { MarkContentChanged(); });
				border_.AddOnDirty([this] { MarkContentChanged(); });
				primary_.AddOnDirty([this] { MarkContentChanged(); });
				primaryForeground_.AddOnDirty([this] { MarkContentChanged(); });
			}

			struct Layout {
				float y = 0.0f;
				float iconSize = 40.0f;
				float contentWidth = 0.0f;
				float titleHeight = 0.0f;
				float titleTop = 0.0f;
				float descriptionHeight = 0.0f;
				float descriptionTop = 0.0f;
				float actionHeight = 0.0f;
				D2D1_RECT_F action{};
			};

			[[nodiscard]] Layout ComputeLayout() const {
				Layout layout;
				const float width = bounds_.right - bounds_.left;
				const float height = bounds_.bottom - bounds_.top;
				layout.contentWidth = (std::min)((std::max)(width - 32.0f, 0.0f), 360.0f);
				layout.titleHeight = title_.Get().empty() ? 0.0f
					: prims::TextMetrics(dwriteFactory_.Get(), titleFormat_.Get(), title_.Get(), layout.contentWidth).height;
				layout.descriptionHeight = description_.Get().empty() ? 0.0f
					: prims::WrappedTextHeight(dwriteFactory_.Get(), format_.Get(), description_.Get(), layout.contentWidth, descriptionStyle_.Get());
				layout.actionHeight = actionText_.Get().empty() ? 0.0f : 36.0f;
				float total = layout.iconSize;
				if (layout.titleHeight > 0.0f) {
					total += 12.0f + layout.titleHeight;
				}
				if (layout.descriptionHeight > 0.0f) {
					total += 6.0f + layout.descriptionHeight;
				}
				if (layout.actionHeight > 0.0f) {
					total += 16.0f + layout.actionHeight;
				}
				float y = bounds_.top + (std::max)(0.0f, (height - total) * 0.5f);
				layout.y = y;
				y += layout.iconSize;
				if (layout.titleHeight > 0.0f) {
					y += 12.0f;
					layout.titleTop = y;
					y += layout.titleHeight;
				}
				if (layout.descriptionHeight > 0.0f) {
					y += 6.0f;
					layout.descriptionTop = y;
					y += layout.descriptionHeight;
				}
				if (layout.actionHeight > 0.0f) {
					y += 16.0f;
					const float centerX = (bounds_.left + bounds_.right) * 0.5f;
					const float buttonWidth = (std::min)((std::max)(160.0f, layout.contentWidth * 0.5f), layout.contentWidth);
					layout.action = D2D1::RectF(centerX - buttonWidth * 0.5f, y, centerX + buttonWidth * 0.5f, y + 36.0f);
				}
				return layout;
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
			Property<std::wstring>& actionText_;     // = options_.actionText
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> titleFormat_;
			ComPtr<IDWriteTextFormat> format_;
			Property<D2D1_COLOR_F>& foreground_;          // = options_.foreground
			Property<D2D1_COLOR_F>& mutedForeground_;     // = options_.mutedForeground
			Property<D2D1_COLOR_F>& muted_;               // = options_.muted
			Property<D2D1_COLOR_F>& border_;              // = options_.border
			Property<D2D1_COLOR_F>& primary_;             // = options_.primary
			Property<D2D1_COLOR_F>& primaryForeground_;   // = options_.primaryForeground
			TextStyleProperty titleStyle_;
			TextStyleProperty descriptionStyle_;
			TextStyleProperty actionStyle_;
			std::function<void()> onAction_;
			bool actionHovered_ = false;
			bool actionPressed_ = false;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_EMPTY_STATE_HPP
