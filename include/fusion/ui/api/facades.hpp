#ifndef FUSION_UI_API_FACADES_HPP
#define FUSION_UI_API_FACADES_HPP
#include "fusion/ui/api/facades.hpp"
#include "fusion/ui/components/primitives/avatar.hpp"

// 24 个控件的 facade（第 5a 步）：只做**属性 + PreferredHeight + 最小事件**。
//
// 与 widgets.hpp 的关系：widgets.hpp 定义 WidgetFacade/WidgetContext + 前 6 个控件，
// 本文件在它之后补齐另外 18 个；widgets.hpp 末尾 include 本文件，保证用户只
// include "ui/api/widgets.hpp" 就能拿到全部 24 个 facade。
//
// 规则（R29 / docs/EVENTS.md）：
//   · 对外状态一律 Property 成员：text / checked / selected / value / items /
//     accentColor / expanded / pressed / scrollOffset…，不许 SetXxx()/Xxx()。
//   · PreferredHeight() 返回 **facade 成员** preferredHeight（SizeHint 落点）。
//   · 事件本轮只接 OnClick / OnInput（OnFocus/OnBlur 留 5b 事件矩阵）。
//   · text / accentColor / value(float) 等仍走 WidgetCell，帧首统一 commit。

#include "fusion/ui/api/widgets.hpp"
#include "fusion/ui/components/data/expandable_note.hpp"
#include "fusion/ui/components/data/scroll_surface.hpp"
#include "fusion/ui/components/primitives/badge.hpp"
#include "fusion/ui/components/primitives/chip_strip.hpp"
#include "fusion/ui/components/inputs/combobox.hpp"
#include "fusion/ui/components/primitives/image_button.hpp"
#include "fusion/ui/components/data/image_frame.hpp"
#include "fusion/ui/components/primitives/knob.hpp"
#include "fusion/ui/components/primitives/progress_bar.hpp"
#include "fusion/ui/components/primitives/radio_button.hpp"
#include "fusion/ui/components/data/scroll_bar.hpp"
#include "fusion/ui/components/primitives/separator.hpp"
#include "fusion/ui/components/primitives/slider.hpp"
#include "fusion/ui/components/primitives/spinner.hpp"
#include "fusion/ui/components/data/table.hpp"
#include "fusion/ui/components/data/tabs.hpp"
#include "fusion/ui/components/primitives/toggle_button.hpp"

namespace ui {

	// ------------------------------------------------------------------
	// Avatar
	// ------------------------------------------------------------------
	class Avatar final : public LeafFacade {
	public:
		struct Options {
			std::wstring initials;
			float fontSize = 0.0f;
			// 6a-6b: weight. Default NORMAL = v1 gallery baseline (gallery passes NORMAL).
			bool bold = false;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Avatar(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Avatar>(
				  options_.initials,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context,
					  detail::ResolveFontSize(context, options_.fontSize),
					  options_.bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.primary, context.tokens.background, context.tokens.foreground)) {
			component_ = widget_.get();
			InitPreferredHeight(context, 48.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Property<std::wstring&> initials = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->initials.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->initials = value; } });


	private:
		fusion::ui::detail::Avatar* Raw() const { return static_cast<fusion::ui::detail::Avatar*>(component_); }
		Options options_;
		std::unique_ptr<fusion::ui::detail::Avatar> widget_;
	};

	// ------------------------------------------------------------------
	// Badge
	// ------------------------------------------------------------------
	class Badge final : public LeafFacade {
	public:
		struct Options {
			std::wstring text;
			float fontSize = 0.0f;
			// 6a-6b: weight. Default NORMAL = v1 gallery baseline.
			bool bold = false;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Badge(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Badge>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context,
					  options_.fontSize > 0.0f ? options_.fontSize : context.theme.captionFontSize,
					  options_.bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.primary, context.tokens.foreground)) {
			component_ = widget_.get();
			InitPreferredHeight(context, 24.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Property<std::wstring&> text = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
			[this](const std::wstring& value) { textCell_.Store(value); });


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
	class ChipStrip final : public LeafFacade {
	public:
		struct Options {
			std::wstring label;
			std::vector<std::wstring> items;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		ChipStrip(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ChipStrip>(
				  options_.label,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  detail::CreateWidgetTextFormat(context, context.theme.captionFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.muted, context.tokens.primary,
				  context.tokens.border, context.tokens.foreground, options_.items)) {
			component_ = widget_.get();
			InitPreferredHeight(context, 68.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		// 只读：芯片内容在构造时定下（改 items 需要重建控件，5b 再做）。
		Property<std::vector<std::wstring>&> items = Property<std::vector<std::wstring>&>(
			[this] { return options_.items; });


	private:
		Options options_;
		std::unique_ptr<fusion::ui::detail::ChipStrip> widget_;
	};

	// ------------------------------------------------------------------
	// ComboBox
	// ------------------------------------------------------------------
	class ComboBox final : public ComponentFacade {
	public:
		struct Options {
			std::vector<std::wstring> items;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		ComboBox(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ComboBox>(
				  options_.items,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.background, context.tokens.primary,
				  context.tokens.border, context.tokens.foreground,
				  [this](std::wstring_view value) { onInput_.Emit(value); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 44.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnInput(std::function<void(std::wstring_view)> callback) {
			return onInput_.Connect(std::move(callback));
		}

		Property<std::vector<std::wstring>&> items = Property<std::vector<std::wstring>&>(
			[this] { return options_.items; });


	private:
		Options options_;
		std::unique_ptr<fusion::ui::detail::ComboBox> widget_;
		Signal<std::wstring_view> onInput_;
	};

	// ------------------------------------------------------------------
	// ExpandableNote
	// ------------------------------------------------------------------
	class ExpandableNote final : public LeafFacade {
	public:
		struct Options {
			std::wstring title;
			std::wstring body;
			// 6a-6b: title weight. Default SEMI_BOLD = facade 原行为（demo 不变）；gallery 传 false。
			bool boldTitle = true;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		ExpandableNote(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ExpandableNote>(
				  options_.title, options_.body,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.theme.bodyFontSize,
					  options_.boldTitle ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_WRAP),
				  detail::CreateWidgetTextFormat(context, context.theme.captionFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_WRAP),
				  context.tokens.muted, context.tokens.border,
				  context.tokens.foreground, context.tokens.mutedForeground)) {
			component_ = widget_.get();
			InitPreferredHeight(context, 96.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Property<std::wstring&> title = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->title.Get() : std::wstring{}; },
			[this](const std::wstring& value) { titleCell_.Store(value); });
		Property<std::wstring&> body = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->body.Get() : std::wstring{}; },
			[this](const std::wstring& value) { bodyCell_.Store(value); });
		Property<bool&> expanded = Property<bool&>(
			[this] { const auto* widget = Raw(); return widget ? widget->expanded.Get() : false; },
			[this](bool value) { if (auto* widget = Raw()) { widget->expanded = value; } });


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
	class ImageButton final : public ComponentFacade {
	public:
		struct Options {
			std::wstring text;
			float fontSize = 0.0f;
			fusion::ui::detail::ImageButtonGlyph glyph = fusion::ui::detail::ImageButtonGlyph::Default;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		ImageButton(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ImageButton>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context,
					  detail::ResolveFontSize(context, options_.fontSize),
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.background, context.tokens.primary,
				  context.tokens.border, context.tokens.foreground,
				  [this] { onClick_.Emit(); }, options_.glyph)) {
			component_ = widget_.get();
			InitPreferredHeight(context, 44.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnClick(std::function<void()> callback) {
			return onClick_.Connect(std::move(callback));
		}

		Property<std::wstring&> text = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
			[this](const std::wstring& value) { textCell_.Store(value); });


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
	class ImageFrame final : public LeafFacade {
	public:
		struct Options {
			// 0 = 未指定比例（不参与 SizeHint，沿用默认高度）；>0 时按比例算高度。
			float contentWidth = 0.0f;
			float contentHeight = 0.0f;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		ImageFrame(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ImageFrame>(
				  context.tokens.border, context.tokens.primary, context.tokens.muted)) {
			component_ = widget_.get();
			InitPreferredHeight(context, 200.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		// 8b：按图片比例算高度（宽度已知时）。旧 API 显式 preferredHeight 仍优先。
		[[nodiscard]] float ContentHeight(float availableWidth) const override {
			if (options_.contentWidth <= 0.0f || options_.contentHeight <= 0.0f) {
				return 0.0f;
			}
			float width = availableWidth;
			// 显式 preferredWidth 时按它算比例（Column 给的可用宽度可能更宽）。
			if (PreferredWidth() > 0.0f) {
				width = PreferredWidth();
			}
			if (width <= 0.0f && widget_) {
				const D2D1_RECT_F bounds = widget_->Bounds();
				width = bounds.right - bounds.left;
			}
			if (width <= 1.0f) {
				return 0.0f;
			}
			return width * options_.contentHeight / options_.contentWidth;
		}

		Property<float&> scrollX = Property<float&>(
			[this] { const auto* widget = Raw(); return widget ? widget->scrollX.Get() : 0.0f; },
			[this](float value) { scrollXCell_.Store(value); });
		Property<float&> scrollY = Property<float&>(
			[this] { const auto* widget = Raw(); return widget ? widget->scrollY.Get() : 0.0f; },
			[this](float value) { scrollYCell_.Store(value); });

		void CommitFrame() override {
			scrollXCell_.Commit();
			scrollYCell_.Commit();
		}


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
	class Knob final : public LeafFacade {
	public:
		struct Options {
			std::wstring label;
			float value = 0.0f;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Knob(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Knob>(
				  options_.label,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.theme.captionFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.muted, context.tokens.primary,
				  context.tokens.border, context.tokens.foreground, options_.value,
				  [this](float value) { onInput_.Emit(value); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 96.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnInput(std::function<void(float)> callback) {
			return onInput_.Connect(std::move(callback));
		}

		Property<std::wstring&> label = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->label.Get() : std::wstring{}; },
			[this](const std::wstring& value) { labelCell_.Store(value); });
		Property<float&> value = Property<float&>(
			[this] { const auto* widget = Raw(); return widget ? widget->value.Get() : 0.0f; },
			[this](float newValue) { valueCell_.Store(newValue); });

		void CommitFrame() override {
			labelCell_.Commit();
			valueCell_.Commit();
		}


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
	class ProgressBar final : public LeafFacade {
	public:
		struct Options {
			std::wstring label;
			// 6a-6b: external animation clock (host's UIAnimation). null = internal value animation.
			fusion::ui::UIAnimation* animation = nullptr;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		ProgressBar(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ProgressBar>(
				  options_.label, context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.theme.captionFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.muted, context.tokens.primary,
				  context.tokens.foreground, options_.animation)) {
			component_ = widget_.get();
			InitPreferredHeight(context, 44.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Property<std::wstring&> label = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->label.Get() : std::wstring{}; },
			[this](const std::wstring& value) { labelCell_.Store(value); });
		Property<float&> value = Property<float&>(
			[this] { const auto* widget = Raw(); return widget ? widget->Value() : 0.0f; },
			[this](float newValue) { valueCell_.Store(newValue); });

		void CommitFrame() override {
			labelCell_.Commit();
			valueCell_.Commit();
		}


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
	class RadioButton final : public LeafFacade {
	public:
		struct Options {
			std::wstring text;
			int value = 0;
			std::shared_ptr<fusion::ui::Property<int>> group;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		RadioButton(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  group_(options_.group ? options_.group : std::make_shared<fusion::ui::Property<int>>(0)),
			  widget_(std::make_unique<fusion::ui::detail::RadioButton>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.background, context.tokens.primary,
				  context.tokens.foreground, context.tokens.border,
				  group_, options_.value,
				  [this](int value) { onInput_.Emit(value); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 32.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnInput(std::function<void(int)> callback) {
			return onInput_.Connect(std::move(callback));
		}

		Property<std::wstring&> text = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
			[this](const std::wstring& value) { textCell_.Store(value); });
		Property<bool&> selected = Property<bool&>(
			[this] { const auto* widget = Raw(); return widget ? widget->selected.Get() : false; });

		void CommitFrame() override { textCell_.Commit(); }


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
	class ScrollArea final : public ComponentFacade {
	public:
		struct Options {
			float contentHeight = 0.0f;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		ScrollArea(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ScrollSurface>(
				  context.tokens.background, context.tokens.border,
				  context.tokens.primary, context.tokens.background)) {
			component_ = widget_.get();
			widget_->contentHeight = options_.contentHeight;
			InitPreferredHeight(context, 200.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Property<float&> contentHeight = Property<float&>(
			[this] { const auto* widget = Raw(); return widget ? widget->contentHeight.Get() : 0.0f; },
			[this](float value) { contentHeightCell_.Store(value); });
		Property<float&> scrollOffset = Property<float&>(
			[this] { const auto* widget = Raw(); return widget ? widget->scrollOffset.Get() : 0.0f; },
			[this](float value) { scrollOffsetCell_.Store(value); });

		void CommitFrame() override {
			contentHeightCell_.Commit();
			scrollOffsetCell_.Commit();
		}


	private:
		fusion::ui::detail::ScrollSurface* Raw() const {
			return static_cast<fusion::ui::detail::ScrollSurface*>(component_);
		}
		Options options_;
		std::unique_ptr<fusion::ui::detail::ScrollSurface> widget_;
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
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		ScrollBar(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ScrollBar>(
				  fusion::ui::detail::ScrollBar::Options{
					  .vertical = options_.orientation == fusion::ui::detail::ScrollOrientation::Vertical,
				  })) {
			component_ = widget_.get();
			adapter_.owner = this;
			widget_->Bind(&adapter_);
			// 独立滚动条（gallery 演示页）没有"内容宿主"，显式常驻（R38 的 alwaysVisible 例外）。
			widget_->SetAlwaysVisible(true);
			InitPreferredHeight(context, options_.orientation == fusion::ui::detail::ScrollOrientation::Horizontal ? 16.0f : 200.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnInput(std::function<void(float)> callback) {
			return onInput_.Connect(std::move(callback));
		}

		Property<float&> value = Property<float&>(
			[this] { return value_; },
			[this](float newValue) { valueCell_.Store(newValue); });

		void CommitFrame() override { valueCell_.Commit(); }


	private:
		fusion::ui::detail::ScrollBar* Raw() const {
			return static_cast<fusion::ui::detail::ScrollBar*>(component_);
		}

		// R24/R38：独立 ScrollBar 只是一个内容契约适配器；值 0..1，pageSize = 可视比例。
		struct Adapter final : fusion::ui::ScrollableContent {
			ScrollBar* owner = nullptr;
			[[nodiscard]] float ContentHeight() const override { return 1.0f; }
			[[nodiscard]] float ViewportHeight() const override { return (std::max)(0.05f, owner->options_.pageSize); }
			[[nodiscard]] float ScrollY() const override { return owner->value_; }
			void SetScrollY(float value) override {
				owner->value_ = (std::clamp)(value, 0.0f, 1.0f);
				owner->onInput_.Emit(owner->value_);
			}
		};

		Options options_;
		Adapter adapter_{};
		std::unique_ptr<fusion::ui::detail::ScrollBar> widget_;
		Signal<float> onInput_;
		float value_ = 0.0f;
		WidgetCell<float> valueCell_{ [this](const float& newValue) {
			value_ = (std::clamp)(newValue, 0.0f, 1.0f);
			if (auto* widget = Raw()) {
				widget->ScrollTo(value_);
			}
		} };
	};

	// ------------------------------------------------------------------
	// Separator
	// ------------------------------------------------------------------
	class Separator final : public LeafFacade {
	public:
		struct Options {
			std::wstring label;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Separator(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Separator>(
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.theme.captionFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.border, context.tokens.mutedForeground, options_.label)) {
			component_ = widget_.get();
			InitPreferredHeight(context, 24.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Property<std::wstring&> label = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->label.Get() : std::wstring{}; },
			[this](const std::wstring& value) { labelCell_.Store(value); });

		void CommitFrame() override { labelCell_.Commit(); }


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
	class Slider final : public LeafFacade {
	public:
		struct Options {
			std::wstring label;
			float value = 0.0f;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Slider(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Slider>(
				  options_.label, context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.theme.captionFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.muted, context.tokens.primary,
				  context.tokens.foreground, context.tokens.border, options_.value,
				  [this](float value) { onInput_.Emit(value); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 44.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnInput(std::function<void(float)> callback) {
			return onInput_.Connect(std::move(callback));
		}

		Property<std::wstring&> label = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->label.Get() : std::wstring{}; },
			[this](const std::wstring& value) { labelCell_.Store(value); });
		Property<float&> value = Property<float&>(
			[this] { const auto* widget = Raw(); return widget ? widget->value.Get() : 0.0f; },
			[this](float newValue) { valueCell_.Store(newValue); });

		void CommitFrame() override {
			labelCell_.Commit();
			valueCell_.Commit();
		}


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
	class Spinner final : public LeafFacade {
	public:
		struct Options {
			float strokeWidth = 3.0f;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Spinner(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Spinner>(
				  context.d2dFactory,
				  context.tokens.primary, context.tokens.border, options_.strokeWidth)) {
			component_ = widget_.get();
			InitPreferredHeight(context, 48.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }


	private:
		Options options_;
		std::unique_ptr<fusion::ui::detail::Spinner> widget_;
	};

	// ------------------------------------------------------------------
	// Table
	// ------------------------------------------------------------------
	class Table final : public ComponentFacade {
	public:
		struct Options {
			std::vector<std::wstring> headers;
			std::vector<std::vector<std::wstring>> rows;
			// 6a-6b: font size. Default 11.5 = v1 gallery baseline (caption).
			float fontSize = 11.5f;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Table(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Table>(
				  options_.headers, options_.rows,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, options_.fontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.background, context.tokens.border,
				  context.tokens.foreground, context.tokens.mutedForeground)) {
			component_ = widget_.get();
			InitPreferredHeight(context, 200.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Property<std::vector<std::wstring>&> headers = Property<std::vector<std::wstring>&>(
			[this] { return options_.headers; });


	private:
		Options options_;
		std::unique_ptr<fusion::ui::detail::Table> widget_;
	};

	// ------------------------------------------------------------------
	// Tabs
	// ------------------------------------------------------------------
	class Tabs final : public ComponentFacade {
	public:
		struct Options {
			std::vector<std::wstring> items;
			int selected = 0;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Tabs(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Tabs>(
				  options_.items, context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.primary, context.tokens.border,
				  context.tokens.foreground, context.tokens.mutedForeground, options_.selected,
				  [this](int value) { onInput_.Emit(value); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 40.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnInput(std::function<void(int)> callback) {
			return onInput_.Connect(std::move(callback));
		}

		Property<int&> selected = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->selected.Get() : 0; },
			[this](int value) { selectedCell_.Store(value); });
		Property<std::vector<std::wstring>&> items = Property<std::vector<std::wstring>&>(
			[this] { return options_.items; });

		void CommitFrame() override { selectedCell_.Commit(); }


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
	class ToggleButton final : public ComponentFacade {
	public:
		struct Options {
			std::wstring text;
			bool pressed = false;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		ToggleButton(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::ToggleButton>(
				  options_.text, context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.theme.bodyFontSize,
					  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
					  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.background, context.tokens.primary,
				  context.tokens.border, context.tokens.foreground, options_.pressed,
				  [this](bool value) { onInput_.Emit(value); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 44.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnInput(std::function<void(bool)> callback) {
			return onInput_.Connect(std::move(callback));
		}

		Property<std::wstring&> text = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
			[this](const std::wstring& value) { textCell_.Store(value); });
		Property<bool&> pressed = Property<bool&>(
			[this] { const auto* widget = Raw(); return widget ? widget->pressed.Get() : false; },
			[this](bool value) { if (auto* widget = Raw()) { widget->pressed = value; } });

		void CommitFrame() override { textCell_.Commit(); }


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

// ------------------------------------------------------------------
	// Spacer（5c）：纯占位，没有底层组件；只参与布局。
	//   · width / height：固定占位尺寸（Column 里用 height，Row 里用 width）；
	//   · grow：>0 时按权重吃父容器的剩余空间（= stretch）。
	// 用法：form.Add<ui::Spacer>({ .height = 12.0f }); 或 { .grow = 1.0f }。
	// ------------------------------------------------------------------
	class Spacer final : public LeafFacade {
	public:
		struct Options {
			Size width = 0.0f;
			Size height = 0.0f;
			float grow = 0.0f;
		};

		Spacer(const detail::WidgetContext& context, Options options) {
			preferredWidth = options.width.value;
			stretch = options.grow;
			InitPreferredHeight(context, options.height.value);
		}

		// 没有底层组件：场景里不会多出一笔绘制，只占布局空间。
		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return nullptr;
		}
	};

} // namespace ui

#endif  // FUSION_UI_API_FACADES_HPP
