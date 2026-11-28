#ifndef FUSION_UI_API_FACADES_OVERLAY_HPP
#define FUSION_UI_API_FACADES_OVERLAY_HPP

// Overlay 体系 facade（由 overlay track 独占，避免修改 ui/api/facades.hpp 造成冲突）：
//
//   ui::Popover / ui::Dialog / ui::AlertDialog / ui::DropdownMenu / ui::ContextMenu /
//   ui::Command，以及演示用的 ui::OverlayTrigger。
//
// 用法（真实窗口）：
//   auto& layer = app.Root(ui::Column{ .padding = 0 }).Add<ui::Overlay>({});
//   auto& popover = layer.Add<ui::Popover>({ .title = L"标题", .anchor = anchorRect });
//   popover.popupLane = true;          // facade 构造里已置；显式写一遍便于阅读
//   popover.Open();
//
// 几何：每个弹层都是**整窗大小**的浮层（facade.bounds = 视口），surface 由组件按
// 锚点/居中/右键点算；放在 ui::Overlay 容器里，z=2000（Popup lane）。
//
// 焦点（R32）：宿主目前没有 WantsTab/FocusScope，overlay_test 每帧安装
// detail::overlay::SetFocusBridge；弹层打开时把焦点迁到自己，关闭还给打开者。
// 交互模式：OverlayTrigger 在弹层打开时 IsFocusable=false，因此 Tab 遍历只剩
// Dialog 自己，WM_CHAR('\t') 到达 Dialog → 内部作用域循环。

#include "fusion/ui/components/overlays/popover.hpp"
#include "fusion/ui/components/overlays/dialog.hpp"
#include "fusion/ui/components/overlays/alert_dialog.hpp"
#include "fusion/ui/components/overlays/dropdown_menu.hpp"
#include "fusion/ui/components/overlays/context_menu.hpp"
#include "fusion/ui/components/overlays/command.hpp"
#include "fusion/ui/api/widgets.hpp"


namespace ui {

	using PopoverPlacement = fusion::ui::detail::overlay::Placement;
	using MenuItem = fusion::ui::detail::overlay::MenuItem;
	using CommandItem = fusion::ui::detail::overlay::CommandItem;

	namespace detail {

		inline Microsoft::WRL::ComPtr<IDWriteTextFormat> MakeOverlayFormat(
			const WidgetContext& context, float size, DWRITE_FONT_WEIGHT weight,
			DWRITE_TEXT_ALIGNMENT alignment = DWRITE_TEXT_ALIGNMENT_LEADING,
			DWRITE_PARAGRAPH_ALIGNMENT paragraph = DWRITE_PARAGRAPH_ALIGNMENT_CENTER) {
			return CreateWidgetTextFormat(context, size, weight, paragraph, alignment,
				DWRITE_WORD_WRAPPING_NO_WRAP);
		}

		inline fusion::ui::detail::overlay::OverlayStyle MakeOverlayStyle(const WidgetContext& context) {
			using fusion::ui::detail::overlay::OverlayStyle;
			OverlayStyle style;
			style.tokens = context.tokens;
			style.dwrite = context.dwriteFactory;
			const float fontXs = context.tokens.fontXs > 0.0f ? context.tokens.fontXs : 12.0f;
			const float fontSm = context.tokens.fontSm > 0.0f ? context.tokens.fontSm : 14.0f;
			const float fontBase = context.tokens.fontBase > 0.0f ? context.tokens.fontBase : 16.0f;
			const float fontLg = context.tokens.fontLg > 0.0f ? context.tokens.fontLg : 18.0f;
			style.title = MakeOverlayFormat(context, fontBase, DWRITE_FONT_WEIGHT_SEMI_BOLD);
			style.heading = MakeOverlayFormat(context, fontLg, DWRITE_FONT_WEIGHT_SEMI_BOLD);
			style.body = MakeOverlayFormat(context, fontSm, DWRITE_FONT_WEIGHT_NORMAL);
			style.bodyWrap = CreateWidgetTextFormat(context, fontSm, DWRITE_FONT_WEIGHT_NORMAL,
				DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_WRAP);
			style.smallText = MakeOverlayFormat(context, fontXs, DWRITE_FONT_WEIGHT_NORMAL);
			style.smallRight = MakeOverlayFormat(context, fontXs, DWRITE_FONT_WEIGHT_NORMAL,
				DWRITE_TEXT_ALIGNMENT_TRAILING);
			style.button = MakeOverlayFormat(context, fontSm, DWRITE_FONT_WEIGHT_SEMI_BOLD,
				DWRITE_TEXT_ALIGNMENT_CENTER);
			style.mono = MakeOverlayFormat(context, fontSm, DWRITE_FONT_WEIGHT_NORMAL);
			return style;
		}

	} // namespace detail

	// ------------------------------------------------------------------
	// OverlayTrigger：可点击的"打开弹层"按钮；弹层打开时退出 Tab 遍历。
	// ------------------------------------------------------------------
	class OverlayTrigger final : public LeafFacade {
	public:
		struct Options {
			std::wstring text;
			D2D1_SIZE_F viewport{ 960.0f, 680.0f };
			Size width{};    // R62 一等尺寸（docs/FACADE_SIZE.md）
			Size height{};
		};

		OverlayTrigger(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::overlay::OverlayTrigger>(
				  options_.text, detail::MakeOverlayStyle(context),
				  [this] { onClick_.Emit(); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 36.0f);
			preferredWidth = 132.0f;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnClick(std::function<void()> callback) { return onClick_.Connect(std::move(callback)); }

		Property<std::wstring&> text = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->Text() : std::wstring{}; },
			[this](const std::wstring&) {});

	private:
		fusion::ui::detail::overlay::OverlayTrigger* Raw() const {
			return static_cast<fusion::ui::detail::overlay::OverlayTrigger*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::overlay::OverlayTrigger> widget_;
		Signal<> onClick_;
	};

	// ------------------------------------------------------------------
	// Popover
	// ------------------------------------------------------------------
	class Popover final : public ComponentFacade {
	public:
		struct Options {
			std::wstring title = L"Popover";
			std::wstring description;
			Size width = 280.0f;
			D2D1_RECT_F anchor{};
			PopoverPlacement placement = PopoverPlacement::Bottom;
			D2D1_SIZE_F viewport{ 960.0f, 680.0f };
		};

		Popover(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::overlay::Popover>(
				  detail::MakeOverlayStyle(context), options_.title, options_.description,
				  options_.width.value, options_.anchor, options_.placement)) {
			component_ = widget_.get();
			InitPreferredHeight(context, 1.0f);
			bounds = D2D1::RectF(0.0f, 0.0f, options_.viewport.width, options_.viewport.height);
			popupLane = true;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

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
		void follow(WidgetFacade& anchor) {
			if (auto* widget = Raw()) {
				widget->Follow(anchor.Component());
			}
		}

		Property<bool&> isOpen = Property<bool&>(
			[this] { const auto* widget = Raw(); return widget ? widget->IsOpen() : false; });

		Property<D2D1_RECT_F&> anchor = Property<D2D1_RECT_F&>(
			[this] { return options_.anchor; },
			[this](const D2D1_RECT_F& value) {
				options_.anchor = value;
				if (auto* widget = Raw()) {
					widget->SetAnchor(value);
				}
			});

		Property<PopoverPlacement&> placement = Property<PopoverPlacement&>(
			[this] { return options_.placement; },
			[this](const PopoverPlacement& value) {
				options_.placement = value;
				if (auto* widget = Raw()) {
					widget->SetPlacement(value);
				}
			});

		Property<D2D1_RECT_F&> surfaceRect = Property<D2D1_RECT_F&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SurfaceRect() : D2D1::RectF(); });

	private:
		fusion::ui::detail::overlay::Popover* Raw() const {
			return static_cast<fusion::ui::detail::overlay::Popover*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::overlay::Popover> widget_;
	};

	// ------------------------------------------------------------------
	// Dialog
	// ------------------------------------------------------------------
	class Dialog final : public ComponentFacade {
	public:
		struct Options {
			std::wstring title = L"对话框";
			std::wstring description;
			std::vector<std::wstring> actions{ L"取消", L"确认" };
			Size width = 420.0f;
			D2D1_SIZE_F viewport{ 960.0f, 680.0f };
		};

		Dialog(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::overlay::Dialog>(
				  detail::MakeOverlayStyle(context), MakeDialogOptions(options_),
				  [this](int index) { onAction_.Emit(index); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 1.0f);
			bounds = D2D1::RectF(0.0f, 0.0f, options_.viewport.width, options_.viewport.height);
			popupLane = true;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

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
		void focusNext() {
			if (auto* widget = Raw()) {
				widget->focusNext();
			}
		}
		void focusPrevious() {
			if (auto* widget = Raw()) {
				widget->focusPrevious();
			}
		}

		Connection OnAction(std::function<void(int)> callback) { return onAction_.Connect(std::move(callback)); }

		Property<bool&> isOpen = Property<bool&>(
			[this] { const auto* widget = Raw(); return widget ? widget->IsOpen() : false; });
		Property<int&> focusedIndex = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->FocusedIndex() : 0; });
		Property<int&> actionCount = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->ActionCount() : 0; });
		Property<D2D1_RECT_F&> surfaceRect = Property<D2D1_RECT_F&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SurfaceRect() : D2D1::RectF(); });

	private:
		static fusion::ui::detail::overlay::DialogOptions MakeDialogOptions(const Options& options) {
			fusion::ui::detail::overlay::DialogOptions dialog;
			dialog.title = options.title;
			dialog.description = options.description;
			dialog.actions = options.actions;
			dialog.width = options.width.value;
			return dialog;
		}

		fusion::ui::detail::overlay::Dialog* Raw() const {
			return static_cast<fusion::ui::detail::overlay::Dialog*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::overlay::Dialog> widget_;
		Signal<int> onAction_;
	};

	// ------------------------------------------------------------------
	// AlertDialog
	// ------------------------------------------------------------------
	class AlertDialog final : public ComponentFacade {
	public:
		struct Options {
			std::wstring title = L"确认操作";
			std::wstring description;
			std::wstring confirmText = L"确认";
			std::wstring cancelText = L"取消";
			bool destructive = false;
			Size width = 420.0f;
			D2D1_SIZE_F viewport{ 960.0f, 680.0f };
		};

		AlertDialog(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::overlay::AlertDialog>(
				  detail::MakeOverlayStyle(context), MakeAlertOptions(options_),
				  [this](bool confirmed) {
					  if (confirmed) {
						  onConfirm_.Emit();
					  }
					  else {
						  onCancel_.Emit();
					  }
					  onResult_.Emit(confirmed);
				  })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 1.0f);
			bounds = D2D1::RectF(0.0f, 0.0f, options_.viewport.width, options_.viewport.height);
			popupLane = true;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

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
		void focusNext() {
			if (auto* widget = Raw()) {
				widget->focusNext();
			}
		}
		void focusPrevious() {
			if (auto* widget = Raw()) {
				widget->focusPrevious();
			}
		}
		void confirm() {
			if (auto* widget = Raw()) {
				widget->ActivateAction(1);
			}
		}
		void cancel() {
			if (auto* widget = Raw()) {
				widget->ActivateAction(0);
			}
		}

		Connection OnConfirm(std::function<void()> callback) { return onConfirm_.Connect(std::move(callback)); }
		Connection OnCancel(std::function<void()> callback) { return onCancel_.Connect(std::move(callback)); }
		Connection OnResult(std::function<void(bool)> callback) { return onResult_.Connect(std::move(callback)); }

		Property<bool&> isOpen = Property<bool&>(
			[this] { const auto* widget = Raw(); return widget ? widget->IsOpen() : false; });
		Property<bool&> destructive = Property<bool&>(
			[this] { return options_.destructive; });
		Property<int&> focusedIndex = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->FocusedIndex() : 0; });
		Property<D2D1_RECT_F&> surfaceRect = Property<D2D1_RECT_F&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SurfaceRect() : D2D1::RectF(); });

	private:
		static fusion::ui::detail::overlay::AlertDialogOptions MakeAlertOptions(const Options& options) {
			fusion::ui::detail::overlay::AlertDialogOptions alert;
			alert.title = options.title;
			alert.description = options.description;
			alert.confirmText = options.confirmText;
			alert.cancelText = options.cancelText;
			alert.destructive = options.destructive;
			alert.width = options.width.value;
			return alert;
		}

		fusion::ui::detail::overlay::AlertDialog* Raw() const {
			return static_cast<fusion::ui::detail::overlay::AlertDialog*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::overlay::AlertDialog> widget_;
		Signal<> onConfirm_;
		Signal<> onCancel_;
		Signal<bool> onResult_;
	};

	// ------------------------------------------------------------------
	// DropdownMenu
	// ------------------------------------------------------------------
	class DropdownMenu final : public ComponentFacade {
	public:
		static constexpr float RowHeight = fusion::ui::detail::overlay::MenuOverlay::kRowHeight;

		struct Options {
			std::vector<MenuItem> items;
			Size width = 240.0f;
			D2D1_RECT_F anchor{};
			D2D1_SIZE_F viewport{ 960.0f, 680.0f };
		};

		DropdownMenu(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::overlay::MenuOverlay>(
				  detail::MakeOverlayStyle(context), options_.items, options_.width.value, false,
				  [this](const MenuItem& item) { onSelect_.Emit(item); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 1.0f);
			bounds = D2D1::RectF(0.0f, 0.0f, options_.viewport.width, options_.viewport.height);
			widget_->SetAnchor(options_.anchor);
			popupLane = true;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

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
		void hoverItem(int index) {
			if (auto* widget = Raw()) {
				widget->HoverItem(index);
			}
		}
		void closeSubmenu() {
			if (auto* widget = Raw()) {
				widget->CloseSubmenu();
			}
		}

		Connection OnSelect(std::function<void(const MenuItem&)> callback) {
			return onSelect_.Connect(std::move(callback));
		}

		Property<bool&> isOpen = Property<bool&>(
			[this] { const auto* widget = Raw(); return widget ? widget->IsOpen() : false; });
		Property<D2D1_RECT_F&> anchor = Property<D2D1_RECT_F&>(
			[this] { return options_.anchor; },
			[this](const D2D1_RECT_F& value) {
				options_.anchor = value;
				if (auto* widget = Raw()) {
					widget->SetAnchor(value);
				}
			});
		Property<D2D1_RECT_F&> surfaceRect = Property<D2D1_RECT_F&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SurfaceRect() : D2D1::RectF(); });
		Property<std::vector<D2D1_RECT_F>&> itemRects = Property<std::vector<D2D1_RECT_F>&>(
			[this] {
				std::vector<D2D1_RECT_F> rects;
				const auto* widget = Raw();
				if (widget) {
					rects.reserve(options_.items.size());
					for (int index = 0; index < static_cast<int>(options_.items.size()); ++index) {
						rects.push_back(widget->ItemRect(index));
					}
				}
				return rects;
			});
		Property<std::vector<D2D1_RECT_F>&> shortcutRects = Property<std::vector<D2D1_RECT_F>&>(
			[this] {
				std::vector<D2D1_RECT_F> rects;
				const auto* widget = Raw();
				if (widget) {
					rects.reserve(options_.items.size());
					for (int index = 0; index < static_cast<int>(options_.items.size()); ++index) {
						rects.push_back(widget->ShortcutRect(index));
					}
				}
				return rects;
			});
		Property<int&> hoveredItem = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->HoveredItem() : -1; });
		Property<int&> selectedItem = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SelectedItem() : -1; });
		Property<bool&> submenuOpen = Property<bool&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SubmenuOpen() : false; });
		Property<int&> submenuItem = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SubmenuItem() : -1; });
		Property<float&> submenuProgress = Property<float&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SubmenuAlpha() : 0.0f; });
		Property<float&> hoverProgress = Property<float&>(
			[this] { const auto* widget = Raw(); return widget ? widget->HoverAlpha() : 0.0f; });
		Property<D2D1_RECT_F&> submenuRect = Property<D2D1_RECT_F&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SubmenuRect() : D2D1::RectF(); });
		Property<D2D1_RECT_F&> submenuChildRect = Property<D2D1_RECT_F&>(
			[this] { const auto* widget = Raw(); return widget && widget->SubmenuHoveredChild() >= 0 ? widget->SubmenuChildRect(widget->SubmenuHoveredChild()) : D2D1::RectF(); });

	private:
		fusion::ui::detail::overlay::MenuOverlay* Raw() const {
			return static_cast<fusion::ui::detail::overlay::MenuOverlay*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::overlay::MenuOverlay> widget_;
		Signal<const MenuItem&> onSelect_;
	};

	// ------------------------------------------------------------------
	// ContextMenu
	// ------------------------------------------------------------------
	class ContextMenu final : public ComponentFacade {
	public:
		static constexpr float RowHeight = DropdownMenu::RowHeight;

		struct Options {
			std::vector<MenuItem> items;
			Size width = 240.0f;
			D2D1_SIZE_F viewport{ 960.0f, 680.0f };
		};

		ContextMenu(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::overlay::ContextMenuOverlay>(
				  detail::MakeOverlayStyle(context), options_.items, options_.width.value,
				  [this](const MenuItem& item) { onSelect_.Emit(item); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 1.0f);
			bounds = D2D1::RectF(0.0f, 0.0f, options_.viewport.width, options_.viewport.height);
			popupLane = true;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		void OpenAt(D2D1_POINT_2F point) {
			if (auto* widget = Raw()) {
				widget->OpenAtPoint(point);
			}
		}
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
		void hoverItem(int index) {
			if (auto* widget = Raw()) {
				widget->HoverItem(index);
			}
		}

		Connection OnSelect(std::function<void(const MenuItem&)> callback) {
			return onSelect_.Connect(std::move(callback));
		}

		Property<bool&> isOpen = Property<bool&>(
			[this] { const auto* widget = Raw(); return widget ? widget->IsOpen() : false; });
		Property<D2D1_RECT_F&> surfaceRect = Property<D2D1_RECT_F&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SurfaceRect() : D2D1::RectF(); });
		Property<bool&> flippedHorizontally = Property<bool&>(
			[this] { const auto* widget = Raw(); return widget ? widget->FlippedHorizontally() : false; });
		Property<bool&> flippedVertically = Property<bool&>(
			[this] { const auto* widget = Raw(); return widget ? widget->FlippedVertically() : false; });
		Property<int&> hoveredItem = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->HoveredItem() : -1; });
		Property<int&> selectedItem = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SelectedItem() : -1; });
		Property<bool&> submenuOpen = Property<bool&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SubmenuOpen() : false; });
		Property<float&> submenuProgress = Property<float&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SubmenuAlpha() : 0.0f; });

	private:
		fusion::ui::detail::overlay::ContextMenuOverlay* Raw() const {
			return static_cast<fusion::ui::detail::overlay::ContextMenuOverlay*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::overlay::ContextMenuOverlay> widget_;
		Signal<const MenuItem&> onSelect_;
	};

	// ------------------------------------------------------------------
	// Command
	// ------------------------------------------------------------------
	class Command final : public LeafFacade {
	public:
		struct Options {
			std::vector<CommandItem> items;
			Size width = 520.0f;
			D2D1_SIZE_F viewport{ 960.0f, 680.0f };
		};

		Command(const detail::WidgetContext& context, Options options)
			: options_(std::move(options)),
			  widget_(std::make_unique<fusion::ui::detail::overlay::CommandPalette>(
				  detail::MakeOverlayStyle(context), options_.items, options_.width.value,
				  [this](const CommandItem& item) { onExecute_.Emit(item); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, 1.0f);
			bounds = D2D1::RectF(0.0f, 0.0f, options_.viewport.width, options_.viewport.height);
			popupLane = true;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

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
		void selectNext() {
			if (auto* widget = Raw()) {
				widget->moveSelection(1);
			}
		}
		void selectPrevious() {
			if (auto* widget = Raw()) {
				widget->moveSelection(-1);
			}
		}
		void execute() {
			if (auto* widget = Raw()) {
				widget->executeSelected();
			}
		}

		Connection OnExecute(std::function<void(const CommandItem&)> callback) {
			return onExecute_.Connect(std::move(callback));
		}

		Property<bool&> isOpen = Property<bool&>(
			[this] { const auto* widget = Raw(); return widget ? widget->IsOpen() : false; });
		Property<std::wstring&> query = Property<std::wstring&>(
			[this] { const auto* widget = Raw(); return widget ? widget->Query() : std::wstring{}; },
			[this](const std::wstring& value) {
				if (auto* widget = Raw()) {
					widget->SetQuery(value);
				}
			});
		Property<int&> selectedIndex = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SelectedIndex() : -1; });
		Property<int&> filteredCount = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->FilteredCount() : 0; });
		Property<int&> visibleRowCount = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->VisibleRowCount() : 0; });
		Property<int&> rowControlCount = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->RowControlCount() : 0; });
		Property<int&> modelCount = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->ModelCount() : 0; });
		Property<int&> executeCount = Property<int&>(
			[this] { const auto* widget = Raw(); return widget ? widget->ExecuteCount() : 0; });
		Property<D2D1_RECT_F&> surfaceRect = Property<D2D1_RECT_F&>(
			[this] { const auto* widget = Raw(); return widget ? widget->SurfaceRect() : D2D1::RectF(); });
		Property<D2D1_RECT_F&> listRect = Property<D2D1_RECT_F&>(
			[this] { const auto* widget = Raw(); return widget ? widget->ListRect() : D2D1::RectF(); });

	private:
		fusion::ui::detail::overlay::CommandPalette* Raw() const {
			return static_cast<fusion::ui::detail::overlay::CommandPalette*>(component_);
		}

		Options options_;
		std::unique_ptr<fusion::ui::detail::overlay::CommandPalette> widget_;
		Signal<const CommandItem&> onExecute_;
	};

} // namespace ui

#endif  // FUSION_UI_API_FACADES_OVERLAY_HPP
