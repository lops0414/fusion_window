#ifndef FUSION_UI_COMPONENTS_INPUTS_COLOR_PICKER_FACADE_HPP
#define FUSION_UI_COMPONENTS_INPUTS_COLOR_PICKER_FACADE_HPP

// R17.5：`ui::ColorPicker` 公开 facade（构造即 Container::Add<ui::ColorPicker>(...)）。
//
//   auto& cp = root.Add<ui::ColorPicker>(ui::ColorPickerOptions{
//       .mode = ui::ColorMode::Both, .alpha = true, .showRecent = true });
//   cp.color = ui::rgb(0xC42B1C);
//   auto conn = cp.OnColorChanged([](const ui::ColorF& value) { /* ... */ });
//   cp.Open();
//   cp.AddRecentColor(ui::rgba(0xFFC42B1C));
//   const auto recent = cp.RecentColors();   // 最新在前，最多 8
//   cp.Close();
//
// 状态一律 Property（R4）：color / mode / isOpen（只读）/ recentCount（只读）。
// 动作带括号：Open / Close / AddRecentColor / commitHex / cycleFocus。
// 实现是 `fusion::ui::detail::ColorPicker`（色块 + SV + 色相/alpha 滑块 + hex + 最近色）。
//
// 弹层 lane（R17.5 / R7）：把 facade 放进 `ui::Overlay`、给显式 bounds 并置
// `cp.popupLane = true`，弹层就会在诊断浮层之后绘制（压诊断）。不置 popupLane 也能用，
// 只是弹层画在诊断浮层下面。
//
// 生命周期：Run() 之后 facade 不再持有组件（ReleaseComponent 已交给宿主），
// 所有方法都通过 component_（Raw()）访问底层组件。

#include "fusion/ui/components/inputs/color_picker.hpp"
#include "fusion/ui/api/widgets.hpp"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ui {

	using ColorMode = fusion::ui::detail::ColorMode;
	using ColorPickerOptions = fusion::ui::detail::ColorPickerOptions;
	using ColorPickerPart = fusion::ui::detail::ColorPickerPart;

	class ColorPicker final : public WidgetFacade {
	public:
		using Options = ColorPickerOptions;

		ColorPicker(const detail::WidgetContext& context, Options options)
			: options_(options),
			  widget_(std::make_unique<fusion::ui::detail::ColorPicker>(
				  options_,
				  context.dwriteFactory,
				  MakeFormat(context, false),
				  MakeFormat(context, true),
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
		void AddRecentColor(const ColorF& value) {
			if (auto* widget = Raw()) {
				widget->AddRecentColor(value);
			}
		}
		void commitHex() {
			if (auto* widget = Raw()) {
				widget->commitHex();
			}
		}
		void cycleFocus() {
			if (auto* widget = Raw()) {
				widget->cycleFocus();
			}
		}

		[[nodiscard]] std::vector<ColorF> RecentColors() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->RecentColors() : std::vector<ColorF>{};
		}

		Connection OnColorChanged(std::function<void(const ColorF&)> callback) {
			auto* widget = Raw();
			return widget != nullptr ? widget->OnColorChanged(std::move(callback)) : Connection{};
		}

		// ---- 公共状态（Property，R4）----
		Property<ColorF> color = Property<ColorF>(
			[this] { const auto* widget = Raw(); return widget ? widget->Value() : ColorF{}; },
			[this](const ColorF& next) {
				if (auto* widget = Raw()) {
					widget->color = next;
					if (requestRedraw_) {
						requestRedraw_();
					}
				}
			});

		Property<ColorMode> mode = Property<ColorMode>(
			[this] { const auto* widget = Raw(); return widget ? widget->mode.Get() : ColorMode::Both; },
			[this](const ColorMode& next) {
				if (auto* widget = Raw()) {
					widget->mode = next;
					if (requestRedraw_) {
						requestRedraw_();
					}
				}
			});

		// 只读：弹层是否打开。
		Property<bool> isOpen = Property<bool>(
			[this] { const auto* widget = Raw(); return widget ? widget->IsOpen() : false; });

		// 只读：最近色个数。
		Property<int> recentCount = Property<int>(
			[this] { const auto* widget = Raw(); return widget ? static_cast<int>(widget->RecentCountForTest()) : 0; });

	private:
		fusion::ui::detail::ColorPicker* Raw() const {
			return static_cast<fusion::ui::detail::ColorPicker*>(component_);
		}

		static Microsoft::WRL::ComPtr<IDWriteTextFormat> MakeFormat(const detail::WidgetContext& context, bool compact) {
			const float size = compact
				? (context.tokens.fontXs > 0.0f ? context.tokens.fontXs : 12.0f)
				: (context.tokens.fontSm > 0.0f ? context.tokens.fontSm : 14.0f);
			const fusion::ui::FontSpec spec = detail::MakeWidgetFontSpec(context, fusion::ui::FontSpec{},
				size, false, false, std::wstring{});
			return detail::CreateWidgetTextFormat(context, spec,
				DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::ColorPicker> widget_;
		std::function<void()> requestRedraw_;
	};

} // namespace ui

#endif  // FUSION_UI_COMPONENTS_INPUTS_COLOR_PICKER_FACADE_HPP
