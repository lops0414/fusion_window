#pragma once

// MenuBar：数据驱动的菜单条 + 下拉（5f-2）。
//
// 分层（R31）：菜单条和下拉都是普通控件，不新造 Layer 类型。下拉画在自身
// bounds 之外（band 之下），宿主通过 HasOpenPopup/PopupHitTest 把它当弹层处理；
// 控件本身放进 ui::Overlay 容器，靠层内 z 序（最高 z）压在内容上。
//
// 数据：MenuEntry{ text / shortcut / enabled / separator / checked /
//                 accelerator / command / children }；子项在下拉里缩进显示。
//
// 交互：点击顶级项打开；已展开时移到别的顶级项直接切换；↑↓ 选项、←→ 切顶级、
// Enter 触发、Esc 关闭，禁用项与分隔线跳过；Alt+字母 加速键。
//
// 线程契约（R27）：items 属性走 Property（任意线程写，下一帧生效）；交互状态
// 只在场景线程读写；回调在触发线程执行，不持任何 GUI 锁。

#include "ui/components/text_layout_cache.hpp"

#include <algorithm>
#include <cwctype>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace fusion::ui {
	namespace detail {

		struct MenuEntry {
			std::wstring text;
			std::wstring shortcut;
			bool enabled = true;
			bool separator = false;
			bool checked = false;
			wchar_t accelerator = 0;
			int command = 0;
			std::vector<MenuEntry> children;
		};

		class MenuBar final : public UIComponent, public MenuBarHost {
		public:
			using Entry = MenuEntry;
			using OpenedCallback = std::function<void(int, std::wstring_view)>;
			using ClosedCallback = std::function<void(int)>;
			using TriggeredCallback = std::function<void(int, std::wstring_view)>;

			MenuBar(std::vector<Entry> items,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> topFormat,
				ComPtr<IDWriteTextFormat> shortcutFormat,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& mutedTextColor,
				OpenedCallback onOpened,
				ClosedCallback onClosed,
				TriggeredCallback onTriggered)
				: items_(std::move(items)),
				  dwriteFactory_(std::move(dwriteFactory)),
				  topFormat_(std::move(topFormat)),
				  shortcutFormat_(std::move(shortcutFormat)),
				  surfaceColor_(surfaceColor),
				  outlineColor_(outlineColor),
				  textColor_(textColor),
				  mutedTextColor_(mutedTextColor),
				  onOpened_(std::move(onOpened)),
				  onClosed_(std::move(onClosed)),
				  onTriggered_(std::move(onTriggered)) {
			}

			bool IsDynamic() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Arrow; }

			void SetItems(std::vector<Entry> items) {
				items_ = std::move(items);
				metricsValid_ = false;
				if (open_ >= static_cast<int>(items_.size())) {
					Close();
				}
				BuildRows();
				MarkContentChanged();
			}

			[[nodiscard]] const std::vector<Entry>& Items() const { return items_; }

			bool HasOpenPopup() const override { return open_ >= 0; }

			// 5f-2b（R35）：菜单默认不画（v1 的 caption 带静止时只显示标题），
			// 悬停/展开时才出现；标题层读这个值淡出标题。
			[[nodiscard]] bool IsActive() const { return active_ || open_ >= 0; }
			bool CapturePointerOutsidePopup() const override { return true; }

			bool PopupHitTest(D2D1_POINT_2F point) const override {
				if (open_ < 0) {
					return false;
				}
				if (TopItemIndexAt(point) >= 0) {
					return true;
				}
				return RowIndexAt(point) >= 0;
			}

			bool HitTest(ID2D1Factory1*, D2D1_POINT_2F point) const override {
				if (!Visible()) {
					return false;
				}
				// 整条菜单带都可命中：静止时标签不可见，但鼠标进入任意位置都激活菜单
				//（v1 的行为）；具体点击仍由 TopItemIndexAt/RowIndexAt 决定。
				return PointInRect(bounds_, point) || RowIndexAt(point) >= 0;
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				const int top = TopItemIndexAt(point);
				if (top >= 0) {
					if (open_ == top) {
						Close();
					}
					else {
						Open(top);
					}
					return;
				}
				if (open_ >= 0) {
					pressedRow_ = RowIndexAt(point);
					if (pressedRow_ < 0) {
						Close();
					}
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				if (open_ >= 0 && pressedRow_ >= 0) {
					const int row = RowIndexAt(point);
					if (row == pressedRow_) {
						ActivateRow(row);
					}
					pressedRow_ = -1;
					return;
				}
				pressedRow_ = -1;
			}

			void OnPointerHover(D2D1_POINT_2F point) override {
				if (!PointInRect(bounds_, point) && RowIndexAt(point) < 0) {
					if (open_ < 0 && active_) {
						active_ = false;
						hoverTop_ = -1;
						MarkDirty();
					}
					return;
				}
				if (open_ < 0 && !active_) {
					active_ = true;
					MarkDirty();
				}
				const int top = TopItemIndexAt(point);
				const int row = RowIndexAt(point);
				bool dirty = false;
				if (top >= 0) {
					if (hoverTop_ != top) {
						hoverTop_ = top;
						dirty = true;
					}
					if (open_ >= 0 && top != open_) {
						Open(top);
						dirty = true;
					}
				}
				else if (open_ < 0 && hoverTop_ != -1) {
					hoverTop_ = -1;
					dirty = true;
				}
				if (row != hoverRow_) {
					hoverRow_ = row;
					if (row >= 0) {
						keyboardRow_ = row;
					}
					dirty = true;
				}
				if (dirty) {
					MarkDirty();
				}
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered && open_ < 0 && (hoverTop_ != -1 || active_)) {
					hoverTop_ = -1;
					active_ = false;
					MarkDirty();
				}
			}

			bool HandleMenuKey(WPARAM key, const KeyModifiers& modifiers) override {
				return HandleKey(key, modifiers);
			}
			bool HandleMenuAccelerator(WPARAM key, const KeyModifiers& modifiers) override {
				return HandleAccelerator(key, modifiers);
			}

			bool HandleKey(WPARAM key, const KeyModifiers&) {
				if (open_ < 0) {
					return false;
				}
				switch (key) {
				case VK_ESCAPE:
					Close();
					return true;
				case VK_LEFT:
					SwitchTop(-1);
					return true;
				case VK_RIGHT:
					SwitchTop(+1);
					return true;
				case VK_UP:
					MoveSelection(-1);
					return true;
				case VK_DOWN:
					MoveSelection(+1);
					return true;
				case VK_HOME:
					SelectFirstRow(1);
					return true;
				case VK_END:
					SelectFirstRow(-1);
					return true;
				case VK_RETURN:
				case VK_SPACE:
					ActivateRow(keyboardRow_ >= 0 ? keyboardRow_ : 0);
					return true;
				default:
					return false;
				}
			}

			bool HandleAccelerator(WPARAM key, const KeyModifiers& modifiers) {
				if (!modifiers.alt || key < L'A' || key > L'Z') {
					return false;
				}
				const wchar_t letter = static_cast<wchar_t>(key);
				for (size_t index = 0; index < items_.size(); ++index) {
					const Entry& item = items_[index];
					const wchar_t accel = item.accelerator != 0 ? static_cast<wchar_t>(towupper(item.accelerator)) : 0;
					if (item.enabled && !item.separator && accel == letter) {
						Open(static_cast<int>(index));
						keyboardRow_ = FirstSelectableRow();
						MarkDirty();
						return true;
					}
				}
				return false;
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!context || !Visible() || items_.empty()) {
					return;
				}
				EnsureMetrics();
				if (!IsActive()) {
					return;  // 静止：只显示标题（v1 的 caption 带），菜单不占像素
				}
				for (size_t index = 0; index < items_.size(); ++index) {
					const float left = bounds_.left + topLefts_[index];
					const float right = left + topWidths_[index];
					const bool active = open_ == static_cast<int>(index) || hoverTop_ == static_cast<int>(index);
					if (active) {
						context->FillRoundedRectangle(
							D2D1::RoundedRect(D2D1::RectF(left, bounds_.top, right, bounds_.bottom), 4.0f, 4.0f),
							PrepareSharedBrush(context, SharedBrushSlot::Primary, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.10f)));
					}
					const auto color = items_[index].enabled ? textColor_ : ApplyBrushOpacity(textColor_, 0.45f);
					DrawText(context, items_[index].text, topFormat_.Get(),
						D2D1::RectF(left + kTopPadding, bounds_.top, right - kTopPadding, bounds_.bottom), color);
				}
				if (open_ >= 0) {
					RenderPopup(context);
				}
			}

		private:
			static constexpr float kTopPadding = 10.0f;
			static constexpr float kPopupPadding = 6.0f;
			static constexpr float kRowHeight = 30.0f;
			static constexpr float kSeparatorHeight = 9.0f;
			static constexpr float kPopupTextLeft = 20.0f;
			static constexpr float kPopupTextRight = 16.0f;

			struct Row {
				std::wstring text;
				std::wstring shortcut;
				bool separator = false;
				bool enabled = true;
				bool checked = false;
				int command = 0;
				bool child = false;
			};

			void EnsureMetrics() const {
				if (metricsValid_) {
					return;
				}
				topLefts_.assign(items_.size(), 0.0f);
				topWidths_.assign(items_.size(), 0.0f);
				float x = 0.0f;
				for (size_t index = 0; index < items_.size(); ++index) {
					const float textWidth = MeasureTextWidth(dwriteFactory_.Get(), topFormat_.Get(), items_[index].text);
					topLefts_[index] = x;
					topWidths_[index] = textWidth + kTopPadding * 2.0f;
					x += topWidths_[index];
				}
				metricsValid_ = true;
			}

			void BuildRows() {
				rows_.clear();
				popupWidth_ = 160.0f;
				if (open_ < 0 || open_ >= static_cast<int>(items_.size())) {
					return;
				}
				float widest = 0.0f;
				for (const Entry& child : items_[static_cast<size_t>(open_)].children) {
					if (child.separator) {
						Row row;
						row.separator = true;
						rows_.push_back(row);
						continue;
					}
					Row row;
					row.text = child.text;
					row.shortcut = child.shortcut;
					row.enabled = child.enabled;
					row.checked = child.checked;
					row.command = child.command;
					widest = (std::max)(widest, RowWidth(row));
					rows_.push_back(row);
					for (const Entry& grandChild : child.children) {
						if (grandChild.separator) {
							Row sep;
							sep.separator = true;
							rows_.push_back(sep);
							continue;
						}
						Row nested;
						nested.text = L"    " + grandChild.text;
						nested.shortcut = grandChild.shortcut;
						nested.enabled = grandChild.enabled;
						nested.checked = grandChild.checked;
						nested.command = grandChild.command;
						nested.child = true;
						widest = (std::max)(widest, RowWidth(nested));
						rows_.push_back(nested);
					}
				}
				popupWidth_ = (std::max)(160.0f, widest + kPopupTextLeft + kPopupTextRight);
			}

			[[nodiscard]] float RowWidth(const Row& row) const {
				if (row.separator) {
					return 0.0f;
				}
				const float textWidth = MeasureTextWidth(dwriteFactory_.Get(), topFormat_.Get(), row.text);
				const float shortcutWidth = row.shortcut.empty() ? 0.0f
					: MeasureTextWidth(dwriteFactory_.Get(), shortcutFormat_.Get(), row.shortcut) + 24.0f;
				return textWidth + shortcutWidth;
			}

			[[nodiscard]] float PopupHeight() const {
				float height = kPopupPadding * 2.0f;
				for (const Row& row : rows_) {
					height += row.separator ? kSeparatorHeight : kRowHeight;
				}
				return height;
			}

			[[nodiscard]] D2D1_RECT_F PopupRect() const {
				if (open_ < 0 || open_ >= static_cast<int>(topLefts_.size())) {
					return D2D1::RectF();
				}
				const float left = bounds_.left + topLefts_[static_cast<size_t>(open_)];
				return D2D1::RectF(left, bounds_.bottom, left + popupWidth_, bounds_.bottom + PopupHeight());
			}

			[[nodiscard]] int TopItemIndexAt(D2D1_POINT_2F point) const {
				EnsureMetrics();
				if (point.y < bounds_.top || point.y > bounds_.bottom) {
					return -1;
				}
				const float x = point.x - bounds_.left;
				for (size_t index = 0; index < topLefts_.size(); ++index) {
					if (x >= topLefts_[index] && x < topLefts_[index] + topWidths_[index]) {
						return static_cast<int>(index);
					}
				}
				return -1;
			}

			[[nodiscard]] int RowIndexAt(D2D1_POINT_2F point) const {
				EnsureMetrics();
				if (open_ < 0) {
					return -1;
				}
				const D2D1_RECT_F popup = PopupRect();
				if (!PointInRect(popup, point)) {
					return -1;
				}
				float y = popup.top + kPopupPadding;
				for (size_t index = 0; index < rows_.size(); ++index) {
					const float height = rows_[index].separator ? kSeparatorHeight : kRowHeight;
					if (point.y >= y && point.y < y + height) {
						return rows_[index].separator ? -1 : static_cast<int>(index);
					}
					y += height;
				}
				return -1;
			}

			void RenderPopup(ID2D1DeviceContext* context) {
				const D2D1_RECT_F popup = PopupRect();
				context->FillRoundedRectangle(D2D1::RoundedRect(popup, 8.0f, 8.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_, 1.0f));
				context->DrawRoundedRectangle(D2D1::RoundedRect(popup, 8.0f, 8.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f), 1.0f);

				float y = popup.top + kPopupPadding;
				for (size_t index = 0; index < rows_.size(); ++index) {
					const Row& row = rows_[index];
					const float height = row.separator ? kSeparatorHeight : kRowHeight;
					if (row.separator) {
						const float lineY = y + height * 0.5f;
						context->DrawLine(D2D1::Point2F(popup.left + 10.0f, lineY),
							D2D1::Point2F(popup.right - 10.0f, lineY),
							PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.7f), 1.0f);
						y += height;
						continue;
					}
					if (static_cast<int>(index) == keyboardRow_ || static_cast<int>(index) == hoverRow_) {
						context->FillRoundedRectangle(
							D2D1::RoundedRect(D2D1::RectF(popup.left + 4.0f, y + 2.0f, popup.right - 4.0f, y + height - 2.0f), 5.0f, 5.0f),
							PrepareSharedBrush(context, SharedBrushSlot::Primary, textColor_, 0.10f));
					}
					if (row.checked) {
						DrawText(context, L"\u2713", topFormat_.Get(),
							D2D1::RectF(popup.left + 6.0f, y, popup.left + kPopupTextLeft, y + height),
							textColor_);
					}
					const D2D1_COLOR_F color = row.enabled ? textColor_ : ApplyBrushOpacity(textColor_, 0.45f);
					DrawText(context, row.text, topFormat_.Get(),
						D2D1::RectF(popup.left + kPopupTextLeft, y, popup.right - kPopupTextRight, y + height), color);
					if (!row.shortcut.empty()) {
						DrawText(context, row.shortcut, shortcutFormat_.Get(),
							D2D1::RectF(popup.left + kPopupTextLeft, y, popup.right - kPopupTextRight, y + height),
							row.enabled ? mutedTextColor_ : ApplyBrushOpacity(mutedTextColor_, 0.45f));
					}
					y += height;
				}
			}

			void DrawText(ID2D1DeviceContext* context, std::wstring_view text, IDWriteTextFormat* format,
				const D2D1_RECT_F& rect, const D2D1_COLOR_F& color) {
				if (!context || !format || text.empty()) {
					return;
				}
				auto* layout = layoutCache_.GetOrCreate(dwriteFactory_.Get(), format, text,
					rect.right - rect.left, rect.bottom - rect.top, nullptr, {}, DWRITE_WORD_WRAPPING_NO_WRAP);
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, color);
				if (layout && brush) {
					context->DrawTextLayout(D2D1::Point2F(rect.left, rect.top), layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
			}

			void Open(int index) {
				if (index < 0 || index >= static_cast<int>(items_.size()) || !items_[static_cast<size_t>(index)].enabled) {
					return;
				}
				const int previous = open_;
				open_ = index;
				active_ = true;
				hoverTop_ = index;
				hoverRow_ = -1;
				keyboardRow_ = -1;
				BuildRows();
				if (previous >= 0 && previous != index && onClosed_) {
					onClosed_(previous);
				}
				if (onOpened_) {
					onOpened_(index, items_[static_cast<size_t>(index)].text);
				}
				MarkContentChanged();
			}

			void Close() {
				if (open_ < 0) {
					return;
				}
				const int previous = open_;
				open_ = -1;
				active_ = false;
				hoverTop_ = -1;
				hoverRow_ = -1;
				keyboardRow_ = -1;
				pressedRow_ = -1;
				rows_.clear();
				if (onClosed_) {
					onClosed_(previous);
				}
				MarkContentChanged();
			}

			void SwitchTop(int direction) {
				if (items_.empty()) {
					return;
				}
				int index = open_;
				for (size_t step = 0; step < items_.size(); ++step) {
					index = (index + direction + static_cast<int>(items_.size())) % static_cast<int>(items_.size());
					if (items_[static_cast<size_t>(index)].enabled) {
						Open(index);
						keyboardRow_ = FirstSelectableRow();
						return;
					}
				}
			}

			[[nodiscard]] int FirstSelectableRow() const {
				for (size_t index = 0; index < rows_.size(); ++index) {
					if (!rows_[index].separator && rows_[index].enabled) {
						return static_cast<int>(index);
					}
				}
				return -1;
			}

			void MoveSelection(int direction) {
				if (rows_.empty()) {
					return;
				}
				int index = keyboardRow_ >= 0 ? keyboardRow_ : FirstSelectableRow();
				for (size_t step = 0; step < rows_.size(); ++step) {
					index += direction;
					if (index < 0) {
						index = static_cast<int>(rows_.size()) - 1;
					}
					else if (index >= static_cast<int>(rows_.size())) {
						index = 0;
					}
					if (!rows_[static_cast<size_t>(index)].separator && rows_[static_cast<size_t>(index)].enabled) {
						keyboardRow_ = index;
						hoverRow_ = index;
						MarkDirty();
						return;
					}
				}
			}

			void SelectFirstRow(int direction) {
				if (rows_.empty()) {
					return;
				}
				int index = direction > 0 ? 0 : static_cast<int>(rows_.size()) - 1;
				for (size_t step = 0; step < rows_.size(); ++step) {
					if (!rows_[static_cast<size_t>(index)].separator && rows_[static_cast<size_t>(index)].enabled) {
						keyboardRow_ = index;
						hoverRow_ = index;
						MarkDirty();
						return;
					}
					index += direction;
					if (index < 0 || index >= static_cast<int>(rows_.size())) {
						return;
					}
				}
			}

			void ActivateRow(int index) {
				if (index < 0 || index >= static_cast<int>(rows_.size())) {
					return;
				}
				const Row& row = rows_[static_cast<size_t>(index)];
				if (row.separator || !row.enabled) {
					return;
				}
				const int command = row.command;
				const std::wstring text = row.text;
				Close();
				if (command != 0 && onTriggered_) {
					onTriggered_(command, text);
				}
			}

			std::vector<Entry> items_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> topFormat_;
			ComPtr<IDWriteTextFormat> shortcutFormat_;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F outlineColor_{};
			D2D1_COLOR_F textColor_{};
			D2D1_COLOR_F mutedTextColor_{};
			OpenedCallback onOpened_;
			ClosedCallback onClosed_;
			TriggeredCallback onTriggered_;

			mutable bool metricsValid_ = false;
			mutable std::vector<float> topLefts_;
			mutable std::vector<float> topWidths_;
			std::vector<Row> rows_;
			float popupWidth_ = 160.0f;

			bool active_ = false;
			int open_ = -1;
			int hoverTop_ = -1;
			int hoverRow_ = -1;
			int keyboardRow_ = -1;
			int pressedRow_ = -1;
			mutable TextLayoutCache layoutCache_;
		};

	}
}
