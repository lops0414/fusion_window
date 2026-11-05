#pragma once

// 默认演示场景（sample scene）。
//
// 刻意不进 ui/native_ui.hpp：库本体是可复用的控件与宿主，只有 demo 应用
// 需要这套具体场景。消费方（例如 ui_gallery）不应该被迫编译这些控件组合。

#include "ui/core/host.hpp"
#include "utils/console.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace fusion::ui {

	class DefaultUiHost final : public UiHost {
	public:
		DefaultUiHost(GraphicsContext graphics, HostCallbacks callbacks)
			: UiHost(std::move(graphics), std::move(callbacks)) {
			InitializeScene();
		}

	protected:
		void BuildScene() override {
			BuildDefaultScene();
		}
		void BuildDefaultScene() {
			layout_ = std::make_unique<VerticalStackLayout>(24.0f, 8.0f);
			ClearSceneComponents();
			leftLayoutOrder_.clear();
			rightLayoutOrder_.clear();
			focusOrder_.clear();

			const auto panelColor = detail::MakeColor(0.988f, 0.988f, 0.992f, 0.98f);
			const auto outlineColor = detail::MakeColor(0.89f, 0.89f, 0.91f, 1.0f);
			const auto accentColor = detail::MakeColor(0.106f, 0.165f, 0.325f, 1.0f);
			const auto accentSoftColor = detail::MakeColor(0.106f, 0.165f, 0.325f, 0.14f);
			const auto textColor = detail::MakeColor(0.09f, 0.09f, 0.11f, 1.0f);
			const auto mutedTextColor = detail::MakeColor(0.45f, 0.45f, 0.50f, 1.0f);
			const auto surfaceColor = detail::MakeColor(1.0f, 1.0f, 1.0f, 1.0f);
			const auto surfaceAltColor = detail::MakeColor(0.964f, 0.965f, 0.973f, 1.0f);
			const auto primaryColor = detail::MakeColor(0.09f, 0.09f, 0.11f, 1.0f);

			auto selectedAimStyle = std::make_shared<Property<int>>(0);

			auto leftCard = std::make_unique<CardSurface>(panelColor, outlineColor, accentColor, accentSoftColor);
			leftCard->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth, 540.0f);
			leftCard->zIndex = 0;
			leftCard_ = leftCard.get();
			components_.push_back(std::move(leftCard));

			auto rightCard = std::make_unique<CardSurface>(panelColor, outlineColor, accentColor, accentSoftColor);
			rightCard->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth, 540.0f);
			rightCard->zIndex = 0;
			rightCard_ = rightCard.get();
			components_.push_back(std::move(rightCard));

			auto title = std::make_unique<TextBlock>(L"Command Surface", graphics_.dwriteFactory, titleFormat_, textColor);
			title->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 34.0f);
			title->zIndex = 1;
			leftLayoutOrder_.push_back(title.get());
			components_.push_back(std::move(title));

			auto subtitle = std::make_unique<TextBlock>(L"Radix / shadcn inspired tokens, focus rings, clipped surfaces and composite widgets.", graphics_.dwriteFactory, captionFormat_, mutedTextColor);
			subtitle->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 32.0f);
			subtitle->zIndex = 1;
			subtitle->styledRanges = {
				StyledTextRange{ 0, 16, TextStyle{.fontFamily = L"Segoe UI", .fontSize = 12.0f, .weight = DWRITE_FONT_WEIGHT_SEMI_BOLD, .style = DWRITE_FONT_STYLE_NORMAL, .stretch = DWRITE_FONT_STRETCH_NORMAL, .color = detail::MakeColor(0.45f, 0.45f, 0.50f, 1.0f), .underline = false, .strikethrough = false, .horizontalAlign = HorizontalAlign::Left, .verticalAlign = VerticalAlign::Top, .locale = L"en-us" } },
				StyledTextRange{ 17, 7, TextStyle{.fontFamily = L"Segoe UI", .fontSize = 12.0f, .weight = DWRITE_FONT_WEIGHT_NORMAL, .style = DWRITE_FONT_STYLE_ITALIC, .stretch = DWRITE_FONT_STRETCH_NORMAL, .color = detail::MakeColor(0.45f, 0.45f, 0.50f, 1.0f), .underline = true, .strikethrough = false, .horizontalAlign = HorizontalAlign::Left, .verticalAlign = VerticalAlign::Top, .locale = L"en-us" } }
				};
			leftLayoutOrder_.push_back(subtitle.get());
			components_.push_back(std::move(subtitle));

			auto preview = std::make_unique<ImageFrame>(outlineColor, accentColor, surfaceAltColor);
			preview->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 110.0f);
			preview->zIndex = 1;
			preview_ = preview.get();
			leftLayoutOrder_.push_back(preview.get());
			components_.push_back(std::move(preview));

			auto previewButton = std::make_unique<ImageButton>(L"Open Preview", graphics_.dwriteFactory, buttonFormat_, surfaceColor, accentColor, outlineColor, textColor, [this]() {
				UpdateStatus(L"Image button activated from the header-only UI host.");
				});
			previewButton->horizontalAlign = HorizontalAlign::Left;
			previewButton->verticalAlign = VerticalAlign::Center;
			previewButton->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 46.0f);
			previewButton->zIndex = 3;
			focusOrder_.push_back(previewButton.get());
			leftLayoutOrder_.push_back(previewButton.get());
			components_.push_back(std::move(previewButton));

			auto resetButton = std::make_unique<Button>(L"Reset Canvas", graphics_.dwriteFactory, buttonFormat_, primaryColor, surfaceAltColor, outlineColor, surfaceColor, [this]() {
				if (callbacks_.onResetCanvas) {
					callbacks_.onResetCanvas();
				}
				UpdateStatus(L"Reset requested from the native UI layer.");
				}, true);
			resetButton->horizontalAlign = HorizontalAlign::Center;
			resetButton->verticalAlign = VerticalAlign::Center;
			resetButton->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, detail::kControlHeight);
			resetButton->zIndex = 3;
			focusOrder_.push_back(resetButton.get());
			leftLayoutOrder_.push_back(resetButton.get());
			components_.push_back(std::move(resetButton));

			auto checkbox = std::make_unique<Checkbox>(L"Mirror show-grid state", graphics_.dwriteFactory, bodyFormat_, surfaceColor, accentColor, textColor, outlineColor, true, [this](bool checked) {
				if (callbacks_.onGridChanged) {
					callbacks_.onGridChanged(checked);
				}
				UpdateStatus(checked ? L"Grid enabled from checkbox." : L"Grid disabled from checkbox.");
				});
			checkbox->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, detail::kControlHeight);
			checkbox->zIndex = 3;
			focusOrder_.push_back(checkbox.get());
			leftLayoutOrder_.push_back(checkbox.get());
			components_.push_back(std::move(checkbox));

			auto radio0 = std::make_unique<RadioButton>(L"Aim style 0: ring", graphics_.dwriteFactory, bodyFormat_, surfaceColor, accentColor, textColor, outlineColor, selectedAimStyle, 0, [this](int value) {
				if (callbacks_.onAimStyleChanged) callbacks_.onAimStyleChanged(value);
				UpdateStatus(L"Aim style switched to ring mode.");
				});
			radio0->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, detail::kControlHeight);
			radio0->zIndex = 3;
			focusOrder_.push_back(radio0.get());
			leftLayoutOrder_.push_back(radio0.get());
			components_.push_back(std::move(radio0));

			auto radio1 = std::make_unique<RadioButton>(L"Aim style 1: dot", graphics_.dwriteFactory, bodyFormat_, surfaceColor, accentColor, textColor, outlineColor, selectedAimStyle, 1, [this](int value) {
				if (callbacks_.onAimStyleChanged) callbacks_.onAimStyleChanged(value);
				UpdateStatus(L"Aim style switched to dot mode.");
				});
			radio1->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, detail::kControlHeight);
			radio1->zIndex = 3;
			focusOrder_.push_back(radio1.get());
			leftLayoutOrder_.push_back(radio1.get());
			components_.push_back(std::move(radio1));

			auto radio2 = std::make_unique<RadioButton>(L"Aim style 2: triangle", graphics_.dwriteFactory, bodyFormat_, surfaceColor, accentColor, textColor, outlineColor, selectedAimStyle, 2, [this](int value) {
				if (callbacks_.onAimStyleChanged) callbacks_.onAimStyleChanged(value);
				UpdateStatus(L"Aim style switched to triangle mode.");
				});
			radio2->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, detail::kControlHeight);
			radio2->zIndex = 3;
			focusOrder_.push_back(radio2.get());
			leftLayoutOrder_.push_back(radio2.get());
			components_.push_back(std::move(radio2));

			auto slider = std::make_unique<Slider>(L"Aim radius", graphics_.dwriteFactory, captionFormat_, surfaceAltColor, accentColor, textColor, outlineColor, 0.2f, [this](float value) {
				if (callbacks_.onAimRadiusChanged) callbacks_.onAimRadiusChanged(5.0f + value * 75.0f);
				std::wstringstream ss;
				ss << L"Aim radius updated to " << static_cast<int>(5.0f + value * 75.0f) << L" px.";
				UpdateStatus(ss.str());
				});
			slider->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 40.0f);
			slider->zIndex = 3;
			focusOrder_.push_back(slider.get());
			leftLayoutOrder_.push_back(slider.get());
			components_.push_back(std::move(slider));

			auto progress = std::make_unique<ProgressBar>(L"UIAnimation bridge", graphics_.dwriteFactory, captionFormat_, surfaceAltColor, accentColor, textColor, &progressAnimation_);
			progress->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 40.0f);
			progress->zIndex = 3;
			progressBar_ = progress.get();
			leftLayoutOrder_.push_back(progress.get());
			components_.push_back(std::move(progress));

			auto layoutFamilyTitle = std::make_unique<TextBlock>(L"Layout family: left / center / right + x,y,parent", graphics_.dwriteFactory, captionFormat_, mutedTextColor);
			layoutFamilyTitle->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 24.0f);
			layoutFamilyTitle->zIndex = 3;
			leftLayoutOrder_.push_back(layoutFamilyTitle.get());
			components_.push_back(std::move(layoutFamilyTitle));

			auto leftAlignedButton = std::make_unique<Button>(L"Left aligned", graphics_.dwriteFactory, bodyFormat_, primaryColor, surfaceAltColor, outlineColor, surfaceColor, [this]() {
				UpdateStatus(L"Layout demo: left alignment.");
				}, true);
			leftAlignedButton->bounds = D2D1::RectF(0.0f, 0.0f, 162.0f, 30.0f);
			leftAlignedButton->layoutHorizontalAlign = LayoutHorizontalAlign::Left;
			leftAlignedButton->x = 9999.0f;
			leftAlignedButton->y = 9999.0f;
			leftAlignedButton->zIndex = 3;
			leftLayoutOrder_.push_back(leftAlignedButton.get());
			components_.push_back(std::move(leftAlignedButton));

			auto centerAlignedButton = std::make_unique<Button>(L"Center aligned", graphics_.dwriteFactory, bodyFormat_, primaryColor, surfaceAltColor, outlineColor, surfaceColor, [this]() {
				UpdateStatus(L"Layout demo: center alignment.");
				}, true);
			centerAlignedButton->bounds = D2D1::RectF(0.0f, 0.0f, 162.0f, 30.0f);
			centerAlignedButton->layoutHorizontalAlign = LayoutHorizontalAlign::Center;
			centerAlignedButton->x = -9999.0f;
			centerAlignedButton->y = -9999.0f;
			centerAlignedButton->zIndex = 3;
			leftLayoutOrder_.push_back(centerAlignedButton.get());
			components_.push_back(std::move(centerAlignedButton));

			auto rightAlignedButton = std::make_unique<Button>(L"Right aligned", graphics_.dwriteFactory, bodyFormat_, primaryColor, surfaceAltColor, outlineColor, surfaceColor, [this]() {
				UpdateStatus(L"Layout demo: right alignment.");
				}, true);
			rightAlignedButton->bounds = D2D1::RectF(0.0f, 0.0f, 162.0f, 30.0f);
			rightAlignedButton->layoutHorizontalAlign = LayoutHorizontalAlign::Right;
			rightAlignedButton->zIndex = 3;
			leftLayoutOrder_.push_back(rightAlignedButton.get());
			components_.push_back(std::move(rightAlignedButton));

			auto xyParentBadge = std::make_unique<TextBlock>(L"x/y + parent (clipped by parent)", graphics_.dwriteFactory, captionFormat_, detail::MakeColor(0.30f, 0.30f, 0.36f, 1.0f));
			xyParentBadge->bounds = D2D1::RectF(0.0f, 0.0f, 220.0f, 22.0f);
			xyParentBadge->zIndex = 3;
			xyParentBadge->layoutHorizontalAlign = LayoutHorizontalAlign::Left;
			xyParentBadge_ = xyParentBadge.get();
			rightLayoutOrder_.push_back(xyParentBadge_);
			components_.push_back(std::move(xyParentBadge));

			auto singleInput = std::make_unique<TextInput>(L"Single-line input", L"Type a command...", L"draw hitmarker", graphics_.dwriteFactory, fieldFormat_, surfaceColor, outlineColor, textColor, mutedTextColor, accentColor, false, [this](std::wstring_view value) {
				std::wstring status = L"Single-line input: ";
				status.append(value.substr(0, 64));
				UpdateStatus(status);
				});
			singleInput->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 60.0f);
			singleInput->zIndex = 3;
			singleInput_ = singleInput.get();
			focusOrder_.push_back(singleInput_);
			rightLayoutOrder_.push_back(singleInput_);
			components_.push_back(std::move(singleInput));

			auto multiInput = std::make_unique<TextInput>(L"Multiline editor", L"Notes...", L"Header-only migration complete.\nNext: richer text selection and IME support.", graphics_.dwriteFactory, fieldFormat_, surfaceColor, outlineColor, textColor, mutedTextColor, accentColor, true, [this](std::wstring_view) {
				UpdateStatus(L"Multiline editor changed.");
				});
			multiInput->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 118.0f);
			multiInput->zIndex = 3;
			multiInput_ = multiInput.get();
			focusOrder_.push_back(multiInput_);
			rightLayoutOrder_.push_back(multiInput_);
			components_.push_back(std::move(multiInput));

			// 测试专用：FUSION_TSF_SELFTEST_LOG 指向文件时，场景构建完立刻跑一遍 TSF 合成
			// 状态机自检（正常上屏 / Esc 取消 / 两个输入框隔离）。没有 TSF 输入法的机器上
			// TextService::Store() 是空的，探针消息进不到输入框，只有这里能覆盖同一段产品代码。
			if (const wchar_t* tsfSelftestLog = _wgetenv(L"FUSION_TSF_SELFTEST_LOG"); tsfSelftestLog && *tsfSelftestLog) {
				static std::ofstream stream{ std::filesystem::path(tsfSelftestLog) };
				multiInput_->SelftestTsfCompositionState();
				utils::console(stream, "tsf-selftest: composition lifecycle ok (start/end tracked, cancel keeps undo stack clean, two inputs isolated)\n");
			}

			auto listBox = std::make_unique<ListBox>(std::vector<std::wstring>{ L"Aster", L"Beryl", L"Cinder", L"Delta", L"Ember", L"Flint", L"Grove", L"Halo", L"Iris", L"Juniper", L"Kite", L"Lumen" }, graphics_.dwriteFactory, bodyFormat_, surfaceColor, accentColor, outlineColor, textColor, [this](std::wstring_view value) {
				std::wstring status = L"List box selected: ";
				status.append(value);
				UpdateStatus(status);
				});
			listBox->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 142.0f);
			listBox->zIndex = 3;
			listBox_ = listBox.get();
			focusOrder_.push_back(listBox_);
			rightLayoutOrder_.push_back(listBox_);
			components_.push_back(std::move(listBox));

			auto comboBox = std::make_unique<ComboBox>(std::vector<std::wstring>{ L"Telemetry", L"Diagnostics", L"Staging", L"Release", L"Canary", L"Recovery", L"Support", L"Archive" }, graphics_.dwriteFactory, bodyFormat_, surfaceColor, accentColor, outlineColor, textColor, [this](std::wstring_view value) {
				std::wstring status = L"Combo box selected: ";
				status.append(value);
				UpdateStatus(status);
				});
			comboBox->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 38.0f);
			comboBox->zIndex = 10;
			comboBox_ = comboBox.get();
			focusOrder_.push_back(comboBox_);
			rightLayoutOrder_.push_back(comboBox_);
			components_.push_back(std::move(comboBox));

			auto chipStrip = std::make_unique<ChipStrip>(L"Horizontal overflow", graphics_.dwriteFactory, bodyFormat_, captionFormat_, surfaceAltColor, accentColor, outlineColor, textColor, std::vector<std::wstring>{ L"Telemetry", L"Render Thread", L"Composition", L"Clipboard", L"IME", L"Selection", L"VirtualSurface", L"Animation" });
			chipStrip->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 76.0f);
			chipStrip->zIndex = 3;
			focusOrder_.push_back(chipStrip.get());
			rightLayoutOrder_.push_back(chipStrip.get());
			components_.push_back(std::move(chipStrip));

			auto knob = std::make_unique<Knob>(L"Encoder", graphics_.dwriteFactory, captionFormat_, surfaceAltColor, accentColor, outlineColor, textColor, 0.42f, [this](float value) {
				std::wstringstream ss;
				ss << L"Knob rotated to " << static_cast<int>(value * 100.0f) << L"%.";
				UpdateStatus(ss.str());
				});
			knob->fullCircle = true;
			knob->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 136.0f);
			knob->zIndex = 3;
			knob_ = knob.get();
			focusOrder_.push_back(knob_);
			rightLayoutOrder_.push_back(knob_);
			components_.push_back(std::move(knob));

			auto statusText = std::make_unique<ExpandableNote>(L"Animation extension demo", L"This block uses the generic animation-slot API on UIComponent. Click to expand or collapse and reuse the same slot pattern in custom components.", graphics_.dwriteFactory, bodyFormat_, captionFormat_, surfaceAltColor, outlineColor, textColor, mutedTextColor);
			statusText->bounds = D2D1::RectF(0.0f, 0.0f, detail::kCardWidth - 48.0f, 84.0f);
			statusText->zIndex = 3;
			statusText_ = statusText.get();
			focusOrder_.push_back(statusText_);
			rightLayoutOrder_.push_back(statusText_);
			components_.push_back(std::move(statusText));

			for (const auto& component : components_) {
				component->AttachAnimationSystem(&animationSystem_);
			}
		}
	};

} // namespace fusion::ui