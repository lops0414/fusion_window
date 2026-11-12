#pragma once

// R17.4 DatePicker —— 日期输入框 + 日历弹层（detail 实现；facade 见 date_picker_facade.hpp）。
//
// 组成：
//   · 输入框（36 DIP 高，圆角 6，token 取色）：显示 `YYYY-MM-DD`（DateTime 模式
//     `YYYY-MM-DD HH:mm`），可键入、可校验；非法输入**回退旧值**并计数；
//   · 日历弹层（Popup lane，压诊断）：内嵌 `detail::Calendar`（6×7 日网格 / 月视图），
//     底部 Today / Clear 两个文字按钮；今天/清除都走"提交 → 关闭"；
//   · min/max：传给 Calendar，越界日置灰且不可选；键入越界同样回退；
//   · 键盘（R17.4）：←→↑↓ 选日、PageUp/PageDown 换月、Shift+PageUp/Down 换年、
//     Home/End 周首/周末、Enter 提交、Esc 取消（逐级：先关弹层并回退，未开弹层时回退编辑）。
//     Space/Alt+↓ 打开弹层，Tab 由宿主负责焦点环。
//   · 弹层关闭路径：Esc、点弹层外、再次点输入框；打开即捕获（CapturePointerOutsidePopup）。
//
// 动效（R23，全部走 AnimateSlot / UIAnimation）：
//   · 弹层 160ms（motionPopover）淡入 + 0.98→1 缩放（同一个 layer：opacity + transform）；
//   · 底部按钮 hover 100ms（motionHover）；
//   · 输入框 focus ring 90ms（基类 focusAnimation_）；
//   · 日历内部的月份 150ms cross-fade / 选中 120ms 由 Calendar 负责（同一 animator）。
//
// 命中（R15）：输入框/弹层/日历/按钮全部用 `LocalPoint()` + 当前帧弹层几何
// （`PopupPoint()` 把指针按当前缩放逆变换回未缩放坐标），动画中的命中与渲染同帧一致。
//
// 线程契约（R4）：
//   | 操作                  | 允许线程 | 同步机制             | 最坏阻塞     |
//   | date 写               | 任意     | Property 既有写路径  | 一次赋值     |
//   | Open()/Close()/动作   | 帧线程   | 普通成员             | O(1)         |
//   | Render / 命中 / 键盘  | 渲染线程 | 普通成员             | O(42)        |
//   | OnDateChanged         | 输入线程 | Signal 快照 + 令牌   | 回调执行时间 |
//
// 文本：编辑缓冲区是本控件**唯一**副本（≤22 字符、无 IME/TSF），不做整篇拷贝（R5）。

#include "ui/components/calendar.hpp"
#include "ui/core/ui_component.hpp"
#include "ui/events.hpp"
#include "ui/theme.hpp"
#include "utils/aver.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace fusion::ui {
	namespace detail {

		enum class DatePickerMode {
			Date = 0,
			DateTime = 1,
		};

		struct DatePickerOptions {
			DatePickerMode mode = DatePickerMode::Date;
			Date min{};
			Date max{};
			FirstDayOfWeek firstDayOfWeek = FirstDayOfWeek::Monday;
			std::wstring placeholder;

			friend bool operator==(const DatePickerOptions&, const DatePickerOptions&) = default;
		};

		class DatePicker final : public UIComponent {
		public:
			using Options = DatePickerOptions;

			DatePicker(Options options,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				ComPtr<IDWriteTextFormat> headerFormat,
				ComPtr<IDWriteTextFormat> buttonFormat,
				::ui::ThemeTokens tokens);

			// ---- 对外状态（R4/R17.4）----
			Property<Date> date;

			// ---- UIComponent ----
			// 只在动画/弹层/编辑态要帧；关闭且静止时交给宿主的静态段缓存（R1：静止不重画）。
			bool IsDynamic() const override { return WantsFrameTick(); }
			bool IsFocusable() const override { return true; }
			bool WantsFrameTick() const override;
			bool HasOpenPopup() const override { return open_ || openAnimation_.Value() > 0.01f; }
			bool CapturePointerOutsidePopup() const override { return true; }
			bool HitTest(ID2D1Factory1* factory, D2D1_POINT_2F point) const override;
			bool PopupHitTest(D2D1_POINT_2F point) const override { return HitTest(nullptr, point); }
			void OnAttachAnimations() override;
			void OnFocus(bool focused) override;
			void OnPointerDown(D2D1_POINT_2F point) override;
			void OnPointerUp(D2D1_POINT_2F point) override;
			void OnPointerHover(D2D1_POINT_2F point) override;
			void OnKeyDown(WPARAM key, const KeyModifiers& modifiers) override;
			void OnChar(wchar_t ch) override;
			CursorKind CursorAt(D2D1_POINT_2F point) const override;
			void Render(ID2D1DeviceContext* context) override;

			// ---- 动作（带括号）----
			void Open();
			void Close();
			void commitEdit();
			void openToday();
			void clearValue();

			[[nodiscard]] ::ui::Connection OnDateChanged(std::function<void(const Date&)> callback) {
				return onDateChanged_.Connect(std::move(callback));
			}

			// ---- 只读观测 / 几何探针（测试用）----
			[[nodiscard]] const Options& OptionsValue() const { return options_; }
			[[nodiscard]] bool IsOpen() const { return open_; }
			[[nodiscard]] float OpenAmountForTest() const { return (std::clamp)(openAnimation_.Value(), 0.0f, 1.0f); }
			[[nodiscard]] Date Value() const { return date.Get(); }
			[[nodiscard]] std::wstring DisplayText() const;
			[[nodiscard]] std::wstring EditBufferForTest() const { return editBuffer_; }
			[[nodiscard]] bool EditingForTest() const { return editing_; }
			[[nodiscard]] int RevertCount() const { return reverts_; }
			[[nodiscard]] D2D1_RECT_F FieldRect() const { return bounds_; }
			[[nodiscard]] D2D1_RECT_F PopupRect() const;
			[[nodiscard]] D2D1_RECT_F CalendarRect() const;
			[[nodiscard]] D2D1_RECT_F TodayButtonRect() const;
			[[nodiscard]] D2D1_RECT_F ClearButtonRect() const;
			[[nodiscard]] D2D1_POINT_2F DayCenterForTest(int year, unsigned month, unsigned day) const;
			[[nodiscard]] Calendar& CalendarForTest() { return calendar_; }
			[[nodiscard]] const Calendar& CalendarForTest() const { return calendar_; }
			[[nodiscard]] Calendar& CalendarComponent() { return calendar_; }
			[[nodiscard]] const Calendar& CalendarComponent() const { return calendar_; }
			[[nodiscard]] float MonthFadeForTest() const { return calendar_.MonthFadeForTest(); }
			[[nodiscard]] float SelectInForTest() const { return calendar_.SelectInForTest(); }
			[[nodiscard]] float SelectOutForTest() const { return calendar_.SelectOutForTest(); }
			[[nodiscard]] float CloseAnimationForTest() const { return (std::clamp)(openAnimation_.Value(), 0.0f, 1.0f); }

			// 固定几何（DIP）。
			static constexpr float kRadius = 6.0f;
			static constexpr float kPopupRadius = 8.0f;
			static constexpr float kPopupGap = 6.0f;
			static constexpr float kPopupPadding = 12.0f;
			static constexpr float kFooterHeight = 32.0f;
			static constexpr float kFooterGap = 8.0f;
			static constexpr float kTextPaddingX = 12.0f;
			static constexpr float kIconWidth = 16.0f;
			static constexpr size_t kMaxEditLength = 22;

		private:
			void OnExternalDateWrite();
			void OnCalendarActivated(const Date& value);
			void ApplyDate(const Date& next, bool emit);
			void CommitAndClose(const Date& next);
			void CancelAndClose();
			void SyncBuffer();
			void SelectAllBuffer();
			void BeginEditing();
			[[nodiscard]] std::wstring FormatValue() const;
			[[nodiscard]] std::wstring PlaceholderText() const;
			[[nodiscard]] bool ValueInRange(const Date& value) const;
			[[nodiscard]] bool PointInPopup(D2D1_POINT_2F point) const;
			[[nodiscard]] D2D1_POINT_2F UnscaledPopupPoint(D2D1_POINT_2F point) const;
			[[nodiscard]] float PopupScale() const;
			[[nodiscard]] float PopupOpacity() const;

			void DrawField(ID2D1DeviceContext* context);
			void DrawPopup(ID2D1DeviceContext* context);
			void DrawCalendarGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, const D2D1_COLOR_F& color, float alpha);
			void DrawFooterButton(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, const std::wstring& text,
				const D2D1_COLOR_F& color, bool hovered, bool primary, float alpha, IDWriteTextFormat* format);
			void DrawCaret(ID2D1DeviceContext* context, const D2D1_RECT_F& textRect, const D2D1_COLOR_F& color);

			Options options_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ComPtr<IDWriteTextFormat> headerFormat_;
			ComPtr<IDWriteTextFormat> buttonFormat_;
			::ui::ThemeTokens tokens_{};
			Calendar calendar_;

			bool open_ = false;
			UIAnimation openAnimation_{};
			bool editing_ = false;
			bool selectAll_ = false;
			bool pointerOnField_ = false;
			bool hoverToday_ = false;
			bool hoverClear_ = false;
			std::wstring editBuffer_;
			size_t editCaret_ = 0;
			int reverts_ = 0;
			Date pendingStart_{};
			D2D1_RECT_F lastCalendarBounds_{};
			// 每帧不重建文本 layout（R1：Debug 下 CreateStyledTextLayout 明显吃预算）。
			ComPtr<IDWriteTextLayout> fieldLayout_;
			std::wstring fieldLayoutText_;
			D2D1_SIZE_F fieldLayoutSize_{};
			std::unordered_map<std::wstring, ComPtr<IDWriteTextLayout>> footerLayouts_;
			::ui::Signal<Date> onDateChanged_;
			::ui::Connection activatedConnection_{};
		};

	} // namespace detail
} // namespace fusion::ui
// ======================================================================
// 实现（header-heavy 惯例）
// ======================================================================
namespace fusion::ui {
	namespace detail {

		inline DatePicker::DatePicker(Options options,
			ComPtr<IDWriteFactory> dwriteFactory,
			ComPtr<IDWriteTextFormat> format,
			ComPtr<IDWriteTextFormat> headerFormat,
			ComPtr<IDWriteTextFormat> buttonFormat,
			::ui::ThemeTokens tokens)
			: date(Date{}, [this]() { OnExternalDateWrite(); }),
			  options_(std::move(options)),
			  dwriteFactory_(std::move(dwriteFactory)),
			  format_(std::move(format)),
			  headerFormat_(std::move(headerFormat)),
			  buttonFormat_(std::move(buttonFormat)),
			  tokens_(tokens),
			  calendar_(CalendarOptions{
						  .firstDayOfWeek = options_.firstDayOfWeek,
						  .showWeekNumbers = false,
						  .showSurface = false,
						  .min = options_.min,
						  .max = options_.max },
				  dwriteFactory_, format_, headerFormat_, tokens_) {
			if (options_.min.HasValue() && options_.max.HasValue() && options_.max < options_.min) {
				std::swap(options_.min, options_.max);
			}
			if (options_.placeholder.empty()) {
				options_.placeholder = options_.mode == DatePickerMode::DateTime ? L"YYYY-MM-DD HH:mm" : L"YYYY-MM-DD";
			}
			RegisterAnimationSlot(L"hoverToday", 0.0f);
			RegisterAnimationSlot(L"hoverClear", 0.0f);
			activatedConnection_ = calendar_.DateActivated().Connect([this](const Date& value) { OnCalendarActivated(value); });
			SyncBuffer();
			MarkContentChanged();
		}

		inline void DatePicker::OnAttachAnimations() {
			calendar_.AttachAnimationSystem(animator_);
			if (animator_) {
				animator_->Attach(openAnimation_, open_ ? 1.0f : 0.0f);
			}
			MarkContentChanged();
		}

		inline bool DatePicker::WantsFrameTick() const {
			return IsAnimating() || openAnimation_.IsAnimating() || HasOpenPopup()
				|| calendar_.WantsFrameTick() || hoverToday_ || hoverClear_;
		}

		inline float DatePicker::PopupOpacity() const {
			return (std::clamp)(openAnimation_.Value(), 0.0f, 1.0f);
		}

		inline float DatePicker::PopupScale() const {
			return 0.98f + 0.02f * PopupOpacity();
		}

		inline D2D1_RECT_F DatePicker::PopupRect() const {
			const D2D1_RECT_F content = calendar_.ContentSize();
			const float width = content.right + 2.0f * kPopupPadding;
			const float height = content.bottom + 2.0f * kPopupPadding + kFooterGap + kFooterHeight;
			return D2D1::RectF(bounds_.left, bounds_.bottom + kPopupGap,
				bounds_.left + width, bounds_.bottom + kPopupGap + height);
		}

		inline D2D1_RECT_F DatePicker::CalendarRect() const {
			const D2D1_RECT_F popup = PopupRect();
			const D2D1_RECT_F content = calendar_.ContentSize();
			return D2D1::RectF(popup.left + kPopupPadding, popup.top + kPopupPadding,
				popup.left + kPopupPadding + content.right, popup.top + kPopupPadding + content.bottom);
		}

		inline D2D1_RECT_F DatePicker::TodayButtonRect() const {
			const D2D1_RECT_F popup = PopupRect();
			const float top = popup.bottom - kPopupPadding - kFooterHeight;
			return D2D1::RectF(popup.left + kPopupPadding, top, popup.left + kPopupPadding + 72.0f, top + kFooterHeight);
		}

		inline D2D1_RECT_F DatePicker::ClearButtonRect() const {
			const D2D1_RECT_F popup = PopupRect();
			const float top = popup.bottom - kPopupPadding - kFooterHeight;
			return D2D1::RectF(popup.right - kPopupPadding - 72.0f, top, popup.right - kPopupPadding, top + kFooterHeight);
		}

		inline D2D1_POINT_2F DatePicker::DayCenterForTest(int year, unsigned month, unsigned day) const {
			const Date target = ::ui::MakeDate(year, month, day);
			const int cell = calendar_.CellIndexOfDate(target);
			if (cell < 0) {
				return D2D1::Point2F(-1.0f, -1.0f);
			}
			return calendar_.CellCenter(cell);
		}

		inline D2D1_POINT_2F DatePicker::UnscaledPopupPoint(D2D1_POINT_2F point) const {
			const D2D1_RECT_F popup = PopupRect();
			const float scale = PopupScale();
			const D2D1_POINT_2F anchor{ (popup.left + popup.right) * 0.5f, popup.top };
			return D2D1::Point2F(anchor.x + (point.x - anchor.x) / scale, anchor.y + (point.y - anchor.y) / scale);
		}

		inline bool DatePicker::PointInPopup(D2D1_POINT_2F point) const {
			return PointInRect(PopupRect(), UnscaledPopupPoint(point));
		}

		inline bool DatePicker::HitTest(ID2D1Factory1* factory, D2D1_POINT_2F point) const {
			(void)factory;
			if (!visible_ || !enabled_) {
				return false;
			}
			if (PointInRect(bounds_, LocalPoint(point))) {
				return true;
			}
			if (!HasOpenPopup()) {
				return false;
			}
			return PointInRect(PopupRect(), UnscaledPopupPoint(point));
		}

		// ---- 值 ----
		inline std::wstring DatePicker::FormatValue() const {
			const Date value = date.Get();
			if (!value.HasValue()) {
				return {};
			}
			return options_.mode == DatePickerMode::DateTime ? ::ui::FormatDateTime(value) : ::ui::FormatDate(value);
		}

		inline std::wstring DatePicker::DisplayText() const {
			if (editing_) {
				return editBuffer_;
			}
			return FormatValue();
		}

		inline std::wstring DatePicker::PlaceholderText() const {
			return options_.placeholder;
		}

		inline bool DatePicker::ValueInRange(const Date& value) const {
			if (!value.HasValue()) {
				return true;
			}
			const std::int64_t day = value.Days();
			if (options_.min.HasValue() && day < options_.min.Days()) {
				return false;
			}
			if (options_.max.HasValue() && day > options_.max.Days()) {
				return false;
			}
			return true;
		}

		inline void DatePicker::SyncBuffer() {
			editBuffer_ = FormatValue();
			editCaret_ = editBuffer_.size();
			selectAll_ = editBuffer_.empty();
		}

		inline void DatePicker::SelectAllBuffer() {
			editCaret_ = editBuffer_.size();
			selectAll_ = true;
		}

		inline void DatePicker::BeginEditing() {
			editing_ = true;
			SyncBuffer();
			selectAll_ = true;
			MarkContentChanged();
		}

		inline void DatePicker::ApplyDate(const Date& next, bool emit) {
			Date value = next;
			if (value.HasValue()) {
				if (options_.min.HasValue() && value.Days() < options_.min.Days()) {
					value = options_.min;
				}
				if (options_.max.HasValue() && value.Days() > options_.max.Days()) {
					value = options_.max;
				}
			}
			const Date old = date.Get();
			if (value == old) {
				return;
			}
			date.ValueRef() = value;
			if (value.HasValue()) {
				calendar_.selectDate(value);
			}
			else {
				calendar_.clear();
			}
			MarkContentChanged();
			if (emit) {
				onDateChanged_.Emit(value);
			}
		}

		inline void DatePicker::OnExternalDateWrite() {
			ApplyDate(date.Get(), false);
			SyncBuffer();
			selectAll_ = true;
			MarkContentChanged();
		}

		inline void DatePicker::OnCalendarActivated(const Date& value) {
			Date next = value;
			if (options_.mode == DatePickerMode::DateTime && next.HasValue()) {
				const Date current = date.Get();
				if (current.HasValue()) {
					next.hour = current.hour;
					next.minute = current.minute;
				}
			}
			CommitAndClose(next);
		}

		inline void DatePicker::CommitAndClose(const Date& next) {
			ApplyDate(next, true);
			editing_ = false;
			SyncBuffer();
			Close();
			MarkContentChanged();
		}

		inline void DatePicker::CancelAndClose() {
			if (pendingStart_.HasValue()) {
				calendar_.selectDate(pendingStart_);
			}
			else {
				calendar_.clear();
			}
			editing_ = false;
			SyncBuffer();
			Close();
			MarkContentChanged();
		}

		// ---- 动作 ----
		inline void DatePicker::Open() {
			if (open_) {
				return;
			}
			open_ = true;
			pendingStart_ = date.Get();
			if (pendingStart_.HasValue()) {
				calendar_.selectDate(pendingStart_);
				calendar_.goToMonth(std::chrono::year_month{ pendingStart_.ymd.year(), pendingStart_.ymd.month() });
			}
			calendar_.monthView = false;
			editing_ = false;
			SyncBuffer();
			selectAll_ = true;
			Animate(openAnimation_, 1.0f, 0.16, 0.3, 0.3);
			MarkContentChanged();
		}

		inline void DatePicker::Close() {
			if (!open_ && !HasOpenPopup()) {
				return;
			}
			open_ = false;
			hoverToday_ = false;
			hoverClear_ = false;
			Animate(openAnimation_, 0.0f, 0.12, 0.3, 0.3);
			MarkContentChanged();
		}

		inline void DatePicker::commitEdit() {
			if (editBuffer_.empty()) {
				ApplyDate(Date{}, true);
			}
			else {
				Date parsed{};
				if (::ui::ParseDate(editBuffer_, options_.mode == DatePickerMode::DateTime, parsed)
					&& ValueInRange(parsed)) {
					ApplyDate(parsed, true);
				}
				else {
					// 非法/越界：回退旧值（date 不变），缓冲回填旧值。
					++reverts_;
				}
			}
			editing_ = true;
			SyncBuffer();
			selectAll_ = true;
			MarkContentChanged();
		}

		inline void DatePicker::openToday() {
			const Date today = ::ui::Today();
			if (!ValueInRange(today)) {
				return;
			}
			Date value = today;
			if (options_.mode == DatePickerMode::DateTime) {
				const Date current = date.Get();
				if (current.HasValue()) {
					value.hour = current.hour;
					value.minute = current.minute;
				}
			}
			CommitAndClose(value);
		}

		inline void DatePicker::clearValue() {
			const bool hadValue = date.Get().HasValue();
			date.ValueRef() = Date{};
			calendar_.clear();
			editing_ = false;
			SyncBuffer();
			MarkContentChanged();
			if (hadValue) {
				onDateChanged_.Emit(Date{});
			}
			Close();
		}

		// ---- 输入 ----
		inline void DatePicker::OnFocus(bool focused) {
			UIComponent::OnFocus(focused);
			if (focused) {
				if (!editing_) {
					BeginEditing();
				}
				return;
			}
			if (editing_) {
				editing_ = false;
				SyncBuffer();
				MarkContentChanged();
			}
		}

		inline void DatePicker::OnPointerDown(D2D1_POINT_2F point) {
			if (ContainsPoint(point)) {
				UIComponent::OnPointerDown(point);
				pointerOnField_ = true;
				MarkContentChanged();
				return;
			}
			if (HasOpenPopup() && PointInPopup(point)) {
				UIComponent::OnPointerDown(point);
				const D2D1_POINT_2F popupPoint = UnscaledPopupPoint(point);
				if (PointInRect(calendar_.Bounds(), popupPoint)) {
					calendar_.OnPointerDown(popupPoint);
				}
				MarkContentChanged();
			}
		}

		inline void DatePicker::OnPointerUp(D2D1_POINT_2F point) {
			const bool fieldPress = pointerOnField_;
			pointerOnField_ = false;
			UIComponent::OnPointerUp(point);
			if (HasOpenPopup()) {
				if (PointInPopup(point)) {
					const D2D1_POINT_2F popupPoint = UnscaledPopupPoint(point);
					if (PointInRect(calendar_.Bounds(), popupPoint)) {
						calendar_.OnPointerUp(popupPoint);
						MarkContentChanged();
						return;
					}
					if (PointInRect(TodayButtonRect(), popupPoint)) {
						openToday();
						return;
					}
					if (PointInRect(ClearButtonRect(), popupPoint)) {
						clearValue();
						return;
					}
					return;
				}
				// 点输入框 = 再点一次收起；点弹层外 = 关闭（R17.4）。
				Close();
				return;
			}
			if (fieldPress && ContainsPoint(point)) {
				BeginEditing();
				Open();
			}
		}

		inline void DatePicker::OnPointerHover(D2D1_POINT_2F point) {
			if (!HasOpenPopup()) {
				return;
			}
			const D2D1_POINT_2F popupPoint = UnscaledPopupPoint(point);
			calendar_.OnPointerHover(popupPoint);
			const bool overToday = PointInRect(TodayButtonRect(), popupPoint);
			const bool overClear = PointInRect(ClearButtonRect(), popupPoint);
			if (overToday != hoverToday_) {
				hoverToday_ = overToday;
				AnimateSlot(L"hoverToday", overToday ? 1.0f : 0.0f, 0.10, 0.3, 0.3);
				MarkContentChanged();
			}
			if (overClear != hoverClear_) {
				hoverClear_ = overClear;
				AnimateSlot(L"hoverClear", overClear ? 1.0f : 0.0f, 0.10, 0.3, 0.3);
				MarkContentChanged();
			}
		}

		inline void DatePicker::OnKeyDown(WPARAM key, const KeyModifiers& modifiers) {
			if (open_) {
				if (key == VK_RETURN) {
					Date next = calendar_.SelectedDate();
					if (options_.mode == DatePickerMode::DateTime && next.HasValue()) {
						const Date current = date.Get();
						if (current.HasValue()) {
							next.hour = current.hour;
							next.minute = current.minute;
						}
					}
					if (next.HasValue()) {
						CommitAndClose(next);
					}
					else {
						Close();
					}
					return;
				}
				if (key == VK_ESCAPE) {
					CancelAndClose();
					return;
				}
				if (calendar_.HandleKey(key, modifiers)) {
					editing_ = false;
					MarkContentChanged();
					return;
				}
				return;
			}
			switch (key) {
			case VK_RETURN:
				commitEdit();
				return;
			case VK_ESCAPE:
				if (editing_) {
					editing_ = false;
					SyncBuffer();
					MarkContentChanged();
				}
				return;
			case VK_SPACE:
				Open();
				return;
			case VK_DOWN:
				if (modifiers.alt) {
					Open();
					return;
				}
				break;
			case VK_BACK:
				if (editing_) {
					if (selectAll_) {
						editBuffer_.clear();
						editCaret_ = 0;
						selectAll_ = false;
					}
					else if (editCaret_ > 0) {
						editBuffer_.erase(editCaret_ - 1, 1);
						--editCaret_;
					}
					MarkContentChanged();
				}
				return;
			case VK_DELETE:
				if (editing_ && !selectAll_ && editCaret_ < editBuffer_.size()) {
					editBuffer_.erase(editCaret_, 1);
					MarkContentChanged();
				}
				return;
			case VK_LEFT:
				if (editing_) {
					editCaret_ = selectAll_ ? 0 : (editCaret_ > 0 ? editCaret_ - 1 : 0);
					selectAll_ = false;
					MarkContentChanged();
				}
				return;
			case VK_RIGHT:
				if (editing_) {
					editCaret_ = selectAll_ ? editBuffer_.size() : (std::min)(editCaret_ + 1, editBuffer_.size());
					selectAll_ = false;
					MarkContentChanged();
				}
				return;
			case VK_HOME:
				if (editing_) {
					editCaret_ = 0;
					selectAll_ = false;
					MarkContentChanged();
				}
				return;
			case VK_END:
				if (editing_) {
					editCaret_ = editBuffer_.size();
					selectAll_ = false;
					MarkContentChanged();
				}
				return;
			default:
				break;
			}
		}

		inline void DatePicker::OnChar(wchar_t ch) {
			if (ch < L' ') {
				return;
			}
			const bool allowed = (ch >= L'0' && ch <= L'9') || ch == L'-' || ch == L':' || ch == L' ' || ch == L'T';
			if (!allowed) {
				return;
			}
			if (!editing_) {
				BeginEditing();
			}
			if (selectAll_) {
				editBuffer_.clear();
				editCaret_ = 0;
				selectAll_ = false;
			}
			if (editBuffer_.size() >= kMaxEditLength) {
				return;
			}
			editBuffer_.insert(editBuffer_.begin() + static_cast<std::ptrdiff_t>(editCaret_), ch);
			++editCaret_;
			MarkContentChanged();
		}

		inline CursorKind DatePicker::CursorAt(D2D1_POINT_2F point) const {
			if (ContainsPoint(point)) {
				return CursorKind::IBeam;
			}
			if (HasOpenPopup() && PointInPopup(point)) {
				const D2D1_POINT_2F popupPoint = UnscaledPopupPoint(point);
				if (PointInRect(TodayButtonRect(), popupPoint) || PointInRect(ClearButtonRect(), popupPoint)) {
					return CursorKind::Hand;
				}
				return calendar_.CursorAt(popupPoint);
			}
			return CursorKind::Arrow;
		}

		// ---- 绘制 ----
		inline void DatePicker::DrawCalendarGlyph(ID2D1DeviceContext* context, const D2D1_RECT_F& rect,
			const D2D1_COLOR_F& color, float alpha) {
			ID2D1SolidColorBrush* brush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, color, alpha);
			context->DrawRoundedRectangle(D2D1::RoundedRect(rect, 2.0f, 2.0f), brush, 1.2f);
			context->DrawLine(D2D1::Point2F(rect.left, rect.top + 0.35f * (rect.bottom - rect.top)),
				D2D1::Point2F(rect.right, rect.top + 0.35f * (rect.bottom - rect.top)), brush, 1.2f);
			const float dotY = rect.top + 0.72f * (rect.bottom - rect.top);
			context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(rect.left + 0.3f * (rect.right - rect.left), dotY), 1.2f, 1.2f),
				PrepareSharedBrush(context, SharedBrushSlot::Primary, color, alpha));
		}

		inline void DatePicker::DrawCaret(ID2D1DeviceContext* context, const D2D1_RECT_F& textRect,
			const D2D1_COLOR_F& color) {
			if (!dwriteFactory_ || !format_) {
				return;
			}
			const std::wstring display = DisplayText();
			const size_t caret = (std::min)(editCaret_, display.size());
			const std::wstring prefix = display.substr(0, caret);
			TextStyle style = CaptureTextStyle(format_.Get(), color);
			style.horizontalAlign = HorizontalAlign::Left;
			style.verticalAlign = VerticalAlign::Center;
			const DWRITE_TEXT_METRICS metrics = MeasureTextMetrics(
				dwriteFactory_.Get(), format_.Get(), prefix, &style, DWRITE_WORD_WRAPPING_NO_WRAP);
			const float centerY = (textRect.top + textRect.bottom) * 0.5f;
			const float x = (std::clamp)(textRect.left + metrics.width, textRect.left, (std::max)(textRect.left, textRect.right - 1.0f));
			context->DrawLine(D2D1::Point2F(x, centerY - 8.0f), D2D1::Point2F(x, centerY + 8.0f),
				PrepareSharedBrush(context, SharedBrushSlot::Primary, color), 1.0f);
		}

		inline void DatePicker::DrawField(ID2D1DeviceContext* context) {
			const D2D1_RECT_F field = bounds_;
			context->FillRoundedRectangle(D2D1::RoundedRect(field, kRadius, kRadius),
				PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.background));
			context->DrawRoundedRectangle(D2D1::RoundedRect(field, kRadius, kRadius),
				PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.border), 1.0f);
			const float focus = FocusProgress();
			if (focus > 0.01f) {
				const D2D1_RECT_F ring = D2D1::RectF(field.left - 1.0f, field.top - 1.0f, field.right + 1.0f, field.bottom + 1.0f);
				context->DrawRoundedRectangle(D2D1::RoundedRect(ring, kRadius + 1.0f, kRadius + 1.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Tertiary, tokens_.ring, focus), 1.5f);
			}

			const float iconSize = 14.0f;
			const D2D1_RECT_F icon = D2D1::RectF(field.right - kTextPaddingX - iconSize,
				(field.top + field.bottom - iconSize) * 0.5f, field.right - kTextPaddingX,
				(field.top + field.bottom + iconSize) * 0.5f);
			DrawCalendarGlyph(context, icon, tokens_.mutedForeground, 0.9f);

			const D2D1_RECT_F textRect = D2D1::RectF(field.left + kTextPaddingX, field.top,
				(std::max)(field.left + kTextPaddingX, icon.left - 8.0f), field.bottom);
			const bool hasValue = date.Get().HasValue();
			const std::wstring display = DisplayText();
			const bool showPlaceholder = display.empty() && !hasValue;
			const std::wstring text = showPlaceholder ? PlaceholderText() : display;
			const D2D1_COLOR_F color = showPlaceholder || !hasValue ? tokens_.mutedForeground : tokens_.foreground;
			const D2D1_SIZE_F textSize = D2D1::SizeF((std::max)(1.0f, textRect.right - textRect.left),
				(std::max)(1.0f, textRect.bottom - textRect.top));
			if (!fieldLayout_ || fieldLayoutText_ != text
				|| fieldLayoutSize_.width != textSize.width || fieldLayoutSize_.height != textSize.height) {
				TextStyle style = CaptureTextStyle(format_.Get(), tokens_.foreground);
				style.horizontalAlign = HorizontalAlign::Left;
				style.verticalAlign = VerticalAlign::Center;
				fieldLayout_ = CreateStyledTextLayout(dwriteFactory_.Get(), format_.Get(), text,
					textSize.width, textSize.height, &style);
				fieldLayoutText_ = text;
				fieldLayoutSize_ = textSize;
			}
			if (fieldLayout_) {
				context->DrawTextLayout(D2D1::Point2F(textRect.left, textRect.top), fieldLayout_.Get(),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, color), D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}
			if (editing_ && focused_) {
				DrawCaret(context, textRect, tokens_.foreground);
			}
		}

		inline void DatePicker::DrawFooterButton(ID2D1DeviceContext* context, const D2D1_RECT_F& rect,
			const std::wstring& text, const D2D1_COLOR_F& color, bool hovered, bool primary, float alpha,
			IDWriteTextFormat* textFormat) {
			const float hover = (std::clamp)(AnimationSlotValue(primary ? L"hoverToday" : L"hoverClear", 0.0f), 0.0f, 1.0f);
			(void)hovered;
			if (hover > 0.001f) {
				context->FillRoundedRectangle(D2D1::RoundedRect(rect, 6.0f, 6.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.accent, alpha * hover));
			}
			if (!textFormat) {
				return;
			}
			// 底栏两个文字按钮的 layout 只建一次（R1：每帧新建 layout 在 Debug 下吃预算）。
			auto found = footerLayouts_.find(text);
			if (found == footerLayouts_.end()) {
				TextStyle style = CaptureTextStyle(textFormat, tokens_.foreground);
				style.horizontalAlign = HorizontalAlign::Center;
				style.verticalAlign = VerticalAlign::Center;
				ComPtr<IDWriteTextLayout> layout = CreateStyledTextLayout(dwriteFactory_.Get(), textFormat, text,
					(std::max)(1.0f, rect.right - rect.left), (std::max)(1.0f, rect.bottom - rect.top), &style);
				found = footerLayouts_.emplace(text, std::move(layout)).first;
			}
			if (found->second) {
				context->DrawTextLayout(D2D1::Point2F(rect.left, rect.top), found->second.Get(),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, color), D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}
		}

		inline void DatePicker::DrawPopup(ID2D1DeviceContext* context) {
			const float opacity = PopupOpacity();
			if (opacity <= 0.001f) {
				return;
			}
			const D2D1_RECT_F popup = PopupRect();
			const float scale = PopupScale();
			const D2D1_POINT_2F anchor{ (popup.left + popup.right) * 0.5f, popup.top };
			// 弹层整体（表面 + 日历 + 底部按钮）：0.98→1 缩放走 SetTransform，淡入走同一个
			// opacity 乘到每个图元的 alpha 上（R7 同 alpha）。命中用 UnscaledPopupPoint()
			// 做同一变换的逆，R15 同帧一致。
			D2D1_MATRIX_3X2_F previousTransform{};
			context->GetTransform(&previousTransform);
			context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, anchor));

			// 阴影（md 语义用 token 的 border 低透明度近似）+ 表面。
			context->FillRoundedRectangle(
				D2D1::RoundedRect(D2D1::RectF(popup.left, popup.top + 2.0f, popup.right, popup.bottom + 2.0f),
					kPopupRadius, kPopupRadius),
				PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.border, 0.35f * opacity));
			context->FillRoundedRectangle(D2D1::RoundedRect(popup, kPopupRadius, kPopupRadius),
				PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.popover, opacity));
			context->DrawRoundedRectangle(D2D1::RoundedRect(popup, kPopupRadius, kPopupRadius),
				PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.border, opacity), 1.0f);

			const D2D1_RECT_F calendarRect = CalendarRect();
			if (calendarRect.left != lastCalendarBounds_.left || calendarRect.top != lastCalendarBounds_.top
				|| calendarRect.right != lastCalendarBounds_.right || calendarRect.bottom != lastCalendarBounds_.bottom) {
				calendar_.bounds = calendarRect;
				lastCalendarBounds_ = calendarRect;
			}
			calendar_.SetRenderOpacity(opacity);
			calendar_.Render(context);
			calendar_.SetRenderOpacity(1.0f);

			DrawFooterButton(context, TodayButtonRect(), L"Today", tokens_.primary, hoverToday_, true, opacity,
				buttonFormat_.Get());
			DrawFooterButton(context, ClearButtonRect(), L"Clear", tokens_.mutedForeground, hoverClear_, false, opacity,
				buttonFormat_.Get());
			context->SetTransform(previousTransform);
		}

		inline void DatePicker::Render(ID2D1DeviceContext* context) {
			if (!context) {
				return;
			}
			if (bounds_.right - bounds_.left <= 1.0f || bounds_.bottom - bounds_.top <= 1.0f) {
				return;
			}
			DrawField(context);
			if (open_ || openAnimation_.Value() > 0.001f) {
				DrawPopup(context);
			}
		}

	} // namespace detail
} // namespace fusion::ui
