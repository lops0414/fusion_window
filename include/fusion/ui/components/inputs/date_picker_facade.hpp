#ifndef FUSION_UI_COMPONENTS_INPUTS_DATE_PICKER_FACADE_HPP
#define FUSION_UI_COMPONENTS_INPUTS_DATE_PICKER_FACADE_HPP

// R17.4：`ui::DatePicker` 公开 facade（构造即 Container::Add<ui::DatePicker>(...)）。
//
//   auto& dp = root.Add<ui::DatePicker>({ .mode = ui::DatePickerMode::Date,
//                                          .min = ui::MakeDate(2026, 1, 10),
//                                          .max = ui::MakeDate(2026, 3, 20),
//                                          .firstDayOfWeek = ui::FirstDayOfWeek::Monday });
//   dp.date = ui::MakeDate(2026, 3, 15);
//   dp.Open();
//   auto conn = dp.OnDateChanged([](const ui::Date& value) { /* ... */ });
//   dp.Close();
//
// 状态一律 Property（R4）：date / monthView（弹层日历的日/月视图）/ displayText（只读）。
// 动作带括号：Open / Close / commitEdit / openToday / clearValue。
// 实现是 `fusion::ui::detail::DatePicker`（内嵌 detail::Calendar）。
//
// 弹层 lane（R17.4 / R7）：把 facade 放进 `ui::Overlay`、给显式 bounds 并置
// `dp.popupLane = true`，弹层就会在诊断浮层之后绘制（压诊断）。不置 popupLane 也能用，
// 只是弹层画在诊断浮层下面。
//
// 生命周期：Run() 之后 facade 不再持有组件（ReleaseComponent 已交给宿主），
// 所有方法都通过 component_（Raw()）访问底层组件。

#include "fusion/ui/components/inputs/date_picker.hpp"
#include "fusion/ui/api/widgets.hpp"

#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace ui {

	using DatePickerMode = fusion::ui::detail::DatePickerMode;
	using DatePickerOptions = fusion::ui::detail::DatePickerOptions;

	class DatePicker final : public WidgetFacade {
	public:
		using Options = DatePickerOptions;

		DatePicker(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::DatePicker>(
				  options_,
				  context.dwriteFactory,
				  MakeFormat(context, false),
				  MakeFormat(context, true),
				  MakeFormat(context, false),
				  context.tokens)) {
			component_ = widget_.get();
			InitPreferredHeight(context, context.tokens.controlHeight > 0.0f ? context.tokens.controlHeight : 36.0f);
			preferredWidth = 240.0f;
			requestRedraw_ = context.requestRedraw;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		// ---- 动作（带括号）----
		void Open() {
			if (auto* widget = Raw()) {
				widget->Open();
			}
		}
		void Close() {
			if (auto* widget = Raw()) {
				widget->Close();
			}
		}
		void commitEdit() {
			if (auto* widget = Raw()) {
				widget->commitEdit();
			}
		}
		void openToday() {
			if (auto* widget = Raw()) {
				widget->openToday();
			}
		}
		void clearValue() {
			if (auto* widget = Raw()) {
				widget->clearValue();
			}
		}

		Connection OnDateChanged(std::function<void(const Date&)> callback) {
			auto* widget = Raw();
			return widget != nullptr ? widget->OnDateChanged(std::move(callback)) : Connection{};
		}

		// ---- 公共状态（Property，R4）----
		Property<Date> date = Property<Date>(
			[this] { const auto* widget = Raw(); return widget ? widget->Value() : Date{}; },
			[this](const Date& next) {
				if (auto* widget = Raw()) {
					widget->date = next;
					if (requestRedraw_) {
						requestRedraw_();
					}
				}
			});

		// 弹层日历的日/月视图（false = 6×7 日网格，true = 4×3 月网格）。
		Property<bool> monthView = Property<bool>(
			[this] { const auto* widget = Raw(); return widget ? widget->CalendarComponent().monthView.Get() : false; },
			[this](bool next) {
				if (auto* widget = Raw()) {
					widget->CalendarComponent().monthView = next;
					if (requestRedraw_) {
						requestRedraw_();
					}
				}
			});

		// 只读：输入框当前显示文本（编辑中是缓冲区原文）。
		Property<std::wstring> displayText = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->DisplayText() : std::wstring{}; });

		// 只读：弹层是否打开。
		Property<bool> isOpen = Property<bool>(
			[this] { const auto* widget = Raw(); return widget ? widget->IsOpen() : false; });

	private:
		fusion::ui::detail::DatePicker* Raw() const {
			return static_cast<fusion::ui::detail::DatePicker*>(component_);
		}

		static Microsoft::WRL::ComPtr<IDWriteTextFormat> MakeFormat(const detail::WidgetContext& context, bool bold) {
			const fusion::ui::FontSpec spec = detail::MakeWidgetFontSpec(context, fusion::ui::FontSpec{},
				context.tokens.fontSm > 0.0f ? context.tokens.fontSm : 14.0f, bold, false, std::wstring{});
			return detail::CreateWidgetTextFormat(context, spec,
				DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::DatePicker> widget_;
		std::function<void()> requestRedraw_;
	};

} // namespace ui

#endif  // FUSION_UI_COMPONENTS_INPUTS_DATE_PICKER_FACADE_HPP
