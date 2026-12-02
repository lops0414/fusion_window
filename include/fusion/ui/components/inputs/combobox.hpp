#ifndef FUSION_UI_COMPONENTS_INPUTS_COMBOBOX_HPP
#define FUSION_UI_COMPONENTS_INPUTS_COMBOBOX_HPP

// Combobox = Select（弹层列表/键盘/虚拟化/统一 ScrollBar）+ Input（可输入过滤）。
//
// 复用关系：
//   · 输入引擎：`detail::TextInput`（经 TextInputSurface 外壳，R5 唯一副本）；
//   · 弹层列表/虚拟化/滚动条/行命中：`detail::SelectList`（与 Select 同一份实现）；
//   · 本文件只加：可输入过滤、Empty 态、allowCustom、Enter 选第一项/提交自定义值。
//
// 交互（shadcn combobox 对齐）：
//   · 点触发器/↓/Enter/Space 打开；打开时清空查询、列出全部；
//   · 键入即过滤（大小写不敏感 includes），无匹配显示 `No results.` Empty 态；
//   · ↑↓/Home/End/PageUp/Down 移动，Enter 选当前高亮（或第一项），Esc 关闭并回退文本；
//   · allowCustom=true 时「无匹配 + Enter」保留输入并提交 selectedIndex=-1；
//   · 点外部关闭（CapturePointerOutsidePopup）。

#include "fusion/ui/components/data/scroll_bar.hpp"
#include "fusion/ui/components/inputs/input_field.hpp"
#include "fusion/ui/components/inputs/select.hpp"
#include "fusion/ui/components/primitives/chip_strip.hpp"
#include "fusion/ui/core/surface_style.hpp"


namespace fusion::ui::detail {

	struct ComboboxOptions {
		std::vector<std::wstring> items;
		int selectedIndex = -1;
		std::wstring placeholder = L"Search...";
		int maxVisibleRows = 8;
		bool allowCustom = false;
		bool enabled = true;
	};

	class Combobox final : public TextInputSurface {
	public:
		// ---- 三件套（R62 / 阶段 4）----
		//  面板/条目/选中是构造期；两项都在控件内部随交互变化，外壳只读。
		struct Options {
			std::vector<std::wstring> items;
			int selectedIndex = -1;
			std::wstring placeholder = L"Search...";
			int maxVisibleRows = 8;
			bool allowCustom = false;
			bool disabled = false;
			Size width{};
			Size height{};
		};

		struct Slots {};
		struct Events { ::ui::Signal<int> changed; };

		static constexpr bool kAcceptsChildren = true;

		template <class Context>
		Combobox(Options& options, Slots&, Events& events, const Context& context)
			: TextInputSurface(MakeBaseOptionsFromNew(options), context.dwriteFactory, nullptr, nullptr, {}),
			  storage_(std::in_place),
			  options_(storage_->options),
			  events_(events),
			  factory_(context.dwriteFactory),
			  iconFormat_(nullptr),
			  list_(factory_, nullptr, nullptr, options.maxVisibleRows, 32.0f) {
			options_ = options;
			Bootstrap();
		}

		// 框架引导：两个 format 与主题色由 facade 注入（formats 必须后补：
		// TextInputSurface 基类的构造期还没有它们）。
		void InitializeLook(Microsoft::WRL::ComPtr<IDWriteTextFormat> bodyFormat,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat) {
			SetFormats(bodyFormat, iconFormat);
			iconFormat_ = iconFormat;
			list_.SetFormats(bodyFormat, iconFormat);
		}

		Combobox(ComboboxOptions options, Microsoft::WRL::ComPtr<IDWriteFactory> factory,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> bodyFormat,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat,
			std::function<void(int)> onChanged)
			: TextInputSurface(MakeBaseOptions(options), factory, bodyFormat, iconFormat, {}),
			  storage_(std::in_place, TranslateLegacy(options)),
			  options_(storage_->options),
			  events_(storage_->events),
			  factory_(std::move(factory)),
			  iconFormat_(std::move(iconFormat)),
			  onChanged_(std::move(onChanged)),
			  list_(factory_, bodyFormat_, iconFormat_, options_.maxVisibleRows, 32.0f) {
			Bootstrap();
			suppress_ = true;
			if (selected_ >= 0) {
				TextInputSurface::SetText(list_.ItemAt(static_cast<size_t>(selected_)));
			}
			suppress_ = false;
			empty_ = false;
		}

		~Combobox() override = default;

		Combobox(const Combobox&) = delete;
		Combobox& operator=(const Combobox&) = delete;

		// ---- 状态 ----
		[[nodiscard]] int SelectedIndex() const { return selected_; }
		void SetSelectedIndex(int index) {
			selected_ = ClampIndex(index);
			list_.SetSelected(selected_);
			suppress_ = true;
			TextInputSurface::SetText(selected_ >= 0 ? list_.ItemAt(static_cast<size_t>(selected_)) : std::wstring{});
			suppress_ = false;
			if (open_) {
				list_.ApplyFilter(L"");
				list_.HoverSelectedOrFirst();
			}
			MarkContentChanged();
		}
		[[nodiscard]] const std::vector<std::wstring>& ItemsRef() const { return list_.Items(); }
		void SetItems(std::vector<std::wstring> items) {
			list_.SetItems(std::move(items));
			selected_ = ClampIndex(selected_);
			list_.SetSelected(selected_);
			MarkContentChanged();
		}
		[[nodiscard]] bool AllowCustom() const { return options_.allowCustom; }
		void SetAllowCustom(bool allow) { options_.allowCustom = allow; }
		[[nodiscard]] bool IsOpen() const { return open_; }
		[[nodiscard]] size_t FilteredCount() const { return list_.Count(); }
		[[nodiscard]] bool EmptyState() const { return open_ && list_.Empty(); }
		[[nodiscard]] std::wstring Query() const { return Text(); }
		[[nodiscard]] std::wstring CustomValue() const { return customValue_; }

		void Open() {
			if (open_ || !Enabled()) {
				return;
			}
			prevSelected_ = selected_;
			textBeforeOpen_ = Text();
			open_ = true;
			suppress_ = true;
			TextInputSurface::SetText(L"");
			suppress_ = false;
			list_.SetOpen(true);
			list_.ApplyFilter(L"");
			list_.SetSelected(selected_);
			SyncListGeometry();
			// 每次打开从顶部开始，再保证选中项可见（翻上时首项贴 anchor）。
			list_.SetScrollY(0.0f);
			list_.HoverSelectedOrFirst();
			empty_ = list_.Empty();
			AnimateSlot(L"comboOpen", 1.0f, 0.16);
			list_.TouchReveal();
			MarkContentChanged();
		}
		void Close(bool restoreText) {
			if (!open_ && AnimationSlotValue(L"comboOpen", 0.0f) <= 0.01f) {
				return;
			}
			open_ = false;
			list_.SetOpen(false);
			AnimateSlot(L"comboOpen", 0.0f, 0.12);
			if (restoreText) {
				suppress_ = true;
				if (selected_ >= 0) {
					TextInputSurface::SetText(list_.ItemAt(static_cast<size_t>(selected_)));
				}
				else if (options_.allowCustom && !customValue_.empty()) {
					TextInputSurface::SetText(customValue_);
				}
				else if (prevSelected_ >= 0) {
					TextInputSurface::SetText(list_.ItemAt(static_cast<size_t>(prevSelected_)));
				}
				else {
					// 没有可恢复的选中项/自定义值：恢复打开前的文本，而不是强制清空——
					// 打开时清空的是查询串，关闭时清掉会覆盖刚写进去的选中项。
					TextInputSurface::SetText(textBeforeOpen_);
				}
				suppress_ = false;
			}
			MarkContentChanged();
		}

		// ---- 观测 ----
		[[nodiscard]] int LastDrawnRowsForTest() const { return list_.LastDrawnRows(); }
		[[nodiscard]] size_t VisibleRowsForTest() const {
			const float height = list_.FullHeight() - 8.0f;
			return static_cast<size_t>((std::max)(1.0f, height / list_.RowHeight()));
		}
		[[nodiscard]] int HoveredItemForTest() const { return list_.HoveredItem(); }
		[[nodiscard]] D2D1_RECT_F PopupRectForTest() const { return list_.PopupRect(); }
		[[nodiscard]] float OpenProgressForTest() const { return AnimationSlotValue(L"comboOpen", 0.0f); }
		[[nodiscard]] D2D1_RECT_F ContentRectForTest() const { return list_.ContentRect(); }
		[[nodiscard]] ScrollBar& BarForTest() { return list_.Bar(); }
		// ---- R46 几何观测 ----
		[[nodiscard]] bool PopupFlippedYForTest() const { return list_.FlippedY(); }
		[[nodiscard]] bool PopupFlippedXForTest() const { return list_.FlippedX(); }
		[[nodiscard]] float PopupMaxHeightForTest() const { return list_.MaxPopupHeight(); }
		void SetPopupWorkArea(std::optional<D2D1_RECT_F> area) {
			popupWorkArea_ = area;
			SyncListGeometry();
			MarkContentChanged();
		}
		[[nodiscard]] float ReserveForTest() const { return list_.Bar().ReserveExtent(); }
		[[nodiscard]] bool PopupEmptyTextVisibleForTest() const { return open_ && list_.Empty(); }

		// ---- UIComponent ----
		bool IsFocusable() const override { return true; }
		bool SupportsCachedRendering() const override { return false; }
		bool IsDynamic() const override {
			return IsAnimating() || open_ || list_.Bar().WantsFrameTick();
		}
		bool IsAnimating() const override { return UIComponent::IsAnimating() || TextInputSurface::IsAnimating(); }
		bool WantsFrameTick() const override {
			return TextInputSurface::WantsFrameTick() || open_
				|| AnimationSlotValue(L"comboOpen", 0.0f) > 0.01f || list_.Bar().WantsFrameTick();
		}
		CursorKind Cursor() const override { return Enabled() ? CursorKind::IBeam : CursorKind::Arrow; }
		CursorKind CursorAt(D2D1_POINT_2F point) const override {
			if (Enabled() && HasOpenPopup() && PointInRect(list_.PopupRect(), point)) {
				return CursorKind::Hand;
			}
			return TextInputSurface::CursorAt(point);
		}
		bool HasOpenPopup() const override {
			return open_ || AnimationSlotValue(L"comboOpen", 0.0f) > 0.01f;
		}
		bool CapturePointerOutsidePopup() const override { return true; }
		bool PopupHitTest(D2D1_POINT_2F point) const override {
			return ContainsPoint(point) || (HasOpenPopup() && PointInRect(list_.PopupRect(), point));
		}
		bool HitTest(ID2D1Factory1*, D2D1_POINT_2F point) const override {
			if (!Visible() || !Enabled()) {
				return false;
			}
			if (ContainsPoint(point)) {
				return true;
			}
			return HasOpenPopup() && PointInRect(list_.PopupRect(), LocalPoint(point));
		}

		void Render(ID2D1DeviceContext* context) override {
			if (context == nullptr) {
				return;
			}
			SyncListGeometry();
			// R47：首帧预热阴影管线（开销记入首帧，不计 R1 预算）。
			list_.WarmupShadow(context);
			TextInputSurface::Render(context);
			const float progress = AnimationSlotValue(L"comboOpen", 0.0f);
			if (progress > 0.01f) {
				list_.Render(context, progress, true);
			}
		}

		void OnAttachAnimations() override {
			TextInputSurface::OnAttachAnimations();
			list_.AttachAnimations(animator_);
		}

		void OnHover(bool hovered) override {
			TextInputSurface::OnHover(hovered);
			list_.SetHostHovered(hovered && open_);
		}

		void OnFocus(bool focused) override {
			TextInputSurface::OnFocus(focused);
			list_.SetFocused(focused);
			// 正在点弹层项（已按下、还没抬起）时不要抢跑关闭：否则焦点先丢 →
			// Close(true) 抢在 CommitItem 之前把文本恢复成空/旧值，抬起的 CommitItem
			// 又因为弹层已经关了而找不到行——用户看到"点了项、弹层关了、框里空白"。
			if (!focused && pressedPos_ < 0) {
				Close(true);
			}
		}

		void OnPointerDown(D2D1_POINT_2F point) override {
			if (!Enabled()) {
				return;
			}
			SyncListGeometry();
			if (open_ && PointInRect(list_.PopupRect(), point)) {
				barPressed_ = list_.HitBar(point);
				if (barPressed_) {
					list_.SetHostHovered(true);
					list_.Bar().OnPointerDown(point);
					return;
				}
				pressedPos_ = list_.RowAt(point);
				if (pressedPos_ >= 0) {
					list_.SetHoverPos(pressedPos_);
				}
				return;
			}
			if (open_ && !ContainsPoint(point)) {
				Close(true);
				return;
			}
			TextInputSurface::OnPointerDown(point);
			if (ContainsPoint(point)) {
				triggerPressed_ = true;
			}
		}

		void OnPointerMove(D2D1_POINT_2F point) override {
			SyncListGeometry();
			if (barPressed_) {
				list_.Bar().OnPointerMove(point);
				MarkContentChanged();
				return;
			}
			if (open_) {
				list_.SetHostHovered(PointInRect(list_.PopupRect(), point));
				if (PointInRect(list_.PopupRect(), point)) {
					const int pos = list_.RowAt(point);
					if (pos >= 0 && pos != list_.HoverPos()) {
						list_.SetHoverPos(pos);
						MarkContentChanged();
					}
					return;
				}
			}
			TextInputSurface::OnPointerMove(point);
		}

		void OnPointerUp(D2D1_POINT_2F point) override {
			SyncListGeometry();
			if (barPressed_) {
				list_.Bar().OnPointerUp(point);
				barPressed_ = false;
				return;
			}
			if (pressedPos_ >= 0) {
				const int pos = list_.RowAt(point);
				const int item = list_.ItemForOrderPos(pressedPos_);
				pressedPos_ = -1;
				if (pos >= 0 && item >= 0) {
					CommitItem(item);
				}
				return;
			}
			TextInputSurface::OnPointerUp(point);
			if (triggerPressed_) {
				triggerPressed_ = false;
				if (ContainsPoint(point)) {
					if (open_) {
						Close(true);
					}
					else {
						Open();
					}
				}
			}
		}

		bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
			if (!open_ || !PointInRect(list_.PopupRect(), point) || !list_.NeedsBar()) {
				return false;
			}
			list_.SetHostHovered(true);
			const float previous = list_.ScrollY();
			list_.SetScrollY(previous + (delta > 0 ? -list_.RowHeight() : list_.RowHeight()));
			return !NearlyEqual(previous, list_.ScrollY(), 0.05f);
		}

		void OnChar(wchar_t ch) override {
			if (!Enabled()) {
				return;
			}
			if (!open_ && ch >= 32 && ch != 127) {
				Open();
			}
			TextInputSurface::OnChar(ch);
		}

	protected:
		bool OnSurfaceKeyDown(WPARAM key, const KeyModifiers&) override {
			if (!Enabled()) {
				return true;
			}
			if (!open_) {
				if (key == VK_DOWN || key == VK_RETURN || key == VK_SPACE) {
					Open();
					return true;
				}
				if (key == VK_BACK) {
					Open();
					return false;
				}
				return false;
			}
			switch (key) {
			case VK_UP:
				list_.MoveHover(-1);
				MarkContentChanged();
				return true;
			case VK_DOWN:
				list_.MoveHover(1);
				MarkContentChanged();
				return true;
			case VK_HOME:
				list_.HoverFirst();
				MarkContentChanged();
				return true;
			case VK_END:
				list_.HoverLast();
				MarkContentChanged();
				return true;
			case VK_PRIOR:
				list_.MoveHover(-static_cast<int>(VisibleRowsForTest()));
				MarkContentChanged();
				return true;
			case VK_NEXT:
				list_.MoveHover(static_cast<int>(VisibleRowsForTest()));
				MarkContentChanged();
				return true;
			case VK_RETURN: {
				if (list_.Count() > 0) {
					int item = list_.HoveredItem();
					if (item < 0) {
						item = list_.ItemForOrderPos(0);
					}
					if (item >= 0) {
						CommitItem(item);
					}
				}
				else if (options_.allowCustom) {
					CommitCustom();
				}
				return true;
			}
			case VK_ESCAPE:
				Close(true);
				return true;
			default:
				return false;
			}
		}
		void OnInnerTextChanged() override {
			if (suppress_) {
				return;
			}
			if (open_) {
				list_.ApplyFilter(Text());
				empty_ = list_.Empty();
			}
			MarkContentChanged();
		}
		void DrawDecorations(ID2D1DeviceContext* context) override {
			const auto& tokens = ::fusion::ui::facade::ActiveThemeTokens();
			const float cy = (bounds_.top + bounds_.bottom) * 0.5f;
			const std::wstring glyph = open_ ? L"\uE70E" : L"\uE70D";
			if (!chevronLayout_ || cachedChevron_ != glyph) {
				chevronLayout_.Reset();
				if (factory_ != nullptr && iconFormat_ != nullptr) {
					Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
					if (SUCCEEDED(factory_->CreateTextLayout(glyph.data(), static_cast<UINT32>(glyph.size()),
							iconFormat_.Get(), 20.0f, 20.0f, &layout)) && layout) {
						layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
						layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
						layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
						chevronLayout_ = std::move(layout);
						cachedChevron_ = glyph;
					}
				}
			}
			if (chevronLayout_) {
				context->DrawTextLayout(D2D1::Point2F(bounds_.right - 28.0f, cy - 10.0f), chevronLayout_.Get(),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary,
						InputWithAlpha(tokens.mutedForeground, Enabled() ? 1.0f : 0.5f)),
					D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}
		}

	private:
		void SyncListGeometry() {
			const D2D1_RECT_F work = popupWorkArea_.has_value() ? *popupWorkArea_ : PopupWorkArea(this);
			list_.SyncGeometry(bounds_, work);
		}
		static InputOptions MakeBaseOptions(const ComboboxOptions& options) {
			InputOptions input;
			input.placeholder = options.placeholder;
			input.multiline = false;
			input.editable = true;
			input.clearable = false;
			input.suffixIcon = L"\uE70D";   // 只为 InnerPadRight 预留；实际绘制在 DrawDecorations
			return input;
		}
		[[nodiscard]] int ClampIndex(int index) const {
			const auto& items = list_.Items();
			return index >= 0 && static_cast<size_t>(index) < items.size() ? index : -1;
		}
		void CommitItem(int itemIndex) {
			const bool changed = itemIndex != selected_;
			selected_ = itemIndex;
			customValue_.clear();
			list_.SetSelected(selected_);
			suppress_ = true;
			TextInputSurface::SetText(list_.ItemAt(static_cast<size_t>(itemIndex)));
			suppress_ = false;
			open_ = false;
			list_.SetOpen(false);
			AnimateSlot(L"comboOpen", 0.0f, 0.12);
			MarkContentChanged();
			if (changed && onChanged_) {
				onChanged_(selected_);
			}
		}
		void CommitCustom() {
			const std::wstring value = Text();
			selected_ = -1;
			customValue_ = value;
			list_.SetSelected(-1);
			open_ = false;
			list_.SetOpen(false);
			AnimateSlot(L"comboOpen", 0.0f, 0.12);
			MarkContentChanged();
			if (onChanged_) {
				onChanged_(-1);
			}
		}

		struct OwnedStorage {
			OwnedStorage() = default;
			explicit OwnedStorage(Options initial) : options(std::move(initial)) {}
			Options options;
			Slots slots;
			Events events;
		};
		std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
		Options& options_;
		Events& events_;

		static ComboboxOptions ToLegacy(const Options& options) {
			ComboboxOptions legacy;
			legacy.items = options.items;
			legacy.selectedIndex = options.selectedIndex;
			legacy.placeholder = options.placeholder;
			legacy.maxVisibleRows = options.maxVisibleRows;
			legacy.allowCustom = options.allowCustom;
			legacy.enabled = !options.disabled;
			return legacy;
		}

		static InputOptions MakeBaseOptionsFromNew(const Options& options) {
			return MakeBaseOptions(ToLegacy(options));
		}

		// 旧 ComboboxOptions → 新的 Options（字段一一对应，enabled 取反）。
		static Options TranslateLegacy(const ComboboxOptions& legacy) {
			Options options;
			options.items = legacy.items;
			options.selectedIndex = legacy.selectedIndex;
			options.placeholder = legacy.placeholder;
			options.maxVisibleRows = legacy.maxVisibleRows;
			options.allowCustom = legacy.allowCustom;
			options.disabled = !legacy.enabled;
			return options;
		}

		void Bootstrap() {
			RegisterAnimationSlot(L"comboOpen", 0.0f);
			list_.SetItems(options_.items);
			selected_ = ClampIndex(options_.selectedIndex);
			list_.SetSelected(selected_);
			enabled = !options_.disabled;
			onChanged_ = [this](int index) { events_.changed.Emit(index); };
		}
		Microsoft::WRL::ComPtr<IDWriteFactory> factory_;
		Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat_;
		std::function<void(int)> onChanged_;
		SelectList list_;
		std::optional<D2D1_RECT_F> popupWorkArea_;
		bool open_ = false;
		bool suppress_ = false;
		bool empty_ = false;
		bool triggerPressed_ = false;
		bool barPressed_ = false;
		int pressedPos_ = -1;
		int selected_ = -1;
		int prevSelected_ = -1;
		// 打开前的文本：Close(true) 在没有任何可恢复值时用它恢复，而不是强制清空。
		std::wstring textBeforeOpen_;
		std::wstring customValue_;
		std::wstring cachedChevron_;
		Microsoft::WRL::ComPtr<IDWriteTextLayout> chevronLayout_;
	};

} // namespace fusion::ui::detail

// ---------------------------------------------------------------------------
// 同概念合并（R54）：本文件同时提供两个独立控件，语义不同，类不合并：
//   detail::Combobox  —— 可输入过滤的下拉框（Select 弹层 + TextInput 过滤，facade ui::Combobox）
//   detail::ComboBox  —— 带动画/自绘 chevron 的下拉框（facade ui::ComboBox）
// 原先拆在 combobox.hpp / combo_box.hpp 两个文件，重复同类项已收口到本文件。
// ---------------------------------------------------------------------------

// ComboBox：下拉选择 + 动画。

namespace fusion::ui {
	namespace detail {

		// R24：下拉候选也走统一 ScrollBar（弹层内的 ScrollableContent 由本控件实现）。
		class ComboBox final : public UIComponent, public ScrollableContent {
		public:
			// ---- 三件套（R62 / 阶段 4）----
			//  外壳只暴露只读的 `items`；颜色/尺寸都是构造期常量，所以全是按值字段。
			struct Options {
				std::vector<std::wstring> items;
				D2D1_COLOR_F surfaceColor{};
				D2D1_COLOR_F accentColor{};
				D2D1_COLOR_F outlineColor{};
				D2D1_COLOR_F textColor{};
				Size width{};
				Size height{};
			};

			struct Slots {};
			struct Events { ::ui::Signal<std::wstring_view> input; };

			static constexpr bool kAcceptsChildren = true;

			template <class Context>
			ComboBox(Options& options, Slots&, Events& events, const Context& context)
				: options_(options),
				  events_(events),
				  items_(options.items),
				  dwriteFactory_(context.dwriteFactory),
				  surfaceColor_(options.surfaceColor),
				  accentColor_(options.accentColor),
				  outlineColor_(options.outlineColor),
				  textColor_(options.textColor) {
				onChanged_ = [this](std::wstring_view value) { events_.input.Emit(value); };
				SyncSurface();
				popupBar_.Bind(this);
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			ComboBox(std::vector<std::wstring> items, ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor, std::function<void(std::wstring_view)> onChanged)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(storage_->events),
				  items_(std::move(items)),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(surfaceColor),
				  accentColor_(accentColor),
				  outlineColor_(outlineColor),
				  textColor_(textColor),
				  onChanged_(std::move(onChanged)),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor_), [this]() { textStyleOverride_ = true; MarkContentChanged(); })) {
				options_.items = items_;
				SyncSurface();
				popupBar_.Bind(this);
			}

		public:
			void InitializeLook(ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor) {
				format_ = std::move(format);
				surfaceColor_ = surfaceColor;
				accentColor_ = accentColor;
				outlineColor_ = outlineColor;
				textColor_ = textColor;
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor_);
				});
				SyncSurface();
			}

		private:
			void SyncSurface() {
				surface_ = SurfaceStyle::Uniform(1.0f, outlineColor_, kCornerRadius,
					EdgeInsets{ 0.0f, 30.0f, 0.0f, 14.0f });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Events& events_;

		public:

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || openAnimation_.IsAnimating() || popupBar_.WantsHostFrameTick(); }
			bool WantsFrameTick() const override { return IsAnimating() || HasOpenPopup(); }

			bool HasOpenPopup() const override {
				return open_ || openAnimation_.Value() > 0.01f;
			}

			// 弹层展开进度 0..1（透明度与纵向位移共用这条曲线）。
			// 逐帧动画探针用它取证；运行期没有别的消费者。
			float OpenAmount() const {
				return openAnimation_.Value();
			}

			static constexpr float kCornerRadius = 12.0f;

			// 箭头几何的唯一来源：Render 与几何探针共用。
			//
			// 等距规则：箭头路径包围盒（12×8）在垂直方向居中，右侧内边距等于
			// 上下内边距（42 高时 = (42-8)/2 = 17），再各自扣掉一半描边后
			// 三个方向的视觉间距完全相等（16.1 / 16.1 / 16.1）。
			// 右侧内边距同时不得小于圆角半径 + 半描边（12.9），保证箭头
			// 完全落在 bounds 内缩 radius 之后的矩形里，压不到圆角弧线。
			struct IndicatorChevronGeometry {
				D2D1_POINT_2F center{};
				float halfWidth = 6.0f;
				float halfHeight = 4.0f;
				float upperY = 0.0f;
				float lowerY = 0.0f;
				float strokeWidth = 1.8f;
				D2D1_RECT_F pathBounds{};
				D2D1_RECT_F paintedBounds{};
			};

			IndicatorChevronGeometry ChevronGeometry() const {
				IndicatorChevronGeometry geometry{};
				const float height = bounds_.bottom - bounds_.top;
				const float halfStroke = geometry.strokeWidth * 0.5f;
				const float verticalGap = (std::max)(0.0f, (height - geometry.halfHeight * 2.0f) * 0.5f);
				const float rightInset = (std::max)(verticalGap, kCornerRadius + halfStroke);
				const float centerY = (bounds_.top + bounds_.bottom) * 0.5f;
				geometry.center = D2D1::Point2F(bounds_.right - rightInset - geometry.halfWidth, centerY);
				geometry.upperY = centerY - geometry.halfHeight;
				geometry.lowerY = centerY + geometry.halfHeight;
				geometry.pathBounds = D2D1::RectF(
					geometry.center.x - geometry.halfWidth, geometry.upperY,
					geometry.center.x + geometry.halfWidth, geometry.lowerY);
				geometry.paintedBounds = D2D1::RectF(
					geometry.pathBounds.left - halfStroke, geometry.pathBounds.top - halfStroke,
					geometry.pathBounds.right + halfStroke, geometry.pathBounds.bottom + halfStroke);
				return geometry;
			}

			D2D1_RECT_F IndicatorChevronBounds() const {
				return ChevronGeometry().paintedBounds;
			}

			bool CapturePointerOutsidePopup() const override {
				return true;
			}

			bool PopupHitTest(D2D1_POINT_2F point) const override {
				return ContainsPoint(point) || (HasOpenPopup() && PointInRect(PopupBounds(openAnimation_.Value()), point));
			}

			bool HitTest(ID2D1Factory1*, D2D1_POINT_2F point) const override {
				return ContainsPoint(point) || (HasOpenPopup() && PointInRect(PopupBounds(openAnimation_.Value()), point));
			}

			void Render(ID2D1DeviceContext* context) override {
				const float openAmount = openAnimation_.Value();
				// 闭合框：填充 + 边框走 SurfaceStyle。焦点/展开调制保持原乘数
				// （宽度 1 + progress、描边 alpha 0.5 + 0.5 * progress），
				// alpha 烘进边框色，画刷不透明度固定 1.0。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, bounds_, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				const float revealProgress = (std::max)(FocusProgress(), openAmount);
				DrawSurfaceBorder(context, bounds_, frame.Scaled(1.0f + revealProgress, 0.5f + 0.5f * revealProgress),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));
				if (!items_.empty()) {
					// 闭合框内容视区 = bounds_ - 边框 - SurfaceStyle 内边距（左侧 14 / 右侧 30）。
					const D2D1_RECT_F textViewport = SurfaceViewport(bounds_, frame);
					const std::wstring& selected = items_[selectedIndex_];
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), selected, textStyleOverride_ ? &textStyle_.Get() : nullptr);
					const float textTop = bounds_.top + (std::max)(0.0f, std::floor(((bounds_.bottom - bounds_.top) - (std::max)(metrics.height, detail::kLineHeight)) * 0.5f));
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, textStyleOverride_ ? textStyle_->color : textColor_), selected, D2D1::RectF(textViewport.left, textTop, textViewport.right, textTop + (std::max)(metrics.height, detail::kLineHeight) + 1.0f), textStyleOverride_ ? &textStyle_.Get() : nullptr);
				}
				DrawIndicatorChevron(context, openAmount);
				if (openAmount <= 0.01f) {
					return;
				}
				D2D1_RECT_F popup = PopupBounds(openAmount);
				// 弹层透明度与位移共用一条 0.16s 曲线：只改 alpha，不改尺寸/布局，
				// 不会触发静态段重录，也不会出现"框没动、内容先跳出来"。
				const float popupAlpha = (std::clamp)(openAmount, 0.0f, 1.0f);
				// 弹层是临时覆盖层，几何（12 圆角 / 1.5px 描边 / 6px 内容内缩）保持原样，
				// 不跟随 surface_：展开、命中、滚动条状态都以这组固定常量为准。
				context->FillRoundedRectangle(D2D1::RoundedRect(popup, 12.0f, 12.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_, popupAlpha));
				context->DrawRoundedRectangle(D2D1::RoundedRect(popup, 12.0f, 12.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, popupAlpha), 1.5f);
				const D2D1_RECT_F popupContent = PopupContentBounds(popup, PopupReservesScrollbar());
				if (popupContent.right > popupContent.left && popupContent.bottom > popupContent.top) {
					context->PushAxisAlignedClip(popupContent, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
					for (size_t index = 0; index < items_.size(); ++index) {
						D2D1_RECT_F rowRect = PopupRowRect(popupContent, index);
						if (rowRect.bottom < popupContent.top || rowRect.top > popupContent.bottom) {
							continue;
						}
						const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), items_[index], textStyleOverride_ ? &textStyle_.Get() : nullptr);
						const float textTop = rowRect.top + (std::max)(0.0f, std::floor(((rowRect.bottom - rowRect.top) - (std::max)(metrics.height, detail::kLineHeight)) * 0.5f));
						const D2D1_RECT_F textRect = D2D1::RectF(rowRect.left + 12.0f, textTop, rowRect.right - 12.0f, textTop + (std::max)(metrics.height, detail::kLineHeight) + 1.0f);
						if (index == selectedIndex_) {
							context->FillRoundedRectangle(D2D1::RoundedRect(rowRect, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, (0.14f + 0.1f * openAmount) * popupAlpha));
						}
						if (hoveredIndex_ && *hoveredIndex_ == index) {
							context->FillRoundedRectangle(D2D1::RoundedRect(rowRect, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, (index == selectedIndex_ ? 0.26f : 0.18f) * popupAlpha));
						}
						D2D1_COLOR_F rowText = textStyleOverride_ ? textStyle_->color : textColor_;
						rowText.a *= popupAlpha;
						DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, rowText), items_[index], textRect, textStyleOverride_ ? &textStyle_.Get() : nullptr);
					}
					context->PopAxisAlignedClip();
				}
				if (HasOpenPopup()) {
					popupBar_.bounds = PopupBarBounds(popup);
					popupBar_.Render(context);
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				if (!HasOpenPopup()) {
					return;
				}
				const D2D1_RECT_F popup = PopupBounds(openAnimation_.Value());
				popupBar_.bounds = PopupBarBounds(popup);
				popupBar_.SetHostHovered(PointInRect(popup, point));
				if (popupBar_.DraggingForTest()) {
					popupBar_.OnPointerMove(point);
					MarkCacheDirty();
					return;
				}
				const D2D1_POINT_2F local = LocalPoint(point);
				const bool overBar = popupBar_.VisibleForTest() && popupBar_.HitBar(local);
				popupBar_.OnHover(overBar);
				if (overBar) {
					popupBar_.OnPointerMove(point);
					AssignAndDirty(hoveredIndex_, std::optional<size_t>{});
					return;
				}
				AssignAndDirty(hoveredIndex_, PopupRowFromPoint(point));
			}

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(openAnimation_, open_ ? 1.0f : 0.0f);
				}
				// R24/R38：弹层内的标准滚动条接同一个动画系统（150/800/200ms 时序）。
				popupBar_.AttachAnimationSystem(animator_);
			}

			void OnFocus(bool focused) override {
				UIComponent::OnFocus(focused);
				popupBar_.SetFocused(focused);
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				if (!HasOpenPopup()) {
					return;
				}
				const D2D1_RECT_F popup = PopupBounds(openAnimation_.Value());
				popupBar_.bounds = PopupBarBounds(popup);
				const D2D1_POINT_2F local = LocalPoint(point);
				// R24/R35：弹层给条预留 10 DIP 独立带，带内点击归条（thumb 拖动/轨道翻页）；
				// overlay=true 时只有 thumb 归条，轨道区穿透到候选行。
				const bool overBar = popupBar_.VisibleForTest() && popupBar_.HitBar(local);
				if (overBar && (popupBar_.HitThumb(local) || !popupOverlay_)) {
					popupBar_.SetHostHovered(true);
					popupBar_.OnPointerDown(point);
					popupBarPress_ = true;
					CapturePointer(ActivePointerId());
					MarkCacheDirty();
					return;
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				if (!pressed_) {
					return;
				}
				const bool wasBarPress = popupBarPress_;
				popupBarPress_ = false;
				UIComponent::OnPointerUp(point);
				if (wasBarPress) {
					popupBar_.bounds = PopupBarBounds(PopupBounds(openAnimation_.Value()));
					popupBar_.OnPointerUp(point);
					ReleasePointer(ActivePointerId());
					MarkCacheDirty();
					return;
				}
				if (ContainsPoint(point)) {
					TogglePopup();
					return;
				}
				if (HasOpenPopup()) {
					auto row = PopupRowFromPoint(point);
					if (row && *row < items_.size()) {
						SelectIndex(*row);
					}
					ClosePopup();
				}
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				popupBar_.SetHostHovered(hovered && HasOpenPopup());
				if (!hovered && !popupBar_.DraggingForTest()) {
					popupBar_.OnHover(false);
					if (!HasOpenPopup()) {
						AssignAndDirty(hoveredIndex_, std::optional<size_t>{});
					}
				}
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!HasOpenPopup() || !PointInRect(PopupBounds(openAnimation_.Value()), point)) {
					return false;
				}
				popupBar_.SetHostHovered(true);
				if (!NeedsPopupScrollBar()) {
					return false;
				}
				const float previous = popupScrollOffset_;
				SetScrollY(popupScrollOffset_ + (delta > 0 ? -PopupRowHeight() : PopupRowHeight()));
				const bool changed = !NearlyEqual(previous, popupScrollOffset_, 0.05f);
				AssignAndDirty(hoveredIndex_, PopupRowFromPoint(point));
				return changed;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (items_.empty()) {
					return;
				}
				if (key == VK_SPACE || key == VK_RETURN) {
					TogglePopup();
					return;
				}
				if (key == VK_ESCAPE) {
					ClosePopup();
					return;
				}
				if (HasOpenPopup() && NeedsPopupScrollBar()) {
					const float page = PopupViewportHeight();
					const float previous = popupScrollOffset_;
					switch (key) {
					case VK_PRIOR:
						SetScrollY(popupScrollOffset_ - page);
						break;
					case VK_NEXT:
						SetScrollY(popupScrollOffset_ + page);
						break;
					case VK_HOME:
						SetScrollY(0.0f);
						break;
					case VK_END:
						SetScrollY(PopupMaxScrollOffset());
						break;
					default:
						break;
					}
					if (!NearlyEqual(previous, popupScrollOffset_, 0.05f)) {
						return;
					}
				}
				if (key == VK_UP && selectedIndex_ > 0) {
					SelectIndex(selectedIndex_ - 1);
					return;
				}
				if (key == VK_DOWN && selectedIndex_ + 1 < items_.size()) {
					SelectIndex(selectedIndex_ + 1);
				}
			}

		private:
			D2D1_RECT_F PopupBounds(float openAmount = 1.0f) const {
				if (!cachedPopupBoundsValid_
					|| !detail::NearlyEqual(cachedPopupHostBounds_.left, bounds_.left, 0.01f)
					|| !detail::NearlyEqual(cachedPopupHostBounds_.top, bounds_.top, 0.01f)
					|| !detail::NearlyEqual(cachedPopupHostBounds_.right, bounds_.right, 0.01f)
					|| !detail::NearlyEqual(cachedPopupHostBounds_.bottom, bounds_.bottom, 0.01f)
					|| !detail::NearlyEqual(cachedPopupOpenAmount_, openAmount, 0.001f)) {
					const float fullHeight = PopupExpandedHeight();
					cachedPopupHostBounds_ = bounds_;
					cachedPopupOpenAmount_ = openAmount;
					cachedPopupBounds_ = D2D1::RectF(bounds_.left, bounds_.bottom + 6.0f, bounds_.right, bounds_.bottom + 6.0f + fullHeight * openAmount);
					cachedPopupBoundsValid_ = true;
				}
				return cachedPopupBounds_;
			}

			float PopupRowHeight() const {
				return 28.0f;
			}

			float PopupExpandedHeight() const {
				return static_cast<float>(PopupVisibleRows()) * PopupRowHeight() + 12.0f;
			}

			size_t PopupVisibleRows() const {
				return (std::min)(items_.size(), kPopupMaxVisibleRows);
			}

			float PopupContentHeight() const {
				// 只有候选行算内容高度；12px 是弹层内边距，不属于可滚动内容
				// （否则 3 行的下拉也会凭空溢出 12px、永远挂一条滚动条）。
				return static_cast<float>(items_.size()) * PopupRowHeight();
			}

			float PopupMaxScrollOffset() const {
				return (std::max)(0.0f, PopupContentHeight() - PopupViewportHeight());
			}

			bool NeedsPopupScrollBar() const {
				return PopupMaxScrollOffset() > 0.5f;
			}

			// R35：默认给滚动条预留 10 DIP；只有显式 overlay 才浮层覆盖（命中穿透到行）。
			bool PopupReservesScrollbar() const {
				return NeedsPopupScrollBar() && !popupOverlay_;
			}

			D2D1_RECT_F PopupContentBounds(const D2D1_RECT_F& popup, bool reserveScrollbar) const {
				D2D1_RECT_F content = D2D1::RectF(popup.left + 6.0f, popup.top + 6.0f, popup.right - 6.0f, popup.bottom - 6.0f);
				if (reserveScrollbar) {
					// R35：预留宽度取自 ScrollBar::ReserveExtent()（10 DIP），不写死。
					content.right = (std::max)(content.left + 1.0f, content.right - popupBar_.ReserveExtent());
				}
				content.bottom = (std::max)(content.top + 1.0f, content.bottom);
				return content;
			}

			// R24/R35：弹层滚动条固定落在预留带内（右 10 DIP）；hover 变宽只改绘制。
			D2D1_RECT_F PopupBarBounds(const D2D1_RECT_F& popup) const {
				return D2D1::RectF(popup.right - 13.0f, popup.top + 6.0f, popup.right - 3.0f, popup.bottom - 6.0f);
			}

			float PopupViewportHeight() const {
				return (std::max)(1.0f, PopupExpandedHeight() - 12.0f);
			}

			D2D1_RECT_F PopupContentRect() const {
				return PopupContentBounds(PopupBounds(openAnimation_.Value()), PopupReservesScrollbar());
			}

			// ---- R24 ScrollableContent：下拉候选列表的滚动量 ----
			[[nodiscard]] float ContentHeight() const override { return PopupContentHeight(); }
			[[nodiscard]] float ViewportHeight() const override { return PopupViewportHeight(); }
			[[nodiscard]] float ScrollY() const override { return popupScrollOffset_; }
			void SetScrollY(float value) override {
				const float clamped = (std::clamp)(value, 0.0f, PopupMaxScrollOffset());
				if (NearlyEqual(clamped, popupScrollOffset_, 0.01f)) {
					return;
				}
				popupScrollOffset_ = clamped;
				MarkCacheDirty();
				popupBar_.ContentScrolled();
			}
			void OnScrollbarPage(int direction) override {
				SetScrollY(popupScrollOffset_ + static_cast<float>(direction) * PopupViewportHeight());
			}
			void OnScrollbarReveal() override { popupBar_.ContentScrolled(); }

			D2D1_RECT_F PopupRowRect(const D2D1_RECT_F& popupContent, size_t index) const {
				const float rowTop = popupContent.top + static_cast<float>(index) * PopupRowHeight() - popupScrollOffset_;
				return D2D1::RectF(popupContent.left + 1.0f, rowTop + 1.0f, popupContent.right - 1.0f, rowTop + PopupRowHeight() - 3.0f);
			}

			void EnsureSelectedVisible() {
				if (items_.empty()) {
					if (!NearlyEqual(popupScrollOffset_, 0.0f, 0.05f)) {
						popupScrollOffset_ = 0.0f;
						MarkCacheDirty();
					}
					return;
				}
				const float previous = popupScrollOffset_;
				const float rowTop = static_cast<float>(selectedIndex_) * PopupRowHeight();
				const float rowBottom = rowTop + PopupRowHeight();
				if (rowTop < popupScrollOffset_) {
					popupScrollOffset_ = rowTop;
				}
				else if (rowBottom > popupScrollOffset_ + PopupExpandedHeight() - 12.0f) {
					popupScrollOffset_ = rowBottom - (PopupExpandedHeight() - 12.0f);
				}
				popupScrollOffset_ = (std::clamp)(popupScrollOffset_, 0.0f, PopupMaxScrollOffset());
				if (!NearlyEqual(previous, popupScrollOffset_, 0.05f)) {
					MarkCacheDirty();
				}
			}

			void SelectIndex(size_t index) {
				if (items_.empty()) {
					return;
				}
				selectedIndex_ = (std::min)(index, items_.size() - 1);
				EnsureSelectedVisible();
				AssignAndDirty(hoveredIndex_, std::optional<size_t>(selectedIndex_));
				if (onChanged_) {
					onChanged_(items_[selectedIndex_]);
				}
			}

			void TogglePopup() {
				if (open_) {
					ClosePopup();
				}
				else {
					OpenPopup();
				}
			}

			void OpenPopup() {
				open_ = true;
				popupBar_.SetHostHovered(false);
				AssignAndDirty(hoveredIndex_, items_.empty() ? std::optional<size_t>{} : std::optional<size_t>(selectedIndex_));
				EnsureSelectedVisible();
				MarkCacheDirty();
				Animate(openAnimation_, 1.0f, 0.16, 0.3, 0.3);
			}

			void ClosePopup() {
				open_ = false;
				popupBar_.SetHostHovered(false);
				AssignAndDirty(hoveredIndex_, std::optional<size_t>{});
				MarkCacheDirty();
				Animate(openAnimation_, 0.0f, 0.16, 0.3, 0.3);
			}

			void DrawIndicatorChevron(ID2D1DeviceContext* context, float openAmount) {
				auto* outlineBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.72f + 0.28f * openAmount);
				const IndicatorChevronGeometry geometry = ChevronGeometry();
				const float centerX = geometry.center.x;
				const float leftX = centerX - geometry.halfWidth;
				const float rightX = centerX + geometry.halfWidth;
				const float upperY = geometry.upperY;
				const float lowerY = geometry.lowerY;
				const float sideY = upperY + (lowerY - upperY) * openAmount;
				const float tipY = lowerY - (lowerY - upperY) * openAmount;
				context->DrawLine(D2D1::Point2F(leftX, sideY), D2D1::Point2F(centerX, tipY), outlineBrush, geometry.strokeWidth);
				context->DrawLine(D2D1::Point2F(centerX, tipY), D2D1::Point2F(rightX, sideY), outlineBrush, geometry.strokeWidth);
			}

			std::optional<size_t> PopupRowFromPoint(D2D1_POINT_2F point) const {
				D2D1_RECT_F popup = PopupBounds(openAnimation_.Value());
				if (!PointInRect(popup, point)) {
					return std::nullopt;
				}
				const D2D1_RECT_F popupContent = PopupContentBounds(popup, PopupReservesScrollbar());
				if (!PointInRect(popupContent, point)) {
					return std::nullopt;
				}
				const float relativeY = point.y - popupContent.top + popupScrollOffset_;
				if (relativeY < 0.0f) {
					return std::nullopt;
				}
				size_t row = static_cast<size_t>(relativeY / PopupRowHeight());
				return row < items_.size() ? std::optional<size_t>(row) : std::nullopt;
			}

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				auto* self = const_cast<ComboBox*>(this);
				self->popupBar_.bounds = self->PopupBarBounds(self->PopupBounds(openAnimation_.Value()));
				const bool insidePopup = HasOpenPopup() && PointInRect(self->PopupBounds(openAnimation_.Value()), point);
				self->popupBar_.SetHostHovered(insidePopup);
				const D2D1_POINT_2F local = LocalPoint(point);
				const bool overBar = self->popupBar_.VisibleForTest() && self->popupBar_.HitBar(local);
				self->popupBar_.OnHover(overBar);
				if (insidePopup) {
					std::optional<size_t> row;
					if (!overBar) {
						row = self->PopupRowFromPoint(point);
					}
					if (self->hoveredIndex_ != row) {
						self->hoveredIndex_ = row;
						self->MarkCacheDirty();
					}
				}
				return CursorKind::Arrow;
			}

			std::vector<std::wstring> items_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F accentColor_{};
			D2D1_COLOR_F outlineColor_{};
			D2D1_COLOR_F textColor_{};
			TextStyleProperty textStyle_;
			bool textStyleOverride_ = false;
			size_t selectedIndex_ = 0;
			bool open_ = false;
			UIAnimation openAnimation_{};
			float popupScrollOffset_ = 0.0f;
			bool popupBarPress_ = false;
			bool popupOverlay_ = false;   // R35：默认预留条宽
			std::optional<size_t> hoveredIndex_;
			std::function<void(std::wstring_view)> onChanged_;
			mutable bool cachedPopupBoundsValid_ = false;
			mutable D2D1_RECT_F cachedPopupHostBounds_{ D2D1::RectF() };
			mutable D2D1_RECT_F cachedPopupBounds_{ D2D1::RectF() };
			mutable float cachedPopupOpenAmount_ = -1.0f;
			// 闭合框的表面样式（旧硬编码：r=12、1px 边框、左 14 / 右 30 文字内缩）。
			// 弹层不在此列，见 Render 里的固定几何。公开入口见 SetSurfaceStyle。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), kCornerRadius,
				EdgeInsets{ 0.0f, 30.0f, 0.0f, 14.0f });
			// R24/R38：弹层候选列表唯一滚动条实现（自动隐藏；预留 10 DIP 独立带）。
			UnifiedScrollBar popupBar_{ UnifiedScrollBar::Options{ .vertical = true, .overlay = false } };
			static constexpr size_t kPopupMaxVisibleRows = 5;

		public:
			// 逐边/逐角定制入口：闭合框的边框不再硬编码。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
			// 闭合框内容视区 = 外框 - 四边边框 - 内边距；文字绘制用它。
			// 箭头仍按 ChevronGeometry()（与 kCornerRadius 绑定），不改几何探针契约。
			[[nodiscard]] D2D1_RECT_F ContentViewport() const { return SurfaceViewport(bounds_, surface_); }

			// ---- R24/R35/R38 探针 ----
			[[nodiscard]] D2D1_RECT_F PopupBoundsForTest() const { return PopupBounds(openAnimation_.Value()); }
			[[nodiscard]] D2D1_RECT_F PopupBarBoundsForTest() const { return PopupBarBounds(PopupBounds(openAnimation_.Value())); }
			[[nodiscard]] D2D1_RECT_F PopupContentRectForTest() const { return PopupContentRect(); }
			[[nodiscard]] float PopupScrollOffsetForTest() const { return popupScrollOffset_; }
			[[nodiscard]] bool PopupOpenForTest() const { return HasOpenPopup(); }
			[[nodiscard]] size_t PopupRowFromPointForTest(D2D1_POINT_2F point) const {
				const auto row = PopupRowFromPoint(point);
				return row ? *row : static_cast<size_t>(-1);
			}
			[[nodiscard]] UnifiedScrollBar& popupBarForTest() { return popupBar_; }
			[[nodiscard]] bool PopupScrollbarOverlay() const { return popupOverlay_; }
			void SetPopupScrollbarOverlay(bool overlay) {
				if (popupOverlay_ == overlay) {
					return;
				}
				popupOverlay_ = overlay;
				MarkContentChanged();
			}
		};


	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_INPUTS_COMBOBOX_HPP
