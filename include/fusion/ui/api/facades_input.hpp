#ifndef FUSION_UI_API_FACADES_INPUT_HPP
#define FUSION_UI_API_FACADES_INPUT_HPP

// inputs（Input / Textarea / Select / Combobox / Field）的 facade。
//
// 单独成文件是为了并行 track 不改 ui/api/facades.hpp：
//   ui::Input      -> detail::InputField（包 TextInput 单行，reuse=TextInput）
//   ui::Textarea   -> detail::Textarea（包 TextInput 多行 + 统一 ScrollBar，reuse=TextInput+ScrollBar）
//   ui::Select     -> detail::Select（新触发器 + Popup lane 虚拟化列表 + ScrollBar，reuse=new）
//   ui::Combobox   -> detail::Combobox（TextInput 过滤 + SelectList 弹层，reuse=TextInput+SelectList）
//   ui::Field      -> 纯组合（TextBlock label/description/error + 控件槽，reuse=TextBlock）
//
// 状态一律 Property（R4），动作带括号（Open/Close/Clear/activateLabel）。
//
// 线程契约（R4）：
//   · `text`（Input/Textarea）：任意线程可写；内部走 TextInput::TsfSetState 的
//     textMutex_，写后请求一帧；回调在锁外派发。
//   · `error/disabled/selectedIndex/items/allowCustom`：只允许 GUI/帧回调线程写
//     （与现有 facade 的 bool/enum 属性同契约），下一帧渲染/命中生效。
//   · 事件订阅：`OnChanged` 在输入线程/帧线程触发，回调时不持 GUI 锁。

#include "fusion/ui/api/widgets.hpp"
#include "fusion/ui/components/inputs/input_field.hpp"
#include "fusion/ui/components/inputs/textarea.hpp"
#include "fusion/ui/components/inputs/select.hpp"
#include "fusion/ui/components/inputs/combobox.hpp"
#include "fusion/ui/components/inputs/field.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ui {

	namespace input_facade {

		inline Microsoft::WRL::ComPtr<IDWriteTextFormat> BodyFormat(const detail::WidgetContext& context,
			float fontSize, bool bold = false,
			DWRITE_PARAGRAPH_ALIGNMENT paragraph = DWRITE_PARAGRAPH_ALIGNMENT_CENTER) {
			const float size = fontSize > 0.0f ? fontSize
				: (context.tokens.fontSm > 0.0f ? context.tokens.fontSm : 14.0f);
			const FontSpec spec = detail::MakeWidgetFontSpec(context, FontSpec{}, size, bold, false, std::wstring{});
			return detail::CreateWidgetTextFormat(context, spec, paragraph,
				DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP);
		}

		inline Microsoft::WRL::ComPtr<IDWriteTextFormat> IconFormat(const detail::WidgetContext& context) {
			FontSpec spec = context.fonts ? context.fonts->DefaultFont.Get() : FontSpec{};
			spec.families = { L"Segoe Fluent Icons", L"Segoe MDL2 Assets", L"Segoe UI Symbol" };
			spec.size = 14.0f;
			return detail::CreateWidgetTextFormat(context, spec, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
				DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP);
		}

	} // namespace input_facade

	// ------------------------------------------------------------------
	// Input（单行）
	// ------------------------------------------------------------------
	class Input final : public WidgetFacade {
	public:
		struct Options {
			std::wstring text;
			std::wstring placeholder;
			std::wstring prefix;
			std::wstring suffix;
			std::wstring prefixIcon;
			std::wstring suffixIcon;
			bool clearable = false;
			bool disabled = false;
			bool error = false;
			float fontSize = 0.0f;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Input(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::InputField>(
				  MakeComponentOptions(options_),
				  context.dwriteFactory,
				  input_facade::BodyFormat(context, options_.fontSize),
				  input_facade::IconFormat(context),
				  [this] { onChanged_.Emit(ReadText()); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 36.0f);
			requestRedraw_ = context.requestRedraw;
			requestLayout_ = context.requestLayout;
			widget_->enabled = !options_.disabled;
			widget_->SetError(options_.error);
			if (context.requestLayout) {
				widget_->SetLayoutRequestSink(context.requestLayout);
			}
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		Connection OnChanged(std::function<void(const std::wstring&)> callback) {
			return onChanged_.Connect(std::move(callback));
		}

		void Clear() {
			if (auto* widget = Raw()) {
				widget->ClearText();
				if (requestRedraw_) {
					requestRedraw_();
				}
			}
		}

		Property<std::wstring> text = Property<std::wstring>(
			[this] { return ReadText(); },
			[this](const std::wstring& value) {
				if (auto* widget = Raw()) {
					widget->SetText(value);
				}
				if (requestRedraw_) {
					requestRedraw_();
				}
			});

		Property<bool> error = Property<bool>(
			[this] { const auto* widget = Raw(); return widget != nullptr && widget->Error(); },
			[this](bool value) {
				if (auto* widget = Raw()) {
					widget->SetError(value);
				}
				if (requestRedraw_) {
					requestRedraw_();
				}
			});

		Property<bool> disabled = Property<bool>(
			[this] { const auto* widget = Raw(); return widget != nullptr && !widget->Enabled(); },
			[this](bool value) {
				if (auto* widget = Raw()) {
					widget->enabled = !value;
					widget->SetEditable(!value);
				}
				if (requestRedraw_) {
					requestRedraw_();
				}
			});

	private:
		static fusion::ui::detail::InputOptions MakeComponentOptions(const Options& options) {
			fusion::ui::detail::InputOptions input;
			input.text = options.text;
			input.placeholder = options.placeholder;
			input.prefix = options.prefix;
			input.suffix = options.suffix;
			input.prefixIcon = options.prefixIcon;
			input.suffixIcon = options.suffixIcon;
			input.clearable = options.clearable;
			input.multiline = false;
			input.editable = !options.disabled;
			return input;
		}

		[[nodiscard]] std::wstring ReadText() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->Text() : std::wstring{};
		}

		fusion::ui::detail::InputField* Raw() const {
			return static_cast<fusion::ui::detail::InputField*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::InputField> widget_;
		Signal<std::wstring> onChanged_;
		std::function<void()> requestRedraw_;
		std::function<void()> requestLayout_;
	};

	// ------------------------------------------------------------------
	// Textarea（多行 + ScrollBar）
	// ------------------------------------------------------------------
	class Textarea final : public WidgetFacade {
	public:
		struct Options {
			std::wstring text;
			std::wstring placeholder;
			int minRows = 3;
			int maxRows = 8;
			bool resizable = true;
			bool disabled = false;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Textarea(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Textarea>(
				  MakeComponentOptions(options_),
				  context.dwriteFactory,
				  input_facade::BodyFormat(context, 0.0f, false, DWRITE_PARAGRAPH_ALIGNMENT_NEAR),
				  input_facade::IconFormat(context),
				  [this] { onChanged_.Emit(ReadText()); })) {
			component_ = widget_.get();
			requestRedraw_ = context.requestRedraw;
			requestLayout_ = context.requestLayout;
			widget_->enabled = !options_.disabled;
			widget_->SetPreferredHeightSink([this](float height) { preferredHeight = height; });
			if (context.requestLayout) {
				widget_->SetLayoutRequestSink(context.requestLayout);
			}
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		[[nodiscard]] float ContentHeight(float availableWidth) const override {
			const auto* widget = Raw();
			return widget != nullptr ? widget->DesiredHeight(availableWidth) : 0.0f;
		}

		Connection OnChanged(std::function<void(const std::wstring&)> callback) {
			return onChanged_.Connect(std::move(callback));
		}

		Property<std::wstring> text = Property<std::wstring>(
			[this] { return ReadText(); },
			[this](const std::wstring& value) {
				if (auto* widget = Raw()) {
					widget->SetText(value);
				}
				if (requestLayout_) {
					requestLayout_();
				}
				if (requestRedraw_) {
					requestRedraw_();
				}
			});

		Property<bool> disabled = Property<bool>(
			[this] { const auto* widget = Raw(); return widget != nullptr && !widget->Enabled(); },
			[this](bool value) {
				if (auto* widget = Raw()) {
					widget->enabled = !value;
					widget->SetEditable(!value);
				}
				if (requestRedraw_) {
					requestRedraw_();
				}
			});

	private:
		static fusion::ui::detail::TextareaOptions MakeComponentOptions(const Options& options) {
			fusion::ui::detail::TextareaOptions textarea;
			textarea.text = options.text;
			textarea.placeholder = options.placeholder;
			textarea.minRows = options.minRows;
			textarea.maxRows = options.maxRows;
			textarea.resizable = options.resizable;
			textarea.editable = !options.disabled;
			return textarea;
		}

		[[nodiscard]] std::wstring ReadText() const {
			const auto* widget = Raw();
			return widget != nullptr ? widget->Text() : std::wstring{};
		}

		fusion::ui::detail::Textarea* Raw() const {
			return static_cast<fusion::ui::detail::Textarea*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::Textarea> widget_;
		Signal<std::wstring> onChanged_;
		std::function<void()> requestRedraw_;
		std::function<void()> requestLayout_;
	};

	// ------------------------------------------------------------------
	// Select
	// ------------------------------------------------------------------
	class Select final : public ComponentFacade {
	public:
		struct Options {
			std::vector<std::wstring> items;
			int selectedIndex = -1;
			std::wstring placeholder = L"Select...";
			int maxVisibleRows = 8;
			bool check = true;
			bool disabled = false;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Select(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Select>(
				  MakeComponentOptions(options_),
				  context.dwriteFactory,
				  input_facade::BodyFormat(context, 0.0f),
				  input_facade::IconFormat(context),
				  [this](int index) { onChanged_.Emit(index); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 36.0f);
			preferredWidth = 240.0f;
			requestRedraw_ = context.requestRedraw;
			// R7/R36：弹层走 Popup lane（压诊断浮层）；宿主绘制顺序与 z 都由它决定。
			popupLane = true;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		Connection OnChanged(std::function<void(int)> callback) {
			return onChanged_.Connect(std::move(callback));
		}

		void Open() {
			if (auto* widget = Raw()) {
				widget->Open();
				if (requestRedraw_) {
					requestRedraw_();
				}
			}
		}
		void Close() {
			if (auto* widget = Raw()) {
				widget->Close();
				if (requestRedraw_) {
					requestRedraw_();
				}
			}
		}

		Property<int> selectedIndex = Property<int>(
			[this] { const auto* widget = Raw(); return widget != nullptr ? widget->SelectedIndex() : -1; },
			[this](int value) {
				if (auto* widget = Raw()) {
					widget->SetSelectedIndex(value);
				}
				if (requestRedraw_) {
					requestRedraw_();
				}
			});

		Property<std::vector<std::wstring>> items = Property<std::vector<std::wstring>>(
			[this] {
				const auto* widget = Raw();
				return widget != nullptr ? widget->ItemsRef() : std::vector<std::wstring>{};
			},
			[this](const std::vector<std::wstring>& value) {
				if (auto* widget = Raw()) {
					widget->SetItems(value);
				}
				if (requestRedraw_) {
					requestRedraw_();
				}
			});

		Property<bool> isOpen = Property<bool>(
			[this] { const auto* widget = Raw(); return widget != nullptr && widget->IsOpen(); });

	private:
		static fusion::ui::detail::SelectOptions MakeComponentOptions(const Options& options) {
			fusion::ui::detail::SelectOptions select;
			select.items = options.items;
			select.selectedIndex = options.selectedIndex;
			select.placeholder = options.placeholder;
			select.maxVisibleRows = options.maxVisibleRows;
			select.check = options.check;
			select.enabled = !options.disabled;
			return select;
		}

		fusion::ui::detail::Select* Raw() const {
			return static_cast<fusion::ui::detail::Select*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::Select> widget_;
		Signal<int> onChanged_;
		std::function<void()> requestRedraw_;
	};

	// ------------------------------------------------------------------
	// Combobox（Select 弹层 + 可输入过滤）
	// ------------------------------------------------------------------
	class Combobox final : public ComponentFacade {
	public:
		struct Options {
			std::vector<std::wstring> items;
			int selectedIndex = -1;
			std::wstring placeholder = L"Search...";
			int maxVisibleRows = 8;
			bool allowCustom = false;
			bool disabled = false;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Combobox(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Combobox>(
				  MakeComponentOptions(options_),
				  context.dwriteFactory,
				  input_facade::BodyFormat(context, 0.0f),
				  input_facade::IconFormat(context),
				  [this](int index) { onChanged_.Emit(index); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 36.0f);
			preferredWidth = 280.0f;
			requestRedraw_ = context.requestRedraw;
			popupLane = true;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		Connection OnChanged(std::function<void(int)> callback) {
			return onChanged_.Connect(std::move(callback));
		}

		void Open() {
			if (auto* widget = Raw()) {
				widget->Open();
				if (requestRedraw_) {
					requestRedraw_();
				}
			}
		}
		void Close() {
			if (auto* widget = Raw()) {
				widget->Close(true);
				if (requestRedraw_) {
					requestRedraw_();
				}
			}
		}

		Property<int> selectedIndex = Property<int>(
			[this] { const auto* widget = Raw(); return widget != nullptr ? widget->SelectedIndex() : -1; },
			[this](int value) {
				if (auto* widget = Raw()) {
					widget->SetSelectedIndex(value);
				}
				if (requestRedraw_) {
					requestRedraw_();
				}
			});

		Property<std::vector<std::wstring>> items = Property<std::vector<std::wstring>>(
			[this] {
				const auto* widget = Raw();
				return widget != nullptr ? widget->ItemsRef() : std::vector<std::wstring>{};
			},
			[this](const std::vector<std::wstring>& value) {
				if (auto* widget = Raw()) {
					widget->SetItems(value);
				}
				if (requestRedraw_) {
					requestRedraw_();
				}
			});

		Property<bool> allowCustom = Property<bool>(
			[this] { const auto* widget = Raw(); return widget != nullptr && widget->AllowCustom(); },
			[this](bool value) {
				if (auto* widget = Raw()) {
					widget->SetAllowCustom(value);
				}
			});

		Property<bool> isOpen = Property<bool>(
			[this] { const auto* widget = Raw(); return widget != nullptr && widget->IsOpen(); });

		// 只读：过滤后的结果数 / Empty 态 / 本帧绘制行数（R21 虚拟化取证）。
		Property<int> filteredCount = Property<int>(
			[this] { const auto* widget = Raw(); return widget != nullptr ? static_cast<int>(widget->FilteredCount()) : 0; });
		Property<bool> emptyState = Property<bool>(
			[this] { const auto* widget = Raw(); return widget != nullptr && widget->EmptyState(); });
		Property<int> drawnRows = Property<int>(
			[this] { const auto* widget = Raw(); return widget != nullptr ? widget->LastDrawnRowsForTest() : 0; });

	private:
		static fusion::ui::detail::ComboboxOptions MakeComponentOptions(const Options& options) {
			fusion::ui::detail::ComboboxOptions combo;
			combo.items = options.items;
			combo.selectedIndex = options.selectedIndex;
			combo.placeholder = options.placeholder;
			combo.maxVisibleRows = options.maxVisibleRows;
			combo.allowCustom = options.allowCustom;
			combo.enabled = !options.disabled;
			return combo;
		}

		fusion::ui::detail::Combobox* Raw() const {
			return static_cast<fusion::ui::detail::Combobox*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::Combobox> widget_;
		Signal<int> onChanged_;
		std::function<void()> requestRedraw_;
	};

} // namespace ui

#endif  // FUSION_UI_API_FACADES_INPUT_HPP
