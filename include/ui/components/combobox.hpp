#pragma once

// Combobox = Select（弹层列表/键盘/虚拟化/统一 ScrollBar）+ Input（可输入过滤）。
//
// 复用关系：
//   · 输入引擎：`detail::TextInput`（经 TextInputSurface 外壳，R5 唯一副本）；
//   · 弹层列表/虚拟化/滚动条/行命中：`detail::SelectList`（与 Select 同一份实现）；
//   · 本文件只加：可输入过滤、Empty 态、allowCustom、Enter 选第一项/提交自定义值。
//
// 交互（shadcn combobox 对齐）：
//   · 点触发器/↓/Enter/Space 打开；打开时清空查询、列出全部；
//   · 键入即过滤（大小写不敏感 includes），无匹配显示 `No results.` Empty 态；
//   · ↑↓/Home/End/PageUp/Down 移动，Enter 选当前高亮（或第一项），Esc 关闭并回退文本；
//   · allowCustom=true 时「无匹配 + Enter」保留输入并提交 selectedIndex=-1；
//   · 点外部关闭（CapturePointerOutsidePopup）。

#include "ui/components/input_field.hpp"
#include "ui/components/select.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fusion::ui::detail {

	struct ComboboxOptions {
		std::vector<std::wstring> items;
		int selectedIndex = -1;
		std::wstring placeholder = L"Search...";
		int maxVisibleRows = 8;
		bool allowCustom = false;
		bool enabled = true;
	};

	class Combobox final : public TextInputSurface {
	public:
		Combobox(ComboboxOptions options, Microsoft::WRL::ComPtr<IDWriteFactory> factory,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> bodyFormat,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat,
			std::function<void(int)> onChanged)
			: TextInputSurface(MakeBaseOptions(options), factory, bodyFormat, iconFormat, {}),
			  comboOptions_(std::move(options)),
			  factory_(std::move(factory)),
			  iconFormat_(std::move(iconFormat)),
			  onChanged_(std::move(onChanged)),
			  list_(factory_, bodyFormat_, iconFormat_, comboOptions_.maxVisibleRows, 32.0f) {
			RegisterAnimationSlot(L"comboOpen", 0.0f);
			list_.SetItems(comboOptions_.items);
			selected_ = ClampIndex(comboOptions_.selectedIndex);
			list_.SetSelected(selected_);
			enabled = comboOptions_.enabled;
			suppress_ = true;
			if (selected_ >= 0) {
				TextInputSurface::SetText(list_.ItemAt(static_cast<size_t>(selected_)));
			}
			suppress_ = false;
			empty_ = false;
		}

		~Combobox() override = default;

		Combobox(const Combobox&) = delete;
		Combobox& operator=(const Combobox&) = delete;

		// ---- 状态 ----
		[[nodiscard]] int SelectedIndex() const { return selected_; }
		void SetSelectedIndex(int index) {
			selected_ = ClampIndex(index);
			list_.SetSelected(selected_);
			suppress_ = true;
			TextInputSurface::SetText(selected_ >= 0 ? list_.ItemAt(static_cast<size_t>(selected_)) : std::wstring{});
			suppress_ = false;
			if (open_) {
				list_.ApplyFilter(L"");
				list_.HoverSelectedOrFirst();
			}
			MarkContentChanged();
		}
		[[nodiscard]] const std::vector<std::wstring>& ItemsRef() const { return list_.Items(); }
		void SetItems(std::vector<std::wstring> items) {
			list_.SetItems(std::move(items));
			selected_ = ClampIndex(selected_);
			list_.SetSelected(selected_);
			MarkContentChanged();
		}
		[[nodiscard]] bool AllowCustom() const { return comboOptions_.allowCustom; }
		void SetAllowCustom(bool allow) { comboOptions_.allowCustom = allow; }
		[[nodiscard]] bool IsOpen() const { return open_; }
		[[nodiscard]] size_t FilteredCount() const { return list_.Count(); }
		[[nodiscard]] bool EmptyState() const { return open_ && list_.Empty(); }
		[[nodiscard]] std::wstring Query() const { return Text(); }
		[[nodiscard]] std::wstring CustomValue() const { return customValue_; }

		void Open() {
			if (open_ || !Enabled()) {
				return;
			}
			prevSelected_ = selected_;
			open_ = true;
			suppress_ = true;
			TextInputSurface::SetText(L"");
			suppress_ = false;
			list_.SetOpen(true);
			list_.ApplyFilter(L"");
			list_.SetSelected(selected_);
			SyncListGeometry();
			// 每次打开从顶部开始，再保证选中项可见（翻上时首项贴 anchor）。
			list_.SetScrollY(0.0f);
			list_.HoverSelectedOrFirst();
			empty_ = list_.Empty();
			AnimateSlot(L"comboOpen", 1.0f, 0.16);
			list_.TouchReveal();
			MarkContentChanged();
		}
		void Close(bool restoreText) {
			if (!open_ && AnimationSlotValue(L"comboOpen", 0.0f) <= 0.01f) {
				return;
			}
			open_ = false;
			list_.SetOpen(false);
			AnimateSlot(L"comboOpen", 0.0f, 0.12);
			if (restoreText) {
				suppress_ = true;
				if (selected_ >= 0) {
					TextInputSurface::SetText(list_.ItemAt(static_cast<size_t>(selected_)));
				}
				else if (comboOptions_.allowCustom && !customValue_.empty()) {
					TextInputSurface::SetText(customValue_);
				}
				else if (prevSelected_ >= 0) {
					TextInputSurface::SetText(list_.ItemAt(static_cast<size_t>(prevSelected_)));
				}
				else {
					TextInputSurface::SetText(L"");
				}
				suppress_ = false;
			}
			MarkContentChanged();
		}

		// ---- 观测 ----
		[[nodiscard]] int LastDrawnRowsForTest() const { return list_.LastDrawnRows(); }
		[[nodiscard]] size_t VisibleRowsForTest() const {
			const float height = list_.FullHeight() - 8.0f;
			return static_cast<size_t>((std::max)(1.0f, height / list_.RowHeight()));
		}
		[[nodiscard]] int HoveredItemForTest() const { return list_.HoveredItem(); }
		[[nodiscard]] D2D1_RECT_F PopupRectForTest() const { return list_.PopupRect(); }
		[[nodiscard]] float OpenProgressForTest() const { return AnimationSlotValue(L"comboOpen", 0.0f); }
		[[nodiscard]] D2D1_RECT_F ContentRectForTest() const { return list_.ContentRect(); }
		[[nodiscard]] ScrollBar& BarForTest() { return list_.Bar(); }
		// ---- R46 几何观测 ----
		[[nodiscard]] bool PopupFlippedYForTest() const { return list_.FlippedY(); }
		[[nodiscard]] bool PopupFlippedXForTest() const { return list_.FlippedX(); }
		[[nodiscard]] float PopupMaxHeightForTest() const { return list_.MaxPopupHeight(); }
		void SetPopupWorkArea(std::optional<D2D1_RECT_F> area) {
			popupWorkArea_ = area;
			SyncListGeometry();
			MarkContentChanged();
		}
		[[nodiscard]] float ReserveForTest() const { return list_.Bar().ReserveExtent(); }
		[[nodiscard]] bool PopupEmptyTextVisibleForTest() const { return open_ && list_.Empty(); }

		// ---- UIComponent ----
		bool IsFocusable() const override { return true; }
		bool SupportsCachedRendering() const override { return false; }
		bool IsDynamic() const override {
			return IsAnimating() || open_ || list_.Bar().WantsFrameTick();
		}
		bool IsAnimating() const override { return UIComponent::IsAnimating() || TextInputSurface::IsAnimating(); }
		bool WantsFrameTick() const override {
			return TextInputSurface::WantsFrameTick() || open_
				|| AnimationSlotValue(L"comboOpen", 0.0f) > 0.01f || list_.Bar().WantsFrameTick();
		}
		CursorKind Cursor() const override { return Enabled() ? CursorKind::IBeam : CursorKind::Arrow; }
		CursorKind CursorAt(D2D1_POINT_2F point) const override {
			if (Enabled() && HasOpenPopup() && PointInRect(list_.PopupRect(), point)) {
				return CursorKind::Hand;
			}
			return TextInputSurface::CursorAt(point);
		}
		bool HasOpenPopup() const override {
			return open_ || AnimationSlotValue(L"comboOpen", 0.0f) > 0.01f;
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
			TextInputSurface::Render(context);
			const float progress = AnimationSlotValue(L"comboOpen", 0.0f);
			if (progress > 0.01f) {
				list_.Render(context, progress, true);
			}
		}

		void OnAttachAnimations() override {
			TextInputSurface::OnAttachAnimations();
			list_.AttachAnimations(animator_);
		}

		void OnHover(bool hovered) override {
			TextInputSurface::OnHover(hovered);
			list_.SetHostHovered(hovered && open_);
		}

		void OnFocus(bool focused) override {
			TextInputSurface::OnFocus(focused);
			list_.SetFocused(focused);
			if (!focused) {
				Close(true);
			}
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
			if (open_ && !ContainsPoint(point)) {
				Close(true);
				return;
			}
			TextInputSurface::OnPointerDown(point);
			if (ContainsPoint(point)) {
				triggerPressed_ = true;
			}
		}

		void OnPointerMove(D2D1_POINT_2F point) override {
			SyncListGeometry();
			if (barPressed_) {
				list_.Bar().OnPointerMove(point);
				MarkContentChanged();
				return;
			}
			if (open_) {
				list_.SetHostHovered(PointInRect(list_.PopupRect(), point));
				if (PointInRect(list_.PopupRect(), point)) {
					const int pos = list_.RowAt(point);
					if (pos >= 0 && pos != list_.HoverPos()) {
						list_.SetHoverPos(pos);
						MarkContentChanged();
					}
					return;
				}
			}
			TextInputSurface::OnPointerMove(point);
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
			TextInputSurface::OnPointerUp(point);
			if (triggerPressed_) {
				triggerPressed_ = false;
				if (ContainsPoint(point)) {
					if (open_) {
						Close(true);
					}
					else {
						Open();
					}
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

		void OnChar(wchar_t ch) override {
			if (!Enabled()) {
				return;
			}
			if (!open_ && ch >= 32 && ch != 127) {
				Open();
			}
			TextInputSurface::OnChar(ch);
		}

	protected:
		bool OnSurfaceKeyDown(WPARAM key, const KeyModifiers&) override {
			if (!Enabled()) {
				return true;
			}
			if (!open_) {
				if (key == VK_DOWN || key == VK_RETURN || key == VK_SPACE) {
					Open();
					return true;
				}
				if (key == VK_BACK) {
					Open();
					return false;
				}
				return false;
			}
			switch (key) {
			case VK_UP:
				list_.MoveHover(-1);
				MarkContentChanged();
				return true;
			case VK_DOWN:
				list_.MoveHover(1);
				MarkContentChanged();
				return true;
			case VK_HOME:
				list_.HoverFirst();
				MarkContentChanged();
				return true;
			case VK_END:
				list_.HoverLast();
				MarkContentChanged();
				return true;
			case VK_PRIOR:
				list_.MoveHover(-static_cast<int>(VisibleRowsForTest()));
				MarkContentChanged();
				return true;
			case VK_NEXT:
				list_.MoveHover(static_cast<int>(VisibleRowsForTest()));
				MarkContentChanged();
				return true;
			case VK_RETURN: {
				if (list_.Count() > 0) {
					int item = list_.HoveredItem();
					if (item < 0) {
						item = list_.ItemForOrderPos(0);
					}
					if (item >= 0) {
						CommitItem(item);
					}
				}
				else if (comboOptions_.allowCustom) {
					CommitCustom();
				}
				return true;
			}
			case VK_ESCAPE:
				Close(true);
				return true;
			default:
				return false;
			}
		}
		void OnInnerTextChanged() override {
			if (suppress_) {
				return;
			}
			if (open_) {
				list_.ApplyFilter(Text());
				empty_ = list_.Empty();
			}
			MarkContentChanged();
		}
		void DrawDecorations(ID2D1DeviceContext* context) override {
			const auto& tokens = ::ui::detail::ActiveThemeTokens();
			const float cy = (bounds_.top + bounds_.bottom) * 0.5f;
			const std::wstring glyph = open_ ? L"\uE70E" : L"\uE70D";
			if (!chevronLayout_ || cachedChevron_ != glyph) {
				chevronLayout_.Reset();
				if (factory_ != nullptr && iconFormat_ != nullptr) {
					Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
					if (SUCCEEDED(factory_->CreateTextLayout(glyph.data(), static_cast<UINT32>(glyph.size()),
							iconFormat_.Get(), 20.0f, 20.0f, &layout)) && layout) {
						layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
						layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
						layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
						chevronLayout_ = std::move(layout);
						cachedChevron_ = glyph;
					}
				}
			}
			if (chevronLayout_) {
				context->DrawTextLayout(D2D1::Point2F(bounds_.right - 28.0f, cy - 10.0f), chevronLayout_.Get(),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary,
						InputWithAlpha(tokens.mutedForeground, Enabled() ? 1.0f : 0.5f)),
					D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}
		}

	private:
		void SyncListGeometry() {
			const D2D1_RECT_F work = popupWorkArea_.has_value() ? *popupWorkArea_ : PopupWorkArea(this);
			list_.SyncGeometry(bounds_, work);
		}
		static InputOptions MakeBaseOptions(const ComboboxOptions& options) {
			InputOptions input;
			input.placeholder = options.placeholder;
			input.multiline = false;
			input.editable = true;
			input.clearable = false;
			input.suffixIcon = L"\uE70D";   // 只为 InnerPadRight 预留；实际绘制在 DrawDecorations
			return input;
		}
		[[nodiscard]] int ClampIndex(int index) const {
			const auto& items = list_.Items();
			return index >= 0 && static_cast<size_t>(index) < items.size() ? index : -1;
		}
		void CommitItem(int itemIndex) {
			const bool changed = itemIndex != selected_;
			selected_ = itemIndex;
			customValue_.clear();
			list_.SetSelected(selected_);
			suppress_ = true;
			TextInputSurface::SetText(list_.ItemAt(static_cast<size_t>(itemIndex)));
			suppress_ = false;
			open_ = false;
			list_.SetOpen(false);
			AnimateSlot(L"comboOpen", 0.0f, 0.12);
			MarkContentChanged();
			if (changed && onChanged_) {
				onChanged_(selected_);
			}
		}
		void CommitCustom() {
			const std::wstring value = Text();
			selected_ = -1;
			customValue_ = value;
			list_.SetSelected(-1);
			open_ = false;
			list_.SetOpen(false);
			AnimateSlot(L"comboOpen", 0.0f, 0.12);
			MarkContentChanged();
			if (onChanged_) {
				onChanged_(-1);
			}
		}

		ComboboxOptions comboOptions_;
		Microsoft::WRL::ComPtr<IDWriteFactory> factory_;
		Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat_;
		std::function<void(int)> onChanged_;
		SelectList list_;
		std::optional<D2D1_RECT_F> popupWorkArea_;
		bool open_ = false;
		bool suppress_ = false;
		bool empty_ = false;
		bool triggerPressed_ = false;
		bool barPressed_ = false;
		int pressedPos_ = -1;
		int selected_ = -1;
		int prevSelected_ = -1;
		std::wstring customValue_;
		std::wstring cachedChevron_;
		Microsoft::WRL::ComPtr<IDWriteTextLayout> chevronLayout_;
	};

} // namespace fusion::ui::detail