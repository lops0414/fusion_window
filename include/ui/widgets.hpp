#pragma once

// 六个控件门面：TextBlock / Button / TextInput / ListBox / Checkbox / Switch。
//
// 这一层只做**组合**：每个 facade 内部持有一个现有 detail::Xxx，转交构造参数、
// 暴露最少属性与订阅入口。不改 ui/components/* 的内部实现。
//
// 线程契约（R27，第 1 步）：
//   · 属性写（text / checked）
//       text  -> 任意线程直接写底层 Property（TextInput 走 TsfSetState 的 textMutex_），
//                写后只标脏，下一帧渲染线程生效；
//       checked -> 任意线程写底层 Property<bool>，下一帧生效。
//     本步底层 Property 还是裸值，跨线程并发写的数据竞争是**已知技术债**，
//     第 4 步用 WidgetCell + 帧首 commit 修掉；接口不变。
//   · 事件订阅/回调：触发线程执行（Click 在输入线程、TextChanged 在 TSF 线程），
//     回调前不持任何 GUI 锁（TextInput 内部的 NotifyChanged 目前仍在 textMutex_ 内
//     回调，属 R27 点名缺陷，本步不改控件内部，订阅方不要在回调里读 Text()）。
//   · Add<T> 是结构变更：只能在 App::Run() 之前调用。
//
// 高度表（Column 布局用）：
//   Button 44 / TextBlock 26 / TextInput 60（多行 132）/ ListBox 132 /
//   Checkbox 32 / Switch 32。

#include "ui/components/button.hpp"
#include "ui/components/checkbox.hpp"
#include "ui/components/list_box.hpp"
#include "ui/components/switch_toggle.hpp"
#include "ui/components/text_block.hpp"
#include "ui/components/text_input.hpp"
#include "ui/events.hpp"
#include "ui/theme.hpp"

#include <dwrite.h>
#include <wrl.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ui {

	namespace detail {

		// App 在构造时创建 DirectWrite 工厂，之后每个 facade 用它建文本格式。
		// WidgetContext 只在 App::Run() 之前的构建阶段被读；Host 建好后不再修改。
		struct WidgetContext {
			Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory;
			Theme theme{};
			// App 注入：属性写后叫醒渲染线程，保证"任意线程写、下一帧生效"真的有一帧。
			std::function<void()> requestRedraw;
		};

		inline Microsoft::WRL::ComPtr<IDWriteTextFormat> CreateWidgetTextFormat(
			IDWriteFactory* factory,
			float fontSize,
			DWRITE_FONT_WEIGHT weight,
			DWRITE_PARAGRAPH_ALIGNMENT paragraphAlignment,
			DWRITE_TEXT_ALIGNMENT textAlignment = DWRITE_TEXT_ALIGNMENT_LEADING,
			DWRITE_WORD_WRAPPING wrapping = DWRITE_WORD_WRAPPING_NO_WRAP) {
			Microsoft::WRL::ComPtr<IDWriteTextFormat> format;
			if (!factory) {
				return format;
			}
			if (FAILED(factory->CreateTextFormat(L"Microsoft YaHei UI", nullptr, weight,
				DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, fontSize, L"zh-cn", &format))) {
				return format;
			}
			format->SetTextAlignment(textAlignment);
			format->SetParagraphAlignment(paragraphAlignment);
			format->SetWordWrapping(wrapping);
			return format;
		}

		inline float ResolveFontSize(const WidgetContext& context, float requested) {
			return requested > 0.0f ? requested : context.theme.bodyFontSize;
		}

	} // namespace detail

	// 一个带 getter/setter 的文本值。`widget.text = L"..."` 这种"直接成员"写法
	// 可用，但真正落地到控件属性，且控件释放后（host 已销毁）安全地变成空操作。
	class TextValue {
	public:
		using Getter = std::function<std::wstring()>;
		using Setter = std::function<void(std::wstring_view)>;

		TextValue() = default;
		TextValue(Getter getter, Setter setter)
			: getter_(std::move(getter)), setter_(std::move(setter)) {
		}

		TextValue& operator=(std::wstring_view value) {
			if (setter_) {
				setter_(value);
			}
			return *this;
		}

		TextValue& operator=(const std::wstring& value) {
			return operator=(std::wstring_view(value));
		}

		TextValue& operator=(const wchar_t* value) {
			return operator=(std::wstring_view(value ? value : L""));
		}

		[[nodiscard]] std::wstring Get() const {
			return getter_ ? getter_() : std::wstring{};
		}

		operator std::wstring() const {
			return Get();
		}

	private:
		Getter getter_;
		Setter setter_;
	};

	// 所有 facade 的基类：Container::Add<T> 用它统一取底层组件与默认高度。
	class WidgetFacade {
	public:
		virtual ~WidgetFacade() = default;

		// 把底层 UIComponent 交给 UiHost。调用后 facade 仍保留 raw 指针用于属性转发，
		// 但不再拥有对象——组件随宿主销毁。
		virtual std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() = 0;
		virtual float PreferredHeight() const = 0;

		// 宿主销毁后由 ShadowHost 回调：切断 raw 指针，避免外部线程仍在写属性时 UAF。
		virtual void OnHostDestroyed() {
			component_ = nullptr;
		}

		[[nodiscard]] fusion::ui::UIComponent* Component() const {
			return component_;
		}

	protected:
		template <typename T>
		[[nodiscard]] T* Raw() const {
			return static_cast<T*>(component_);
		}

		fusion::ui::UIComponent* component_ = nullptr;
	};

	// ------------------------------------------------------------------
	// TextBlock
	// ------------------------------------------------------------------
	class TextBlock final : public WidgetFacade {
	public:
		struct Options {
			std::wstring text;
			float fontSize = 0.0f;  // 0 = 主题 bodyFontSize
			bool bold = false;
		};

		TextBlock(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::TextBlock>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(),
					  detail::ResolveFontSize(context, options_.fontSize),
					  options_.bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING,
					  DWRITE_WORD_WRAPPING_WRAP),
				  context.theme.textColor)),
			  text([this]() { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
				  [this, requestRedraw = context.requestRedraw](std::wstring_view value) {
					  if (auto* widget = Raw()) {
						  widget->text = std::wstring(value);
					  }
					  if (requestRedraw) {
						  requestRedraw();
					  }
				  }) {
			component_ = widget_.get();
		}

		fusion::ui::detail::TextBlock* Raw() const {
			return static_cast<fusion::ui::detail::TextBlock*>(component_);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		float PreferredHeight() const override {
			return 26.0f;
		}

		[[nodiscard]] std::wstring Text() const {
			return text.Get();
		}

		TextValue text;

	private:
		Options options_;
		std::unique_ptr<fusion::ui::detail::TextBlock> widget_;
	};

	// ------------------------------------------------------------------
	// Button
	// ------------------------------------------------------------------
	class Button final : public WidgetFacade {
	public:
		struct Options {
			std::wstring text;
			bool primary = false;
			float fontSize = 0.0f;  // 0 = 主题 bodyFontSize
		};

		Button(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Button>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(),
					  detail::ResolveFontSize(context, options_.fontSize),
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.accentColor,
				  context.theme.surfaceColor,
				  context.theme.outlineColor,
				  options_.primary ? context.theme.surfaceColor : context.theme.textColor,
				  [this]() { onClick_.Emit(); },
				  options_.primary)),
			  text([this]() { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
				  [this, requestRedraw = context.requestRedraw](std::wstring_view value) {
					  if (auto* widget = Raw()) {
						  widget->text = std::wstring(value);
					  }
					  if (requestRedraw) {
						  requestRedraw();
					  }
				  }) {
			component_ = widget_.get();
		}

		fusion::ui::detail::Button* Raw() const {
			return static_cast<fusion::ui::detail::Button*>(component_);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		float PreferredHeight() const override {
			return 44.0f;
		}

		Connection OnClick(std::function<void()> callback) {
			return onClick_.Connect(std::move(callback));
		}

		[[nodiscard]] std::wstring Text() const {
			return text.Get();
		}

		TextValue text;

	private:
		Options options_;
		std::unique_ptr<fusion::ui::detail::Button> widget_;
		Signal<> onClick_;
	};

	// ------------------------------------------------------------------
	// TextInput
	// ------------------------------------------------------------------
	class TextInput final : public WidgetFacade {
	public:
		struct Options {
			std::wstring label;
			std::wstring placeholder;
			std::wstring text;
			float fontSize = 0.0f;  // 0 = 主题 bodyFontSize
			bool multiline = false;
		};

		TextInput(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::TextInput>(
				  options_.label,
				  options_.placeholder,
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(),
					  detail::ResolveFontSize(context, options_.fontSize),
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.surfaceColor,
				  context.theme.outlineColor,
				  context.theme.textColor,
				  context.theme.mutedTextColor,
				  context.theme.accentColor,
				  options_.multiline,
				  [this](std::wstring_view value) { onTextChanged_.Emit(value); })),
			  text([this]() {
					   const auto* widget = Raw();
					   if (!widget) {
						   return std::wstring{};
					   }
					   auto read = widget->LockRead();
					   return std::wstring(read.Text());
				   },
				   [this, requestRedraw = context.requestRedraw](std::wstring_view value) {
					   auto* widget = Raw();
					   if (!widget) {
						   return;
					   }
					   // R23: 文本只有一份，TsfSetState 内部持 textMutex_。
					   widget->TsfSetState(value, value.size(), value.size());
					   if (requestRedraw) {
						   requestRedraw();
					   }
				   }) {
			component_ = widget_.get();
		}

		fusion::ui::detail::TextInput* Raw() const {
			return static_cast<fusion::ui::detail::TextInput*>(component_);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		float PreferredHeight() const override {
			return options_.multiline ? 132.0f : 60.0f;
		}

		// 订阅文本变化（触发线程：TSF 线程；不要在回调里调用 Text()，见文件头）。
		Connection OnTextChanged(std::function<void(std::wstring_view)> callback) {
			return onTextChanged_.Connect(std::move(callback));
		}

		[[nodiscard]] std::wstring Text() const {
			return text.Get();
		}

		bool IsMultiline() const {
			return options_.multiline;
		}

		TextValue text;

	private:
		Options options_;
		std::unique_ptr<fusion::ui::detail::TextInput> widget_;
		Signal<std::wstring_view> onTextChanged_;
	};

	// ------------------------------------------------------------------
	// ListBox
	// ------------------------------------------------------------------
	class ListBox final : public WidgetFacade {
	public:
		struct Options {
			std::vector<std::wstring> items;
		};

		ListBox(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ListBox>(
				  options_.items,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(),
					  context.theme.bodyFontSize, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING,
					  DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.surfaceColor,
				  context.theme.accentColor,
				  context.theme.outlineColor,
				  context.theme.textColor,
				  [this](std::wstring_view value) {
					  selected_.assign(value);
					  onSelectionChanged_.Emit(value);
				  })) {
			component_ = widget_.get();
		}

		fusion::ui::detail::ListBox* Raw() const {
			return static_cast<fusion::ui::detail::ListBox*>(component_);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		float PreferredHeight() const override {
			return 132.0f;
		}

		Connection OnSelectionChanged(std::function<void(std::wstring_view)> callback) {
			return onSelectionChanged_.Connect(std::move(callback));
		}

		[[nodiscard]] std::wstring SelectedText() const {
			return selected_;
		}

	private:
		Options options_;
		std::unique_ptr<fusion::ui::detail::ListBox> widget_;
		std::wstring selected_;
		Signal<std::wstring_view> onSelectionChanged_;
	};

	// ------------------------------------------------------------------
	// Checkbox
	// ------------------------------------------------------------------
	class Checkbox final : public WidgetFacade {
	public:
		struct Options {
			std::wstring text;
			bool checked = false;
		};

		Checkbox(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  checked_(options_.checked),
			  widget_(std::make_unique<fusion::ui::detail::Checkbox>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(),
					  context.theme.bodyFontSize, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING,
					  DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.surfaceColor,
				  context.theme.accentColor,
				  context.theme.textColor,
				  context.theme.outlineColor,
				  options_.checked,
				  [this](bool value) {
					  checked_ = value;
					  onChanged_.Emit(value);
				  })),
			  text([this]() { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
				  [this, requestRedraw = context.requestRedraw](std::wstring_view value) {
					  if (auto* widget = Raw()) {
						  widget->text = std::wstring(value);
					  }
					  if (requestRedraw) {
						  requestRedraw();
					  }
				  }) {
			component_ = widget_.get();
		}

		fusion::ui::detail::Checkbox* Raw() const {
			return static_cast<fusion::ui::detail::Checkbox*>(component_);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		float PreferredHeight() const override {
			return 32.0f;
		}

		Connection OnChanged(std::function<void(bool)> callback) {
			return onChanged_.Connect(std::move(callback));
		}

		[[nodiscard]] bool Checked() const {
			return checked_;
		}

		void SetChecked(bool value) {
			checked_ = value;
			if (auto* widget = Raw()) {
				widget->checked = value;
			}
		}

		TextValue text;

	private:
		Options options_;
		bool checked_ = false;
		std::unique_ptr<fusion::ui::detail::Checkbox> widget_;
		Signal<bool> onChanged_;
	};

	// ------------------------------------------------------------------
	// Switch
	// ------------------------------------------------------------------
	class Switch final : public WidgetFacade {
	public:
		struct Options {
			std::wstring text;
			bool checked = false;
		};

		Switch(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  checked_(options_.checked),
			  widget_(std::make_unique<fusion::ui::detail::Switch>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(),
					  context.theme.bodyFontSize, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING,
					  DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.surfaceColor,
				  context.theme.accentColor,
				  context.theme.textColor,
				  context.theme.outlineColor,
				  options_.checked,
				  [this](bool value) {
					  checked_ = value;
					  onChanged_.Emit(value);
				  })),
			  text([this]() { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
				  [this, requestRedraw = context.requestRedraw](std::wstring_view value) {
					  if (auto* widget = Raw()) {
						  widget->text = std::wstring(value);
					  }
					  if (requestRedraw) {
						  requestRedraw();
					  }
				  }) {
			component_ = widget_.get();
		}

		fusion::ui::detail::Switch* Raw() const {
			return static_cast<fusion::ui::detail::Switch*>(component_);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		float PreferredHeight() const override {
			return 32.0f;
		}

		Connection OnChanged(std::function<void(bool)> callback) {
			return onChanged_.Connect(std::move(callback));
		}

		[[nodiscard]] bool Checked() const {
			return checked_;
		}

		void SetChecked(bool value) {
			checked_ = value;
			if (auto* widget = Raw()) {
				widget->checked = value;
			}
		}

		TextValue text;

	private:
		Options options_;
		bool checked_ = false;
		std::unique_ptr<fusion::ui::detail::Switch> widget_;
		Signal<bool> onChanged_;
	};

} // namespace ui