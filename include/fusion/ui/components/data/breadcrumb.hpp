#ifndef FUSION_UI_COMPONENTS_DATA_BREADCRUMB_HPP
#define FUSION_UI_COMPONENTS_DATA_BREADCRUMB_HPP

// Breadcrumb：面包屑导航（shadcn breadcrumb）。
//
// 规格：分隔符 + 末项 foreground、其余 muted-foreground、可点击；
// hover 100ms 颜色过渡（R23 AnimateSlot），键盘 ←/→/Enter，命中走 LocalPoint（R15）。

#include "fusion/ui/components/primitives/label.hpp"

namespace fusion::ui {
	namespace detail {

		class Breadcrumb final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			struct Options {
				Property<std::vector<std::wstring>> items{};
				Property<std::wstring> separator{ std::wstring(L"/") };
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height{};
			};

			struct Slots {};
			struct Events { ::ui::Signal<int> itemClicked; };

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			Breadcrumb(Options& options, Slots&, Events& events, const Context& context)
				: options_(options),
				  events_(events),
				  dwriteFactory_(context.dwriteFactory),
				  items_(options.items),
				  separator_(options.separator),
				  items(options.items),
				  separator(options.separator) {
				onItemClicked_ = [this](int index) { events_.itemClicked.Emit(index); };
				WireProperties();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Breadcrumb(std::vector<std::wstring> items, std::wstring separator,
				const ::ui::ThemeTokens& tokens, ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format, std::function<void(int)> onItemClicked)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(storage_->events),
				  tokens_(tokens),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  onItemClicked_(std::move(onItemClicked)),
				  items_(options_.items),
				  separator_(options_.separator),
				  items(options_.items),
				  separator(options_.separator) {
				options_.items.StoreSilently(std::move(items));
				options_.separator = std::move(separator);
				style_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), tokens.mutedForeground);
				});
				WireProperties();
			}

			void InitializeLook(const ::ui::ThemeTokens& tokens, ComPtr<IDWriteTextFormat> format) {
				tokens_ = tokens;
				format_ = std::move(format);
				style_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), tokens_.mutedForeground);
				});
			}

			[[nodiscard]] bool IsFocusable() const override { return enabled_ && !items_.Get().empty(); }

			void Render(ID2D1DeviceContext* context) override {
				if (!context) {
					return;
				}
				const std::vector<Entry> entries = BuildEntries();
				context->PushAxisAlignedClip(bounds_, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				for (std::size_t index = 0; index < entries.size(); ++index) {
					const Entry& entry = entries[index];
					if (entry.isSeparator) {
						TextStyle style = style_.Get();
						style.horizontalAlign = HorizontalAlign::Center;
						style.verticalAlign = VerticalAlign::Center;
						style.color = prims::WithAlpha(tokens_.mutedForeground, enabled_ ? 0.65f : 0.35f);
						prims::DrawText(context, dwriteFactory_.Get(), format_.Get(), entry.rect, separator_.Get(), style);
						continue;
					}
					const bool isLast = index + 1 == entries.size();
					const float hover = AnimationSlotValue(HoverKey(entry.itemIndex), 0.0f);
					if (!isLast && focused_ && keyboardIndex_ == entry.itemIndex && FocusProgress() > 0.001f) {
						prims::FillRounded(context, prims::Inset(entry.rect, -4.0f, -2.0f, -4.0f, -2.0f), 4.0f,
							tokens_.ring, 0.12f * FocusProgress());
					}
					D2D1_COLOR_F color = isLast ? tokens_.foreground : tokens_.mutedForeground;
					if (!isLast) {
						color = prims::Mix(color, tokens_.foreground, hover);
					}
					TextStyle style = style_.Get();
					style.horizontalAlign = HorizontalAlign::Left;
					style.verticalAlign = VerticalAlign::Center;
					style.color = prims::WithAlpha(color, enabled_ ? 1.0f : 0.5f);
					prims::DrawText(context, dwriteFactory_.Get(), format_.Get(), entry.rect, entry.text, style);
				}
				context->PopAxisAlignedClip();
			}

			[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F point) const override {
				const int index = ItemAt(LocalPoint(point));
				return index >= 0 && index + 1 < static_cast<int>(items_.Get().size()) ? CursorKind::Hand : CursorKind::Arrow;
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				const int index = ItemAt(LocalPoint(point));
				if (index == hoveredIndex_) {
					return;
				}
				if (hoveredIndex_ >= 0) {
					AnimateSlot(HoverKey(hoveredIndex_), 0.0f, 0.10);
				}
				hoveredIndex_ = index;
				if (hoveredIndex_ >= 0 && hoveredIndex_ + 1 < static_cast<int>(items_.Get().size())) {
					AnimateSlot(HoverKey(hoveredIndex_), 1.0f, 0.10);
				}
			}

			void OnPointerHover(D2D1_POINT_2F point) override {
				OnPointerMove(point);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				const bool wasPressed = pressed_ && !ConsumeClickSuppression();
				UIComponent::OnPointerUp(point);
				if (!wasPressed) {
					return;
				}
				const int index = ItemAt(LocalPoint(point));
				if (index >= 0) {
					Activate(index);
				}
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (!enabled_ || items_.Get().empty()) {
					return;
				}
				const int count = static_cast<int>(items_.Get().size());
				switch (key) {
				case VK_LEFT:
					keyboardIndex_ = (std::max)(0, keyboardIndex_ - 1);
					break;
				case VK_RIGHT:
					keyboardIndex_ = (std::min)(count - 1, keyboardIndex_ + 1);
					break;
				case VK_HOME:
					keyboardIndex_ = 0;
					break;
				case VK_END:
					keyboardIndex_ = count - 1;
					break;
				case VK_RETURN:
				case VK_SPACE:
					Activate(keyboardIndex_);
					break;
				default:
					break;
				}
			}

			// 动作（R29）：激活第 index 项；末项是当前页，不可点击。
			void Activate(int index) {
				const int count = static_cast<int>(items_.Get().size());
				if (index < 0 || index >= count || index + 1 == count || !enabled_) {
					return;
				}
				if (onItemClicked_) {
					onItemClicked_(index);
				}
			}

			[[nodiscard]] D2D1_RECT_F ItemRect(int index) const {
				for (const Entry& entry : BuildEntries()) {
					if (!entry.isSeparator && entry.itemIndex == index) {
						return entry.rect;
					}
				}
				return D2D1::RectF();
			}

			[[nodiscard]] int ItemCount() const { return static_cast<int>(items_.Get().size()); }

			Property<std::vector<std::wstring>>& items;
			Property<std::wstring>& separator;

		private:
			struct Entry {
				bool isSeparator = false;
				int itemIndex = -1;
				std::wstring text;
				D2D1_RECT_F rect{};
			};

			[[nodiscard]] static std::wstring HoverKey(int index) {
				return std::wstring(L"crumbHover") + std::to_wstring(index);
			}

			[[nodiscard]] std::vector<Entry> BuildEntries() const {
				std::vector<Entry> entries;
				const float height = (std::max)(0.0f, bounds_.bottom - bounds_.top);
				const float gap = 8.0f;
				float x = bounds_.left;
				const auto& list = items_.Get();
				for (std::size_t index = 0; index < list.size(); ++index) {
					const float width = prims::TextWidth(dwriteFactory_.Get(), format_.Get(), list[index]);
					Entry entry;
					entry.itemIndex = static_cast<int>(index);
					entry.text = list[index];
					entry.rect = D2D1::RectF(x, bounds_.top, x + width, bounds_.top + height);
					entries.push_back(entry);
					x += width;
					if (index + 1 < list.size()) {
						const float separatorWidth = (std::max)(12.0f,
							prims::TextWidth(dwriteFactory_.Get(), format_.Get(), separator_.Get()) + gap);
						Entry separator;
						separator.isSeparator = true;
						separator.text = separator_.Get();
						separator.rect = D2D1::RectF(x + gap * 0.5f, bounds_.top, x + separatorWidth - gap * 0.5f, bounds_.top + height);
						entries.push_back(separator);
						x += separatorWidth;
					}
				}
				return entries;
			}

			[[nodiscard]] int ItemAt(D2D1_POINT_2F point) const {
				for (const Entry& entry : BuildEntries()) {
					if (!entry.isSeparator && prims::HitRect(entry.rect, point)) {
						return entry.itemIndex;
					}
				}
				return -1;
			}

			void WireProperties() {
				items_.AddOnDirty([this] { MarkContentChanged(); });
				separator_.AddOnDirty([this] { MarkContentChanged(); });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Events& events_;
			Property<std::vector<std::wstring>>& items_;   // = options_.items
			Property<std::wstring>& separator_;            // = options_.separator
			::ui::ThemeTokens tokens_{};
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			TextStyleProperty style_;
			std::function<void(int)> onItemClicked_;
			int hoveredIndex_ = -1;
			int keyboardIndex_ = 0;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_BREADCRUMB_HPP
