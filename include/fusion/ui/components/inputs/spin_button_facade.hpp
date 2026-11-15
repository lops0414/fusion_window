#ifndef FUSION_UI_COMPONENTS_INPUTS_SPIN_BUTTON_FACADE_HPP
#define FUSION_UI_COMPONENTS_INPUTS_SPIN_BUTTON_FACADE_HPP

// R17.3：`ui::SpinButton` 公开 facade（构造即 Container::Add<ui::SpinButton>(...)）。
//
//   auto& spin = root.Add<ui::SpinButton>({ .min = 0.0, .max = 100.0, .step = 1.0,
//                                          .value = 0.0, .decimals = 0, .wrap = false });
//   spin.value = 5.0;
//   auto conn = spin.OnValueChanged([](double value) { /* ... */ });
//   spin.stepUp();
//
// 状态一律 Property（R4）：value / options / displayText（只读）。
// 动作带括号：stepUp / stepDown / commitEdit。
// 实现是 `fusion::ui::detail::SpinButton`（内嵌 detail::TextInput + 两枚 20×18 按钮）。

#include "fusion/ui/components/inputs/spin_button.hpp"
#include "fusion/ui/api/widgets.hpp"

#include <memory>
#include <string>
#include <utility>

namespace ui {

	using fusion::ui::detail::SpinButtonOptions;

	class SpinButton final : public WidgetFacade {
	public:
		using Options = SpinButtonOptions;

		SpinButton(const detail::WidgetContext& context, Options options)
			: options_(options),
			  widget_(std::make_unique<fusion::ui::detail::SpinButton>(
				  options_,
				  MakeEditor(context, options_),
				  context.dwriteFactory,
				  MakeFormat(context),
				  context.d2dFactory,
				  context.tokens.background,
				  context.tokens.muted,
				  context.tokens.border,
				  context.tokens.foreground,
				  context.tokens.mutedForeground,
				  context.tokens.accent,
				  context.tokens.ring)) {
			component_ = widget_.get();
			InitPreferredHeight(context, context.tokens.controlHeight > 0.0f ? context.tokens.controlHeight : 36.0f);
			preferredWidth = 140.0f;
			requestRedraw_ = context.requestRedraw;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		// ---- 动作（带括号）----
		void stepUp() {
			if (auto* widget = Raw()) {
				widget->stepUp();
			}
		}
		void stepDown() {
			if (auto* widget = Raw()) {
				widget->stepDown();
			}
		}
		void commitEdit() {
			if (auto* widget = Raw()) {
				widget->commitEdit();
			}
		}

		Connection OnValueChanged(std::function<void(double)> callback) {
			auto* widget = Raw();
			return widget != nullptr ? widget->OnValueChanged(std::move(callback)) : Connection{};
		}

		// ---- 公共状态（Property，R4）----
		Property<double> value = Property<double>(
			[this] { const auto* widget = Raw(); return widget ? widget->Value() : 0.0; },
			[this](const double& next) {
				if (auto* widget = Raw()) {
					widget->value = next;
					if (requestRedraw_) {
						requestRedraw_();
					}
				}
			});

		Property<Options> options = Property<Options>(
			[this] { const auto* widget = Raw(); return widget ? widget->OptionsValue() : options_; },
			[this](const Options& next) {
				options_ = next;
				if (auto* widget = Raw()) {
					widget->ApplyOptions(next);
					if (requestRedraw_) {
						requestRedraw_();
					}
				}
			});

		// 只读：当前显示文本（未聚焦 = 格式化值；聚焦 = 编辑缓冲区）。
		Property<std::wstring> displayText = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->DisplayText() : std::wstring{}; });

	private:
		fusion::ui::detail::SpinButton* Raw() const {
			return static_cast<fusion::ui::detail::SpinButton*>(component_);
		}

		static Microsoft::WRL::ComPtr<IDWriteTextFormat> MakeFormat(const detail::WidgetContext& context) {
			const fusion::ui::FontSpec spec = detail::MakeWidgetFontSpec(context, fusion::ui::FontSpec{},
				context.tokens.fontSm > 0.0f ? context.tokens.fontSm : 14.0f, false, false, std::wstring{});
			return detail::CreateWidgetTextFormat(context, spec,
				DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP);
		}

		static std::unique_ptr<fusion::ui::detail::TextInput> MakeEditor(const detail::WidgetContext& context, const Options& options) {
			const fusion::ui::FontSpec spec = detail::MakeWidgetFontSpec(context, fusion::ui::FontSpec{},
				context.tokens.fontSm > 0.0f ? context.tokens.fontSm : 14.0f, false, false, std::wstring{});
			auto format = detail::CreateWidgetTextFormat(context, spec,
				DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP);
			return std::make_unique<fusion::ui::detail::TextInput>(
				std::wstring{}, std::wstring{}, fusion::ui::detail::FormatSpinValue(options, options.value),
				context.dwriteFactory, std::move(format),
				context.tokens.background, context.tokens.border, context.tokens.foreground,
				context.tokens.mutedForeground, context.tokens.primary,
				/*multiline=*/false,
				[](const fusion::ui::TextChange&) {});
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::SpinButton> widget_;
		std::function<void()> requestRedraw_;
	};

} // namespace ui

#endif  // FUSION_UI_COMPONENTS_INPUTS_SPIN_BUTTON_FACADE_HPP
