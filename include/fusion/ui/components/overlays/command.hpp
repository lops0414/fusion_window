#ifndef FUSION_UI_COMPONENTS_OVERLAYS_COMMAND_HPP
#define FUSION_UI_COMPONENTS_OVERLAYS_COMMAND_HPP

// Command palette（R7 Popup lane / R21 虚拟化）：搜索框 + 分组结果列表。
//
//   · ↑↓ 选择、Enter 执行、Esc 关闭；
//   · 结果模型 >200 项时**只创建可见行控件**：行池按可见区间 + overscan 复用，
//     控件数 <= 可见 + 8（验收口径）；
//   · 分组标题按分组变化插入，滚动按行高前缀和，不全量测量；
//   · 键盘输入过滤（子串、忽略大小写），Backspace 删除，滚轮滚动。

#include "fusion/ui/components/overlays/popover.hpp"


namespace fusion::ui::detail::overlay {

	struct CommandItem {
		std::wstring id;
		std::wstring title;
		std::wstring group;
		std::wstring shortcut;
	};

	class CommandPalette final : public OverlayBase {
	public:
		static constexpr float kItemHeight = 36.0f;
		static constexpr float kHeaderHeight = 28.0f;
		static constexpr float kSearchHeight = 52.0f;
		static constexpr float kOverscan = 4.0f;

		// ---- 三件套（R62 / 阶段 4）----
		//  items 是构造期常量（外壳只读）；查询串由控件自己改，外壳只读。
		struct Options {
			std::vector<CommandItem> items;
			Size width = 520.0f;        // R62：面板宽度 = value
			D2D1_SIZE_F viewport{ 960.0f, 680.0f };
		};

		struct Slots {};
		struct Events { ::ui::Signal<const CommandItem&> execute; };

		static constexpr bool kAcceptsChildren = true;

		template <class Context>
		CommandPalette(Options& options, Slots&, Events& events, const Context&)
			: OverlayBase(OverlayStyle{}),
			  storage_(std::in_place),
			  options_(storage_->options),
			  events_(events),
			  items_(options.items),
			  width_(options.width.value > 240.0f ? options.width.value : 520.0f) {
			options_.items = items_;
			options_.width = Size{ width_ };
			options_.viewport = options.viewport;
			onExecute_ = [this](const CommandItem& item) { events_.execute.Emit(item); };
			WireProperties();
			RebuildFilter();
		}

		void InitializeLook(OverlayStyle style) { SetStyle(std::move(style)); }

		// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
		CommandPalette(OverlayStyle style, std::vector<CommandItem> items, float width,
			std::function<void(const CommandItem&)> onExecute)
			: OverlayBase(std::move(style)),
			  storage_(std::in_place),
			  options_(storage_->options),
			  events_(storage_->events),
			  items_(std::move(items)),
			  width_(width > 240.0f ? width : 520.0f),
			  onExecute_(std::move(onExecute)) {
			options_.items = items_;
			options_.width = Size{ width_ };
			RebuildFilter();
		}

		// ---- 只读状态（Property 在 facade 层暴露）----
		[[nodiscard]] const std::wstring& Query() const { return query_; }
		[[nodiscard]] int ModelCount() const { return static_cast<int>(items_.size()); }
		[[nodiscard]] int FilteredCount() const { return static_cast<int>(filtered_.size()); }
		[[nodiscard]] int SelectedIndex() const { return selected_; }
		[[nodiscard]] int VisibleRowCount() const { return visibleRows_; }
		[[nodiscard]] int RowControlCount() const { return static_cast<int>(pool_.size()); }
		[[nodiscard]] int ExecuteCount() const { return executeCount_; }
		[[nodiscard]] float ScrollOffset() const { return scroll_; }

		void SetQuery(std::wstring query) {
			if (query_ == query) {
				return;
			}
			query_ = std::move(query);
			RebuildFilter();
			selected_ = filtered_.empty() ? -1 : 0;
			scroll_ = 0.0f;
			UpdateVisibleRows();
			MarkCacheDirty();
			MarkDirty();
		}

		[[nodiscard]] D2D1_RECT_F SurfaceRect() const override {
			const float viewportWidth = bounds_.right - bounds_.left;
			const float viewportHeight = bounds_.bottom - bounds_.top;
			const float width = (std::min)(width_, (std::max)(240.0f, viewportWidth - 32.0f));
			const float height = (std::min)(380.0f, (std::max)(180.0f, viewportHeight - 64.0f));
			const float left = bounds_.left + (viewportWidth - width) * 0.5f;
			const float top = ClampAxis(bounds_.top + viewportHeight * 0.12f, bounds_.top + 24.0f,
				bounds_.bottom - 24.0f - height);
			return D2D1::RectF(left, top, left + width, top + height);
		}

		[[nodiscard]] D2D1_RECT_F ListRect() const {
			const D2D1_RECT_F surface = SurfaceRect();
			return D2D1::RectF(surface.left + 6.0f, surface.top + kSearchHeight,
				surface.right - 6.0f, surface.bottom - 8.0f);
		}

		[[nodiscard]] D2D1_RECT_F SearchRect() const {
			const D2D1_RECT_F surface = SurfaceRect();
			return D2D1::RectF(surface.left + 16.0f, surface.top, surface.right - 16.0f,
				surface.top + kSearchHeight);
		}

		[[nodiscard]] const CommandItem* SelectedItem() const {
			if (selected_ < 0 || selected_ >= static_cast<int>(filtered_.size())) {
				return nullptr;
			}
			return &items_[static_cast<std::size_t>(filtered_[static_cast<std::size_t>(selected_)])];
		}

		void moveSelection(int delta) {
			if (filtered_.empty()) {
				return;
			}
			const int count = static_cast<int>(filtered_.size());
			selected_ = (std::max)(0, (std::min)(count - 1, selected_ + delta));
			EnsureSelectedVisible();
			UpdateVisibleRows();
			MarkCacheDirty();
			MarkDirty();
		}

		void executeSelected() {
			const CommandItem* item = SelectedItem();
			if (item == nullptr) {
				return;
			}
			++executeCount_;
			if (onExecute_) {
				onExecute_(*item);
			}
			Close();
		}

		[[nodiscard]] std::vector<int> VisibleDisplayRows() const {
			std::vector<int> rows;
			for (const RowView& view : pool_) {
				if (view.displayIndex >= 0) {
					rows.push_back(view.displayIndex);
				}
			}
			return rows;
		}

		[[nodiscard]] int DisplayRowCount() const { return static_cast<int>(display_.size()); }

		[[nodiscard]] D2D1_RECT_F DisplayRowRect(int displayIndex) const {
			const D2D1_RECT_F list = ListRect();
			if (displayIndex < 0 || displayIndex >= static_cast<int>(display_.size())) {
				return D2D1::RectF();
			}
			const DisplayRow& row = display_[static_cast<std::size_t>(displayIndex)];
			return D2D1::RectF(list.left, list.top + row.top - scroll_, list.right,
				list.top + row.top + row.height - scroll_);
		}

	protected:
		int InitialFocusIndex() const override { return 0; }

		void OnOpened() override {
			hoverDisplay_ = -1;
			pressedDisplay_ = -1;
			scroll_ = 0.0f;
			if (selected_ < 0 && !filtered_.empty()) {
				selected_ = 0;
			}
			UpdateVisibleRows();
		}

		void OnOverlayChar(wchar_t character) override {
			if (character >= 32 && character != 127) {
				std::wstring next = query_;
				next.push_back(character);
				SetQuery(std::move(next));
			}
		}

		void OnOverlayKey(WPARAM key, const KeyModifiers&) override {
			switch (key) {
			case VK_DOWN:
				moveSelection(1);
				break;
			case VK_UP:
				moveSelection(-1);
				break;
			case VK_HOME:
				selected_ = filtered_.empty() ? -1 : 0;
				EnsureSelectedVisible();
				UpdateVisibleRows();
				break;
			case VK_END:
				selected_ = filtered_.empty() ? -1 : static_cast<int>(filtered_.size()) - 1;
				EnsureSelectedVisible();
				UpdateVisibleRows();
				break;
			case VK_BACK:
				if (!query_.empty()) {
					std::wstring next = query_;
					next.pop_back();
					SetQuery(std::move(next));
				}
				break;
			case VK_RETURN:
				executeSelected();
				break;
			default:
				break;
			}
			MarkCacheDirty();
			MarkDirty();
		}

		void OnEscape() override { Close(); }

		bool OnMouseWheel(int delta, D2D1_POINT_2F) override {
			const D2D1_RECT_F list = ListRect();
			const float maxScroll = (std::max)(0.0f, ContentHeight() - (list.bottom - list.top));
			scroll_ = (std::clamp)(scroll_ - static_cast<float>(delta) / 120.0f * kItemHeight * 2.0f,
				0.0f, maxScroll);
			UpdateVisibleRows();
			MarkCacheDirty();
			MarkDirty();
			return true;
		}

		void OnSurfaceDown(D2D1_POINT_2F point) override {
			pressedDisplay_ = DisplayAt(point);
		}

		void OnSurfaceUp(D2D1_POINT_2F point) override {
			const int displayIndex = DisplayAt(point);
			const int pressed = pressedDisplay_;
			pressedDisplay_ = -1;
			if (displayIndex < 0 || displayIndex != pressed) {
				return;
			}
			const DisplayRow& row = display_[static_cast<std::size_t>(displayIndex)];
			if (row.header) {
				return;
			}
			selected_ = ItemIndexToFiltered(row.item);
			UpdateVisibleRows();
			executeSelected();
		}

		void OnSurfaceHover(D2D1_POINT_2F point) override {
			const int displayIndex = DisplayAt(point);
			const int item = displayIndex >= 0 ? display_[static_cast<std::size_t>(displayIndex)].item : -1;
			if (displayIndex != hoverDisplay_) {
				hoverDisplay_ = displayIndex;
				hoverItem_ = item;
				RequestHoverState(item >= 0);
			}
		}

		void DrawContent(ID2D1DeviceContext* context, const D2D1_RECT_F& surface, float alpha) override {
			const D2D1_RECT_F search = SearchRect();
			const bool hasQuery = !query_.empty();
			DrawTextLine(context, style_.body.Get(),
				hasQuery ? query_ : std::wstring(L"搜索命令..."),
				D2D1::RectF(search.left + 28.0f, search.top, search.right, search.bottom),
				hasQuery ? style_.tokens.foreground : style_.tokens.mutedForeground, alpha);
			{
				const auto iconBrush = MakeBrush(context, WithAlpha(style_.tokens.mutedForeground, alpha));
				if (iconBrush) {
					context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(search.left + 14.0f, search.top + 24.0f),
						4.5f, 4.5f), iconBrush.Get(), 1.5f);
					context->DrawLine(D2D1::Point2F(search.left + 18.0f, search.top + 28.0f),
						D2D1::Point2F(search.left + 21.0f, search.top + 31.0f), iconBrush.Get(), 1.5f);
				}
			}
			const auto divider = MakeBrush(context, WithAlpha(style_.tokens.border, alpha));
			if (divider) {
				context->DrawLine(D2D1::Point2F(surface.left + 12.0f, search.bottom),
					D2D1::Point2F(surface.right - 12.0f, search.bottom), divider.Get(), 1.0f);
			}

			const D2D1_RECT_F list = ListRect();
			context->PushAxisAlignedClip(list, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
			for (const RowView& view : pool_) {
				if (view.displayIndex >= 0) {
					DrawDisplayRow(context, view.displayIndex, alpha);
				}
			}
			context->PopAxisAlignedClip();
			if (filtered_.empty()) {
				DrawTextLine(context, style_.smallText.Get(), L"没有匹配的结果",
					D2D1::RectF(list.left, list.top + 8.0f, list.right, list.top + 36.0f),
					style_.tokens.mutedForeground, alpha);
			}
		}

	private:
		struct DisplayRow {
			bool header = false;
			std::wstring label;
			int item = -1;
			float top = 0.0f;
			float height = kItemHeight;
		};

		struct RowView {
			int displayIndex = -1;
		};

		void RebuildFilter() {
			filtered_.clear();
			display_.clear();
			const std::wstring needle = Lowercase(query_);
			float top = 0.0f;
			std::wstring lastGroup;
			bool first = true;
			for (int index = 0; index < static_cast<int>(items_.size()); ++index) {
				const CommandItem& item = items_[static_cast<std::size_t>(index)];
				if (!needle.empty() && Lowercase(item.title).find(needle) == std::wstring::npos
					&& Lowercase(item.group).find(needle) == std::wstring::npos) {
					continue;
				}
				if (first || item.group != lastGroup) {
					DisplayRow header;
					header.header = true;
					header.label = item.group;
					header.top = top;
					header.height = kHeaderHeight;
					top += header.height;
					display_.push_back(std::move(header));
					lastGroup = item.group;
					first = false;
				}
				DisplayRow row;
				row.item = index;
				row.top = top;
				row.height = kItemHeight;
				top += row.height;
				display_.push_back(row);
				filtered_.push_back(index);
			}
			contentHeight_ = top;
			selected_ = filtered_.empty() ? -1 : (std::min)(selected_, static_cast<int>(filtered_.size()) - 1);
			if (selected_ < 0 && !filtered_.empty()) {
				selected_ = 0;
			}
			UpdateVisibleRows();
		}

		[[nodiscard]] float ContentHeight() const { return contentHeight_; }

		void UpdateVisibleRows() {
			const D2D1_RECT_F list = ListRect();
			const float listHeight = (std::max)(0.0f, list.bottom - list.top);
			const float maxScroll = (std::max)(0.0f, contentHeight_ - listHeight);
			scroll_ = (std::clamp)(scroll_, 0.0f, maxScroll);
			int first = 0;
			for (int index = 0; index < static_cast<int>(display_.size()); ++index) {
				const DisplayRow& row = display_[static_cast<std::size_t>(index)];
				if (row.top + row.height > scroll_) {
					first = index;
					break;
				}
			}
			int last = first;
			while (last < static_cast<int>(display_.size())
				&& display_[static_cast<std::size_t>(last)].top < scroll_ + listHeight) {
				++last;
			}
			const int count = last - first;
			visibleRows_ = count;
			// 行控件池按可见行复用；容量上限 = 可见 + overscan*2（= 可见 + 8）。
			const int maxControls = (std::max)(1, count) + static_cast<int>(kOverscan) * 2;
			const int desired = (std::min)(count, maxControls);
			while (static_cast<int>(pool_.size()) < desired) {
				pool_.push_back(RowView{});
			}
			for (int index = 0; index < static_cast<int>(pool_.size()); ++index) {
				pool_[static_cast<std::size_t>(index)].displayIndex = index < count ? first + index : -1;
			}
			rowControls_ = static_cast<int>(pool_.size());
		}

		void EnsureSelectedVisible() {
			if (selected_ < 0) {
				return;
			}
			const D2D1_RECT_F list = ListRect();
			const float listHeight = (std::max)(0.0f, list.bottom - list.top);
			for (const DisplayRow& row : display_) {
				if (!row.header && row.item == filtered_[static_cast<std::size_t>(selected_)]) {
					if (row.top < scroll_) {
						scroll_ = row.top;
					}
					else if (row.top + row.height > scroll_ + listHeight) {
						scroll_ = row.top + row.height - listHeight;
					}
					const float maxScroll = (std::max)(0.0f, contentHeight_ - listHeight);
					scroll_ = (std::clamp)(scroll_, 0.0f, maxScroll);
					return;
				}
			}
		}

		[[nodiscard]] int DisplayAt(D2D1_POINT_2F point) const {
			const D2D1_RECT_F list = ListRect();
			if (!PointInRect(list, point)) {
				return -1;
			}
			const float y = point.y - list.top + scroll_;
			for (int index = 0; index < static_cast<int>(display_.size()); ++index) {
				const DisplayRow& row = display_[static_cast<std::size_t>(index)];
				if (y >= row.top && y < row.top + row.height) {
					return index;
				}
			}
			return -1;
		}

		[[nodiscard]] int ItemIndexToFiltered(int itemIndex) const {
			for (int index = 0; index < static_cast<int>(filtered_.size()); ++index) {
				if (filtered_[static_cast<std::size_t>(index)] == itemIndex) {
					return index;
				}
			}
			return -1;
		}

		void DrawDisplayRow(ID2D1DeviceContext* context, int displayIndex, float alpha) {
			const D2D1_RECT_F list = ListRect();
			const DisplayRow& row = display_[static_cast<std::size_t>(displayIndex)];
			const D2D1_RECT_F rect = D2D1::RectF(list.left, list.top + row.top - scroll_,
				list.right, list.top + row.top + row.height - scroll_);
			if (rect.bottom < list.top || rect.top > list.bottom) {
				return;
			}
			if (row.header) {
				DrawTextLine(context, style_.smallText.Get(), row.label,
					D2D1::RectF(rect.left + 10.0f, rect.top, rect.right - 10.0f, rect.bottom),
					style_.tokens.mutedForeground, alpha * 0.85f);
				return;
			}
			const CommandItem& item = items_[static_cast<std::size_t>(row.item)];
			const bool isSelected = selected_ >= 0 && selected_ < static_cast<int>(filtered_.size())
				&& filtered_[static_cast<std::size_t>(selected_)] == row.item;
			const bool isHover = displayIndex == hoverDisplay_;
			if (isSelected || (isHover && HoverAlpha() > 0.001f)) {
				const float fillAlpha = isSelected ? 1.0f : HoverAlpha();
				FillRounded(context, InsetBy(rect, 6.0f, 2.0f), 4.0f,
					WithAlpha(style_.tokens.accent, alpha * fillAlpha));
			}
			DrawTextLine(context, style_.body.Get(), item.title,
				D2D1::RectF(rect.left + 12.0f, rect.top, rect.right - 92.0f, rect.bottom),
				style_.tokens.foreground, alpha);
			if (!item.group.empty()) {
				DrawTextLine(context, style_.smallText.Get(), item.group,
					D2D1::RectF(rect.right - 88.0f, rect.top, rect.right - 12.0f, rect.bottom),
					style_.tokens.mutedForeground, alpha * 0.8f);
			}
		}

		[[nodiscard]] static std::wstring Lowercase(const std::wstring& value) {
			std::wstring result = value;
			for (wchar_t& character : result) {
				character = static_cast<wchar_t>(std::towlower(character));
			}
			return result;
		}

		struct OwnedStorage {
			OwnedStorage() = default;
			Options options;
			Slots slots;
			Events events;
		};
		std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
		Options& options_;
		Events& events_;

		void WireProperties() {}

		std::vector<CommandItem> items_;
		std::vector<int> filtered_;
		std::vector<DisplayRow> display_;
		std::vector<RowView> pool_;
		float width_ = 520.0f;
		float scroll_ = 0.0f;
		float contentHeight_ = 0.0f;
		std::wstring query_;
		int selected_ = -1;
		int hoverDisplay_ = -1;
		int hoverItem_ = -1;
		int pressedDisplay_ = -1;
		int visibleRows_ = 0;
		int rowControls_ = 0;
		int executeCount_ = 0;
		std::function<void(const CommandItem&)> onExecute_;

	public:
		[[nodiscard]] int RowControls() const { return rowControls_; }
	};

} // namespace fusion::ui::detail::overlay

#endif  // FUSION_UI_COMPONENTS_OVERLAYS_COMMAND_HPP
