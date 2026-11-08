#pragma once

// 24 个控件的 facade（第 5a 步）：只做**属性 + PreferredHeight + 最小事件**。
//
// 与 widgets.hpp 的关系：widgets.hpp 定义 WidgetFacade/WidgetContext + 前 6 个控件，
// 本文件在它之后补齐另外 18 个；widgets.hpp 末尾 include 本文件，保证用户只
// include "ui/widgets.hpp" 就能拿到全部 24 个 facade。
//
// 规则（R29 / docs/EVENTS.md）：
//   · 对外状态一律 Property 成员：text / checked / selected / value / items /
//     accentColor / expanded / pressed / scrollOffset…，不许 SetXxx()/Xxx()。
//   · PreferredHeight() 返回 **facade 成员** preferredHeight（SizeHint 落点）。
//   · 事件本轮只接 OnClick / OnInput（OnFocus/OnBlur 留 5b 事件矩阵）。
//   · text / accentColor / value(float) 等仍走 WidgetCell，帧首统一 commit。

#include "ui/widgets.hpp"

namespace ui {

	// ------------------------------------------------------------------
	// Avatar
	// ------------------------------------------------------------------
	class Avatar final : public WidgetFacade {
	public:
		struct Options {
			std::wstring initials;
			float fontSize = 0.0f;
		};

		Avatar(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Avatar>(
				  options_.initials,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(),
					  detail::ResolveFontSize(context, options_.fontSize),
					  DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.accentColor, context.theme.surfaceColor, context.theme.textColor)) {
			component_ = widget_.get();
			preferredHeight = 48.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Property<std::wstring> initials = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->initials.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->initials = value; } });

		float preferredHeight = 48.0f;

	private:
		fusion::ui::detail::Avatar* Raw() const { return static_cast<fusion::ui::detail::Avatar*>(component_); }
		Options options_;
		std::unique_ptr<fusion::ui::detail::Avatar> widget_;
	};

	// ------------------------------------------------------------------
	// Badge
	// ------------------------------------------------------------------
	class Badge final : public WidgetFacade {
	public:
		struct Options {
			std::wstring text;
			float fontSize = 0.0f;
		};

		Badge(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Badge>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(),
					  detail::ResolveFontSize(context, options_.fontSize),
					  DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.accentColor, context.theme.textColor)) {
			component_ = widget_.get();
			preferredHeight = 24.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Property<std::wstring> text = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
			[this](const std::wstring& value) { textCell_.Store(value); });

		float preferredHeight = 24.0f;

	private:
		fusion::ui::detail::Badge* Raw() const { return static_cast<fusion::ui::detail::Badge*>(component_); }
		Options options_;
		std::unique_ptr<fusion::ui::detail::Badge> widget_;
		WidgetCell<std::wstring> textCell_{ [this](const std::wstring& value) {
			if (auto* widget = Raw()) { widget->text = value; }
		} };
	};

	// ------------------------------------------------------------------
	// ChipStrip
	// ------------------------------------------------------------------
	class ChipStrip final : public WidgetFacade {
	public:
		struct Options {
			std::wstring label;
			std::vector<std::wstring> items;
		};

		ChipStrip(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ChipStrip>(
				  options_.label,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(), context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(), context.theme.captionFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.surfaceColor, context.theme.accentColor,
				  context.theme.outlineColor, context.theme.textColor, options_.items)) {
			component_ = widget_.get();
			preferredHeight = 68.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		// 只读：芯片内容在构造时定下（改 items 需要重建控件，5b 再做）。
		Property<std::vector<std::wstring>> items = Property<std::vector<std::wstring>>(
			[this] { return options_.items; });

		float preferredHeight = 68.0f;

	private:
		Options options_;
		std::unique_ptr<fusion::ui::detail::ChipStrip> widget_;
	};

	// ------------------------------------------------------------------
	// ComboBox
	// ------------------------------------------------------------------
	class ComboBox final : public WidgetFacade {
	public:
		struct Options {
			std::vector<std::wstring> items;
		};

		ComboBox(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ComboBox>(
				  options_.items,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(), context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.surfaceColor, context.theme.accentColor,
				  context.theme.outlineColor, context.theme.textColor,
				  [this](std::wstring_view value) { onInput_.Emit(value); })) {
			component_ = widget_.get();
			preferredHeight = 44.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Connection OnInput(std::function<void(std::wstring_view)> callback) {
			return onInput_.Connect(std::move(callback));
		}

		Property<std::vector<std::wstring>> items = Property<std::vector<std::wstring>>(
			[this] { return options_.items; });

		float preferredHeight = 44.0f;

	private:
		Options options_;
		std::unique_ptr<fusion::ui::detail::ComboBox> widget_;
		Signal<std::wstring_view> onInput_;
	};

	// ------------------------------------------------------------------
	// ExpandableNote
	// ------------------------------------------------------------------
	class ExpandableNote final : public WidgetFacade {
	public:
		struct Options {
			std::wstring title;
			std::wstring body;
		};

		ExpandableNote(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ExpandableNote>(
				  options_.title, options_.body,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(), context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_WRAP),
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(), context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_WRAP),
				  context.theme.surfaceColor, context.theme.outlineColor,
				  context.theme.textColor, context.theme.mutedTextColor)) {
			component_ = widget_.get();
			preferredHeight = 96.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Property<std::wstring> title = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->title.Get() : std::wstring{}; },
			[this](const std::wstring& value) { titleCell_.Store(value); });
		Property<std::wstring> body = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->body.Get() : std::wstring{}; },
			[this](const std::wstring& value) { bodyCell_.Store(value); });
		Property<bool> expanded = Property<bool>(
			[this] { const auto* widget = Raw(); return widget ? widget->expanded.Get() : false; },
			[this](bool value) { if (auto* widget = Raw()) { widget->expanded = value; } });

		float preferredHeight = 96.0f;

	private:
		fusion::ui::detail::ExpandableNote* Raw() const {
			return static_cast<fusion::ui::detail::ExpandableNote*>(component_);
		}
		Options options_;
		std::unique_ptr<fusion::ui::detail::ExpandableNote> widget_;
		WidgetCell<std::wstring> titleCell_{ [this](const std::wstring& value) {
			if (auto* widget = Raw()) { widget->title = value; }
		} };
		WidgetCell<std::wstring> bodyCell_{ [this](const std::wstring& value) {
			if (auto* widget = Raw()) { widget->body = value; }
		} };
	};

	// ------------------------------------------------------------------
	// ImageButton
	// ------------------------------------------------------------------
	class ImageButton final : public WidgetFacade {
	public:
		struct Options {
			std::wstring text;
			float fontSize = 0.0f;
		};

		ImageButton(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ImageButton>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(),
					  detail::ResolveFontSize(context, options_.fontSize),
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.surfaceColor, context.theme.accentColor,
				  context.theme.outlineColor, context.theme.textColor,
				  [this] { onClick_.Emit(); })) {
			component_ = widget_.get();
			preferredHeight = 44.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Connection OnClick(std::function<void()> callback) {
			return onClick_.Connect(std::move(callback));
		}

		Property<std::wstring> text = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
			[this](const std::wstring& value) { textCell_.Store(value); });

		float preferredHeight = 44.0f;

	private:
		fusion::ui::detail::ImageButton* Raw() const {
			return static_cast<fusion::ui::detail::ImageButton*>(component_);
		}
		Options options_;
		std::unique_ptr<fusion::ui::detail::ImageButton> widget_;
		Signal<> onClick_;
		WidgetCell<std::wstring> textCell_{ [this](const std::wstring& value) {
			if (auto* widget = Raw()) { widget->text = value; }
		} };
	};

	// ------------------------------------------------------------------
	// ImageFrame
	// ------------------------------------------------------------------
	class ImageFrame final : public WidgetFacade {
	public:
		struct Options {
			float contentWidth = 1.0f;
			float contentHeight = 1.0f;
		};

		ImageFrame(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ImageFrame>(
				  context.theme.outlineColor, context.theme.accentColor, context.theme.mutedTextColor)) {
			component_ = widget_.get();
			preferredHeight = 200.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Property<float> scrollX = Property<float>(
			[this] { const auto* widget = Raw(); return widget ? widget->scrollX.Get() : 0.0f; },
			[this](float value) { scrollXCell_.Store(value); });
		Property<float> scrollY = Property<float>(
			[this] { const auto* widget = Raw(); return widget ? widget->scrollY.Get() : 0.0f; },
			[this](float value) { scrollYCell_.Store(value); });

		void CommitFrame() override {
			scrollXCell_.Commit();
			scrollYCell_.Commit();
		}

		float preferredHeight = 200.0f;

	private:
		fusion::ui::detail::ImageFrame* Raw() const {
			return static_cast<fusion::ui::detail::ImageFrame*>(component_);
		}
		Options options_;
		std::unique_ptr<fusion::ui::detail::ImageFrame> widget_;
		WidgetCell<float> scrollXCell_{ [this](const float& value) {
			if (auto* widget = Raw()) { widget->scrollX = value; }
		} };
		WidgetCell<float> scrollYCell_{ [this](const float& value) {
			if (auto* widget = Raw()) { widget->scrollY = value; }
		} };
	};

	// ------------------------------------------------------------------
	// Knob
	// ------------------------------------------------------------------
	class Knob final : public WidgetFacade {
	public:
		struct Options {
			std::wstring label;
			float value = 0.0f;
		};

		Knob(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Knob>(
				  options_.label,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(), context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.surfaceColor, context.theme.accentColor,
				  context.theme.outlineColor, context.theme.textColor, options_.value,
				  [this](float value) { onInput_.Emit(value); })) {
			component_ = widget_.get();
			preferredHeight = 96.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Connection OnInput(std::function<void(float)> callback) {
			return onInput_.Connect(std::move(callback));
		}

		Property<std::wstring> label = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->label.Get() : std::wstring{}; },
			[this](const std::wstring& value) { labelCell_.Store(value); });
		Property<float> value = Property<float>(
			[this] { const auto* widget = Raw(); return widget ? widget->value.Get() : 0.0f; },
			[this](float newValue) { valueCell_.Store(newValue); });

		void CommitFrame() override {
			labelCell_.Commit();
			valueCell_.Commit();
		}

		float preferredHeight = 96.0f;

	private:
		fusion::ui::detail::Knob* Raw() const {
			return static_cast<fusion::ui::detail::Knob*>(component_);
		}
		Options options_;
		std::unique_ptr<fusion::ui::detail::Knob> widget_;
		Signal<float> onInput_;
		WidgetCell<std::wstring> labelCell_{ [this](const std::wstring& value) {
			if (auto* widget = Raw()) { widget->label = value; }
		} };
		WidgetCell<float> valueCell_{ [this](const float& newValue) {
			if (auto* widget = Raw()) { widget->value = newValue; }
		} };
	};

	// ------------------------------------------------------------------
	// ProgressBar
	// ------------------------------------------------------------------
	class ProgressBar final : public WidgetFacade {
	public:
		struct Options {
			std::wstring label;
		};

		ProgressBar(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ProgressBar>(
				  options_.label, context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(), context.theme.captionFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.surfaceColor, context.theme.accentColor,
				  context.theme.textColor, nullptr)) {
			component_ = widget_.get();
			preferredHeight = 44.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Property<std::wstring> label = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->label.Get() : std::wstring{}; },
			[this](const std::wstring& value) { labelCell_.Store(value); });
		Property<float> value = Property<float>(
			[this] { const auto* widget = Raw(); return widget ? widget->Value() : 0.0f; },
			[this](float newValue) { valueCell_.Store(newValue); });

		void CommitFrame() override {
			labelCell_.Commit();
			valueCell_.Commit();
		}

		float preferredHeight = 44.0f;

	private:
		fusion::ui::detail::ProgressBar* Raw() const {
			return static_cast<fusion::ui::detail::ProgressBar*>(component_);
		}
		Options options_;
		std::unique_ptr<fusion::ui::detail::ProgressBar> widget_;
		WidgetCell<std::wstring> labelCell_{ [this](const std::wstring& value) {
			if (auto* widget = Raw()) { widget->label = value; }
		} };
		WidgetCell<float> valueCell_{ [this](const float& newValue) {
			if (auto* widget = Raw()) { widget->SetValue(newValue); }
		} };
	};

	// ------------------------------------------------------------------
	// RadioButton
	// ------------------------------------------------------------------
	class RadioButton final : public WidgetFacade {
	public:
		struct Options {
			std::wstring text;
			int value = 0;
			std::shared_ptr<fusion::ui::Property<int>> group;
		};

		RadioButton(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  group_(options_.group ? options_.group : std::make_shared<fusion::ui::Property<int>>(0)),
			  widget_(std::make_unique<fusion::ui::detail::RadioButton>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(), context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.surfaceColor, context.theme.accentColor,
				  context.theme.textColor, context.theme.outlineColor,
				  group_, options_.value,
				  [this](int value) { onInput_.Emit(value); })) {
			component_ = widget_.get();
			preferredHeight = 32.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Connection OnInput(std::function<void(int)> callback) {
			return onInput_.Connect(std::move(callback));
		}

		Property<std::wstring> text = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
			[this](const std::wstring& value) { textCell_.Store(value); });
		Property<bool> selected = Property<bool>(
			[this] { const auto* widget = Raw(); return widget ? widget->selected.Get() : false; });

		void CommitFrame() override { textCell_.Commit(); }

		float preferredHeight = 32.0f;

	private:
		fusion::ui::detail::RadioButton* Raw() const {
			return static_cast<fusion::ui::detail::RadioButton*>(component_);
		}
		Options options_;
		std::shared_ptr<fusion::ui::Property<int>> group_;
		std::unique_ptr<fusion::ui::detail::RadioButton> widget_;
		Signal<int> onInput_;
		WidgetCell<std::wstring> textCell_{ [this](const std::wstring& value) {
			if (auto* widget = Raw()) { widget->text = value; }
		} };
	};

	// ------------------------------------------------------------------
	// ScrollArea
	// ------------------------------------------------------------------
	class ScrollArea final : public WidgetFacade {
	public:
		struct Options {
			float contentHeight = 0.0f;
		};

		ScrollArea(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ScrollArea>(
				  context.theme.surfaceColor, context.theme.outlineColor,
				  context.theme.accentColor, context.theme.surfaceColor)) {
			component_ = widget_.get();
			widget_->contentHeight = options_.contentHeight;
			preferredHeight = 200.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Property<float> contentHeight = Property<float>(
			[this] { const auto* widget = Raw(); return widget ? widget->contentHeight.Get() : 0.0f; },
			[this](float value) { contentHeightCell_.Store(value); });
		Property<float> scrollOffset = Property<float>(
			[this] { const auto* widget = Raw(); return widget ? widget->scrollOffset.Get() : 0.0f; },
			[this](float value) { scrollOffsetCell_.Store(value); });

		void CommitFrame() override {
			contentHeightCell_.Commit();
			scrollOffsetCell_.Commit();
		}

		float preferredHeight = 200.0f;

	private:
		fusion::ui::detail::ScrollArea* Raw() const {
			return static_cast<fusion::ui::detail::ScrollArea*>(component_);
		}
		Options options_;
		std::unique_ptr<fusion::ui::detail::ScrollArea> widget_;
		WidgetCell<float> contentHeightCell_{ [this](const float& value) {
			if (auto* widget = Raw()) { widget->contentHeight = value; }
		} };
		WidgetCell<float> scrollOffsetCell_{ [this](const float& value) {
			if (auto* widget = Raw()) { widget->scrollOffset = value; }
		} };
	};

	// ------------------------------------------------------------------
	// ScrollBar
	// ------------------------------------------------------------------
	class ScrollBar final : public WidgetFacade {
	public:
		struct Options {
			fusion::ui::detail::ScrollOrientation orientation = fusion::ui::detail::ScrollOrientation::Vertical;
			float value = 0.0f;
			float pageSize = 0.25f;
		};

		ScrollBar(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ScrollBar>(
				  options_.orientation, context.theme.surfaceColor, context.theme.accentColor,
				  context.theme.outlineColor, options_.value, options_.pageSize,
				  [this](float value) { onInput_.Emit(value); })) {
			component_ = widget_.get();
			preferredHeight = options_.orientation == fusion::ui::detail::ScrollOrientation::Horizontal ? 16.0f : 200.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Connection OnInput(std::function<void(float)> callback) {
			return onInput_.Connect(std::move(callback));
		}

		Property<float> value = Property<float>(
			[this] { const auto* widget = Raw(); return widget ? widget->Value() : 0.0f; },
			[this](float newValue) { valueCell_.Store(newValue); });

		void CommitFrame() override { valueCell_.Commit(); }

		float preferredHeight = 200.0f;

	private:
		fusion::ui::detail::ScrollBar* Raw() const {
			return static_cast<fusion::ui::detail::ScrollBar*>(component_);
		}
		Options options_;
		std::unique_ptr<fusion::ui::detail::ScrollBar> widget_;
		Signal<float> onInput_;
		WidgetCell<float> valueCell_{ [this](const float& newValue) {
			if (auto* widget = Raw()) { widget->ApplyExternalValue(newValue); }
		} };
	};

	// ------------------------------------------------------------------
	// Separator
	// ------------------------------------------------------------------
	class Separator final : public WidgetFacade {
	public:
		struct Options {
			std::wstring label;
		};

		Separator(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Separator>(
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(), context.theme.captionFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.outlineColor, context.theme.mutedTextColor, options_.label)) {
			component_ = widget_.get();
			preferredHeight = 24.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Property<std::wstring> label = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->label.Get() : std::wstring{}; },
			[this](const std::wstring& value) { labelCell_.Store(value); });

		void CommitFrame() override { labelCell_.Commit(); }

		float preferredHeight = 24.0f;

	private:
		fusion::ui::detail::Separator* Raw() const {
			return static_cast<fusion::ui::detail::Separator*>(component_);
		}
		Options options_;
		std::unique_ptr<fusion::ui::detail::Separator> widget_;
		WidgetCell<std::wstring> labelCell_{ [this](const std::wstring& value) {
			if (auto* widget = Raw()) { widget->label = value; }
		} };
	};

	// ------------------------------------------------------------------
	// Slider
	// ------------------------------------------------------------------
	class Slider final : public WidgetFacade {
	public:
		struct Options {
			std::wstring label;
			float value = 0.0f;
		};

		Slider(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Slider>(
				  options_.label, context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(), context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.surfaceColor, context.theme.accentColor,
				  context.theme.textColor, context.theme.outlineColor, options_.value,
				  [this](float value) { onInput_.Emit(value); })) {
			component_ = widget_.get();
			preferredHeight = 44.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Connection OnInput(std::function<void(float)> callback) {
			return onInput_.Connect(std::move(callback));
		}

		Property<std::wstring> label = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->label.Get() : std::wstring{}; },
			[this](const std::wstring& value) { labelCell_.Store(value); });
		Property<float> value = Property<float>(
			[this] { const auto* widget = Raw(); return widget ? widget->value.Get() : 0.0f; },
			[this](float newValue) { valueCell_.Store(newValue); });

		void CommitFrame() override {
			labelCell_.Commit();
			valueCell_.Commit();
		}

		float preferredHeight = 44.0f;

	private:
		fusion::ui::detail::Slider* Raw() const {
			return static_cast<fusion::ui::detail::Slider*>(component_);
		}
		Options options_;
		std::unique_ptr<fusion::ui::detail::Slider> widget_;
		Signal<float> onInput_;
		WidgetCell<std::wstring> labelCell_{ [this](const std::wstring& value) {
			if (auto* widget = Raw()) { widget->label = value; }
		} };
		WidgetCell<float> valueCell_{ [this](const float& newValue) {
			if (auto* widget = Raw()) { widget->value = newValue; }
		} };
	};

	// ------------------------------------------------------------------
	// Spinner
	// ------------------------------------------------------------------
	class Spinner final : public WidgetFacade {
	public:
		struct Options {
			float strokeWidth = 3.0f;
		};

		Spinner(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Spinner>(
				  context.d2dFactory,
				  context.theme.accentColor, context.theme.outlineColor, options_.strokeWidth)) {
			component_ = widget_.get();
			preferredHeight = 48.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		float preferredHeight = 48.0f;

	private:
		Options options_;
		std::unique_ptr<fusion::ui::detail::Spinner> widget_;
	};

	// ------------------------------------------------------------------
	// Table
	// ------------------------------------------------------------------
	class Table final : public WidgetFacade {
	public:
		struct Options {
			std::vector<std::wstring> headers;
			std::vector<std::vector<std::wstring>> rows;
		};

		Table(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Table>(
				  options_.headers, options_.rows,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(), context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.surfaceColor, context.theme.outlineColor,
				  context.theme.textColor, context.theme.mutedTextColor)) {
			component_ = widget_.get();
			preferredHeight = 200.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Property<std::vector<std::wstring>> headers = Property<std::vector<std::wstring>>(
			[this] { return options_.headers; });

		float preferredHeight = 200.0f;

	private:
		Options options_;
		std::unique_ptr<fusion::ui::detail::Table> widget_;
	};

	// ------------------------------------------------------------------
	// Tabs
	// ------------------------------------------------------------------
	class Tabs final : public WidgetFacade {
	public:
		struct Options {
			std::vector<std::wstring> items;
			int selected = 0;
		};

		Tabs(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Tabs>(
				  options_.items, context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(), context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.accentColor, context.theme.outlineColor,
				  context.theme.textColor, context.theme.mutedTextColor, options_.selected,
				  [this](int value) { onInput_.Emit(value); })) {
			component_ = widget_.get();
			preferredHeight = 40.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Connection OnInput(std::function<void(int)> callback) {
			return onInput_.Connect(std::move(callback));
		}

		Property<int> selected = Property<int>(
			[this] { const auto* widget = Raw(); return widget ? widget->selected.Get() : 0; },
			[this](int value) { selectedCell_.Store(value); });
		Property<std::vector<std::wstring>> items = Property<std::vector<std::wstring>>(
			[this] { return options_.items; });

		void CommitFrame() override { selectedCell_.Commit(); }

		float preferredHeight = 40.0f;

	private:
		fusion::ui::detail::Tabs* Raw() const {
			return static_cast<fusion::ui::detail::Tabs*>(component_);
		}
		Options options_;
		std::unique_ptr<fusion::ui::detail::Tabs> widget_;
		Signal<int> onInput_;
		WidgetCell<int> selectedCell_{ [this](const int& value) {
			if (auto* widget = Raw()) { widget->selected = value; }
		} };
	};

	// ------------------------------------------------------------------
	// ToggleButton
	// ------------------------------------------------------------------
	class ToggleButton final : public WidgetFacade {
	public:
		struct Options {
			std::wstring text;
			bool pressed = false;
		};

		ToggleButton(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ToggleButton>(
				  options_.text, context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context.dwriteFactory.Get(), context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.theme.surfaceColor, context.theme.accentColor,
				  context.theme.outlineColor, context.theme.textColor, options_.pressed,
				  [this](bool value) { onInput_.Emit(value); })) {
			component_ = widget_.get();
			preferredHeight = 44.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }
		float PreferredHeight() const override { return preferredHeight; }

		Connection OnInput(std::function<void(bool)> callback) {
			return onInput_.Connect(std::move(callback));
		}

		Property<std::wstring> text = Property<std::wstring>(
			[this] { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
			[this](const std::wstring& value) { textCell_.Store(value); });
		Property<bool> pressed = Property<bool>(
			[this] { const auto* widget = Raw(); return widget ? widget->pressed.Get() : false; },
			[this](bool value) { if (auto* widget = Raw()) { widget->pressed = value; } });

		void CommitFrame() override { textCell_.Commit(); }

		float preferredHeight = 44.0f;

	private:
		fusion::ui::detail::ToggleButton* Raw() const {
			return static_cast<fusion::ui::detail::ToggleButton*>(component_);
		}
		Options options_;
		std::unique_ptr<fusion::ui::detail::ToggleButton> widget_;
		Signal<bool> onInput_;
		WidgetCell<std::wstring> textCell_{ [this](const std::wstring& value) {
			if (auto* widget = Raw()) { widget->text = value; }
		} };
	};

} // namespace ui