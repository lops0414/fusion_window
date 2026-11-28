#ifndef FUSION_UI_COMPONENTS_DATA_TABLE_HPP
#define FUSION_UI_COMPONENTS_DATA_TABLE_HPP

// Table：只读表格，列头 + 行，交替底色（Radix Table 的视觉）。
//
// R21：行区间/滚动/复用池走 VirtualList（固定行高 30，列头单独固定）。
// 百万行也只实现可见窗口；悬停动画前 64 行保留逐行槽（兼容画廊探针），
// 其余走 2 槽交叉淡入，槽数不随 rows 增长。

#include "fusion/ui/components/data/scroll_bar.hpp"
#include "fusion/ui/components/primitives/toggle_button.hpp"
#include "fusion/ui/components/data/virtual_list.hpp"
#include "fusion/ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class TableRowView;

		class Table final : public UIComponent, public VirtualList, public ScrollableContent {
		public:
			static constexpr size_t kRowSlotLimit = 64;
			static constexpr float kScrollbarThickness = 10.0f;

			// ---- 三件套（R62 / 阶段 4）----
			struct Options {
				std::vector<std::wstring> headers;              // 构造期（外壳只读）
				std::vector<std::vector<std::wstring>> rows;    // 构造期
				Property<D2D1_COLOR_F> surfaceColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> outlineColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				D2D1_COLOR_F textColor{};
				D2D1_COLOR_F mutedTextColor{};
				float fontSize = 11.5f;
				Size width{};
				Size height{};
			};

			struct Slots {};
			struct Events {};

			static constexpr bool kAcceptsChildren = true;

			template <class Context>
			Table(Options& options, Slots&, Events&, const Context& context)
				: options_(options),
				  headers_(options.headers),
				  rows_(options.rows),
				  dwriteFactory_(context.dwriteFactory),
				  surfaceColor_(options.surfaceColor),
				  outlineColor_(options.outlineColor) {
				WireProperties();
				SyncSurface();
				SetFixedRowHeight(kRowHeight);
				SetRowCount(rows_.size());
				scrollbar_.Bind(this);
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Table(std::vector<std::wstring> headers, std::vector<std::vector<std::wstring>> rows,
				ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor, const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor, const D2D1_COLOR_F& mutedTextColor)
				: storage_(std::in_place),
				  options_(storage_->options),
				  headers_(options_.headers),
				  rows_(options_.rows),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(options_.surfaceColor),
				  outlineColor_(options_.outlineColor),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  mutedStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), mutedTextColor), [this]() { MarkContentChanged(); })) {
				options_.headers = std::move(headers);
				options_.rows = std::move(rows);
				StoreIfUnset(options_.surfaceColor, surfaceColor);
				StoreIfUnset(options_.outlineColor, outlineColor);
				WireProperties();
				SyncSurface();
				SetFixedRowHeight(kRowHeight);
				SetRowCount(rows_.size());
				scrollbar_.Bind(this);
			}

		public:
			void InitializeLook(ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& mutedTextColor) {
				format_ = std::move(format);
				StoreIfUnset(options_.surfaceColor, surfaceColor);
				StoreIfUnset(options_.outlineColor, outlineColor);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor);
				});
				mutedStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), mutedTextColor);
				});
				SyncSurface();
			}

		private:
			void SyncSurface() {
				surface_ = SurfaceStyle::Uniform(1.0f, options_.outlineColor.Get(), 6.0f,
					EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
			}

			void WireProperties() {
				surfaceColor_.AddOnDirty([this]() { MarkContentChanged(); });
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
			std::vector<std::wstring>& headers_;           // = options_.headers
			std::vector<std::vector<std::wstring>>& rows_; // = options_.rows
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			Property<D2D1_COLOR_F>& surfaceColor_;   // = options_.surfaceColor
			Property<D2D1_COLOR_F>& outlineColor_;   // = options_.outlineColor

		public:

			bool IsDynamic() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || scrollbar_.WantsHostFrameTick(); }
			bool WantsFrameTick() const override { return IsAnimating(); }

			// 行悬停要做逐帧补间，所以必须常驻动态层。
			void OnAttachAnimations() override {
				const size_t slotRows = (std::min)(rows_.size(), kRowSlotLimit);
				for (size_t index = 0; index < slotRows; ++index) {
					RegisterAnimationSlot(RowHoverKey(index), 0.0f);
				}
				for (size_t slot = 0; slot < kCrossfadeSlots; ++slot) {
					RegisterAnimationSlot(HoverSlotKey(slot), 0.0f);
				}
				// R24：统一滚动条接到同一个动画系统（淡入/淡出、hover 90ms）。
				scrollbar_.AttachAnimationSystem(animator_);
			}

			// 探针/诊断按名字取槽值（与 ChipStrip::SelectionKey 同一套约定）。
			static std::wstring RowHoverKey(size_t index) {
				return L"tableRowHover" + std::to_wstring(index);
			}

			void Render(ID2D1DeviceContext* context) override {
				if (headers_.empty()) {
					return;
				}
				const float width = (bounds_.right - bounds_.left) / static_cast<float>(headers_.size());
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, bounds_, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->FillRectangle(D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + kRowHeight),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.28f));
				for (size_t column = 0; column < headers_.size(); ++column) {
					const D2D1_RECT_F cell = D2D1::RectF(bounds_.left + width * static_cast<float>(column) + 10.0f, bounds_.top,
						bounds_.left + width * static_cast<float>(column + 1) - 6.0f, bounds_.top + kRowHeight);
					TextStyle style = mutedStyle_.Get();
					style.verticalAlign = VerticalAlign::Center;
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(),
						PrepareSharedBrush(context, SharedBrushSlot::Tertiary, style.color), headers_[column], cell, &style);
				}
				const D2D1_RECT_F content = RowArea();
				context->PushAxisAlignedClip(content, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				const auto window = BindWindow((std::max)(1.0f, content.bottom - content.top));
				for (const WindowRow& row : window) {
					if (row.row >= rows_.size()) {
						continue;
					}
					const float top = content.top + row.top - ScrollY();
					if (top + kRowHeight <= content.top || top >= content.bottom) {
						continue;
					}
					RenderRowView(context, row.row, D2D1::RectF(content.left, top, content.right, top + kRowHeight));
				}
				context->PopAxisAlignedClip();
				// R24：唯一滚动条实现（滑块/轨道/淡入淡出全在 UnifiedScrollBar）。
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.Render(context);
				DrawSurfaceBorder(context, bounds_, frame,
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));
			}

			// 行绘制（RowView 转发）。
			void RenderRowView(ID2D1DeviceContext* context, size_t row, const D2D1_RECT_F& rowRect) {
				if (row >= rows_.size()) {
					return;
				}
				const float width = (rowRect.right - rowRect.left) / static_cast<float>((std::max)(1.0, static_cast<double>(headers_.size())));
				const float hover = HoverAlpha(row);
				const float baseAlpha = row % 2 == 1 ? 0.10f : 0.0f;
				const float rowAlpha = baseAlpha + (0.18f - baseAlpha) * hover;
				if (rowAlpha > 0.002f) {
					context->FillRectangle(rowRect,
						PrepareSharedBrush(context, SharedBrushSlot::Primary, outlineColor_, rowAlpha));
				}
				auto* textBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, textStyle_.Get().color);
				for (size_t column = 0; column < rows_[row].size() && column < headers_.size(); ++column) {
					const D2D1_RECT_F cell = D2D1::RectF(rowRect.left + width * static_cast<float>(column) + 10.0f, rowRect.top,
						rowRect.left + width * static_cast<float>(column + 1) - 6.0f, rowRect.bottom);
					if (format_ && dwriteFactory_ && textBrush != nullptr && column < 64) {
						// R16 精神：单元格 layout 按 (row, column) 缓存，滚动只重放。
						if (layoutCache_.size() > 512) {
							layoutCache_.clear();
						}
						ComPtr<IDWriteTextLayout>& layout = layoutCache_[row * 64 + column];
						if (!layout) {
							const float cellWidth = (std::max)(16.0f, (cell.right - cell.left));
							if (FAILED(dwriteFactory_->CreateTextLayout(rows_[row][column].c_str(),
								static_cast<UINT32>(rows_[row][column].size()), format_.Get(), cellWidth, kRowHeight, &layout))) {
								layout.Reset();
							}
						}
						if (layout) {
							context->DrawTextLayout(D2D1::Point2F(cell.left, cell.top), layout.Get(), textBrush);
							continue;
						}
					}
					TextStyle style = textStyle_.Get();
					style.verticalAlign = VerticalAlign::Center;
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), textBrush, rows_[row][column], cell, &style);
				}
				context->DrawLine(D2D1::Point2F(bounds_.left, rowRect.bottom - 0.5f),
					D2D1::Point2F(bounds_.right, rowRect.bottom - 0.5f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.5f), 1.0f);
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				// R38：指针进入/离开宿主 ⇒ 滚动条淡入 / 800ms 后淡出。
				scrollbar_.SetHostHovered(hovered);
				if (!hovered && !scrollbar_.DraggingForTest()) {
					scrollbar_.OnHover(false);
					UpdateHoverRow(-1);
				}
			}

			void OnFocus(bool focused) override {
				UIComponent::OnFocus(focused);
				scrollbar_.SetFocused(focused);
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.SetHostHovered(true);
				const D2D1_POINT_2F local = LocalPoint(point);
				// R24：overlay=true 时轨道区穿透（只有 滑块 可拖）；overlay=false 时轨道可翻页。
				const bool overBar = scrollbar_.VisibleForTest() && scrollbar_.HitBar(local);
				if (overBar && (scrollbar_.HitThumb(local) || !overlay_)) {
					scrollbar_.OnPointerDown(point);
					CapturePointer(ActivePointerId());
					MarkCacheDirty();
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.OnPointerUp(point);
				ReleasePointer(ActivePointerId());
				UIComponent::OnPointerUp(point);
				MarkCacheDirty();
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.SetHostHovered(ContainsPoint(point));
				if (scrollbar_.DraggingForTest()) {
					scrollbar_.OnPointerMove(point);
					MarkCacheDirty();
					return;
				}
				const D2D1_POINT_2F local = LocalPoint(point);
				const bool overBar = scrollbar_.VisibleForTest() && scrollbar_.HitBar(local);
				if (overBar) {
					scrollbar_.OnHover(true);
					scrollbar_.OnPointerMove(point);
					UpdateHoverRow(-1);
					return;
				}
				scrollbar_.OnHover(false);
				UpdateHoverRow(RowAt(point));
			}

			CursorKind Cursor() const override { return CursorKind::Arrow; }

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				auto* self = const_cast<Table*>(this);
				self->scrollbar_.bounds = self->ScrollbarBounds();
				self->scrollbar_.SetHostHovered(ContainsPoint(point));
				const D2D1_POINT_2F local = LocalPoint(point);
				const bool overBar = self->scrollbar_.VisibleForTest() && self->scrollbar_.HitBar(local);
				self->scrollbar_.OnHover(overBar);
				if (overBar) {
					self->UpdateHoverRow(-1);
					return CursorKind::Arrow;
				}
				self->UpdateHoverRow(self->RowAt(point));
				return CursorKind::Arrow;
			}

			// 行悬停公开入口（探针用；宿主鼠标移动走 CursorAt）。
			void HoverAt(D2D1_POINT_2F point) {
				UpdateHoverRow(RowAt(point));
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!ContainsPoint(point)) {
					return false;
				}
				const float previous = ScrollY();
				SetScrollY(ScrollY() + (delta > 0 ? -3.0f * kRowHeight : 3.0f * kRowHeight));
				const bool changed = std::fabs(ScrollY() - previous) > 0.05f;
				if (changed) {
					scrollbar_.ContentScrolled();
					MarkContentChanged();
				}
				return changed;
			}

			// ---- R24 ScrollableContent ----
			[[nodiscard]] float ContentHeight() const override { return TotalHeight(); }
			[[nodiscard]] float ViewportHeight() const override {
				const D2D1_RECT_F content = ContentViewport();
				return (std::max)(1.0f, content.bottom - content.top);
			}
			[[nodiscard]] float ScrollY() const override { return VirtualList::ScrollY(); }
			void SetScrollY(float value) override {
				VirtualList::SetScrollY(value);
				MarkCacheDirty();
			}
			void OnScrollbarPage(int direction) override {
				VirtualList::SetScrollY(ScrollY() + static_cast<float>(direction) * ViewportHeight());
				scrollbar_.ContentScrolled();
				MarkCacheDirty();
			}
			void OnScrollbarReveal() override { scrollbar_.ContentScrolled(); }

			// ---- R24 探针 ----
			[[nodiscard]] bool ScrollbarOverlay() const { return overlay_; }
			void SetScrollbarOverlay(bool overlay) {
				if (overlay_ == overlay) {
					return;
				}
				overlay_ = overlay;
				MarkContentChanged();
			}
			[[nodiscard]] D2D1_RECT_F ScrollbarBounds() const {
				return D2D1::RectF(bounds_.right - 13.0f, bounds_.top, bounds_.right, bounds_.bottom);
			}
			[[nodiscard]] D2D1_RECT_F RowArea() const {
				D2D1_RECT_F area = ContentViewport();
				if (!overlay_ && NeedsScrollBarForLayout()) {
					area.right = (std::max)(area.left + 1.0f, area.right - scrollbar_.ReserveExtent());
				}
				return area;
			}
			[[nodiscard]] bool NeedsScrollBarForLayout() const {
				return TotalHeight() > ViewportHeight() + 0.5f;
			}
			[[nodiscard]] float RowAreaWidthForTest() const { return RowArea().right - RowArea().left; }
			[[nodiscard]] UnifiedScrollBar& scrollbarForTest() { return scrollbar_; }

			// 逐边/逐角定制入口。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
			[[nodiscard]] D2D1_RECT_F ContentViewport() const {
				D2D1_RECT_F content = SurfaceViewport(bounds_, surface_);
				content.top = (std::min)(content.bottom, content.top + kRowHeight);
				return content;
			}
			[[nodiscard]] Stats ListStats() const { return StatsNow(); }
			[[nodiscard]] size_t RowCountForTest() const { return rows_.size(); }
			[[nodiscard]] int HoverRowForTest() const { return hoverRow_; }
			[[nodiscard]] size_t RowFromPointForTest(D2D1_POINT_2F point) {
				const int row = RowAt(point);
				return row < 0 ? kNoVirtualRow : static_cast<size_t>(row);
			}
			[[nodiscard]] float RowTopForTest(size_t row) {
				return ContentViewport().top + static_cast<float>(VirtualList::RowTop(row)) - ScrollY();
			}

		protected:
			std::unique_ptr<RowView> CreateRowView() override;

		private:
			static constexpr float kRowHeight = 30.0f;
			static constexpr size_t kCrossfadeSlots = 2;

			[[nodiscard]] static std::wstring HoverSlotKey(size_t slot) {
				return L"tableHoverFade" + std::to_wstring(slot);
			}

			int RowAt(D2D1_POINT_2F point) {
				if (!ContainsPoint(point)) {
					return -1;
				}
				const D2D1_POINT_2F local = LocalPoint(point);
				const D2D1_RECT_F content = ContentViewport();
				if (local.y < content.top || local.y > content.bottom) {
					return -1;
				}
				const auto window = BindWindow((std::max)(1.0f, content.bottom - content.top));
				const float contentY = local.y - content.top + ScrollY();
				for (const WindowRow& row : window) {
					if (contentY >= row.top && contentY < row.top + kRowHeight) {
						return row.row < rows_.size() ? static_cast<int>(row.row) : -1;
					}
				}
				return -1;
			}

			float HoverAlpha(size_t row) const {
				if (row < kRowSlotLimit) {
					return (std::clamp)(AnimationSlotValue(RowHoverKey(row), 0.0f), 0.0f, 1.0f);
				}
				float alpha = 0.0f;
				for (size_t slot = 0; slot < kCrossfadeSlots; ++slot) {
					if (hoverFadeRow_[slot] == row) {
						alpha = (std::max)(alpha, AnimationSlotValue(HoverSlotKey(slot), 0.0f));
					}
				}
				return (std::clamp)(alpha, 0.0f, 1.0f);
			}

			void UpdateHoverRow(int row) {
				if (row == hoverRow_) {
					return;
				}
				const int previous = hoverRow_;
				hoverRow_ = row;
				if (previous >= 0 && static_cast<size_t>(previous) < kRowSlotLimit) {
					AnimateSlot(RowHoverKey(static_cast<size_t>(previous)), 0.0f, 0.16, 0.3, 0.3);
				}
				if (previous >= 0 && static_cast<size_t>(previous) >= kRowSlotLimit
					&& hoverFadeRow_[hoverActiveSlot_] == static_cast<size_t>(previous)) {
					AnimateSlot(HoverSlotKey(hoverActiveSlot_), 0.0f, 0.16);
				}
				if (row >= 0) {
					if (static_cast<size_t>(row) < kRowSlotLimit) {
						AnimateSlot(RowHoverKey(static_cast<size_t>(row)), 1.0f, 0.16, 0.3, 0.3);
					}
					else {
						const size_t next = 1 - hoverActiveSlot_;
						hoverFadeRow_[next] = static_cast<size_t>(row);
						hoverActiveSlot_ = next;
						AnimateSlot(HoverSlotKey(next), 1.0f, 0.16);
					}
				}
				MarkCacheDirty();
			}


			mutable std::unordered_map<size_t, ComPtr<IDWriteTextLayout>> layoutCache_;

			TextStyleProperty textStyle_;
			TextStyleProperty mutedStyle_;
			int hoverRow_ = -1;
			bool overlay_ = false;   // R35：默认预留条宽
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 6.0f,
				EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
			// R24：唯一滚动条实现。
			UnifiedScrollBar scrollbar_{};
			size_t hoverFadeRow_[kCrossfadeSlots]{ kNoVirtualRow, kNoVirtualRow };
			size_t hoverActiveSlot_ = 0;
		};

		class TableRowView final : public RowView {
		public:
			explicit TableRowView(Table* owner)
				: owner_(owner) {
			}

			void Bind(size_t row, float rowHeight) override {
				MarkBound(row, rowHeight);
			}

			void Unbind() override {
				MarkUnbound();
			}

			void Render(ID2D1DeviceContext* context, const D2D1_RECT_F& rowRect) override {
				if (owner_ != nullptr) {
					owner_->RenderRowView(context, BoundRow(), rowRect);
				}
			}

		private:
			Table* owner_ = nullptr;
		};

		inline std::unique_ptr<RowView> Table::CreateRowView() {
			return std::make_unique<TableRowView>(this);
		}

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_TABLE_HPP
