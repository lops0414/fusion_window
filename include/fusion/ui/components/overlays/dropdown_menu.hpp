#ifndef FUSION_UI_COMPONENTS_OVERLAYS_DROPDOWN_MENU_HPP
#define FUSION_UI_COMPONENTS_OVERLAYS_DROPDOWN_MENU_HPP

// DropdownMenu：h32 条目 / accent hover / 分隔线 / 快捷键右对齐 / 禁用置灰 /
// 子菜单 hover 展开 160ms（R7）。
//
// 菜单本体与 ContextMenu 共用（ContextMenu 只换锚点与边缘翻转）。整个菜单是
// 一个整窗浮层组件：surface 矩形由锚点算，子菜单画在 surface 之外（不裁）。

#include "fusion/ui/components/overlays/popover.hpp"


namespace fusion::ui::detail::overlay {

	struct MenuItem {
		std::wstring text;
		std::wstring shortcut;
		bool disabled = false;
		bool separator = false;
		bool checked = false;
		int command = 0;
		std::vector<MenuItem> children;
	};

	inline float MenuItemsHeight(const std::vector<MenuItem>& items) {
		float height = 0.0f;
		for (const MenuItem& item : items) {
			height += item.separator ? 9.0f : 32.0f;
		}
		return height;
	}

	class MenuOverlay : public OverlayBase {
	public:
		static constexpr float kRowHeight = 32.0f;
		static constexpr float kSeparatorHeight = 9.0f;
		static constexpr float kPadding = 4.0f;

		// 行布局（提前声明：DrawRows 的参数类型要用）。
		struct Row {
			int item = -1;
			bool separator = false;
			float top = 0.0f;
			float height = kRowHeight;
		};

		// ---- 三件套（R62 / 阶段 4）----
		//  菜单 items 是构造期常量（外壳只读），所以 Options 全按值；事件走 Events。
		struct Options {
			std::vector<MenuItem> items;
			Size width = 240.0f;        // R62：面板宽度 = value
			D2D1_RECT_F anchor{};
			D2D1_SIZE_F viewport{ 960.0f, 680.0f };
			bool contextMode = false;   // ContextMenu 用
		};

		struct Slots {};
		struct Events { ::ui::Signal<const MenuItem&> select; };

		static constexpr bool kAcceptsChildren = true;

		template <class Context>
		MenuOverlay(Options& options, Slots&, Events& events, const Context&)
			: OverlayBase(OverlayStyle{}),
			  options_(options),
			  events_(events),
			  items_(options.items),
			  width_(options.width.value > 120.0f ? options.width.value : 240.0f),
			  contextMode_(options.contextMode) {
			onActivate_ = [this](const MenuItem& item) { events_.select.Emit(item); };
			RebuildRows();
			selectedItem_ = FirstEnabledItem();
		}

		// 派生类型（ContextMenuOverlay）把翻译后的 Options 按值交进来。
		template <class Context>
		MenuOverlay(Options&& options, Slots&, Events& events, const Context&)
			: OverlayBase(OverlayStyle{}),
			  storage_(std::in_place),
			  options_(storage_->options),
			  events_(events),
			  items_(options_.items),
			  width_(240.0f),
			  contextMode_(false) {
			options_ = std::move(options);
			items_ = options_.items;
			width_ = options_.width.value > 120.0f ? options_.width.value : 240.0f;
			contextMode_ = options_.contextMode;
			onActivate_ = [this](const MenuItem& item) { events_.select.Emit(item); };
			RebuildRows();
			selectedItem_ = FirstEnabledItem();
		}

		void InitializeLook(OverlayStyle style) { SetStyle(std::move(style)); }

		// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
		MenuOverlay(OverlayStyle style, std::vector<MenuItem> items, float width,
			bool contextMode, std::function<void(const MenuItem&)> onActivate)
			: OverlayBase(std::move(style)),
			  storage_(std::in_place),
			  options_(storage_->options),
			  events_(storage_->events),
			  items_(options_.items),
			  width_(width > 120.0f ? width : 240.0f),
			  contextMode_(contextMode),
			  onActivate_(std::move(onActivate)) {
			options_.items = items_;
			options_.width = Size{ width_ };
			options_.contextMode = contextMode;
			RebuildRows();
			selectedItem_ = FirstEnabledItem();
		}

		[[nodiscard]] bool IsContextMode() const { return contextMode_; }
		[[nodiscard]] const std::vector<MenuItem>& Items() const { return items_; }

		void SetAnchor(const D2D1_RECT_F& anchor) {
			anchor_ = anchor;
			MarkCacheDirty();
			MarkDirty();
			MarkGeometryChanged();
		}

		// 右键弹出点（客户区 DIP）。
		void SetAnchorPoint(D2D1_POINT_2F point) {
			anchorPoint_ = point;
			MarkCacheDirty();
			MarkDirty();
			MarkGeometryChanged();
		}

		[[nodiscard]] D2D1_RECT_F SurfaceRect() const override {
			const D2D1_RECT_F viewport = bounds_;
			const float height = MainHeight();
			const float margin = 8.0f;
			if (contextMode_) {
				float left = anchorPoint_.x;
				float top = anchorPoint_.y;
				if (left + width_ > viewport.right - margin) {
					left = anchorPoint_.x - width_;
				}
				if (top + height > viewport.bottom - margin) {
					top = anchorPoint_.y - height;
				}
				left = ClampAxis(left, viewport.left + margin, viewport.right - margin - width_);
				top = ClampAxis(top, viewport.top + margin, viewport.bottom - margin - height);
				return D2D1::RectF(left, top, left + width_, top + height);
			}
			const D2D1_RECT_F anchor = anchor_;
			const float gap = 4.0f;
			float left = anchor.left;
			float top = anchor.bottom + gap;
			if (top + height > viewport.bottom - margin) {
				top = anchor.top - gap - height;
			}
			if (left + width_ > viewport.right - margin) {
				left = anchor.right - width_;
			}
			left = ClampAxis(left, viewport.left + margin, viewport.right - margin - width_);
			top = ClampAxis(top, viewport.top + margin, viewport.bottom - margin - height);
			return D2D1::RectF(left, top, left + width_, top + height);
		}

		[[nodiscard]] bool FlippedHorizontally() const {
			return contextMode_ && anchorPoint_.x + width_ > bounds_.right - 8.0f;
		}

		[[nodiscard]] bool FlippedVertically() const {
			return contextMode_ && anchorPoint_.y + MainHeight() > bounds_.bottom - 8.0f;
		}

		[[nodiscard]] float MainHeight() const {
			return kPadding * 2.0f + MenuItemsHeight(items_);
		}

		[[nodiscard]] D2D1_RECT_F ItemRect(int itemIndex) const {
			for (const Row& row : rows_) {
				if (row.item == itemIndex) {
					const D2D1_RECT_F surface = SurfaceRect();
					return D2D1::RectF(surface.left + kPadding + 4.0f,
						surface.top + kPadding + row.top,
						surface.right - kPadding - 4.0f,
						surface.top + kPadding + row.top + row.height);
				}
			}
			return D2D1::RectF();
		}

		// 快捷键槽位（右对齐，右边界 = 条目右 - 8，宽 56）。
		[[nodiscard]] D2D1_RECT_F ShortcutRect(int itemIndex) const {
			const D2D1_RECT_F row = ItemRect(itemIndex);
			if (row.right <= row.left) {
				return D2D1::RectF();
			}
			return D2D1::RectF(row.right - 64.0f, row.top, row.right - 8.0f, row.bottom);
		}

		[[nodiscard]] int HoveredItem() const { return hoverItem_; }
		[[nodiscard]] int SelectedItem() const { return selectedItem_; }
		[[nodiscard]] bool SubmenuOpen() const { return submenuOpen_; }
		[[nodiscard]] int SubmenuItem() const { return submenuItem_; }
		[[nodiscard]] int SubmenuHoveredChild() const { return submenuHoveredChild_; }

		[[nodiscard]] D2D1_RECT_F SubmenuRect() const {
			if (submenuItem_ < 0 || submenuItem_ >= static_cast<int>(items_.size())) {
				return D2D1::RectF();
			}
			const auto& children = items_[static_cast<std::size_t>(submenuItem_)].children;
			if (children.empty()) {
				return D2D1::RectF();
			}
			const D2D1_RECT_F surface = SurfaceRect();
			const float submenuWidth = 200.0f;
			const float submenuHeight = kPadding * 2.0f + MenuItemsHeight(children);
			const D2D1_RECT_F row = ItemRect(submenuItem_);
			float left = surface.right - 2.0f;
			if (left + submenuWidth > bounds_.right - 8.0f) {
				left = surface.left - submenuWidth + 2.0f;
			}
			float top = row.top - kPadding;
			top = ClampAxis(top, bounds_.top + 8.0f, bounds_.bottom - 8.0f - submenuHeight);
			return D2D1::RectF(left, top, left + submenuWidth, top + submenuHeight);
		}

		[[nodiscard]] D2D1_RECT_F SubmenuChildRect(int childIndex) const {
			const auto& children = SubmenuItems();
			const D2D1_RECT_F submenu = SubmenuRect();
			if (childIndex < 0 || childIndex >= static_cast<int>(children.size())
				|| submenu.right <= submenu.left) {
				return D2D1::RectF();
			}
			float top = kPadding;
			for (int index = 0; index < static_cast<int>(children.size()); ++index) {
				const float height = children[static_cast<std::size_t>(index)].separator
					? kSeparatorHeight : kRowHeight;
				if (index == childIndex) {
					return D2D1::RectF(submenu.left + kPadding + 4.0f, submenu.top + top,
						submenu.right - kPadding - 4.0f, submenu.top + top + height);
				}
				top += height;
			}
			return D2D1::RectF();
		}

		void HoverItem(int itemIndex) {
			if (itemIndex == hoverItem_) {
				return;
			}
			hoverItem_ = itemIndex;
			RequestHoverState(hoverItem_ >= 0);
			if (itemIndex >= 0 && itemIndex < static_cast<int>(items_.size())
				&& !items_[static_cast<std::size_t>(itemIndex)].children.empty()) {
				OpenSubmenu(itemIndex);
			}
			else if (submenuOpen_) {
				CloseSubmenu();
			}
		}

		void OpenSubmenu(int itemIndex) {
			if (itemIndex < 0 || itemIndex >= static_cast<int>(items_.size())
				|| items_[static_cast<std::size_t>(itemIndex)].children.empty()) {
				return;
			}
			const bool wasOpen = submenuOpen_ && submenuItem_ == itemIndex;
			submenuItem_ = itemIndex;
			submenuHoveredChild_ = -1;
			submenuOpen_ = true;
			if (!wasOpen) {
				AnimateSlot(L"submenu", 1.0f, 0.16);
			}
			MarkCacheDirty();
			MarkDirty();
		}

		void CloseSubmenu() {
			if (!submenuOpen_ && SubmenuAlpha() <= 0.01f) {
				return;
			}
			submenuOpen_ = false;
			submenuHoveredChild_ = -1;
			AnimateSlot(L"submenu", 0.0f, 0.16);
			MarkCacheDirty();
			MarkDirty();
		}

		// 测试/自动化：直接触发某个条目（等价点击）。
		bool ActivateItem(int itemIndex) {
			if (itemIndex < 0 || itemIndex >= static_cast<int>(items_.size())) {
				return false;
			}
			const MenuItem& item = items_[static_cast<std::size_t>(itemIndex)];
			if (item.disabled || item.separator) {
				return false;
			}
			if (onActivate_) {
				onActivate_(item);
			}
			Close();
			return true;
		}

		bool ActivateChild(int childIndex) {
			const auto& children = SubmenuItems();
			if (childIndex < 0 || childIndex >= static_cast<int>(children.size())) {
				return false;
			}
			const MenuItem& item = children[static_cast<std::size_t>(childIndex)];
			if (item.disabled || item.separator) {
				return false;
			}
			if (onActivate_) {
				onActivate_(item);
			}
			Close();
			return true;
		}

	protected:
		int FocusItemCount() const override {
			return static_cast<int>(items_.size());
		}

		void OnOpened() override {
			hoverItem_ = -1;
			pressedItem_ = -1;
			pressedChild_ = -1;
			submenuOpen_ = false;
			submenuItem_ = -1;
			submenuHoveredChild_ = -1;
			selectedItem_ = FirstEnabledItem();
		}

		void OnEscape() override {
			if (submenuOpen_ || SubmenuAlpha() > 0.1f) {
				CloseSubmenu();
				return;
			}
			Close();
		}

		void OnSurfaceDown(D2D1_POINT_2F point) override {
			pressedChild_ = -1;
			pressedItem_ = ItemAt(point);
		}

		bool OnOutsidePointerDown(D2D1_POINT_2F point) override {
			// 子菜单在主 surface 之外：命中它不能触发"点外关"。
			if (submenuOpen_ && PointInRect(SubmenuRect(), point)) {
				pressedChild_ = SubmenuChildAt(point);
				pressedItem_ = -1;
				return true;
			}
			return false;
		}

		void OnOutsidePointerUp(D2D1_POINT_2F point) override {
			if (!submenuOpen_ || !PointInRect(SubmenuRect(), point)) {
				pressedChild_ = -1;
				return;
			}
			const int child = SubmenuChildAt(point);
			const int pressedChild = pressedChild_;
			pressedChild_ = -1;
			if (child >= 0 && child == pressedChild) {
				ActivateChild(child);
			}
		}

		void OnSurfaceUp(D2D1_POINT_2F point) override {
			const int item = ItemAt(point);
			const int pressedItem = pressedItem_;
			pressedItem_ = -1;
			pressedChild_ = -1;
			if (item >= 0 && item == pressedItem) {
				const MenuItem& candidate = items_[static_cast<std::size_t>(item)];
				// R7：点击父行无效，只有 hover 展开 flyout。
				if (!candidate.children.empty()) {
					OpenSubmenu(item);
					return;
				}
				ActivateItem(item);
			}
		}

		void OnSurfaceHover(D2D1_POINT_2F point) override {
			const D2D1_RECT_F submenu = SubmenuRect();
			if (submenuOpen_ && PointInRect(submenu, point)) {
				submenuHoveredChild_ = SubmenuChildAt(point);
				if (submenuHoveredChild_ >= 0) {
					const MenuItem& child = SubmenuItems()[static_cast<std::size_t>(submenuHoveredChild_)];
					if (child.disabled || child.separator) {
						submenuHoveredChild_ = -1;
					}
				}
				RequestHoverState(submenuHoveredChild_ >= 0);
				return;
			}
			if (!PointInRect(SurfaceRect(), point)) {
				HoverItem(-1);
				return;
			}
			const int item = ItemAt(point);
			if (item >= 0) {
				const MenuItem& candidate = items_[static_cast<std::size_t>(item)];
				if (candidate.disabled || candidate.separator) {
					HoverItem(-1);
					return;
				}
			}
			HoverItem(item);
		}

		void OnOverlayKey(WPARAM key, const KeyModifiers&) override {
			if (key == VK_DOWN) {
				MoveSelection(1);
			}
			else if (key == VK_UP) {
				MoveSelection(-1);
			}
			else if (key == VK_RIGHT) {
				if (selectedItem_ >= 0 && !items_[static_cast<std::size_t>(selectedItem_)].children.empty()) {
					OpenSubmenu(selectedItem_);
				}
			}
			else if (key == VK_LEFT) {
				CloseSubmenu();
			}
			else if (key == VK_RETURN) {
				if (submenuOpen_ && submenuHoveredChild_ >= 0) {
					ActivateChild(submenuHoveredChild_);
				}
				else if (selectedItem_ >= 0) {
					const MenuItem& item = items_[static_cast<std::size_t>(selectedItem_)];
					if (!item.children.empty()) {
						OpenSubmenu(selectedItem_);
					}
					else {
						ActivateItem(selectedItem_);
					}
				}
			}
		}

		void DrawContent(ID2D1DeviceContext* context, const D2D1_RECT_F& surface, float alpha) override {
			DrawRows(context, surface, alpha, rows_, hoverItem_, -1, false);
		}

		void DrawSurfaceOverlay(ID2D1DeviceContext* context, const D2D1_RECT_F&, float alpha) override {
			DrawSubmenu(context, alpha);
		}

		void DrawRows(ID2D1DeviceContext* context, const D2D1_RECT_F& surface, float alpha,
			const std::vector<Row>& rows, int hoverIndex, int hoverChild, bool submenuRows) {
			const float hover = HoverAlpha();
			for (const Row& row : rows) {
				const D2D1_RECT_F rowRect = D2D1::RectF(surface.left + kPadding, surface.top + kPadding + row.top,
					surface.right - kPadding, surface.top + kPadding + row.top + row.height);
				const MenuItem& item = submenuRows ? SubmenuItems()[static_cast<std::size_t>(row.item)]
					: items_[static_cast<std::size_t>(row.item)];
				if (row.separator) {
					const auto brush = MakeBrush(context, WithAlpha(style_.tokens.border, alpha));
					if (brush) {
						const float lineY = rowRect.top + row.height * 0.5f;
						context->DrawLine(D2D1::Point2F(rowRect.left + 10.0f, lineY),
							D2D1::Point2F(rowRect.right - 10.0f, lineY), brush.Get(), 1.0f);
					}
					continue;
				}
				const bool isHover = submenuRows ? (row.item == hoverChild) : (row.item == hoverIndex);
				const bool isSelected = !submenuRows && row.item == selectedItem_ && Focused();
				if ((isHover && hover > 0.001f) || isSelected) {
					const float accentAlpha = isHover ? hover : 1.0f;
					FillRounded(context, InsetBy(rowRect, 2.0f, 1.0f), 4.0f,
						WithAlpha(style_.tokens.accent, alpha * accentAlpha));
				}
				const float textAlpha = item.disabled ? 0.45f : 1.0f;
				const D2D1_COLOR_F textColor = item.disabled
					? style_.tokens.mutedForeground : style_.tokens.foreground;
				float left = rowRect.left + 8.0f;
				if (item.checked) {
					DrawTextLine(context, style_.smallText.Get(), L"\u2713",
						D2D1::RectF(rowRect.left + 6.0f, rowRect.top, rowRect.left + 20.0f, rowRect.bottom),
						textColor, alpha * textAlpha);
					left += 18.0f;
				}
				const float shortcutWidth = item.shortcut.empty() ? 0.0f : 64.0f;
				DrawTextLine(context, style_.body.Get(), item.text,
					D2D1::RectF(left, rowRect.top, rowRect.right - 8.0f - shortcutWidth, rowRect.bottom),
					textColor, alpha * textAlpha);
				if (!item.shortcut.empty()) {
					DrawTextLine(context, style_.smallRight.Get(), item.shortcut,
						D2D1::RectF(rowRect.right - 64.0f, rowRect.top, rowRect.right - 8.0f, rowRect.bottom),
						style_.tokens.mutedForeground, alpha * textAlpha);
				}
			}
		}

		void DrawSubmenu(ID2D1DeviceContext* context, float alpha) {
			const D2D1_RECT_F submenu = SubmenuRect();
			if (!submenuOpen_ || submenu.right <= submenu.left || SubmenuAlpha() <= 0.01f) {
				return;
			}
			const float submenuAlpha = alpha * SubmenuAlpha();
			// R55：子菜单与主面板走同一个表面入口（阴影/底色/1px border/圆角 8）。
			::fusion::ui::detail::DrawPopupSurface(context, submenu,
				::fusion::ui::detail::kPopupSurfaceRadius, style_.tokens, submenuAlpha);
			context->PushAxisAlignedClip(submenu, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
			DrawRows(context, submenu, submenuAlpha, SubmenuRows(), -1, submenuHoveredChild_, true);
			context->PopAxisAlignedClip();
		}

	private:
		void RebuildRows() {
			rows_.clear();
			float top = 0.0f;
			for (int index = 0; index < static_cast<int>(items_.size()); ++index) {
				Row row;
				row.item = index;
				row.separator = items_[static_cast<std::size_t>(index)].separator;
				row.height = row.separator ? kSeparatorHeight : kRowHeight;
				row.top = top;
				top += row.height;
				rows_.push_back(row);
			}
		}

		[[nodiscard]] std::vector<Row> SubmenuRows() const {
			std::vector<Row> rows;
			const auto& children = SubmenuItems();
			float top = 0.0f;
			for (int index = 0; index < static_cast<int>(children.size()); ++index) {
				Row row;
				row.item = index;
				row.separator = children[static_cast<std::size_t>(index)].separator;
				row.height = row.separator ? kSeparatorHeight : kRowHeight;
				row.top = top;
				top += row.height;
				rows.push_back(row);
			}
			return rows;
		}

		[[nodiscard]] const std::vector<MenuItem>& SubmenuItems() const {
			static const std::vector<MenuItem> empty;
			if (submenuItem_ < 0 || submenuItem_ >= static_cast<int>(items_.size())) {
				return empty;
			}
			return items_[static_cast<std::size_t>(submenuItem_)].children;
		}

		[[nodiscard]] int ItemAt(D2D1_POINT_2F point) const {
			if (!PointInRect(SurfaceRect(), point)) {
				return -1;
			}
			for (const Row& row : rows_) {
				if (row.separator) {
					continue;
				}
				if (PointInRect(ItemRect(row.item), point)) {
					return row.item;
				}
			}
			return -1;
		}

		[[nodiscard]] int SubmenuChildAt(D2D1_POINT_2F point) const {
			const auto& children = SubmenuItems();
			for (int index = 0; index < static_cast<int>(children.size()); ++index) {
				if (children[static_cast<std::size_t>(index)].separator) {
					continue;
				}
				if (PointInRect(SubmenuChildRect(index), point)) {
					return index;
				}
			}
			return -1;
		}

		[[nodiscard]] int FirstEnabledItem() const {
			for (int index = 0; index < static_cast<int>(items_.size()); ++index) {
				const MenuItem& item = items_[static_cast<std::size_t>(index)];
				if (!item.separator && !item.disabled) {
					return index;
				}
			}
			return -1;
		}

		void MoveSelection(int delta) {
			if (items_.empty()) {
				return;
			}
			int index = selectedItem_;
			for (int step = 0; step < static_cast<int>(items_.size()); ++step) {
				index = (index + delta + static_cast<int>(items_.size())) % static_cast<int>(items_.size());
				const MenuItem& item = items_[static_cast<std::size_t>(index)];
				if (!item.separator && !item.disabled) {
					selectedItem_ = index;
					hoverItem_ = index;
					RequestHoverState(true);
					MarkCacheDirty();
					MarkDirty();
					return;
				}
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
		std::vector<MenuItem> items_;          // = options_.items 的副本（布局用）
		std::vector<Row> rows_;
		float width_ = 240.0f;
		bool contextMode_ = false;
		std::function<void(const MenuItem&)> onActivate_;
		D2D1_RECT_F anchor_{};
		D2D1_POINT_2F anchorPoint_{ 120.0f, 120.0f };
		int hoverItem_ = -1;
		int selectedItem_ = -1;
		int pressedItem_ = -1;
		int pressedChild_ = -1;
		int submenuItem_ = -1;
		int submenuHoveredChild_ = -1;
		bool submenuOpen_ = false;
	};

} // namespace fusion::ui::detail::overlay

#endif  // FUSION_UI_COMPONENTS_OVERLAYS_DROPDOWN_MENU_HPP
