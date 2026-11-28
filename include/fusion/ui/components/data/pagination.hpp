#ifndef FUSION_UI_COMPONENTS_DATA_PAGINATION_HPP
#define FUSION_UI_COMPONENTS_DATA_PAGINATION_HPP

// Pagination: previous / page numbers / ellipsis / next (shadcn pagination).
// Current page uses the primary token; boundary buttons are disabled; hover is a
// 100ms AnimateSlot transition and hit testing goes through LocalPoint (R15).

#include "fusion/ui/components/primitives/label.hpp"

namespace fusion::ui {
	namespace detail {

		class Pagination final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			struct Options {
				Property<int> current{ 1 };
				Property<int> totalPages{ 10 };
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height{};
			};

			struct Slots {};
			struct Events { ::ui::Signal<int> pageChanged; };

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			Pagination(Options& options, Slots&, Events& events, const Context& context)
				: options_(options),
				  events_(events),
				  dwriteFactory_(context.dwriteFactory),
				  current_(options.current),
				  totalPages_(options.totalPages),
				  current(options.current),
				  totalPages(options.totalPages) {
				onPageChanged_ = [this](int page) { events_.pageChanged.Emit(page); };
				WireProperties();
				ClampCurrent();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Pagination(int current, int totalPages, const ::ui::ThemeTokens& tokens,
				ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> format,
				std::function<void(int)> onPageChanged)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(storage_->events),
				  tokens_(tokens),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  onPageChanged_(std::move(onPageChanged)),
				  current_(options_.current),
				  totalPages_(options_.totalPages),
				  current(options_.current),
				  totalPages(options_.totalPages) {
				options_.current.StoreSilently(current);
				options_.totalPages.StoreSilently((std::max)(1, totalPages));
				WireProperties();
				ClampCurrent();
			}

			void InitializeLook(const ::ui::ThemeTokens& tokens, ComPtr<IDWriteTextFormat> format) {
				tokens_ = tokens;
				format_ = std::move(format);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), tokens_.mutedForeground);
				});
			}

			[[nodiscard]] bool IsFocusable() const override { return enabled_; }

			void Render(ID2D1DeviceContext* context) override {
				if (!context) {
					return;
				}
				const std::vector<Item> items = BuildItems();
				context->PushAxisAlignedClip(bounds_, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				const float alpha = enabled_ ? 1.0f : 0.55f;
				for (std::size_t index = 0; index < items.size(); ++index) {
					const Item& item = items[index];
					if (item.kind == ItemKind::Ellipsis) {
						TextStyle style = textStyle_.Get();
						style.horizontalAlign = HorizontalAlign::Center;
						style.verticalAlign = VerticalAlign::Center;
						style.color = prims::WithAlpha(tokens_.mutedForeground, alpha);
						prims::DrawText(context, dwriteFactory_.Get(), format_.Get(), item.rect, L"\u2026", style);
						continue;
					}
					const float hover = AnimationSlotValue(HoverKey(index), 0.0f);
					const bool isCurrent = item.kind == ItemKind::Page && item.page == current_.Get();
					if (isCurrent) {
						prims::FillRounded(context, item.rect, 6.0f, tokens_.primary, alpha);
					}
					else if (hover > 0.001f && item.enabled) {
						prims::FillRounded(context, item.rect, 6.0f, tokens_.accent, alpha * hover);
					}
					if (focused_ && FocusProgress() > 0.001f && static_cast<int>(index) == keyboardIndex_) {
						prims::StrokeRounded(context, prims::Inset(item.rect, 1.0f, 1.0f, 1.0f, 1.0f), 5.0f,
							tokens_.ring, FocusProgress() * alpha, 1.5f, SharedBrushSlot::Secondary);
					}
					TextStyle style = textStyle_.Get();
					style.horizontalAlign = HorizontalAlign::Center;
					style.verticalAlign = VerticalAlign::Center;
					style.color = isCurrent ? prims::WithAlpha(tokens_.primaryForeground, alpha)
						: prims::WithAlpha(tokens_.mutedForeground, alpha * (item.enabled ? (0.85f + 0.15f * hover) : 0.45f));
					prims::DrawText(context, dwriteFactory_.Get(), format_.Get(), item.rect, item.label, style);
				}
				context->PopAxisAlignedClip();
			}

			[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F point) const override {
				const Item* item = ItemAt(LocalPoint(point));
				return item != nullptr && item->enabled && item->kind != ItemKind::Ellipsis ? CursorKind::Hand : CursorKind::Arrow;
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				const std::vector<Item> items = BuildItems();
				int hit = -1;
				for (std::size_t index = 0; index < items.size(); ++index) {
					if (items[index].kind != ItemKind::Ellipsis && items[index].enabled
						&& prims::HitRect(items[index].rect, LocalPoint(point))) {
						hit = static_cast<int>(index);
						break;
					}
				}
				if (hit != hoveredItem_) {
					if (hoveredItem_ >= 0) {
						AnimateSlot(HoverKey(static_cast<std::size_t>(hoveredItem_)), 0.0f, 0.10);
					}
					hoveredItem_ = hit;
					if (hoveredItem_ >= 0) {
						AnimateSlot(HoverKey(static_cast<std::size_t>(hoveredItem_)), 1.0f, 0.10);
					}
				}
			}

			void OnPointerHover(D2D1_POINT_2F point) override {
				OnPointerMove(point);
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				const Item* item = ItemAt(LocalPoint(point));
				pressedItem_ = item != nullptr ? static_cast<int>(item->kind) : -1;
				pressedPage_ = item != nullptr ? item->page : 0;
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				const bool wasPressed = pressed_ && !ConsumeClickSuppression();
				const int page = pressedPage_;
				const int kind = pressedItem_;
				UIComponent::OnPointerUp(point);
				pressedItem_ = -1;
				pressedPage_ = 0;
				if (!wasPressed) {
					return;
				}
				const Item* item = ItemAt(LocalPoint(point));
				if (item == nullptr || !item->enabled || static_cast<int>(item->kind) != kind) {
					return;
				}
				if (item->kind == ItemKind::Page && item->page != page) {
					return;
				}
				Activate(*item);
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (!enabled_) {
					return;
				}
				const int current = current_.Get();
				switch (key) {
				case VK_LEFT:
					GoTo(current - 1);
					break;
				case VK_RIGHT:
					GoTo(current + 1);
					break;
				case VK_HOME:
					GoTo(1);
					break;
				case VK_END:
					GoTo(totalPages_.Get());
					break;
				case VK_RETURN:
				case VK_SPACE:
					ActivatePage(current);
					break;
				default:
					break;
				}
			}

			// Action (R29): go to a page (clamped, callback fires exactly once).
			void GoTo(int page) {
				const int clamped = (std::clamp)(page, 1, totalPages_.Get());
				if (clamped == current_.Get()) {
					return;
				}
				current_ = clamped;
				if (onPageChanged_) {
					onPageChanged_(clamped);
				}
			}

			[[nodiscard]] D2D1_RECT_F RectForPage(int page) const {
				for (const Item& item : BuildItems()) {
					if (item.kind == ItemKind::Page && item.page == page) {
						return item.rect;
					}
				}
				return D2D1::RectF();
			}

			[[nodiscard]] D2D1_RECT_F PrevRect() const {
				for (const Item& item : BuildItems()) {
					if (item.kind == ItemKind::Prev) {
						return item.rect;
					}
				}
				return D2D1::RectF();
			}

			[[nodiscard]] D2D1_RECT_F NextRect() const {
				for (const Item& item : BuildItems()) {
					if (item.kind == ItemKind::Next) {
						return item.rect;
					}
				}
				return D2D1::RectF();
			}

			[[nodiscard]] int PageCount() const { return totalPages_.Get(); }
			[[nodiscard]] int EllipsisCount() const {
				int count = 0;
				for (const Item& item : BuildItems()) {
					if (item.kind == ItemKind::Ellipsis) {
						++count;
					}
				}
				return count;
			}

			Property<int>& current;
			Property<int>& totalPages;

		private:
			enum class ItemKind { Prev, Page, Ellipsis, Next };
			struct Item {
				ItemKind kind = ItemKind::Page;
				int page = 0;
				bool enabled = true;
				std::wstring label;
				D2D1_RECT_F rect{};
			};

			[[nodiscard]] static std::wstring HoverKey(std::size_t index) {
				return std::wstring(L"pageHover") + std::to_wstring(index);
			}

			void ClampCurrent() {
				const int clamped = (std::clamp)(current_.Get(), 1, totalPages_.Get());
				if (clamped != current_.Get()) {
					current_ = clamped;
				}
			}

			[[nodiscard]] std::vector<int> PageNumbers() const {
				const int total = totalPages_.Get();
				const int current = current_.Get();
				std::vector<int> pages;
				if (total <= 7) {
					for (int page = 1; page <= total; ++page) {
						pages.push_back(page);
					}
					return pages;
				}
				pages.push_back(1);
				const int start = (std::max)(2, current - 1);
				const int end = (std::min)(total - 1, current + 1);
				for (int page = start; page <= end; ++page) {
					pages.push_back(page);
				}
				pages.push_back(total);
				return pages;
			}

			[[nodiscard]] std::vector<Item> BuildItems() const {
				std::vector<Item> items;
				const float height = (std::max)(0.0f, bounds_.bottom - bounds_.top);
				const float top = bounds_.top;
				const auto measure = [this](std::wstring_view text) {
					return prims::TextWidth(dwriteFactory_.Get(), format_.Get(), text) + 24.0f;
				};
				const float prevWidth = (std::max)(64.0f, measure(L"\u4e0a\u4e00\u9875"));
				const float nextWidth = (std::max)(64.0f, measure(L"\u4e0b\u4e00\u9875"));
				std::vector<float> widths;
				std::vector<Item> draft;
				Item prev;
				prev.kind = ItemKind::Prev;
				prev.label = L"\u4e0a\u4e00\u9875";
				prev.enabled = current_.Get() > 1;
				draft.push_back(prev);
				widths.push_back(prevWidth);
				int previous = 1;
				for (const int page : PageNumbers()) {
					if (page - previous > 1) {
						Item ellipsis;
						ellipsis.kind = ItemKind::Ellipsis;
						ellipsis.label = L"\u2026";
						draft.push_back(ellipsis);
						widths.push_back(24.0f);
					}
					Item item;
					item.kind = ItemKind::Page;
					item.page = page;
					item.label = std::to_wstring(page);
					item.enabled = enabled_;
					draft.push_back(item);
					widths.push_back((std::max)(36.0f, measure(item.label)));
					previous = page;
				}
				Item next;
				next.kind = ItemKind::Next;
				next.label = L"\u4e0b\u4e00\u9875";
				next.enabled = current_.Get() < totalPages_.Get();
				draft.push_back(next);
				widths.push_back(nextWidth);

				const float gap = 4.0f;
				float totalWidth = 0.0f;
				for (const float width : widths) {
					totalWidth += width;
				}
				totalWidth += gap * static_cast<float>(widths.size() - 1);
				float x = bounds_.left + (std::max)(0.0f, ((bounds_.right - bounds_.left) - totalWidth) * 0.5f);
				for (std::size_t index = 0; index < draft.size(); ++index) {
					draft[index].rect = D2D1::RectF(x, top, x + widths[index], top + height);
					x += widths[index] + gap;
				}
				return draft;
			}

			[[nodiscard]] const Item* ItemAt(D2D1_POINT_2F point) const {
				itemsCache_ = BuildItems();
				for (const Item& item : itemsCache_) {
					if (prims::HitRect(item.rect, point)) {
						return &item;
					}
				}
				return nullptr;
			}

			void Activate(const Item& item) {
				switch (item.kind) {
				case ItemKind::Prev:
					GoTo(current_.Get() - 1);
					break;
				case ItemKind::Next:
					GoTo(current_.Get() + 1);
					break;
				case ItemKind::Page:
					GoTo(item.page);
					break;
				case ItemKind::Ellipsis:
				default:
					break;
				}
			}

			void ActivatePage(int page) {
				GoTo(page);
			}

			void WireProperties() {
				current_.AddOnDirty([this] { MarkContentChanged(); });
				totalPages_.AddOnDirty([this] { MarkContentChanged(); });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Events& events_;
			Property<int>& current_;      // = options_.current
			Property<int>& totalPages_;   // = options_.totalPages
			::ui::ThemeTokens tokens_{};
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			TextStyleProperty textStyle_;
			std::function<void(int)> onPageChanged_;
			mutable std::vector<Item> itemsCache_;
			int hoveredItem_ = -1;
			int pressedItem_ = -1;
			int pressedPage_ = 0;
			int keyboardIndex_ = 0;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_PAGINATION_HPP
