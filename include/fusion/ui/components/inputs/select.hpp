#ifndef FUSION_UI_COMPONENTS_INPUTS_SELECT_HPP
#define FUSION_UI_COMPONENTS_INPUTS_SELECT_HPP

// Select：触发器（36 高）+ Popup lane 弹层列表（虚拟化，R21）+ 统一 ScrollBar（R24/R35）。
//
// 关键点：
//   · 列表是**固定行高虚拟化**：只绘制 `[floor(scrollY/rowH)-4, +ceil(viewport/rowH)+8]`
//     区间，10 万项也只画 O(可见)；`LastDrawnRows()` 记录本帧绘制的行数（自检用）。
//   · 滚动条只调 `ScrollableContent::SetScrollY`（R24）；预留 8 DIP（R43），内容右边界
//     相应内收，条不压字。
//   · 键盘：↑↓ / Home / End / PageUp / PageDown / Enter / Esc（R17 通用键盘要求）。
//   · 弹层打开即 `HasOpenPopup()` + `CapturePointerOutsidePopup()`：点外部关闭、Esc 关闭；
//     facade 置 `popupLane=true` 让宿主把它画在诊断浮层之后（R7/R36）。
//   · 选中项画 `check` 字体图标；行文本 CharacterEllipsis（R28）。

#include "fusion/ui/components/inputs/input_field.hpp"
#include "fusion/ui/components/data/scroll_bar.hpp"
#include "fusion/ui/detail/popup.hpp"
#include "fusion/ui/detail/popup.hpp"


namespace fusion::ui::detail {

	// ------------------------------------------------------------------
	// SelectList：Select / Combobox 共用的弹层列表（虚拟化 + 统一 ScrollBar）。
	// 组合关系：Select = 触发器 + SelectList；Combobox = TextInput 外壳 + SelectList。
	// ------------------------------------------------------------------
	class SelectList final : public ScrollableContent {
	public:
		SelectList(Microsoft::WRL::ComPtr<IDWriteFactory> factory,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> itemFormat,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat,
			int maxVisibleRows = 8, float rowHeight = 32.0f)
			: factory_(std::move(factory)),
			  itemFormat_(std::move(itemFormat)),
			  iconFormat_(std::move(iconFormat)),
			  maxVisibleRows_((std::max)(1, maxVisibleRows)),
			  rowHeight_(rowHeight > 8.0f ? rowHeight : 32.0f) {
			bar_.Bind(this);
		}

		// 阶段 4：外壳构造时还没有 format（由 InitializeLook 注入），这里后补。
		void SetFormats(Microsoft::WRL::ComPtr<IDWriteTextFormat> itemFormat,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat) {
			itemFormat_ = std::move(itemFormat);
			iconFormat_ = std::move(iconFormat);
			rowLayouts_.clear();
		}

		~SelectList() override = default;

		SelectList(const SelectList&) = delete;
		SelectList& operator=(const SelectList&) = delete;

		// ---- 数据 ----
		void SetItems(std::vector<std::wstring> items) {
			items_ = std::move(items);
			rowLayouts_.clear();
			order_.clear();
			positionOf_.assign(items_.size(), -1);
			for (size_t index = 0; index < items_.size(); ++index) {
				positionOf_[index] = static_cast<int>(order_.size());
				order_.push_back(index);
			}
			hoverPos_ = order_.empty() ? -1 : 0;
			scrollY_ = 0.0f;
		}
		[[nodiscard]] const std::vector<std::wstring>& Items() const { return items_; }
		[[nodiscard]] size_t Count() const { return order_.size(); }
		[[nodiscard]] bool Empty() const { return order_.empty(); }
		[[nodiscard]] const std::wstring& ItemAt(size_t itemIndex) const { return items_[itemIndex]; }
		[[nodiscard]] int ItemForOrderPos(int pos) const {
			if (pos < 0 || static_cast<size_t>(pos) >= order_.size()) {
				return -1;
			}
			return static_cast<int>(order_[static_cast<size_t>(pos)]);
		}
		[[nodiscard]] int OrderPosForItem(int itemIndex) const {
			if (itemIndex < 0 || static_cast<size_t>(itemIndex) >= positionOf_.size()) {
				return -1;
			}
			return positionOf_[static_cast<size_t>(itemIndex)];
		}

		// 过滤：大小写不敏感的 includes。空查询 = 全部。
		size_t ApplyFilter(std::wstring_view query) {
			order_.clear();
			std::fill(positionOf_.begin(), positionOf_.end(), -1);
			if (query.empty()) {
				for (size_t index = 0; index < items_.size(); ++index) {
					positionOf_[index] = static_cast<int>(order_.size());
					order_.push_back(index);
				}
			}
			else {
				for (size_t index = 0; index < items_.size(); ++index) {
					if (ContainsCaseInsensitive(items_[index], query)) {
						positionOf_[index] = static_cast<int>(order_.size());
						order_.push_back(index);
					}
				}
			}
			scrollY_ = 0.0f;
			hoverPos_ = order_.empty() ? -1 : 0;
			return order_.size();
		}

		// ---- 选择/悬停 ----
		[[nodiscard]] int Selected() const { return selected_; }
		void SetSelected(int itemIndex) {
			selected_ = itemIndex >= 0 && static_cast<size_t>(itemIndex) < items_.size() ? itemIndex : -1;
		}
		[[nodiscard]] int HoverPos() const { return hoverPos_; }
		void SetHoverPos(int pos) {
			if (order_.empty()) {
				hoverPos_ = -1;
				return;
			}
			hoverPos_ = (std::clamp)(pos, 0, static_cast<int>(order_.size()) - 1);
			EnsureVisible(hoverPos_);
		}
		void MoveHover(int delta) {
			if (order_.empty()) {
				return;
			}
			if (hoverPos_ < 0) {
				hoverPos_ = 0;
			}
			else {
				hoverPos_ = (std::clamp)(hoverPos_ + delta, 0, static_cast<int>(order_.size()) - 1);
			}
			EnsureVisible(hoverPos_);
		}
		void HoverFirst() { SetHoverPos(0); }
		void HoverLast() { SetHoverPos(static_cast<int>(order_.size()) - 1); }
		void HoverSelectedOrFirst() {
			const int pos = OrderPosForItem(selected_);
			SetHoverPos(pos >= 0 ? pos : 0);
		}
		[[nodiscard]] int HoveredItem() const { return ItemForOrderPos(hoverPos_); }

		// ---- 几何（每次绘制/命中前由 owner 调 SyncGeometry）----
		// R46：`workArea` = 弹层可用工作区（窗口客户区 / 容器可视区，DIP）。下方不够就翻上，
		// 四向都不够时按 `maxHeight` 限高内滚；已打开弹层在 workArea/bounds 变化时自动重算。
		void SyncGeometry(const D2D1_RECT_F& triggerBounds, const D2D1_RECT_F& workArea) {
			triggerBounds_ = triggerBounds;
			workArea_ = workArea;
			const float wantWidth = (std::max)(1.0f, triggerBounds.right - triggerBounds.left);
			const float wantHeight = (std::max)(1.0f, FullHeight());
			const PopupPlacement placement = PlacePopup(triggerBounds, D2D1::SizeF(wantWidth, wantHeight),
				workArea);
			placement_ = placement;
			flipped_ = placement.flippedY;
			popupRect_ = placement.rect;
			contentRect_ = D2D1::RectF(popupRect_.left + 4.0f, popupRect_.top + 4.0f,
				popupRect_.right - 4.0f, popupRect_.bottom - 4.0f);
			viewportHeight_ = (std::max)(1.0f, contentRect_.bottom - contentRect_.top);
			scrollY_ = scrollY_ < 0.0f ? 0.0f : (scrollY_ > MaxScroll() ? MaxScroll() : scrollY_);
			// R1：空态/候选行 layout 在几何第一次确定时预热（此时还没打开弹层），
			// 避免打开/过滤到空态那一帧才创建 layout 冲高单帧峰值。
			RowLayout(L"No results.", EmptyTextWidth(), rowHeight_);
		}
		[[nodiscard]] D2D1_RECT_F PopupRect() const { return popupRect_; }
		[[nodiscard]] D2D1_RECT_F ContentRect() const { return contentRect_; }
		[[nodiscard]] D2D1_RECT_F WorkArea() const { return workArea_; }
		[[nodiscard]] const PopupPlacement& Placement() const { return placement_; }
		[[nodiscard]] bool FlippedY() const { return placement_.flippedY; }
		[[nodiscard]] bool FlippedX() const { return placement_.flippedX; }
		[[nodiscard]] float MaxPopupHeight() const { return placement_.maxHeight; }
		[[nodiscard]] D2D1_RECT_F BarBounds() const {
			return D2D1::RectF(popupRect_.right - kScrollbarReserveExtent, popupRect_.top + 4.0f,
				popupRect_.right, popupRect_.bottom - 4.0f);
		}
		[[nodiscard]] float FullHeight() const {
			const size_t rows = (std::min)(order_.size(), static_cast<size_t>(maxVisibleRows_));
			return static_cast<float>(rows) * rowHeight_ + 8.0f;
		}
		[[nodiscard]] float RowHeight() const { return rowHeight_; }

		// ---- 渲染（alpha = 弹层动画进度；只改透明度和 y 偏移，不搭布局）----
		void Render(ID2D1DeviceContext* context, float alpha, bool showCheck) {
			if (context == nullptr || alpha <= 0.01f) {
				lastDrawnRows_ = 0;
				return;
			}
			const auto& tokens = ::fusion::ui::detail::ActiveThemeTokens();
			const float a = (std::clamp)(alpha, 0.0f, 1.0f);
			const D2D1_RECT_F popup = D2D1::RectF(popupRect_.left, popupRect_.top - 4.0f * (1.0f - a),
				popupRect_.right, popupRect_.bottom - 4.0f * (1.0f - a));
			// R47：柔和阴影先画在面板下（D2D1Shadow，blur 8 / offsetY 2 / alpha 0.10|0.16），
			// 面板表面保持白底 + 1px border + 圆角 8 不变。
			shadow_.Draw(context, popup, 8.0f, tokens, a);
			// 弹层：只改透明度/位移，不搭布局（R23）。
			context->FillRoundedRectangle(D2D1::RoundedRect(popup, 8.0f, 8.0f),
				PrepareSharedBrush(context, SharedBrushSlot::Primary,
					InputWithAlpha(tokens.popover, a)));
			context->DrawRoundedRectangle(D2D1::RoundedRect(popup, 8.0f, 8.0f),
				PrepareSharedBrush(context, SharedBrushSlot::Secondary,
					InputWithAlpha(tokens.border, a)), 1.0f);

			const D2D1_RECT_F content = D2D1::RectF(contentRect_.left, contentRect_.top,
				contentRect_.right, contentRect_.bottom);
			if (order_.empty()) {
				const float emptyWidth = EmptyTextWidth();
				const float emptyHeight = (std::max)(1.0f, content.bottom - content.top);
				IDWriteTextLayout* emptyLayout = RowLayout(L"No results.", emptyWidth, emptyHeight);
				if (emptyLayout != nullptr) {
					context->DrawTextLayout(D2D1::Point2F(content.left + 8.0f, content.top), emptyLayout,
						PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
							InputWithAlpha(tokens.mutedForeground, a)),
						D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
				lastDrawnRows_ = 0;
				DrawBar(context);
				return;
			}

			// R46：翻到上方时列表向上生长（首项贴 anchor / 面板底边），滚动方向相应反着走。
			int first = 0;
			int last = 0;
			const int rowCount = static_cast<int>(order_.size());
			if (flipped_) {
				const int bottomPos = static_cast<int>(std::floor(scrollY_ / rowHeight_));
				first = (std::max)(0, bottomPos - kOverscan);
				last = (std::min)(rowCount,
					bottomPos + static_cast<int>(std::ceil(viewportHeight_ / rowHeight_)) + kOverscan + 1);
			}
			else {
				first = (std::max)(0, static_cast<int>(std::floor(scrollY_ / rowHeight_)) - kOverscan);
				const int visible = static_cast<int>(std::ceil(viewportHeight_ / rowHeight_)) + 2 * kOverscan;
				last = (std::min)(rowCount, first + visible);
			}
			int drawn = 0;
			context->PushAxisAlignedClip(content, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
			for (int pos = first; pos < last; ++pos) {
				const D2D1_RECT_F row = RowRect(content, pos);
				if (row.bottom <= content.top || row.top >= content.bottom) {
					continue;
				}
				++drawn;
				const int itemIndex = static_cast<int>(order_[static_cast<size_t>(pos)]);
				const bool hovered = pos == hoverPos_;
				const bool selected = itemIndex == selected_;
				if (hovered) {
					context->FillRoundedRectangle(D2D1::RoundedRect(
							D2D1::RectF(row.left + 1.0f, row.top + 1.0f, row.right - 1.0f, row.bottom - 1.0f),
							4.0f, 4.0f),
						PrepareSharedBrush(context, SharedBrushSlot::Secondary,
							InputWithAlpha(tokens.accent, 0.9f * a)));
				}
				const float textRight = showCheck ? row.right - 30.0f : row.right - 8.0f;
				const float textWidth = (std::max)(1.0f, textRight - (row.left + 8.0f));
				IDWriteTextLayout* rowLayout = RowLayout(items_[static_cast<size_t>(itemIndex)], textWidth,
					(std::max)(1.0f, row.bottom - row.top));
				if (rowLayout != nullptr) {
					context->DrawTextLayout(D2D1::Point2F(row.left + 8.0f, row.top), rowLayout,
						PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
							InputWithAlpha(tokens.foreground, a)),
						D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
				if (showCheck && selected && iconFormat_ != nullptr) {
					InputDrawRowText(context, factory_.Get(), iconFormat_.Get(), L"\uE73E",
						D2D1::RectF(row.right - 28.0f, row.top, row.right - 8.0f, row.bottom),
						PrepareSharedBrush(context, SharedBrushSlot::Secondary,
							InputWithAlpha(tokens.primary, a)));
				}
			}
			context->PopAxisAlignedClip();
			lastDrawnRows_ = drawn;
			DrawBar(context);
		}

		// ---- ScrollableContent（R24/R35：预留 8 DIP）----
		[[nodiscard]] float ContentHeight() const override {
			return static_cast<float>(order_.size()) * rowHeight_;
		}
		[[nodiscard]] float ViewportHeight() const override { return viewportHeight_; }
		[[nodiscard]] float ScrollY() const override { return scrollY_; }
		void SetScrollY(float value) override {
			const float maxScroll = (std::max)(0.0f, ContentHeight() - viewportHeight_);
			const float clamped = (std::clamp)(value, 0.0f, maxScroll);
			if (!NearlyEqual(clamped, scrollY_, 0.01f)) {
				scrollY_ = clamped;
				bar_.ContentScrolled();
			}
		}
		void OnScrollbarPage(int direction) override {
			SetScrollY(scrollY_ + static_cast<float>(direction) * viewportHeight_);
		}
		void OnScrollbarReveal() override { bar_.ContentScrolled(); }

		// ---- 观测量 ----
		[[nodiscard]] bool IsOpen() const { return open_; }
		void SetOpen(bool open) {
			open_ = open;
			if (!open) {
				bar_.SetHostHovered(false);
			}
		}
		[[nodiscard]] int LastDrawnRows() const { return lastDrawnRows_; }
		[[nodiscard]] bool RowVisibleForTest(int pos) const {
			if (pos < 0 || static_cast<size_t>(pos) >= order_.size()) {
				return false;
			}
			const D2D1_RECT_F row = RowRect(contentRect_, pos);
			return row.bottom > contentRect_.top + 0.5f && row.top < contentRect_.bottom - 0.5f;
		}
		[[nodiscard]] float MaxScroll() const {
			return (std::max)(0.0f, ContentHeight() - viewportHeight_);
		}
		[[nodiscard]] bool NeedsBar() const { return MaxScroll() > 0.5f; }
		[[nodiscard]] ScrollBar& Bar() { return bar_; }
		[[nodiscard]] const ScrollBar& Bar() const { return bar_; }
		void SetHostHovered(bool hovered) { bar_.SetHostHovered(hovered && NeedsBar()); }
		// R47：首帧预热阴影管线（渲染线程，首帧开销不计 R1 预算）。
		void WarmupShadow(ID2D1DeviceContext* context) {
			shadow_.Warmup(context, ::fusion::ui::detail::ActiveThemeTokens());
		}

		void SetFocused(bool focused) { bar_.SetFocused(focused); }
		void AttachAnimations(UIAnimationSystem* animator) {
			if (animator != nullptr) {
				bar_.AttachAnimationSystem(animator);
			}
		}
		void TouchReveal() { bar_.TouchReveal(); }

		// 命中：返回 order 位置（不是 item 下标）。
		[[nodiscard]] int RowAt(D2D1_POINT_2F point) const {
			if (!UIComponent::PointInRect(contentRect_, point)) {
				return -1;
			}
			const int pos = flipped_
				? static_cast<int>(std::floor((contentRect_.bottom - point.y + scrollY_) / rowHeight_))
				: static_cast<int>(std::floor((point.y - contentRect_.top + scrollY_) / rowHeight_));
			return pos >= 0 && static_cast<size_t>(pos) < order_.size() ? pos : -1;
		}
		[[nodiscard]] bool HitBar(D2D1_POINT_2F point) const {
			if (!NeedsBar() || !bar_.VisibleForTest()) {
				return false;
			}
			return UIComponent::PointInRect(BarBounds(), point) || bar_.HitBar(point);
		}
		[[nodiscard]] D2D1_RECT_F RowRect(const D2D1_RECT_F& content, int pos) const {
			const float top = flipped_
				? content.bottom - static_cast<float>(pos + 1) * rowHeight_ + scrollY_
				: content.top + static_cast<float>(pos) * rowHeight_ - scrollY_;
			return D2D1::RectF(content.left, top, content.right, top + rowHeight_);
		}

	private:
		static constexpr int kOverscan = 4;

		[[nodiscard]] static bool ContainsCaseInsensitive(std::wstring_view haystack, std::wstring_view needle) {
			if (needle.empty()) {
				return true;
			}
			if (haystack.size() < needle.size()) {
				return false;
			}
			for (size_t start = 0; start + needle.size() <= haystack.size(); ++start) {
				bool matched = true;
				for (size_t offset = 0; offset < needle.size(); ++offset) {
					if (TowLowerSimple(haystack[start + offset]) != TowLowerSimple(needle[offset])) {
						matched = false;
						break;
					}
				}
				if (matched) {
					return true;
				}
			}
			return false;
		}
		[[nodiscard]] static wchar_t TowLowerSimple(wchar_t ch) {
			if (ch >= L'A' && ch <= L'Z') {
				return static_cast<wchar_t>(ch - L'A' + L'a');
			}
			return ch;
		}
		void EnsureVisible(int pos) {
			if (pos < 0) {
				return;
			}
			if (flipped_) {
				// 翻转布局：pos 越大越靠上；可见区间 scrollY ∈ [(pos+1)h - viewport, pos*h]。
				const float needBottom = static_cast<float>(pos + 1) * rowHeight_ - viewportHeight_;
				if (scrollY_ < needBottom) {
					SetScrollY(needBottom);
				}
				if (scrollY_ > static_cast<float>(pos) * rowHeight_) {
					SetScrollY(static_cast<float>(pos) * rowHeight_);
				}
				return;
			}
			const float top = static_cast<float>(pos) * rowHeight_;
			const float bottom = top + rowHeight_;
			if (top < scrollY_) {
				SetScrollY(top);
			}
			else if (bottom > scrollY_ + viewportHeight_) {
				SetScrollY(bottom - viewportHeight_);
			}
		}
		void DrawBar(ID2D1DeviceContext* context) {
			bar_.bounds = BarBounds();
			bar_.Render(context);
		}
		[[nodiscard]] float EmptyTextWidth() const {
			return (std::max)(1.0f, (contentRect_.right - 30.0f) - (contentRect_.left + 8.0f));
		}
		// R1：候选行文本 layout 缓存。行内容在弹层打开期间不变，避免每帧为每行
		// CreateTextLayout（10 行 × 60fps 会明显抬高单帧峰值）。
		IDWriteTextLayout* RowLayout(const std::wstring& text, float width, float height) {
			if (factory_ == nullptr || itemFormat_ == nullptr) {
				return nullptr;
			}
			if (std::fabs(width - layoutWidth_) > 0.5f) {
				layoutWidth_ = width;
				rowLayouts_.clear();
			}
			const auto it = rowLayouts_.find(text);
			if (it != rowLayouts_.end()) {
				return it->second.Get();
			}
			Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
			if (FAILED(factory_->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()),
					itemFormat_.Get(), width, height, &layout)) || !layout) {
				return nullptr;
			}
			layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
			layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
			layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
			DWRITE_TRIMMING trimming{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
			Microsoft::WRL::ComPtr<IDWriteInlineObject> ellipsis;
			if (SUCCEEDED(factory_->CreateEllipsisTrimmingSign(itemFormat_.Get(), &ellipsis)) && ellipsis) {
				layout->SetTrimming(&trimming, ellipsis.Get());
			}
			if (rowLayouts_.size() > 128) {
				rowLayouts_.clear();
			}
			auto [inserted, _] = rowLayouts_.emplace(text, std::move(layout));
			return inserted->second.Get();
		}

		Microsoft::WRL::ComPtr<IDWriteFactory> factory_;
		Microsoft::WRL::ComPtr<IDWriteTextFormat> itemFormat_;
		Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat_;
		std::vector<std::wstring> items_;
		std::vector<size_t> order_;
		std::vector<int> positionOf_;
		int maxVisibleRows_ = 8;
		float rowHeight_ = 32.0f;
		int selected_ = -1;
		int hoverPos_ = -1;
		float scrollY_ = 0.0f;
		float viewportHeight_ = 1.0f;
		D2D1_RECT_F triggerBounds_{};
		D2D1_RECT_F popupRect_{};
		D2D1_RECT_F contentRect_{};
		D2D1_RECT_F workArea_{};
		PopupPlacement placement_{};
		bool flipped_ = false;
		PopupShadowRenderer shadow_{};
		int lastDrawnRows_ = 0;
		bool open_ = false;
		float layoutWidth_ = -1.0f;
		std::unordered_map<std::wstring, Microsoft::WRL::ComPtr<IDWriteTextLayout>> rowLayouts_;
		ScrollBar bar_{};
	};

	// ------------------------------------------------------------------
	// Select
	// ------------------------------------------------------------------

	class Select final : public UIComponent {
	public:
	// ---- 三件套的 Options（R62 / 阶段 4）----
	// 字段与外壳一一对应（含 width/height 与 disabled 语义），组件内部把
	// disabled 反成 enabled 再喂给自己。
	struct Options {
		std::vector<std::wstring> items;
		int selectedIndex = -1;
		std::wstring placeholder = L"Select...";
		int maxVisibleRows = 8;
		bool check = true;
		bool disabled = false;
		Size width{};
		Size height{};
	};
		using SelectOptions = Options;   // 旧名过渡（阶段 4 完成后删）

		struct Slots {};
		struct Events { ::ui::Signal<int> changed; };

		static constexpr bool kAcceptsChildren = true;

		// 迁移期兼容构造（旧签名，按值收 SelectOptions）。
		Select(SelectOptions options, Microsoft::WRL::ComPtr<IDWriteFactory> factory,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> itemFormat,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat,
			std::function<void(int)> onChanged)
			: storage_(std::in_place, std::move(options)),
			  options_(storage_->options),
			  events_(storage_->events),
			  factory_(std::move(factory)),
			  itemFormat_(std::move(itemFormat)),
			  iconFormat_(std::move(iconFormat)),
			  onChanged_(std::move(onChanged)),
			  list_(factory_, itemFormat_, iconFormat_, options_.maxVisibleRows, 32.0f) {
			Bootstrap();
		}

		template <class Context>
		Select(Options& options, Slots&, Events& events, const Context& context)
			: options_(options),
			  events_(events),
			  factory_(context.dwriteFactory),
			  list_(factory_, nullptr, nullptr, options_.maxVisibleRows, 32.0f) {
			Bootstrap();
		}

	public:
		// 框架引导：两个 format 由 facade 注入（本控件没有主题色字段）。
		void InitializeLook(Microsoft::WRL::ComPtr<IDWriteTextFormat> itemFormat,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat) {
			itemFormat_ = std::move(itemFormat);
			iconFormat_ = std::move(iconFormat);
			list_.SetFormats(itemFormat_, iconFormat_);
		}

		void Bootstrap() {
			RegisterAnimationSlot(L"selectOpen", 0.0f);
			RegisterAnimationSlot(L"selectHover", 0.0f);
			RegisterAnimationSlot(L"selectFocus", 0.0f);
			list_.SetItems(options_.items);
			SetSelected(options_.selectedIndex);
			enabled = !options_.disabled;
		}


		~Select() override = default;

		Select(const Select&) = delete;
		Select& operator=(const Select&) = delete;

		// ---- 状态 ----
		[[nodiscard]] bool IsOpen() const { return open_; }
		[[nodiscard]] int SelectedIndex() const { return selected_; }
		void SetSelectedIndex(int index) {
			SetSelected(index);
		}
		[[nodiscard]] const std::vector<std::wstring>& ItemsRef() const { return list_.Items(); }
		void SetItems(std::vector<std::wstring> items) {
			list_.SetItems(std::move(items));
			SetSelected(selected_);
			MarkContentChanged();
			if (open_) {
				list_.HoverSelectedOrFirst();
			}
		}
		void Open() {
			if (open_ || !Enabled()) {
				return;
			}
			open_ = true;
			list_.SetOpen(true);
			SyncListGeometry();
			// 弹层每次打开都从顶部开始（翻上时就是"首项贴 anchor"），
			// 再保证当前选中项可见；避免沿用上一次弹层的滚动位置。
			list_.SetScrollY(0.0f);
			list_.HoverSelectedOrFirst();
			AnimateSlot(L"selectOpen", 1.0f, 0.16);
			list_.TouchReveal();
			MarkContentChanged();
		}
		void Close() {
			if (!open_ && AnimationSlotValue(L"selectOpen", 0.0f) <= 0.01f) {
				return;
			}
			open_ = false;
			list_.SetOpen(false);
			AnimateSlot(L"selectOpen", 0.0f, 0.12);
			MarkContentChanged();
		}
		void Toggle() {
			if (open_) {
				Close();
			}
			else {
				Open();
			}
		}
		[[nodiscard]] std::wstring DisplayText() const {
			const int index = selected_;
			if (index < 0 || static_cast<size_t>(index) >= list_.Items().size()) {
				return {};
			}
			return list_.Items()[static_cast<size_t>(index)];
		}

		// ---- 观测 ----
		[[nodiscard]] int LastDrawnRowsForTest() const { return list_.LastDrawnRows(); }
		[[nodiscard]] size_t VisibleRowsForTest() const {
			const float height = list_.FullHeight() - 8.0f;
			return static_cast<size_t>((std::max)(1.0f, height / list_.RowHeight()));
		}
		[[nodiscard]] int HoveredItemForTest() const { return list_.HoveredItem(); }
		[[nodiscard]] bool CheckVisibleForTest() const {
			return options_.check && open_ && selected_ >= 0;
		}
		[[nodiscard]] D2D1_RECT_F PopupRectForTest() const { return list_.PopupRect(); }
		[[nodiscard]] D2D1_RECT_F TriggerRectForTest() const { return bounds_; }
		[[nodiscard]] float OpenProgressForTest() const { return AnimationSlotValue(L"selectOpen", 0.0f); }
		[[nodiscard]] ScrollBar& BarForTest() { return list_.Bar(); }
		[[nodiscard]] bool FilterEmptyForTest() const { return list_.Empty(); }
		[[nodiscard]] size_t FilteredCountForTest() const { return list_.Count(); }
		[[nodiscard]] float ReserveForTest() const { return list_.Bar().ReserveExtent(); }
		[[nodiscard]] D2D1_RECT_F ContentRectForTest() const { return list_.ContentRect(); }

		// ---- R46 几何观测 ----
		[[nodiscard]] bool PopupFlippedYForTest() const { return list_.FlippedY(); }
		[[nodiscard]] bool PopupFlippedXForTest() const { return list_.FlippedX(); }
		[[nodiscard]] float PopupMaxHeightForTest() const { return list_.MaxPopupHeight(); }
		[[nodiscard]] D2D1_RECT_F PopupWorkAreaForTest() const { return list_.WorkArea(); }
		[[nodiscard]] bool PopupRowVisibleForTest(int pos) const { return list_.RowVisibleForTest(pos); }
		[[nodiscard]] float PopupScrollYForTest() const { return list_.ScrollY(); }
		[[nodiscard]] float PopupMaxScrollForTest() const { return list_.MaxScroll(); }

		[[nodiscard]] const PopupPlacement& PlacementForTest() const { return list_.Placement(); }

		// 显式工作区（嵌入滚动容器时用容器可视区）；不设置则用窗口客户区（R46）。
		void SetPopupWorkArea(std::optional<D2D1_RECT_F> area) {
			popupWorkArea_ = area;
			SyncListGeometry();
			MarkContentChanged();
		}

		// ---- UIComponent ----
		bool IsFocusable() const override { return true; }
		bool SupportsCachedRendering() const override { return false; }
		bool IsDynamic() const override { return IsAnimating() || open_ || list_.Bar().WantsFrameTick(); }
		bool IsAnimating() const override { return UIComponent::IsAnimating(); }
		bool WantsFrameTick() const override {
			return UIComponent::WantsFrameTick() || open_
				|| AnimationSlotValue(L"selectOpen", 0.0f) > 0.01f || list_.Bar().WantsFrameTick();
		}
		CursorKind Cursor() const override { return Enabled() ? CursorKind::Hand : CursorKind::Arrow; }
		CursorKind CursorAt(D2D1_POINT_2F point) const override {
			if (Enabled() && (ContainsPoint(point) || (HasOpenPopup() && PointInRect(list_.PopupRect(), point)))) {
				return CursorKind::Hand;
			}
			return CursorKind::Arrow;
		}
		bool HasOpenPopup() const override {
			return open_ || AnimationSlotValue(L"selectOpen", 0.0f) > 0.01f;
		}
		bool CapturePointerOutsidePopup() const override { return true; }
		bool PopupHitTest(D2D1_POINT_2F point) const override {
			return ContainsPoint(point) || (HasOpenPopup() && PointInRect(list_.PopupRect(), point));
		}
		bool HitTest(ID2D1Factory1*, D2D1_POINT_2F point) const override {
			if (!Visible() || !Enabled()) {
				return false;
			}
			if (ContainsPoint(point)) {
				return true;
			}
			return HasOpenPopup() && PointInRect(list_.PopupRect(), LocalPoint(point));
		}

		void Render(ID2D1DeviceContext* context) override {
			if (context == nullptr) {
				return;
			}
			SyncListGeometry();
			// R47：首帧预热阴影管线（开销记入首帧，不计 R1 预算）。
			list_.WarmupShadow(context);
			DrawTrigger(context);
			const float progress = AnimationSlotValue(L"selectOpen", 0.0f);
			if (progress > 0.01f) {
				list_.Render(context, progress, options_.check);
			}
		}

		void OnAttachAnimations() override {
			list_.AttachAnimations(animator_);
		}

		void OnHover(bool hovered) override {
			UIComponent::OnHover(hovered);
			AnimateSlot(L"selectHover", hovered ? 1.0f : 0.0f, 0.10);
			list_.SetHostHovered(hovered && open_);
			MarkContentChanged();
		}

		void OnFocus(bool focused) override {
			UIComponent::OnFocus(focused);
			AnimateSlot(L"selectFocus", focused ? 1.0f : 0.0f, 0.09);
			list_.SetFocused(focused);
			if (!focused) {
				Close();
			}
			MarkContentChanged();
		}

		void OnPointerDown(D2D1_POINT_2F point) override {
			if (!Enabled()) {
				return;
			}
			SyncListGeometry();
			if (open_ && PointInRect(list_.PopupRect(), point)) {
				barPressed_ = list_.HitBar(point);
				if (barPressed_) {
					list_.SetHostHovered(true);
					list_.Bar().OnPointerDown(point);
					return;
				}
				pressedPos_ = list_.RowAt(point);
				if (pressedPos_ >= 0) {
					list_.SetHoverPos(pressedPos_);
				}
				return;
			}
			if (ContainsPoint(point)) {
				triggerPressed_ = true;
				return;
			}
			if (open_) {
				Close();
			}
		}

		void OnPointerMove(D2D1_POINT_2F point) override {
			SyncListGeometry();
			if (barPressed_) {
				list_.Bar().OnPointerMove(point);
				MarkContentChanged();
				return;
			}
			if (!open_) {
				return;
			}
			list_.SetHostHovered(PointInRect(list_.PopupRect(), point));
			if (PointInRect(list_.PopupRect(), point)) {
				const int pos = list_.RowAt(point);
				if (pos >= 0 && pos != list_.HoverPos()) {
					list_.SetHoverPos(pos);
					MarkContentChanged();
				}
			}
		}

		void OnPointerUp(D2D1_POINT_2F point) override {
			SyncListGeometry();
			if (barPressed_) {
				list_.Bar().OnPointerUp(point);
				barPressed_ = false;
				return;
			}
			if (pressedPos_ >= 0) {
				const int pos = list_.RowAt(point);
				const int item = list_.ItemForOrderPos(pressedPos_);
				pressedPos_ = -1;
				if (pos >= 0 && item >= 0) {
					CommitItem(item);
				}
				return;
			}
			if (triggerPressed_) {
				triggerPressed_ = false;
				if (ContainsPoint(point)) {
					Toggle();
				}
			}
		}

		bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
			if (!open_ || !PointInRect(list_.PopupRect(), point) || !list_.NeedsBar()) {
				return false;
			}
			list_.SetHostHovered(true);
			const float previous = list_.ScrollY();
			list_.SetScrollY(previous + (delta > 0 ? -list_.RowHeight() : list_.RowHeight()));
			return !NearlyEqual(previous, list_.ScrollY(), 0.05f);
		}

		void OnKeyDown(WPARAM key, const KeyModifiers&) override {
			if (!Enabled()) {
				return;
			}
			if (!open_) {
				if (key == VK_RETURN || key == VK_SPACE || key == VK_DOWN) {
					Open();
				}
				return;
			}
			switch (key) {
			case VK_UP:
				list_.MoveHover(-1);
				MarkContentChanged();
				break;
			case VK_DOWN:
				list_.MoveHover(1);
				MarkContentChanged();
				break;
			case VK_HOME:
				list_.HoverFirst();
				MarkContentChanged();
				break;
			case VK_END:
				list_.HoverLast();
				MarkContentChanged();
				break;
			case VK_PRIOR:
				list_.MoveHover(-static_cast<int>(VisibleRowsForTest()));
				MarkContentChanged();
				break;
			case VK_NEXT:
				list_.MoveHover(static_cast<int>(VisibleRowsForTest()));
				MarkContentChanged();
				break;
			case VK_RETURN:
				if (list_.HoveredItem() >= 0) {
					CommitItem(list_.HoveredItem());
				}
				break;
			case VK_ESCAPE:
				Close();
				break;
			default:
				break;
			}
		}

	private:
		void SyncListGeometry() {
			const D2D1_RECT_F work = popupWorkArea_.has_value() ? *popupWorkArea_ : PopupWorkArea(this);
			list_.SyncGeometry(bounds_, work);
		}
		void SetSelected(int index) {
			selected_ = index >= 0 && static_cast<size_t>(index) < list_.Items().size() ? index : -1;
			list_.SetSelected(selected_);
		}
		void CommitItem(int itemIndex) {
			const bool changed = itemIndex != selected_;
			SetSelected(itemIndex);
			Close();
			if (changed && onChanged_) {
				onChanged_(selected_);
			}
			MarkContentChanged();
		}
		void DrawTrigger(ID2D1DeviceContext* context) {
			const auto& tokens = ::fusion::ui::detail::ActiveThemeTokens();
			const float radius = tokens.radiusMd > 0.0f ? tokens.radiusMd : 6.0f;
			const float hover = AnimationSlotValue(L"selectHover", 0.0f);
			const float focus = AnimationSlotValue(L"selectFocus", 0.0f);
			const bool enabled = Enabled();
			D2D1_COLOR_F background = enabled ? tokens.background
				: InputMixColor(tokens.background, tokens.muted, 0.7f);
			D2D1_COLOR_F border = tokens.input;
			border = InputMixColor(border, tokens.mutedForeground, 0.35f * hover);
			border = InputMixColor(border, tokens.ring, 0.85f * focus);
			if (!enabled) {
				border = InputWithAlpha(tokens.border, 0.6f);
			}
			context->FillRoundedRectangle(D2D1::RoundedRect(bounds_, radius, radius),
				PrepareSharedBrush(context, SharedBrushSlot::Primary, background));
			if (enabled && focus > 0.02f) {
				const D2D1_RECT_F ring = D2D1::RectF(bounds_.left - 1.5f, bounds_.top - 1.5f,
					bounds_.right + 1.5f, bounds_.bottom + 1.5f);
				context->DrawRoundedRectangle(D2D1::RoundedRect(ring, radius + 1.5f, radius + 1.5f),
					PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
						InputWithAlpha(tokens.ring, focus * 0.55f)), 2.0f);
			}
			context->DrawRoundedRectangle(D2D1::RoundedRect(bounds_, radius, radius),
				PrepareSharedBrush(context, SharedBrushSlot::Secondary, border), 1.0f);

			const std::wstring display = DisplayText();
			const float textRight = bounds_.right - 36.0f;
			IDWriteTextLayout* displayLayout = TriggerLayout(display.empty() ? options_.placeholder : display,
				(std::max)(1.0f, textRight - (bounds_.left + 12.0f)),
				(std::max)(1.0f, bounds_.bottom - bounds_.top), false);
			if (displayLayout != nullptr) {
				context->DrawTextLayout(D2D1::Point2F(bounds_.left + 12.0f, bounds_.top), displayLayout,
					PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
						display.empty() ? InputWithAlpha(tokens.mutedForeground, enabled ? 1.0f : 0.5f)
										: InputWithAlpha(tokens.foreground, enabled ? 1.0f : 0.5f)),
					D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}
			// chevron：打开时朝上。
			const float cy = (bounds_.top + bounds_.bottom) * 0.5f;
			IDWriteTextLayout* chevron = TriggerLayout(open_ ? L"\uE70E" : L"\uE70D", 20.0f, 20.0f, true);
			if (chevron != nullptr) {
				context->DrawTextLayout(D2D1::Point2F(bounds_.right - 28.0f, cy - 10.0f), chevron,
					PrepareSharedBrush(context, SharedBrushSlot::Secondary,
						InputWithAlpha(tokens.mutedForeground, enabled ? 1.0f : 0.5f)),
					D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}
		}

		IDWriteTextLayout* TriggerLayout(const std::wstring& text, float width, float height, bool icon) {
			IDWriteTextFormat* format = icon ? iconFormat_.Get() : itemFormat_.Get();
			if (format == nullptr || factory_ == nullptr) {
				return nullptr;
			}
			if (std::fabs(width - triggerWidth_) > 0.5f || std::fabs(height - triggerHeight_) > 0.5f) {
				triggerWidth_ = width;
				triggerHeight_ = height;
				triggerTextLayout_.Reset();
				chevronLayout_.Reset();
			}
			auto& slot = icon ? chevronLayout_ : triggerTextLayout_;
			const std::wstring& cachedText = icon ? cachedChevronText_ : cachedTriggerText_;
			if (slot && cachedText == text) {
				return slot.Get();
			}
			Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
			if (FAILED(factory_->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), format,
					width, height, &layout)) || !layout) {
				return nullptr;
			}
			layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
			layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
			layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
			DWRITE_TRIMMING trimming{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
			Microsoft::WRL::ComPtr<IDWriteInlineObject> ellipsis;
			if (SUCCEEDED(factory_->CreateEllipsisTrimmingSign(format, &ellipsis)) && ellipsis) {
				layout->SetTrimming(&trimming, ellipsis.Get());
			}
			slot = std::move(layout);
			if (icon) {
				cachedChevronText_ = text;
			}
			else {
				cachedTriggerText_ = text;
			}
			return slot.Get();
		}

		struct OwnedStorage {
			explicit OwnedStorage(Options initial) : options(std::move(initial)) {}
			Options options;
			Slots slots;
			Events events;
		};
		std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
		Options& options_;
		Events& events_;

	public:
		Microsoft::WRL::ComPtr<IDWriteFactory> factory_;
		Microsoft::WRL::ComPtr<IDWriteTextFormat> itemFormat_;
		Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat_;
		std::function<void(int)> onChanged_;
		SelectList list_;
		std::optional<D2D1_RECT_F> popupWorkArea_;
		bool open_ = false;
		int selected_ = -1;
		bool triggerPressed_ = false;
		bool barPressed_ = false;
		int pressedPos_ = -1;
		float triggerWidth_ = -1.0f;
		float triggerHeight_ = -1.0f;
		std::wstring cachedTriggerText_;
		std::wstring cachedChevronText_;
		Microsoft::WRL::ComPtr<IDWriteTextLayout> triggerTextLayout_;
		Microsoft::WRL::ComPtr<IDWriteTextLayout> chevronLayout_;
	};

} // namespace fusion::ui::detail

#endif  // FUSION_UI_COMPONENTS_INPUTS_SELECT_HPP
