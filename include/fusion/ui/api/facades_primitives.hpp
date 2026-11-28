#ifndef FUSION_UI_API_FACADES_PRIMITIVES_HPP
#define FUSION_UI_API_FACADES_PRIMITIVES_HPP

// P0 primitives 的 facade：ui::Label / Kbd / Skeleton / Empty / Alert / Toast /
// Tooltip / Card / Pagination / Breadcrumb（并行 track：primitives）。
//
// 统一约定（与 ui/api/facades.hpp 一致）：
//   · 对外状态一律 Property（R29）：text / title / description / current / items …
//     动作保留括号（close()/dismiss()/hide()/goTo()/activate()）。
//   · 颜色/圆角/间距只从 WidgetContext.tokens 取（R18/R19），字体走 FontSpec（R16）。
//   · 尺寸与 PreferredHeight 参与现有布局；动画全部在 detail 组件里走
//     AnimateSlot / ui::animate（R23）。
//
// 用法：container.Add<ui::Label>({ .text = L"邮箱", .htmlFor = L"email" });

#include "fusion/ui/api/widgets.hpp"

#include "fusion/ui/components/data/alert.hpp"
#include "fusion/ui/components/data/breadcrumb.hpp"
#include "fusion/ui/components/data/card.hpp"
#include "fusion/ui/components/data/empty_state.hpp"
#include "fusion/ui/components/primitives/badge.hpp"
#include "fusion/ui/components/primitives/kbd.hpp"
#include "fusion/ui/components/primitives/panel.hpp"
#include "fusion/ui/components/primitives/label.hpp"
#include "fusion/ui/components/data/pagination.hpp"
#include "fusion/ui/components/primitives/skeleton.hpp"
#include "fusion/ui/components/text/text_block.hpp"
#include "fusion/ui/components/overlays/toast.hpp"
#include "fusion/ui/components/overlays/tooltip.hpp"


namespace ui {

	// ------------------------------------------------------------------
	// Label
	// ------------------------------------------------------------------
	class Label final : public LeafFacade {
	public:
		struct Options {
			std::wstring text;
			std::wstring htmlFor;
			bool disabled = false;
			float fontSize = 14.0f;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Label(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Label>(
				  options_.text,
				  options_.htmlFor,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, options_.fontSize, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.foreground,
				  context.tokens.mutedForeground)) {
			component_ = widget_.get();
			widget_->enabled = !options_.disabled;
			widget_->SetActivateSink([this]() { onClick_.Emit(); });
			InitPreferredHeight(context, 20.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		// 文本度量：baseline 锚线用（相对 bounds.top）。
		[[nodiscard]] float BaselineOffset() const override { return options_.fontSize * 0.8f; }

		Connection OnClick(std::function<void()> callback) {
			return onClick_.Connect(std::move(callback));
		}

		Property<std::wstring&> text = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->text = value; } });
		Property<std::wstring&> htmlFor = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->htmlFor.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->htmlFor = value; } });
		Property<bool&> disabled = Property<bool&>(
			[this] { const auto* widget = Raw(); return widget ? !widget->Enabled() : options_.disabled; },
			[this](bool value) { if (auto* widget = Raw()) { widget->enabled = !value; } });

	private:
		fusion::ui::detail::Label* Raw() const {
			return static_cast<fusion::ui::detail::Label*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::Label> widget_;
		Signal<> onClick_;
	};

	// ------------------------------------------------------------------
	// Kbd
	// ------------------------------------------------------------------
	class Kbd final : public LeafFacade {
	public:
		struct Options {
			std::wstring text;
			float fontSize = 12.0f;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Kbd(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Kbd>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context,
					  FontSpec{ .families = { L"Cascadia Mono", L"Consolas", L"Courier New" }, .size = options_.fontSize },
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.muted,
				  context.tokens.border,
				  context.tokens.mutedForeground)) {
			component_ = widget_.get();
			InitPreferredHeight(context, 20.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Property<std::wstring&> text = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->text = value; } });

	private:
		fusion::ui::detail::Kbd* Raw() const {
			return static_cast<fusion::ui::detail::Kbd*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::Kbd> widget_;
	};

	// ------------------------------------------------------------------
	// Skeleton
	// ------------------------------------------------------------------
	class Skeleton final : public LeafFacade {
	public:
		struct Options {
			Size width = 0.0f;
			Size height = 16.0f;
			float radius = 6.0f;
		};

		Skeleton(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Skeleton>(
				  context.tokens.muted,
				  context.tokens.mutedForeground,
				  options_.radius)) {
			component_ = widget_.get();
			if (options_.width.IsFixed()) {
				preferredWidth = options_.width.value;
			}
			if (options_.height.IsFixed()) {
				preferredHeight = options_.height.value;
			}
			InitPreferredHeight(context, 16.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		// 宽高只有基类那份 Property<Size&>（R62 单语义）：`skeleton.width = 120` 改的就是
		// 布局尺寸，`= ui::Size::Auto` 就是撑满。这里只留组件自己的圆角。
		Property<float&> radius = Property<float&>(
			[this] { const auto* widget = Raw(); return widget ? widget->RadiusProperty().Get() : options_.radius; },
			[this](float value) { if (auto* widget = Raw()) { widget->RadiusProperty() = value; } });
		[[nodiscard]] float ShimmerProgress() const {
			const auto* widget = Raw();
			return widget ? widget->ShimmerProgress() : 0.0f;
		}

	private:
		fusion::ui::detail::Skeleton* Raw() const {
			return static_cast<fusion::ui::detail::Skeleton*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::Skeleton> widget_;
	};

	// ------------------------------------------------------------------
	// Empty
	// ------------------------------------------------------------------
	class Empty final : public LeafFacade {
	public:
		struct Options {
			std::wstring title = L"暂无内容";
			std::wstring description;
			std::wstring actionText;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Empty(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::EmptyState>(
				  options_.title,
				  options_.description,
				  options_.actionText,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.tokens.fontBase, DWRITE_FONT_WEIGHT_SEMI_BOLD,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  detail::CreateWidgetTextFormat(context, context.tokens.fontSm, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.foreground,
				  context.tokens.mutedForeground,
				  context.tokens.muted,
				  context.tokens.border,
				  context.tokens.primary,
				  context.tokens.primaryForeground)) {
			component_ = widget_.get();
			widget_->SetActionSink([this]() { onAction_.Emit(); });
			InitPreferredHeight(context, 200.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnAction(std::function<void()> callback) {
			return onAction_.Connect(std::move(callback));
		}

		Property<std::wstring&> title = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->title.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->title = value; } });
		Property<std::wstring&> description = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->description.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->description = value; } });
		Property<std::wstring&> actionText = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->actionText.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->actionText = value; } });
		[[nodiscard]] D2D1_RECT_F ActionRect() const {
			const auto* widget = Raw();
			return widget ? widget->ActionRect() : D2D1::RectF();
		}
		[[nodiscard]] float ActionHoverProgress() const {
			const auto* widget = Raw();
			return widget ? widget->AnimationSlotValue(L"actionHover", 0.0f) : 0.0f;
		}

	private:
		fusion::ui::detail::EmptyState* Raw() const {
			return static_cast<fusion::ui::detail::EmptyState*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::EmptyState> widget_;
		Signal<> onAction_;
	};

	// ------------------------------------------------------------------
	// Alert
	// ------------------------------------------------------------------
	class Alert final : public LeafFacade {
	public:
		using Variant = fusion::ui::detail::AlertVariant;

		struct Options {
			std::wstring title;
			std::wstring description;
			Variant variant = Variant::Info;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Alert(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Alert>(
				  options_.title,
				  options_.description,
				  options_.variant,
				  context.tokens,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.tokens.fontSm, DWRITE_FONT_WEIGHT_SEMI_BOLD,
					  DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  detail::CreateWidgetTextFormat(context, context.tokens.fontSm, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  [this]() { onClose_.Emit(); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 64.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnClose(std::function<void()> callback) {
			return onClose_.Connect(std::move(callback));
		}

		void close() {
			if (auto* widget = Raw()) {
				widget->close();
			}
		}

		Property<std::wstring&> title = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->title.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->title = value; } });
		Property<std::wstring&> description = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->description.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->description = value; } });
		Property<Variant&> variant = Property<Variant&>(
			[this] { const auto* widget = Raw(); return widget ? widget->variant.Get() : Variant::Info; },
			[this](const Variant& value) { if (auto* widget = Raw()) { widget->variant = value; } });
		[[nodiscard]] D2D1_RECT_F CloseRect() const {
			const auto* widget = Raw();
			return widget ? widget->CloseRect() : D2D1::RectF();
		}
		[[nodiscard]] float AppearProgress() const {
			const auto* widget = Raw();
			return widget ? widget->AnimationSlotValue(L"appear", 1.0f) : 1.0f;
		}

	private:
		fusion::ui::detail::Alert* Raw() const {
			return static_cast<fusion::ui::detail::Alert*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::Alert> widget_;
		Signal<> onClose_;
	};

	// ------------------------------------------------------------------
	// Toast
	// ------------------------------------------------------------------
	class Toast final : public LeafFacade {
	public:
		using Placement = fusion::ui::detail::ToastPlacement;

		struct Options {
			std::wstring title;
			std::wstring description;
			int variant = 0;
			Placement placement = Placement::BottomRight;
			double autoDismissMs = 3000.0;
			Size width = 320.0f;
		};

		Toast(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Toast>(
				  options_.title,
				  options_.description,
				  options_.variant,
				  options_.placement,
				  options_.autoDismissMs,
				  context.tokens,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.tokens.fontSm, DWRITE_FONT_WEIGHT_SEMI_BOLD,
					  DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  detail::CreateWidgetTextFormat(context, context.tokens.fontXs, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  [this]() { onClosed_.Emit(); })) {
			component_ = widget_.get();
			preferredWidth = options_.width.value;
			InitPreferredHeight(context, 76.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnClosed(std::function<void()> callback) {
			return onClosed_.Connect(std::move(callback));
		}

		void dismiss() {
			if (auto* widget = Raw()) {
				widget->dismiss();
			}
		}

		[[nodiscard]] bool Dismissing() const {
			const auto* widget = Raw();
			return widget ? widget->Dismissing() : false;
		}
		[[nodiscard]] bool Closed() const {
			const auto* widget = Raw();
			return widget ? widget->Closed() : false;
		}
		[[nodiscard]] float EnterProgress() const {
			const auto* widget = Raw();
			return widget ? widget->EnterProgress() : 1.0f;
		}
		[[nodiscard]] float ExitProgress() const {
			const auto* widget = Raw();
			return widget ? widget->ExitProgress() : 0.0f;
		}
		[[nodiscard]] D2D1_RECT_F CloseRect() const {
			const auto* widget = Raw();
			return widget ? widget->CloseRect() : D2D1::RectF();
		}

		Property<std::wstring&> title = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->title.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->title = value; } });
		Property<std::wstring&> description = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->description.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->description = value; } });
		Property<int&> variant = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->variant.Get() : 0; },
			[this](int value) { if (auto* widget = Raw()) { widget->variant = value; } });

	private:
		fusion::ui::detail::Toast* Raw() const {
			return static_cast<fusion::ui::detail::Toast*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::Toast> widget_;
		Signal<> onClosed_;
	};

	// ------------------------------------------------------------------
	// Tooltip
	// ------------------------------------------------------------------
	class Tooltip final : public LeafFacade {
	public:
		struct Options {
			std::wstring trigger = L"悬停查看";
			std::wstring text;
			double delayMs = 400.0;
			Size width = 128.0f;
		};

		Tooltip(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Tooltip>(
				  options_.trigger,
				  options_.text,
				  options_.delayMs,
				  context.tokens,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.tokens.fontSm, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  detail::CreateWidgetTextFormat(context, context.tokens.fontXs, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP))) {
			component_ = widget_.get();
			// Popup lane：真弹层，压过诊断浮层且不被卡片裁剪（R7/R37）。
			popupLane = true;
			preferredWidth = options_.width.value;
			InitPreferredHeight(context, 32.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		// 动作（R29）：立即显示气泡（预热 / 演示控制）。
		void show() {
			if (auto* widget = Raw()) {
				widget->showNow();
			}
		}

		// 动作（R29）：立即隐藏气泡（Esc / 外部控制）。
		void hide() {
			if (auto* widget = Raw()) {
				widget->hide();
			}
		}

		[[nodiscard]] bool TipVisible() const {
			const auto* widget = Raw();
			return widget ? widget->TipVisible() : false;
		}
		[[nodiscard]] bool Pending() const {
			const auto* widget = Raw();
			return widget ? widget->Pending() : false;
		}
		[[nodiscard]] bool HoverActive() const {
			const auto* widget = Raw();
			return widget ? widget->HoverActive() : false;
		}
		[[nodiscard]] int RenderCount() const {
			const auto* widget = Raw();
			return widget ? widget->RenderCount() : 0;
		}
		[[nodiscard]] int ShowStartCount() const {
			const auto* widget = Raw();
			return widget ? widget->ShowStartCount() : 0;
		}
		[[nodiscard]] int HoverOnCount() const {
			const auto* widget = Raw();
			return widget ? widget->HoverOnCount() : 0;
		}
		[[nodiscard]] int HoverOffCount() const {
			const auto* widget = Raw();
			return widget ? widget->HoverOffCount() : 0;
		}
		[[nodiscard]] double LastHoverElapsedMs() const {
			const auto* widget = Raw();
			return widget ? widget->LastHoverElapsedMs() : -1.0;
		}
		[[nodiscard]] float ShowProgress() const {
			const auto* widget = Raw();
			return widget ? widget->ShowProgress() : 0.0f;
		}
		[[nodiscard]] D2D1_RECT_F BubbleRect() const {
			const auto* widget = Raw();
			return widget ? widget->BubbleRect() : D2D1::RectF();
		}

		Property<std::wstring&> trigger = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->trigger.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->trigger = value; } });
		Property<std::wstring&> text = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->tip.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->tip = value; } });

	private:
		fusion::ui::detail::Tooltip* Raw() const {
			return static_cast<fusion::ui::detail::Tooltip*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::Tooltip> widget_;
	};

	// ------------------------------------------------------------------
	// Card
	// ------------------------------------------------------------------
	class Card final : public ComponentFacade {
	public:
		struct Options {
			std::wstring header;
			std::wstring title;
			std::wstring description;
			std::wstring content;
			std::wstring footer;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Card(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Card>(
				  options_.header,
				  options_.title,
				  options_.description,
				  options_.content,
				  options_.footer,
				  context.tokens,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.tokens.fontXs, DWRITE_FONT_WEIGHT_SEMI_BOLD,
					  DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  detail::CreateWidgetTextFormat(context, context.tokens.fontBase, DWRITE_FONT_WEIGHT_SEMI_BOLD,
					  DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  detail::CreateWidgetTextFormat(context, context.tokens.fontSm, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP))) {
			component_ = widget_.get();
			InitPreferredHeight(context, 240.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Property<std::wstring&> header = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->header.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->header = value; } });
		Property<std::wstring&> title = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->title.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->title = value; } });
		Property<std::wstring&> description = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->description.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->description = value; } });
		Property<std::wstring&> content = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->content.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->content = value; } });
		Property<std::wstring&> footer = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->footer.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->footer = value; } });

	private:
		fusion::ui::detail::Card* Raw() const {
			return static_cast<fusion::ui::detail::Card*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::Card> widget_;
	};

	// ------------------------------------------------------------------
	// Pagination
	// ------------------------------------------------------------------
	class Pagination final : public LeafFacade {
	public:
		struct Options {
			int current = 1;
			int totalPages = 10;
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Pagination(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Pagination>(
				  options_.current,
				  options_.totalPages,
				  context.tokens,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.tokens.fontSm, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  [this](int page) { onPageChanged_.Emit(page); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 36.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnPageChanged(std::function<void(int)> callback) {
			return onPageChanged_.Connect(std::move(callback));
		}

		// 动作（R29）：切页（clamp 后回调一次）。
		void goTo(int page) {
			if (auto* widget = Raw()) {
				widget->GoTo(page);
			}
		}

		[[nodiscard]] D2D1_RECT_F RectForPage(int page) const {
			const auto* widget = Raw();
			return widget ? widget->RectForPage(page) : D2D1::RectF();
		}
		[[nodiscard]] D2D1_RECT_F PrevRect() const {
			const auto* widget = Raw();
			return widget ? widget->PrevRect() : D2D1::RectF();
		}
		[[nodiscard]] D2D1_RECT_F NextRect() const {
			const auto* widget = Raw();
			return widget ? widget->NextRect() : D2D1::RectF();
		}
		[[nodiscard]] int EllipsisCount() const {
			const auto* widget = Raw();
			return widget ? widget->EllipsisCount() : 0;
		}

		Property<int&> current = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->current.Get() : options_.current; },
			[this](int value) { if (auto* widget = Raw()) { widget->GoTo(value); } });
		Property<int&> totalPages = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->totalPages.Get() : options_.totalPages; },
			[this](int value) {
				if (auto* widget = Raw()) {
					widget->totalPages = (std::max)(1, value);
					widget->GoTo(widget->current.Get());
				}
			});

	private:
		fusion::ui::detail::Pagination* Raw() const {
			return static_cast<fusion::ui::detail::Pagination*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::Pagination> widget_;
		Signal<int> onPageChanged_;
	};

	// ------------------------------------------------------------------
	// Breadcrumb
	// ------------------------------------------------------------------
	class Breadcrumb final : public LeafFacade {
	public:
		struct Options {
			std::vector<std::wstring> items;
			std::wstring separator = L"/";
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		Breadcrumb(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Breadcrumb>(
				  options_.items,
				  options_.separator,
				  context.tokens,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, context.tokens.fontSm, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP),
				  [this](int index) { onItemClicked_.Emit(index); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 24.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnItemClicked(std::function<void(int)> callback) {
			return onItemClicked_.Connect(std::move(callback));
		}

		// 动作（R29）：激活第 index 项（末项 = 当前页，不触发）。
		void activate(int index) {
			if (auto* widget = Raw()) {
				widget->Activate(index);
			}
		}

		[[nodiscard]] D2D1_RECT_F ItemRect(int index) const {
			const auto* widget = Raw();
			return widget ? widget->ItemRect(index) : D2D1::RectF();
		}
		[[nodiscard]] int ItemCount() const {
			const auto* widget = Raw();
			return widget ? widget->ItemCount() : 0;
		}

		Property<std::vector<std::wstring>&> items = Property<std::vector<std::wstring>&>(
			[this] { const auto* widget = Raw(); return widget ? widget->items.Get() : options_.items; },
			[this](const std::vector<std::wstring>& value) { if (auto* widget = Raw()) { widget->items = value; } });
		Property<std::wstring&> separator = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->separator.Get() : options_.separator; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->separator = value; } });

	private:
		fusion::ui::detail::Breadcrumb* Raw() const {
			return static_cast<fusion::ui::detail::Breadcrumb*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::Breadcrumb> widget_;
		Signal<int> onItemClicked_;
	};

	// ------------------------------------------------------------------
	// Panel（契约 §2.1）：Component 层 —— 自由定位表面，能 Add 子节点
	// ------------------------------------------------------------------
	//
	//   auto& panel = page.Add<ui::Panel>({ .height = 200 });
	//   auto& btn   = panel.Add<ui::Button>({ .text = L"OK" });
	//   btn.anchors.centerIn = panel;
	//
	// 子节点由内嵌容器（ContainerKind::Free）摆放：有 anchors 的按锚点解，
	// 没有 anchors 也没有显式 bounds 的会在 Debug 下 warning（不静默）。
	class Panel final : public ComponentFacade {
	public:
		struct Options {
			D2D1_COLOR_F background{};   // a == 0 → tokens.card
			D2D1_COLOR_F border{};       // a == 0 → tokens.border
			float radius = -1.0f;        // < 0 → tokens.radiusLg
			float borderWidth = 1.0f;
			float padding = 0.0f;        // 内嵌容器 padding（子节点定位原点）
			float gap = 0.0f;            // 内嵌容器 gap（自由流式子节点之间）
			Size width{};                // R62 一等尺寸
			Size height{};
		};

		Panel(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::PanelSurface>(
				  options_.background.a > 0.0f ? options_.background : context.tokens.card,
				  options_.border.a > 0.0f ? options_.border : context.tokens.border,
				  options_.radius >= 0.0f ? options_.radius : context.tokens.radiusLg,
				  options_.borderWidth)) {
			component_ = widget_.get();
			InitPreferredHeight(context, 0.0f);
			SetInnerSpacing(options_.padding, options_.gap);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		Property<D2D1_COLOR_F&> background = Property<D2D1_COLOR_F&>(
			[this] { const auto* widget = Raw(); return widget ? widget->background : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f); },
			[this](const D2D1_COLOR_F& value) {
				if (auto* widget = Raw()) {
					widget->background = value;
					widget->MarkContentChanged();
				}
			});
		Property<D2D1_COLOR_F&> borderColor = Property<D2D1_COLOR_F&>(
			[this] { const auto* widget = Raw(); return widget ? widget->borderColor : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f); },
			[this](const D2D1_COLOR_F& value) {
				if (auto* widget = Raw()) {
					widget->borderColor = value;
					widget->MarkContentChanged();
				}
			});

	private:
		fusion::ui::detail::PanelSurface* Raw() const {
			return static_cast<fusion::ui::detail::PanelSurface*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::PanelSurface> widget_;
	};

	// ------------------------------------------------------------------
	// Icon（契约 §2.1 的 Leaf 层）：字体图标，编译期没有 Add
	// ------------------------------------------------------------------
	class Icon final : public LeafFacade {
	public:
		struct Options {
			std::wstring glyph;                 // Segoe Fluent Icons 码位
			float size = 16.0f;
			D2D1_COLOR_F color{};               // a == 0 → tokens.foreground
			Size width{};
			Size height{};
		};

		Icon(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::TextBlock>(
				  options_.glyph,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context,
					  detail::MakeWidgetFontSpec(context, FontSpec{},
						  options_.size > 0.0f ? options_.size : 16.0f, false, false,
						  std::wstring{ L"Segoe Fluent Icons" }),
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_CENTER,
					  DWRITE_WORD_WRAPPING_NO_WRAP),
				  options_.color.a > 0.0f ? options_.color : context.tokens.foreground,
				  false,
				  context.fonts)) {
			component_ = widget_.get();
			InitPreferredHeight(context, options_.size > 0.0f ? options_.size : 16.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		Property<std::wstring&> glyph = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->text = value; } });

	private:
		fusion::ui::detail::TextBlock* Raw() const {
			return static_cast<fusion::ui::detail::TextBlock*>(component_);
		}

		Options options_{};
		std::unique_ptr<fusion::ui::detail::TextBlock> widget_;
	};

	// ------------------------------------------------------------------
	// Tag（契约 §2.3）：Leaf 层的小号胶囊标签，Flow 里最常用的子项
	// ------------------------------------------------------------------
	class Tag final : public LeafFacade {
	public:
		struct Options {
			std::wstring text;
			float fontSize = 12.0f;
			Size width{};
			Size height{};
		};

		Tag(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::Badge>(
				  options_.text,
				  context.dwriteFactory,
				  detail::CreateWidgetTextFormat(context, options_.fontSize, DWRITE_FONT_WEIGHT_NORMAL,
					  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP),
				  context.tokens.primary,
				  context.tokens.primaryForeground)) {
			component_ = widget_.get();
			InitPreferredHeight(context, 22.0f);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		Property<std::wstring&> text = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->text.Get() : std::wstring{}; },
			[this](const std::wstring& value) { if (auto* widget = Raw()) { widget->text = value; } });

	private:
		fusion::ui::detail::Badge* Raw() const {
			return static_cast<fusion::ui::detail::Badge*>(component_);
		}

		Options options_{};
		std::unique_ptr<fusion::ui::detail::Badge> widget_;
	};

} // namespace ui

#endif  // FUSION_UI_API_FACADES_PRIMITIVES_HPP
