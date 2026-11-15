#ifndef FUSION_UI_COMPONENTS_INPUTS_CALENDAR_HPP
#define FUSION_UI_COMPONENTS_INPUTS_CALENDAR_HPP

// R17.4 Calendar —— 可复用的月历（`detail::Calendar : UIComponent`）。
//
// 组成（日视图）：
//   · 头部：上一月 / 下一月箭头 + "2026 年 1 月"标题（点击标题切月视图）；
//   · 星期行：按 `firstDayOfWeek` 排列（默认周一起）；
//   · 6×7 = 42 格日网格：非当月日置灰（仍可选，点了会跳到该月）、今天高亮（muted 底 +
//     primary 文字）、min/max 之外置灰且不可选；
//   · 月视图：4×3 = 12 个月格（`monthView == true`），点某月回到该月的日视图；
//   · 可选周数列（`showWeekNumbers`，ISO 周号，周四法，不手写闰年）。
//
// 对外状态（R4/R17.4）：
//   · `Property<ui::Date> selected`：当前选中日（无效 Date = 未选择）；
//   · `Property<bool> monthView`：false=日视图、true=月视图；
//   · 动作带括号：`goToMonth()/shiftMonths()/shiftYears()/selectDate()/activateToday()/clear()`。
//   · 提交回调：`Signal<ui::Date> DateActivated`（点日/点"今天"时 Emit，DatePicker 据此提交）。
//
// 键盘（DatePicker 转发；本控件只负责"选日/换月"这一类动作）：
//   ←→ 选日（±1 天）、↑↓（±7 天）、PageUp/PageDown 换月、Shift+PageUp/PageDown 换年、
//   Home/End 本周首/周末；月视图里 ←→ ±1 月、↑↓ ±3 月、Enter 回到日视图。
//
// 动效（R23，全部走 AnimateSlot / UIAnimation，无手写插值）：
//   · 月份/视图切换 150ms cross-fade（旧视图 alpha=1→0、新视图 0→1）；
//   · 选中日 120ms 交叉淡入淡出（旧选中 1→0、新选中 0→1）；
//   · 悬停格 100ms 交叉淡入淡出；
//   · 焦点环 90ms（UIComponent 基类 focusAnimation_）。
//
// 命中（R15）：一律经 `LocalPoint()` + `bounds_` → `CellIndexForPoint()`；渲染和命中用同一帧
// 的 `current_/previous_` 视图与同一个 `CellRect()`，不做"上一帧 bounds"近似。
//
// 颜色（R18/R19）：构造期只保存 `ThemeTokens` 的语义色，绘制期全部经
// `PrepareSharedBrush()`（内部 ResolveThemeColor）解析，因此运行期切主题无需重建控件。
//
// 线程契约（R4）：
//   | 操作                    | 允许线程 | 同步机制              | 最坏阻塞      |
//   | selected / monthView 写 | 任意     | Property 既有写路径   | 一次赋值      |
//   | 动作（shiftMonths…）    | 帧线程   | 普通成员              | O(1)          |
//   | Render / 命中 / 键盘    | 渲染线程 | 普通成员              | O(42)         |
//   | DateActivated           | 输入线程 | Signal 快照 + 令牌复查| 回调执行时间  |

#include "fusion/ui/components/data/text_layout_cache.hpp"
#include "fusion/ui/core/ui_component.hpp"
#include "fusion/ui/core/events.hpp"
#include "fusion/ui/theme/theme.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cwctype>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace ui {

	// ------------------------------------------------------------------
	// R17.4 日期值类型（DatePicker / Calendar 共用）。
	// ymd 无效（year/month/day 为 0）表示"未选择 / 清空"。
	// ------------------------------------------------------------------
	enum class FirstDayOfWeek {
		Monday = 0,
		Sunday = 1,
	};

	struct Date {
		std::chrono::year_month_day ymd{};
		int hour = 0;
		int minute = 0;

		[[nodiscard]] bool HasValue() const {
			return ymd.ok();
		}

		[[nodiscard]] bool ok() const {
			return ymd.ok() && hour >= 0 && hour < 24 && minute >= 0 && minute < 60;
		}

		// 1970-01-01 = 0；无效日期按 0 处理（调用点只在 HasValue() 之后比较）。
		[[nodiscard]] std::int64_t Days() const {
			return ymd.ok() ? std::chrono::sys_days{ ymd }.time_since_epoch().count() : 0;
		}

		[[nodiscard]] std::int64_t Minutes() const {
			return Days() * 1440 + static_cast<std::int64_t>(hour) * 60 + static_cast<std::int64_t>(minute);
		}

		friend bool operator==(const Date& lhs, const Date& rhs) {
			return lhs.ymd == rhs.ymd && lhs.hour == rhs.hour && lhs.minute == rhs.minute;
		}

		friend std::strong_ordering operator<=>(const Date& lhs, const Date& rhs) {
			return lhs.Minutes() <=> rhs.Minutes();
		}
	};

	[[nodiscard]] inline Date MakeDate(int year, unsigned month, unsigned day, int hour = 0, int minute = 0) {
		return Date{ std::chrono::year_month_day{
			std::chrono::year{ year }, std::chrono::month{ month }, std::chrono::day{ day } }, hour, minute };
	}

	[[nodiscard]] inline Date DateFromDays(std::int64_t days, int hour = 0, int minute = 0) {
		const std::chrono::sys_days serial{ std::chrono::days{ days } };
		return Date{ std::chrono::year_month_day{ serial }, hour, minute };
	}

	[[nodiscard]] inline Date Today(int hour = 0, int minute = 0) {
		SYSTEMTIME local{};
		::GetLocalTime(&local);
		return MakeDate(static_cast<int>(local.wYear), static_cast<unsigned>(local.wMonth),
			static_cast<unsigned>(local.wDay), hour, minute);
	}

	[[nodiscard]] inline Date AddDays(const Date& date, std::int64_t delta) {
		if (!date.HasValue()) {
			return date;
		}
		return DateFromDays(date.Days() + delta, date.hour, date.minute);
	}

	// 换月：目标月没有该日时钳到当月最后一天（1-31 → 2-28/29），闰年交给 year_month_day。
	[[nodiscard]] inline Date AddMonthsClamped(const Date& date, int months) {
		if (!date.HasValue()) {
			return date;
		}
		const std::chrono::year_month base{ date.ymd.year(), date.ymd.month() };
		const std::chrono::year_month target = base + std::chrono::months{ months };
		const std::chrono::year_month_day_last last{ target.year(), std::chrono::month_day_last{ target.month() } };
		const unsigned day = (std::min)(static_cast<unsigned>(date.ymd.day()), static_cast<unsigned>(last.day()));
		return Date{ std::chrono::year_month_day{ target.year(), target.month(), std::chrono::day{ day } },
			date.hour, date.minute };
	}

	[[nodiscard]] inline Date AddYearsClamped(const Date& date, int years) {
		return AddMonthsClamped(date, years * 12);
	}

	// 0 = firstDayOfWeek 指定的那一列。
	[[nodiscard]] inline int WeekdayIndex(const Date& date, FirstDayOfWeek firstDayOfWeek) {
		if (!date.HasValue()) {
			return 0;
		}
		const std::chrono::weekday weekday{ std::chrono::sys_days{ date.ymd } };
		int index = static_cast<int>(weekday.c_encoding());   // 0 = Sunday
		if (firstDayOfWeek == FirstDayOfWeek::Monday) {
			index = (index + 6) % 7;
		}
		return index;
	}

	[[nodiscard]] inline Date WeekStart(const Date& date, FirstDayOfWeek firstDayOfWeek) {
		return AddDays(date, -WeekdayIndex(date, firstDayOfWeek));
	}

	[[nodiscard]] inline std::wstring FormatDate(const Date& date) {
		if (!date.HasValue()) {
			return {};
		}
		return std::format(L"{:04}-{:02}-{:02}",
			static_cast<int>(date.ymd.year()),
			static_cast<unsigned>(date.ymd.month()),
			static_cast<unsigned>(date.ymd.day()));
	}

	[[nodiscard]] inline std::wstring FormatDateTime(const Date& date) {
		if (!date.HasValue()) {
			return {};
		}
		return std::format(L"{:04}-{:02}-{:02} {:02}:{:02}",
			static_cast<int>(date.ymd.year()),
			static_cast<unsigned>(date.ymd.month()),
			static_cast<unsigned>(date.ymd.day()),
			date.hour, date.minute);
	}

	// 严格解析：`YYYY-MM-DD`（withTime 时再允许 " HH:mm" / "THH:mm"）。
	// 非法输入（月 13、日 45、非闰年 2-29、多余字符）一律返回 false，由调用方回退旧值。
	[[nodiscard]] inline bool ParseDate(std::wstring_view text, bool withTime, Date& out) {
		size_t begin = 0;
		size_t end = text.size();
		while (begin < end && std::iswspace(static_cast<wint_t>(text[begin])) != 0) {
			++begin;
		}
		while (end > begin && std::iswspace(static_cast<wint_t>(text[end - 1])) != 0) {
			--end;
		}
		const std::wstring_view trimmed = text.substr(begin, end - begin);
		if (trimmed.size() < 10) {
			return false;
		}
		const auto digit = [](wchar_t ch) { return ch >= L'0' && ch <= L'9'; };
		for (size_t index = 0; index < 10; ++index) {
			if (index == 4 || index == 7) {
				if (trimmed[index] != L'-') {
					return false;
				}
			}
			else if (!digit(trimmed[index])) {
				return false;
			}
		}
		const int year = (trimmed[0] - L'0') * 1000 + (trimmed[1] - L'0') * 100
			+ (trimmed[2] - L'0') * 10 + (trimmed[3] - L'0');
		const unsigned month = static_cast<unsigned>((trimmed[5] - L'0') * 10 + (trimmed[6] - L'0'));
		const unsigned day = static_cast<unsigned>((trimmed[8] - L'0') * 10 + (trimmed[9] - L'0'));
		int hour = 0;
		int minute = 0;
		if (trimmed.size() > 10) {
			if (!withTime || trimmed.size() != 16) {
				return false;
			}
			if (trimmed[10] != L' ' && trimmed[10] != L'T') {
				return false;
			}
			if (trimmed[13] != L':') {
				return false;
			}
			for (size_t index = 11; index < 16; ++index) {
				if (index != 13 && !digit(trimmed[index])) {
					return false;
				}
			}
			hour = (trimmed[11] - L'0') * 10 + (trimmed[12] - L'0');
			minute = (trimmed[14] - L'0') * 10 + (trimmed[15] - L'0');
		}
		const Date parsed = MakeDate(year, month, day, hour, minute);
		if (!parsed.ok()) {
			return false;
		}
		out = parsed;
		return true;
	}

} // namespace ui

namespace fusion::ui {
	namespace detail {

		using Date = ::ui::Date;
		using FirstDayOfWeek = ::ui::FirstDayOfWeek;

		// R17.4 日历选项。min/max 无值（ymd 无效）= 不设边界。
		struct CalendarOptions {
			FirstDayOfWeek firstDayOfWeek = FirstDayOfWeek::Monday;
			bool showWeekNumbers = false;
			// DatePicker 的弹层自己画表面，内嵌的 Calendar 不再叠一层。
			bool showSurface = true;
			Date min{};
			Date max{};

			friend bool operator==(const CalendarOptions&, const CalendarOptions&) = default;
		};

		class Calendar final : public UIComponent {
		public:
			using Options = CalendarOptions;

			Calendar(Options options,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				ComPtr<IDWriteTextFormat> headerFormat,
				::ui::ThemeTokens tokens);

			// ---- 对外状态（R4/R17.4）----
			Property<Date> selected;
			Property<bool> monthView;

			// ---- UIComponent ----
			bool IsDynamic() const override { return true; }
			bool SupportsCachedRendering() const override { return false; }
			bool IsFocusable() const override { return false; }   // 焦点在 DatePicker 上
			bool WantsFrameTick() const override { return IsAnimating(); }
			void OnAttachAnimations() override;
			void Render(ID2D1DeviceContext* context) override;
			void OnPointerDown(D2D1_POINT_2F point) override;
			void OnPointerUp(D2D1_POINT_2F point) override;
			void OnPointerHover(D2D1_POINT_2F point) override;
			CursorKind CursorAt(D2D1_POINT_2F point) const override;

			bool HitTest(ID2D1Factory1* factory, D2D1_POINT_2F point) const override {
				(void)factory;
				if (!visible_ || !enabled_) {
					return false;
				}
				return PointInRect(bounds_, LocalPoint(point));
			}

			// ---- 动作（带括号）----
			void goToMonth(std::chrono::year_month month);
			void shiftMonths(int delta);
			void shiftYears(int delta);
			void toggleMonthView();
			void selectDate(const Date& date);
			void activateToday();
			void clear();
			// 键盘：返回 true = 已消费。Enter/Esc 由 DatePicker 处理（提交/取消语义不同）。
			bool HandleKey(WPARAM key, const KeyModifiers& modifiers);

			// ---- 只读观测 ----
			[[nodiscard]] const Options& OptionsValue() const { return options_; }
			[[nodiscard]] std::chrono::year_month DisplayedMonth() const { return current_.month; }
			[[nodiscard]] bool ShowsMonthView() const { return current_.monthView; }
			[[nodiscard]] Date SelectedDate() const { return selected.Get(); }
			[[nodiscard]] bool IsDayEnabled(const Date& date) const;
			[[nodiscard]] bool IsDayInCurrentMonth(const Date& date) const;
			[[nodiscard]] int CellIndexForPoint(D2D1_POINT_2F point) const;
			[[nodiscard]] int CellIndexOfDate(const Date& date) const;
			[[nodiscard]] Date DateForCellIndex(int index) const;
			[[nodiscard]] int MonthCellIndexForPoint(D2D1_POINT_2F point) const;

			// 几何探针（命中断言/测试用；均为控件本地坐标）。
			[[nodiscard]] D2D1_RECT_F CellRect(int index) const;
			[[nodiscard]] D2D1_RECT_F MonthCellRect(int index) const;
			[[nodiscard]] D2D1_RECT_F HeaderRect() const;
			[[nodiscard]] D2D1_RECT_F WeekRowRect() const;
			[[nodiscard]] D2D1_RECT_F GridRect() const;
			[[nodiscard]] D2D1_RECT_F PrevButtonRect() const;
			[[nodiscard]] D2D1_RECT_F NextButtonRect() const;
			[[nodiscard]] D2D1_RECT_F TitleRect() const;
			[[nodiscard]] D2D1_POINT_2F CellCenter(int index) const;
			[[nodiscard]] D2D1_RECT_F ContentSize() const;
			[[nodiscard]] float MonthFadeForTest() const { return MonthFade(); }
			[[nodiscard]] float SelectInForTest() const { return AnimationSlotValue(L"selectIn", 1.0f); }
			[[nodiscard]] float SelectOutForTest() const { return AnimationSlotValue(L"selectOut", 0.0f); }
			// 弹层整体透明度：DatePicker 的 160ms 淡入把整个日历乘同一个 alpha（R7 同 alpha）。
			void SetRenderOpacity(float opacity) { renderOpacity_ = (std::clamp)(opacity, 0.0f, 1.0f); }
			[[nodiscard]] float RenderOpacity() const { return renderOpacity_; }
			[[nodiscard]] std::wstring HeaderTextForTest() const { return HeaderText(); }
			[[nodiscard]] ::ui::Signal<Date>& DateActivated() { return onDateActivated_; }

			// 固定几何（DIP）：所有尺寸在这里，绘制/命中/测试共用。
			static constexpr float kPadX = 8.0f;
			static constexpr float kPadY = 8.0f;
			static constexpr float kHeaderHeight = 30.0f;
			static constexpr float kWeekRowHeight = 20.0f;
			static constexpr float kCellWidth = 34.0f;
			static constexpr float kCellHeight = 30.0f;
			static constexpr float kRows = 6.0f;
			static constexpr float kWeekColumnWidth = 24.0f;
			static constexpr float kSurfaceRadius = 8.0f;
			static constexpr int kDayCellCount = 42;
			static constexpr int kMonthCellCount = 12;

		private:
			struct ViewState {
				std::chrono::year_month month{};
				bool monthView = false;

				// 不用 = default：std::chrono::year_month 的 operator== 在全局模块片段里
				// 声明后，purview 内的默认比较找不到它（MSVC 19.52），于是显式比较字段。
				friend bool operator==(const ViewState& a, const ViewState& b) noexcept {
					return static_cast<int>(a.month.year()) == static_cast<int>(b.month.year()) &&
					       static_cast<unsigned>(a.month.month()) == static_cast<unsigned>(b.month.month()) &&
					       a.monthView == b.monthView;
				}
			};

			// ---- 属性写回 ----
			void OnExternalSelectedWrite();
			void OnExternalMonthViewWrite();

			// ---- 视图/动画 ----
			void BeginViewTransition(const ViewState& next);
			void ApplySelection(const Date& next);
			void SetHoveredCell(int cell);
			[[nodiscard]] float MonthFade() const { return AnimationSlotValue(L"monthFade", 0.0f); }
			void JumpSlot(std::wstring_view key, float value);

			// ---- 几何 ----
			[[nodiscard]] float GridLeft() const;
			[[nodiscard]] float GridTop() const;
			[[nodiscard]] Date FirstGridDate(const std::chrono::year_month& month) const;
			[[nodiscard]] D2D1_RECT_F Inset(const D2D1_RECT_F& rect, float amount) const;

			// ---- 绘制 ----
			void DrawSurface(ID2D1DeviceContext* context);
			void DrawHeader(ID2D1DeviceContext* context, float opacity);
			void DrawView(ID2D1DeviceContext* context, const ViewState& view, float alpha);
			void DrawWeekRow(ID2D1DeviceContext* context, float alpha);
			void DrawDayCells(ID2D1DeviceContext* context, const ViewState& view, float alpha);
			void DrawMonthCells(ID2D1DeviceContext* context, const ViewState& view, float alpha);
			void DrawLabel(ID2D1DeviceContext* context, const std::wstring& text, const D2D1_RECT_F& rect,
				const D2D1_COLOR_F& color, float alpha, bool wide, bool bold);
			void DrawChevron(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, bool left, float alpha,
				const D2D1_COLOR_F& color);
			[[nodiscard]] IDWriteTextLayout* CachedLayout(
				std::unordered_map<std::wstring, ComPtr<IDWriteTextLayout>>& cache,
				const std::wstring& text, float width, float height, bool bold);
			[[nodiscard]] IDWriteTextLayout* CellLayout(const std::wstring& text);
			[[nodiscard]] IDWriteTextLayout* MonthLayout(const std::wstring& text);
			[[nodiscard]] IDWriteTextLayout* HeaderLayout(const std::wstring& text);
			[[nodiscard]] std::wstring HeaderText() const;

			// ---- 键盘 helpers ----
			bool MoveSelection(int days);
			bool MoveByMonths(int months);
			bool MoveByYears(int years);
			bool MoveWeekEdge(bool weekEnd);

			Options options_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ComPtr<IDWriteTextFormat> headerFormat_;
			::ui::ThemeTokens tokens_{};

			ViewState current_{};
			std::optional<ViewState> previous_{};
			std::optional<Date> previousSelected_{};
			Date appliedSelected_{};
			int hoveredCell_ = -1;
			int previousHoveredCell_ = -1;
			bool hoverPrevButton_ = false;
			bool hoverNextButton_ = false;
			bool pointerDown_ = false;
			float renderOpacity_ = 1.0f;

			std::unordered_map<std::wstring, ComPtr<IDWriteTextLayout>> cellLayouts_;
			std::unordered_map<std::wstring, ComPtr<IDWriteTextLayout>> monthLayouts_;
			std::unordered_map<std::wstring, ComPtr<IDWriteTextLayout>> headerLayouts_;
			::ui::Signal<Date> onDateActivated_;
		};

	} // namespace detail
} // namespace fusion::ui
// ======================================================================
// 实现（header-heavy 惯例：声明与实现在同一头文件内）
// ======================================================================
namespace fusion::ui {
	namespace detail {

		[[nodiscard]] inline bool SameDay(const Date& lhs, const Date& rhs) {
			return lhs.HasValue() && rhs.HasValue() && lhs.ymd == rhs.ymd;
		}

		// 静态标签表：每帧不分配（std::format 只在首次建表时用）。
		[[nodiscard]] inline const std::wstring& DayNumberText(unsigned day) {
			static const std::array<std::wstring, 32> texts = [] {
				std::array<std::wstring, 32> values{};
				for (unsigned value = 0; value <= 31; ++value) {
					values[value] = std::format(L"{}", value);
				}
				return values;
			}();
			return texts[(std::min)(day, 31u)];
		}

		[[nodiscard]] inline const std::array<std::wstring, 7>& WeekdayLabels() {
			static const std::array<std::wstring, 7> labels{ L"日", L"一", L"二", L"三", L"四", L"五", L"六" };
			return labels;
		}

		[[nodiscard]] inline const std::array<std::wstring, 12>& MonthLabels() {
			static const std::array<std::wstring, 12> labels{ L"1 月", L"2 月", L"3 月", L"4 月", L"5 月", L"6 月",
				L"7 月", L"8 月", L"9 月", L"10 月", L"11 月", L"12 月" };
			return labels;
		}

		// ISO 周号（周四法）：本周周四所在年即 ISO 年。
		[[nodiscard]] inline int IsoWeekNumber(const Date& date) {
			const Date thursday = ::ui::AddDays(date, 3 - ::ui::WeekdayIndex(date, FirstDayOfWeek::Monday));
			const Date yearStart = ::ui::MakeDate(static_cast<int>(thursday.ymd.year()), 1, 1);
			return static_cast<int>((thursday.Days() - yearStart.Days()) / 7) + 1;
		}

		inline Calendar::Calendar(Options options,
			ComPtr<IDWriteFactory> dwriteFactory,
			ComPtr<IDWriteTextFormat> format,
			ComPtr<IDWriteTextFormat> headerFormat,
			::ui::ThemeTokens tokens)
			: selected(Date{}, [this]() { OnExternalSelectedWrite(); }),
			  monthView(false, [this]() { OnExternalMonthViewWrite(); }),
			  options_(options),
			  dwriteFactory_(std::move(dwriteFactory)),
			  format_(std::move(format)),
			  headerFormat_(std::move(headerFormat)),
			  tokens_(tokens) {
			aver::verify(options_.firstDayOfWeek == FirstDayOfWeek::Monday || options_.firstDayOfWeek == FirstDayOfWeek::Sunday,
				"Calendar: firstDayOfWeek 只能是 Monday 或 Sunday");
			if (options_.min.HasValue() && options_.max.HasValue() && options_.max < options_.min) {
				std::swap(options_.min, options_.max);
			}
			const Date today = ::ui::Today();
			current_.month = std::chrono::year_month{ today.ymd.year(), today.ymd.month() };
			current_.monthView = false;
			appliedSelected_ = today;
			selected.ValueRef() = today;
			RegisterAnimationSlot(L"monthFade", 0.0f);
			RegisterAnimationSlot(L"selectIn", 1.0f);
			RegisterAnimationSlot(L"selectOut", 0.0f);
			RegisterAnimationSlot(L"hoverIn", 0.0f);
			RegisterAnimationSlot(L"hoverOut", 0.0f);
			// 预热标签 layout 缓存：首帧打开弹层不再一次性建 ~50 个 layout（R1 首帧单列）。
			for (unsigned day = 1; day <= 31; ++day) {
				(void)CellLayout(DayNumberText(day));
			}
			for (const std::wstring& label : WeekdayLabels()) {
				(void)CellLayout(label);
			}
			for (const std::wstring& label : MonthLabels()) {
				(void)MonthLayout(label);
			}
			MarkContentChanged();
		}

		inline void Calendar::OnAttachAnimations() {
			MarkContentChanged();
		}

		inline void Calendar::JumpSlot(std::wstring_view key, float value) {
			customAnimations_.erase(std::wstring(key));
			RegisterAnimationSlot(std::wstring(key), value);
		}

		inline void Calendar::OnExternalSelectedWrite() {
			const Date next = selected.Get();
			if (next.HasValue() && !IsDayEnabled(next)) {
				// 边界外：拒绝写入，回退到已生效值。
				selected.ValueRef() = appliedSelected_;
				return;
			}
			ApplySelection(next);
		}

		inline void Calendar::OnExternalMonthViewWrite() {
			const bool wanted = monthView.Get();
			if (wanted == current_.monthView) {
				return;
			}
			BeginViewTransition(ViewState{ current_.month, wanted });
		}

		inline void Calendar::BeginViewTransition(const ViewState& next) {
			if (next == current_) {
				return;
			}
			previous_ = current_;
			current_ = next;
			monthView.ValueRef() = current_.monthView;
			JumpSlot(L"monthFade", 1.0f);
			AnimateSlot(L"monthFade", 0.0f, 0.15, 0.3, 0.3);
			MarkContentChanged();
		}

		inline void Calendar::ApplySelection(const Date& next) {
			const Date old = appliedSelected_;
			if (next == old) {
				return;
			}
			appliedSelected_ = next;
			selected.ValueRef() = next;
			previousSelected_ = old.HasValue() ? std::optional<Date>(old) : std::nullopt;
			JumpSlot(L"selectOut", previousSelected_.has_value() ? 1.0f : 0.0f);
			JumpSlot(L"selectIn", 0.0f);
			AnimateSlot(L"selectOut", 0.0f, 0.12, 0.3, 0.3);
			AnimateSlot(L"selectIn", 1.0f, 0.12, 0.3, 0.3);
			if (next.HasValue() && !current_.monthView) {
				const auto month = std::chrono::year_month{ next.ymd.year(), next.ymd.month() };
				if (!(month == current_.month)) {
					BeginViewTransition(ViewState{ month, false });
				}
			}
			MarkContentChanged();
		}

		inline void Calendar::SetHoveredCell(int cell) {
			if (cell == hoveredCell_) {
				return;
			}
			previousHoveredCell_ = hoveredCell_;
			hoveredCell_ = cell;
			JumpSlot(L"hoverOut", previousHoveredCell_ >= 0 ? 1.0f : 0.0f);
			JumpSlot(L"hoverIn", 0.0f);
			AnimateSlot(L"hoverOut", 0.0f, 0.10, 0.3, 0.3);
			AnimateSlot(L"hoverIn", 1.0f, 0.10, 0.3, 0.3);
			MarkContentChanged();
		}

		// ---- 动作 ----
		inline void Calendar::goToMonth(std::chrono::year_month month) {
			BeginViewTransition(ViewState{ month, current_.monthView });
		}

		inline void Calendar::shiftMonths(int delta) {
			if (delta == 0) {
				return;
			}
			BeginViewTransition(ViewState{ current_.month + std::chrono::months{ delta }, current_.monthView });
		}

		inline void Calendar::shiftYears(int delta) {
			if (delta == 0) {
				return;
			}
			BeginViewTransition(ViewState{ current_.month + std::chrono::months{ delta * 12 }, current_.monthView });
		}

		inline void Calendar::toggleMonthView() {
			BeginViewTransition(ViewState{ current_.month, !current_.monthView });
		}

		inline void Calendar::selectDate(const Date& date) {
			if (!IsDayEnabled(date)) {
				return;
			}
			ApplySelection(date);
		}

		inline void Calendar::activateToday() {
			const Date today = ::ui::Today();
			if (!IsDayEnabled(today)) {
				return;
			}
			ApplySelection(today);
			onDateActivated_.Emit(appliedSelected_);
		}

		inline void Calendar::clear() {
			ApplySelection(Date{});
			hoveredCell_ = -1;
			MarkContentChanged();
		}

		// ---- 边界 / 几何 ----
		inline bool Calendar::IsDayEnabled(const Date& date) const {
			if (!date.HasValue()) {
				return false;
			}
			const std::int64_t day = date.Days();
			if (options_.min.HasValue() && day < options_.min.Days()) {
				return false;
			}
			if (options_.max.HasValue() && day > options_.max.Days()) {
				return false;
			}
			return true;
		}

		inline bool Calendar::IsDayInCurrentMonth(const Date& date) const {
			return date.HasValue()
				&& date.ymd.year() == current_.month.year()
				&& date.ymd.month() == current_.month.month();
		}

		inline float Calendar::GridLeft() const {
			return bounds_.left + kPadX + (options_.showWeekNumbers ? kWeekColumnWidth : 0.0f);
		}

		inline float Calendar::GridTop() const {
			return bounds_.top + kPadY + kHeaderHeight + kWeekRowHeight;
		}

		inline D2D1_RECT_F Calendar::Inset(const D2D1_RECT_F& rect, float amount) const {
			return D2D1::RectF(rect.left + amount, rect.top + amount, rect.right - amount, rect.bottom - amount);
		}

		inline D2D1_RECT_F Calendar::HeaderRect() const {
			return D2D1::RectF(bounds_.left + kPadX, bounds_.top + kPadY,
				bounds_.right - kPadX, bounds_.top + kPadY + kHeaderHeight);
		}

		inline D2D1_RECT_F Calendar::WeekRowRect() const {
			const float top = GridTop() - kWeekRowHeight;
			return D2D1::RectF(GridLeft(), top, GridLeft() + 7.0f * kCellWidth, GridTop());
		}

		inline D2D1_RECT_F Calendar::GridRect() const {
			return D2D1::RectF(GridLeft(), GridTop(), GridLeft() + 7.0f * kCellWidth, GridTop() + 6.0f * kCellHeight);
		}

		inline D2D1_RECT_F Calendar::PrevButtonRect() const {
			const D2D1_RECT_F header = HeaderRect();
			return D2D1::RectF(header.left, header.top + 2.0f, header.left + 24.0f, header.top + 26.0f);
		}

		inline D2D1_RECT_F Calendar::NextButtonRect() const {
			const D2D1_RECT_F header = HeaderRect();
			return D2D1::RectF(header.right - 24.0f, header.top + 2.0f, header.right, header.top + 26.0f);
		}

		inline D2D1_RECT_F Calendar::TitleRect() const {
			const D2D1_RECT_F header = HeaderRect();
			return D2D1::RectF(header.left + 26.0f, header.top, header.right - 26.0f, header.bottom);
		}

		inline D2D1_RECT_F Calendar::ContentSize() const {
			return D2D1::RectF(0.0f, 0.0f,
				2.0f * kPadX + (options_.showWeekNumbers ? kWeekColumnWidth : 0.0f) + 7.0f * kCellWidth,
				2.0f * kPadY + kHeaderHeight + kWeekRowHeight + 6.0f * kCellHeight);
		}

		inline D2D1_RECT_F Calendar::CellRect(int index) const {
			const int column = index % 7;
			const int row = index / 7;
			const float left = GridLeft() + static_cast<float>(column) * kCellWidth;
			const float top = GridTop() + static_cast<float>(row) * kCellHeight;
			return D2D1::RectF(left, top, left + kCellWidth, top + kCellHeight);
		}

		inline D2D1_RECT_F Calendar::MonthCellRect(int index) const {
			const int column = index % 3;
			const int row = index / 3;
			const float width = 7.0f * kCellWidth / 3.0f;
			const float height = 6.0f * kCellHeight / 4.0f;
			const float left = GridLeft() + static_cast<float>(column) * width;
			const float top = GridTop() + static_cast<float>(row) * height;
			return D2D1::RectF(left, top, left + width, top + height);
		}

		inline D2D1_POINT_2F Calendar::CellCenter(int index) const {
			const D2D1_RECT_F cell = CellRect(index);
			return D2D1::Point2F((cell.left + cell.right) * 0.5f, (cell.top + cell.bottom) * 0.5f);
		}

		inline int Calendar::CellIndexForPoint(D2D1_POINT_2F point) const {
			const D2D1_RECT_F grid = GridRect();
			if (!PointInRect(grid, point)) {
				return -1;
			}
			int column = static_cast<int>((point.x - grid.left) / kCellWidth);
			int row = static_cast<int>((point.y - grid.top) / kCellHeight);
			column = (std::clamp)(column, 0, 6);
			row = (std::clamp)(row, 0, 5);
			return row * 7 + column;
		}

		inline int Calendar::MonthCellIndexForPoint(D2D1_POINT_2F point) const {
			const D2D1_RECT_F grid = GridRect();
			if (!PointInRect(grid, point)) {
				return -1;
			}
			const float cellWidth = 7.0f * kCellWidth / 3.0f;
			const float cellHeight = 6.0f * kCellHeight / 4.0f;
			int column = static_cast<int>((point.x - grid.left) / cellWidth);
			int row = static_cast<int>((point.y - grid.top) / cellHeight);
			column = (std::clamp)(column, 0, 2);
			row = (std::clamp)(row, 0, 3);
			return row * 3 + column;
		}

		inline Date Calendar::FirstGridDate(const std::chrono::year_month& month) const {
			const Date first{ std::chrono::year_month_day{ month.year(), month.month(), std::chrono::day{ 1 } }, 0, 0 };
			return ::ui::WeekStart(first, options_.firstDayOfWeek);
		}

		inline Date Calendar::DateForCellIndex(int index) const {
			return ::ui::AddDays(FirstGridDate(current_.month), index);
		}

		inline int Calendar::CellIndexOfDate(const Date& date) const {
			if (!date.HasValue()) {
				return -1;
			}
			const std::int64_t offset = date.Days() - FirstGridDate(current_.month).Days();
			if (offset < 0 || offset >= static_cast<std::int64_t>(kDayCellCount)) {
				return -1;
			}
			return static_cast<int>(offset);
		}

		// ---- 键盘 ----
		inline bool Calendar::MoveSelection(int days) {
			const Date base = appliedSelected_.HasValue() ? appliedSelected_ : DateForCellIndex(0);
			const Date next = ::ui::AddDays(base, days);
			if (!IsDayEnabled(next)) {
				return false;
			}
			ApplySelection(next);
			return true;
		}

		inline bool Calendar::MoveByMonths(int months) {
			const Date base = appliedSelected_.HasValue() ? appliedSelected_ : DateForCellIndex(0);
			const Date next = ::ui::AddMonthsClamped(base, months);
			if (!next.HasValue()) {
				return false;
			}
			if (IsDayEnabled(next)) {
				ApplySelection(next);
			}
			else {
				BeginViewTransition(ViewState{ std::chrono::year_month{ next.ymd.year(), next.ymd.month() }, false });
			}
			return true;
		}

		inline bool Calendar::MoveByYears(int years) {
			const Date base = appliedSelected_.HasValue() ? appliedSelected_ : DateForCellIndex(0);
			const Date next = ::ui::AddYearsClamped(base, years);
			if (!next.HasValue()) {
				return false;
			}
			if (IsDayEnabled(next)) {
				ApplySelection(next);
			}
			else {
				BeginViewTransition(ViewState{ std::chrono::year_month{ next.ymd.year(), next.ymd.month() }, false });
			}
			return true;
		}

		inline bool Calendar::MoveWeekEdge(bool weekEnd) {
			const Date base = appliedSelected_.HasValue() ? appliedSelected_ : DateForCellIndex(0);
			const Date next = ::ui::AddDays(::ui::WeekStart(base, options_.firstDayOfWeek), weekEnd ? 6 : 0);
			if (!IsDayEnabled(next)) {
				return false;
			}
			ApplySelection(next);
			return true;
		}

		inline bool Calendar::HandleKey(WPARAM key, const KeyModifiers& modifiers) {
			if (current_.monthView) {
				switch (key) {
				case VK_LEFT:
					return MoveByMonths(-1);
				case VK_RIGHT:
					return MoveByMonths(1);
				case VK_UP:
					return MoveByMonths(-3);
				case VK_DOWN:
					return MoveByMonths(3);
				case VK_RETURN: {
					const Date selection = appliedSelected_;
					BeginViewTransition(ViewState{
						selection.HasValue() ? std::chrono::year_month{ selection.ymd.year(), selection.ymd.month() } : current_.month,
						false });
					return true;
				}
				default:
					return false;
				}
			}
			switch (key) {
			case VK_LEFT:
				return MoveSelection(-1);
			case VK_RIGHT:
				return MoveSelection(1);
			case VK_UP:
				return MoveSelection(-7);
			case VK_DOWN:
				return MoveSelection(7);
			case VK_PRIOR:
				return modifiers.shift ? MoveByYears(-1) : MoveByMonths(-1);
			case VK_NEXT:
				return modifiers.shift ? MoveByYears(1) : MoveByMonths(1);
			case VK_HOME:
				return MoveWeekEdge(false);
			case VK_END:
				return MoveWeekEdge(true);
			default:
				return false;
			}
		}

		// ---- 输入 ----
		inline void Calendar::OnPointerDown(D2D1_POINT_2F point) {
			if (!ContainsPoint(point)) {
				return;
			}
			UIComponent::OnPointerDown(point);
			pointerDown_ = true;
			MarkContentChanged();
		}

		inline void Calendar::OnPointerUp(D2D1_POINT_2F point) {
			const bool wasDown = pointerDown_;
			pointerDown_ = false;
			UIComponent::OnPointerUp(point);
			if (!wasDown) {
				return;
			}
			const D2D1_POINT_2F local = LocalPoint(point);
			if (!PointInRect(bounds_, local)) {
				return;
			}
			if (PointInRect(PrevButtonRect(), local)) {
				shiftMonths(-1);
				return;
			}
			if (PointInRect(NextButtonRect(), local)) {
				shiftMonths(1);
				return;
			}
			if (PointInRect(TitleRect(), local)) {
				toggleMonthView();
				return;
			}
			if (current_.monthView) {
				const int cell = MonthCellIndexForPoint(local);
				if (cell < 0) {
					return;
				}
				const int year = static_cast<int>(current_.month.year());
				BeginViewTransition(ViewState{
					std::chrono::year_month{ std::chrono::year{ year }, std::chrono::month{ static_cast<unsigned>(cell + 1) } },
					false });
				return;
			}
			const int cell = CellIndexForPoint(local);
			if (cell < 0) {
				return;
			}
			const Date date = DateForCellIndex(cell);
			if (!IsDayEnabled(date)) {
				return;
			}
			ApplySelection(date);
			onDateActivated_.Emit(appliedSelected_);
		}

		inline void Calendar::OnPointerHover(D2D1_POINT_2F point) {
			const D2D1_POINT_2F local = LocalPoint(point);
			const bool prevHover = PointInRect(PrevButtonRect(), local);
			const bool nextHover = PointInRect(NextButtonRect(), local);
			if (prevHover != hoverPrevButton_) {
				hoverPrevButton_ = prevHover;
				MarkContentChanged();
			}
			if (nextHover != hoverNextButton_) {
				hoverNextButton_ = nextHover;
				MarkContentChanged();
			}
			if (current_.monthView) {
				SetHoveredCell(-1);
				return;
			}
			SetHoveredCell(CellIndexForPoint(local));
		}

		inline CursorKind Calendar::CursorAt(D2D1_POINT_2F point) const {
			const D2D1_POINT_2F local = LocalPoint(point);
			if (PointInRect(PrevButtonRect(), local) || PointInRect(NextButtonRect(), local) || PointInRect(TitleRect(), local)) {
				return CursorKind::Hand;
			}
			if (current_.monthView) {
				return MonthCellIndexForPoint(local) >= 0 ? CursorKind::Hand : CursorKind::Arrow;
			}
			const int cell = CellIndexForPoint(local);
			if (cell < 0) {
				return CursorKind::Arrow;
			}
			return IsDayEnabled(DateForCellIndex(cell)) ? CursorKind::Hand : CursorKind::Arrow;
		}

		// ---- 绘制 ----
		inline IDWriteTextLayout* Calendar::CachedLayout(
			std::unordered_map<std::wstring, ComPtr<IDWriteTextLayout>>& cache,
			const std::wstring& text, float width, float height, bool bold) {
			if (!dwriteFactory_ || !format_) {
				return nullptr;
			}
			auto found = cache.find(text);
			if (found != cache.end()) {
				return found->second.Get();
			}
			IDWriteTextFormat* textFormat = bold ? headerFormat_.Get() : format_.Get();
			if (textFormat == nullptr) {
				textFormat = format_.Get();
			}
			TextStyle style = CaptureTextStyle(textFormat, tokens_.foreground);
			style.horizontalAlign = HorizontalAlign::Center;
			style.verticalAlign = VerticalAlign::Center;
			ComPtr<IDWriteTextLayout> layout = CreateStyledTextLayout(
				dwriteFactory_.Get(), textFormat, text, (std::max)(1.0f, width), (std::max)(1.0f, height), &style);
			auto inserted = cache.emplace(text, layout);
			return inserted.first->second.Get();
		}

		inline IDWriteTextLayout* Calendar::CellLayout(const std::wstring& text) {
			return CachedLayout(cellLayouts_, text, kCellWidth, kCellHeight, false);
		}

		inline IDWriteTextLayout* Calendar::MonthLayout(const std::wstring& text) {
			return CachedLayout(monthLayouts_, text, 7.0f * kCellWidth / 3.0f, 6.0f * kCellHeight / 4.0f, false);
		}

		inline IDWriteTextLayout* Calendar::HeaderLayout(const std::wstring& text) {
			return CachedLayout(headerLayouts_, text, 220.0f, kHeaderHeight, true);
		}

		inline std::wstring Calendar::HeaderText() const {
			if (current_.monthView) {
				return std::format(L"{} 年", static_cast<int>(current_.month.year()));
			}
			return std::format(L"{} 年 {} 月", static_cast<int>(current_.month.year()),
				static_cast<unsigned>(current_.month.month()));
		}

		inline void Calendar::DrawSurface(ID2D1DeviceContext* context) {
			if (!options_.showSurface) {
				return;
			}
			const float alpha = renderOpacity_;
			context->FillRoundedRectangle(D2D1::RoundedRect(bounds_, kSurfaceRadius, kSurfaceRadius),
				PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.popover, alpha));
			context->DrawRoundedRectangle(D2D1::RoundedRect(bounds_, kSurfaceRadius, kSurfaceRadius),
				PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.border, alpha), 1.0f);
		}

		inline void Calendar::DrawChevron(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, bool left,
			float alpha, const D2D1_COLOR_F& color) {
			const float centerX = (rect.left + rect.right) * 0.5f;
			const float centerY = (rect.top + rect.bottom) * 0.5f;
			const float halfWidth = 3.5f;
			const float halfHeight = 5.0f;
			ID2D1SolidColorBrush* brush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, color, alpha);
			if (left) {
				context->DrawLine(D2D1::Point2F(centerX + halfWidth, centerY - halfHeight),
					D2D1::Point2F(centerX - halfWidth, centerY), brush, 1.5f);
				context->DrawLine(D2D1::Point2F(centerX - halfWidth, centerY),
					D2D1::Point2F(centerX + halfWidth, centerY + halfHeight), brush, 1.5f);
			}
			else {
				context->DrawLine(D2D1::Point2F(centerX - halfWidth, centerY - halfHeight),
					D2D1::Point2F(centerX + halfWidth, centerY), brush, 1.5f);
				context->DrawLine(D2D1::Point2F(centerX + halfWidth, centerY),
					D2D1::Point2F(centerX - halfWidth, centerY + halfHeight), brush, 1.5f);
			}
		}

		inline void Calendar::DrawLabel(ID2D1DeviceContext* context, const std::wstring& text,
			const D2D1_RECT_F& rect, const D2D1_COLOR_F& color, float alpha, bool wide, bool bold) {
			if (alpha <= 0.001f) {
				return;
			}
			IDWriteTextLayout* layout = wide ? HeaderLayout(text) : CellLayout(text);
			if (!layout) {
				return;
			}
			(void)bold;
			context->DrawTextLayout(D2D1::Point2F(rect.left, rect.top), layout,
				PrepareSharedBrush(context, SharedBrushSlot::Tertiary, color, alpha),
				D2D1_DRAW_TEXT_OPTIONS_CLIP);
		}

		inline void Calendar::DrawHeader(ID2D1DeviceContext* context, float opacity) {
			const D2D1_RECT_F prev = PrevButtonRect();
			const D2D1_RECT_F next = NextButtonRect();
			// 按钮 hover：背景与箭头同 alpha（R7）。
			if (hoverPrevButton_) {
				context->FillRoundedRectangle(D2D1::RoundedRect(prev, 6.0f, 6.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.accent, 0.9f * opacity));
			}
			if (hoverNextButton_) {
				context->FillRoundedRectangle(D2D1::RoundedRect(next, 6.0f, 6.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.accent, 0.9f * opacity));
			}
			DrawChevron(context, prev, true, opacity, tokens_.foreground);
			DrawChevron(context, next, false, opacity, tokens_.foreground);
			const std::wstring title = HeaderText();
			if (IDWriteTextLayout* layout = HeaderLayout(title)) {
				const D2D1_RECT_F titleRect = TitleRect();
				const float width = (std::min)(layout->GetMaxWidth(), titleRect.right - titleRect.left);
				const float left = titleRect.left + ((titleRect.right - titleRect.left) - width) * 0.5f;
				context->DrawTextLayout(D2D1::Point2F(left, titleRect.top), layout,
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.foreground, opacity),
					D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}
		}

		inline void Calendar::DrawWeekRow(ID2D1DeviceContext* context, float alpha) {
			const std::array<std::wstring, 7>& labels = WeekdayLabels();
			const D2D1_RECT_F row = WeekRowRect();
			for (int column = 0; column < 7; ++column) {
				const int encoding = options_.firstDayOfWeek == FirstDayOfWeek::Monday ? (column + 1) % 7 : column;
				const D2D1_RECT_F cell = D2D1::RectF(row.left + static_cast<float>(column) * kCellWidth, row.top,
					row.left + static_cast<float>(column + 1) * kCellWidth, row.bottom);
				DrawLabel(context, labels[static_cast<size_t>(encoding)], cell, tokens_.mutedForeground,
					alpha * 0.9f, false, false);
			}
		}

		inline void Calendar::DrawDayCells(ID2D1DeviceContext* context, const ViewState& view, float alpha) {
			const bool isCurrentView = view.month == current_.month && view.monthView == current_.monthView;
			const Date selectedDate = appliedSelected_;
			const Date todayDate = ::ui::Today();
			const float selectIn = isCurrentView ? AnimationSlotValue(L"selectIn", 1.0f) : 0.0f;
			const float selectOut = isCurrentView ? AnimationSlotValue(L"selectOut", 0.0f) : 0.0f;
			const float hoverIn = isCurrentView ? AnimationSlotValue(L"hoverIn", 0.0f) : 0.0f;
			const float hoverOut = isCurrentView ? AnimationSlotValue(L"hoverOut", 0.0f) : 0.0f;
			const Date first = FirstGridDate(view.month);

			for (int index = 0; index < kDayCellCount; ++index) {
				const Date cellDate = ::ui::AddDays(first, index);
				const D2D1_RECT_F cell = CellRect(index);
				const D2D1_RECT_F highlight = Inset(cell, 1.5f);
				const bool inMonth = cellDate.HasValue()
					&& cellDate.ymd.year() == view.month.year()
					&& cellDate.ymd.month() == view.month.month();
				const bool enabledDay = IsDayEnabled(cellDate);
				const bool isSelected = selectedDate.HasValue() && SameDay(cellDate, selectedDate);
				const bool wasSelected = previousSelected_.has_value() && SameDay(cellDate, *previousSelected_)
					&& !isSelected;

				if (isSelected && selectIn > 0.001f) {
					context->FillRoundedRectangle(D2D1::RoundedRect(highlight, 6.0f, 6.0f),
						PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.primary, alpha * selectIn));
				}
				if (wasSelected && selectOut > 0.001f) {
					context->FillRoundedRectangle(D2D1::RoundedRect(highlight, 6.0f, 6.0f),
						PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.primary, alpha * selectOut));
				}
				if (hoveredCell_ == index && enabledDay && !isSelected && hoverIn > 0.001f) {
					context->FillRoundedRectangle(D2D1::RoundedRect(highlight, 6.0f, 6.0f),
						PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.accent, alpha * hoverIn));
				}
				if (previousHoveredCell_ == index && hoveredCell_ != index && hoverOut > 0.001f) {
					context->FillRoundedRectangle(D2D1::RoundedRect(highlight, 6.0f, 6.0f),
						PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.accent, alpha * hoverOut));
				}
				const bool isToday = SameDay(cellDate, todayDate);
				if (isToday && !isSelected) {
					// 今天：muted 底 + primary 描边（不改变布局，仅视觉）。
					context->FillRoundedRectangle(D2D1::RoundedRect(highlight, 6.0f, 6.0f),
						PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.muted, alpha * 0.85f));
					context->DrawRoundedRectangle(D2D1::RoundedRect(highlight, 6.0f, 6.0f),
						PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.primary, alpha * 0.55f), 1.0f);
				}

				D2D1_COLOR_F textColor = tokens_.foreground;
				float textAlpha = alpha * (inMonth ? 1.0f : 0.35f);
				if (isSelected) {
					textColor = tokens_.primaryForeground;
				}
				else if (!enabledDay) {
					textColor = tokens_.mutedForeground;
					textAlpha = alpha * 0.35f;
				}
				DrawLabel(context, DayNumberText(static_cast<unsigned>(cellDate.ymd.day())), cell,
					textColor, textAlpha, false, false);
			}

			if (options_.showWeekNumbers) {
				for (int rowIndex = 0; rowIndex < 6; ++rowIndex) {
					const D2D1_RECT_F weekCell = D2D1::RectF(bounds_.left + kPadX - 2.0f,
						GridTop() + static_cast<float>(rowIndex) * kCellHeight,
						bounds_.left + kPadX + kWeekColumnWidth - 4.0f,
						GridTop() + static_cast<float>(rowIndex + 1) * kCellHeight);
					const Date weekDate = ::ui::AddDays(first, rowIndex * 7);
					DrawLabel(context, DayNumberText(static_cast<unsigned>(IsoWeekNumber(weekDate))), weekCell,
						tokens_.mutedForeground, alpha * 0.65f, false, false);
				}
			}
		}

		inline void Calendar::DrawMonthCells(ID2D1DeviceContext* context, const ViewState& view, float alpha) {
			const bool isCurrentView = view.month == current_.month && view.monthView == current_.monthView;
			const int selectedMonth = appliedSelected_.HasValue()
				? static_cast<int>(static_cast<unsigned>(appliedSelected_.ymd.month())) : 0;
			const bool selectedIsCurrentYear = appliedSelected_.HasValue()
				&& appliedSelected_.ymd.year() == view.month.year();
			for (int index = 0; index < kMonthCellCount; ++index) {
				const D2D1_RECT_F cell = MonthCellRect(index);
				const D2D1_RECT_F highlight = Inset(cell, 2.0f);
				const bool isSelected = isCurrentView && selectedIsCurrentYear && selectedMonth == index + 1;
				if (isSelected) {
					const float progress = AnimationSlotValue(L"selectIn", 1.0f);
					context->FillRoundedRectangle(D2D1::RoundedRect(highlight, 6.0f, 6.0f),
						PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.primary, alpha * progress));
				}
				const D2D1_COLOR_F color = isSelected ? tokens_.primaryForeground : tokens_.foreground;
				DrawLabel(context, MonthLabels()[static_cast<size_t>(index)], cell, color, alpha * 0.95f, false, false);
			}
		}

		inline void Calendar::DrawView(ID2D1DeviceContext* context, const ViewState& view, float alpha) {
			if (alpha <= 0.001f) {
				return;
			}
			if (view.monthView) {
				DrawMonthCells(context, view, alpha);
				return;
			}
			DrawWeekRow(context, alpha);
			DrawDayCells(context, view, alpha);
		}

		inline void Calendar::Render(ID2D1DeviceContext* context) {
			if (!context) {
				return;
			}
			if (bounds_.right - bounds_.left <= 1.0f || bounds_.bottom - bounds_.top <= 1.0f) {
				return;
			}
			DrawSurface(context);
			const float opacity = renderOpacity_;
			const float fade = MonthFade();
			if (fade > 0.001f && previous_.has_value()) {
				DrawView(context, *previous_, fade * opacity);
				DrawView(context, current_, (1.0f - fade) * opacity);
			}
			else {
				DrawView(context, current_, opacity);
			}
			DrawHeader(context, opacity);
			const float focus = FocusProgress();
			if (focus > 0.01f) {
				context->DrawRoundedRectangle(D2D1::RoundedRect(Inset(bounds_, 1.0f), kSurfaceRadius, kSurfaceRadius),
					PrepareSharedBrush(context, SharedBrushSlot::Tertiary, tokens_.ring, focus * opacity), 1.5f);
			}
		}

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_INPUTS_CALENDAR_HPP
