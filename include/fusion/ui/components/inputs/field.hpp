#ifndef FUSION_UI_COMPONENTS_INPUTS_FIELD_HPP
#define FUSION_UI_COMPONENTS_INPUTS_FIELD_HPP

// Field：纯组合（label + 控件槽 + description + error），无新绘制、无新引擎。
//
//   ui::Field field(root, { .label = L"Email", .htmlFor = L"email",
//                           .description = L"工作邮箱" });
//   ui::Input& email = field.Add<ui::Input>({ .placeholder = L"you@example.com" });
//   field.error = L"Email is required";     // 120ms 抖动 + 淡入（只改视觉）
//   field.activateLabel();                  // htmlFor 语义：label 激活 → 聚焦控件
//
// 细节：
//   · 每个 Field 是 Column 里的 4 个既有控件（label/控件槽/description/error），
//     error 行常驻 18px 高（preferredHeight 固定），出现/消失**不改布局**（R23）。
//   · error 文本颜色取 tokens.destructive；抖动/淡入走 ui::animate（120ms，R23），
//     error 为空时淡出到 opacity=0。
//   · htmlFor 语义：`activateLabel()` 调 `OnLabelActivate` 注册的聚焦动作（宿主侧
//     FocusComponentForTest / 自建焦点请求），Field 自身不越权改宿主焦点。

#include "fusion/ui/api/widgets.hpp"

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <utility>

namespace ui {

	struct FieldOptions {
		std::wstring label;
		std::wstring description;
		std::wstring error;
		std::wstring htmlFor;
		bool required = false;
	};

	class Field {
	public:
		Field(Container& parent, FieldOptions options)
			: options_(std::move(options)),
			  labelValue_(MakeLabelText(options_)),
			  descriptionValue_(options_.description),
			  errorValue_(options_.error),
			  htmlForValue_(options_.htmlFor),
			  label([this] { return labelValue_; },
				  [this](const std::wstring& value) {
					  labelValue_ = value;
					  if (labelBlock_ != nullptr) {
						  labelBlock_->text = value;
					  }
				  }),
			  description([this] { return descriptionValue_; },
				  [this](const std::wstring& value) {
					  descriptionValue_ = value;
					  if (descriptionBlock_ != nullptr) {
						  descriptionBlock_->text = value;
					  }
				  }),
			  error([this] { return errorValue_; },
				  [this](const std::wstring& value) { ApplyError(value); }),
			  required([this] { return options_.required; },
				  [this](bool value) {
					  options_.required = value;
					  labelValue_ = MakeLabelText(options_);
					  if (labelBlock_ != nullptr) {
						  labelBlock_->text = labelValue_;
					  }
				  }),
			  htmlFor([this] { return htmlForValue_; },
				  [this](const std::wstring& value) { htmlForValue_ = value; }) {
			stack_ = &parent.Add<Column>({ .gap = 4.0f, .padding = 0.0f });
			labelBlock_ = &stack_->Add<TextBlock>(
				TextBlock::Options{ .text = labelValue_, .fontSize = 14.0f, .bold = true });
			controlSlot_ = &stack_->Add<Column>({ .gap = 4.0f, .padding = 0.0f });
			descriptionBlock_ = &stack_->Add<TextBlock>(
				TextBlock::Options{ .text = descriptionValue_, .fontSize = 12.0f });
			errorBlock_ = &stack_->Add<TextBlock>(
				TextBlock::Options{ .text = errorValue_, .fontSize = 12.0f });
			// error 行常驻高度：错误出现/消失只改 opacity/translateX，不推动布局。
			errorBlock_->preferredHeight = 18.0f;
			const auto& tokens = ::ui::detail::ActiveThemeTokens();
			errorBlock_->accentColor = tokens.destructive;
			errorBlock_->opacity = errorValue_.empty() ? 0.0f : 1.0f;
			errorBlock_->translateX = 0.0f;
		}

		Field(const Field&) = delete;
		Field& operator=(const Field&) = delete;

		// ---- 组合入口 ----
		template <typename T>
		T& Add(typename T::Options options) {
			auto& facade = controlSlot_->Add<T>(std::move(options));
			control_ = &facade;
			return facade;
		}
		[[nodiscard]] Container& controlSlot() { return *controlSlot_; }
		[[nodiscard]] WidgetFacade* control() const { return control_; }

		// ---- htmlFor ----
		void OnLabelActivate(std::function<void()> callback) { onLabelActivate_ = std::move(callback); }
		void activateLabel() {
			if (onLabelActivate_) {
				onLabelActivate_();
			}
		}

		// ---- 观测（自检）----
		[[nodiscard]] float ErrorOpacity() const {
			return errorBlock_ != nullptr ? static_cast<float>(errorBlock_->opacity) : 0.0f;
		}
		[[nodiscard]] float ErrorShake() const {
			return errorBlock_ != nullptr ? static_cast<float>(errorBlock_->translateX) : 0.0f;
		}
		[[nodiscard]] bool ErrorVisible() const {
			return !errorValue_.empty() && ErrorOpacity() > 0.5f;
		}
		[[nodiscard]] D2D1_RECT_F ErrorBounds() const {
			if (errorBlock_ == nullptr) {
				return D2D1::RectF();
			}
			auto* component = errorBlock_->Component();
			return component != nullptr ? component->Bounds() : D2D1::RectF();
		}
		[[nodiscard]] D2D1_RECT_F LabelBounds() const {
			if (labelBlock_ == nullptr) {
				return D2D1::RectF();
			}
			auto* component = labelBlock_->Component();
			return component != nullptr ? component->Bounds() : D2D1::RectF();
		}
		[[nodiscard]] bool HasDescription() const {
			return descriptionBlock_ != nullptr && !descriptionValue_.empty();
		}

		Property<std::wstring> label;
		Property<std::wstring> description;
		Property<std::wstring> error;
		Property<bool> required;
		Property<std::wstring> htmlFor;

	private:
		static std::wstring MakeLabelText(const FieldOptions& options) {
			if (options.required && !options.label.empty()) {
				return options.label + L" *";
			}
			return options.label;
		}

		void ApplyError(const std::wstring& value) {
			errorValue_ = value;
			if (errorBlock_ == nullptr) {
				return;
			}
			errorBlock_->text = value;
			if (value.empty()) {
				errorBlock_->animate(errorBlock_->opacity,
					{ KeyframeOf<float>{ 1.0f, 0.0f } },
					Timing{ .duration = 0.12, .easing = Easing::EaseOut });
				return;
			}
			errorBlock_->opacity = 0.0f;
			errorBlock_->translateX = 0.0f;
			errorBlock_->animate(errorBlock_->opacity,
				{ KeyframeOf<float>{ 0.0f, 0.0f }, KeyframeOf<float>{ 1.0f, 1.0f } },
				Timing{ .duration = 0.12, .easing = Easing::EaseOut });
			errorBlock_->animate(errorBlock_->translateX,
				{ KeyframeOf<float>{ 0.0f, 0.0f }, KeyframeOf<float>{ 0.25f, -3.0f },
					KeyframeOf<float>{ 0.5f, 3.0f }, KeyframeOf<float>{ 0.75f, -2.0f },
					KeyframeOf<float>{ 1.0f, 0.0f } },
				Timing{ .duration = 0.12, .easing = Easing::EaseOut });
		}

		FieldOptions options_;
		std::wstring labelValue_;
		std::wstring descriptionValue_;
		std::wstring errorValue_;
		std::wstring htmlForValue_;
		Container* stack_ = nullptr;
		Container* controlSlot_ = nullptr;
		TextBlock* labelBlock_ = nullptr;
		TextBlock* descriptionBlock_ = nullptr;
		TextBlock* errorBlock_ = nullptr;
		WidgetFacade* control_ = nullptr;
		std::function<void()> onLabelActivate_;
	};

} // namespace ui

#endif  // FUSION_UI_COMPONENTS_INPUTS_FIELD_HPP
