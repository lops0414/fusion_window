#ifndef FUSION_UI_COMPONENTS_INPUTS_INPUT_FIELD_HPP
#define FUSION_UI_COMPONENTS_INPUTS_INPUT_FIELD_HPP

// Input 族（R17.5 / shadcn）：`detail::TextInputSurface` = 输入框通用外壳（chrome +
// 五态 + 前后缀 + clear），`detail::InputField` = 单行 Input。
//
// 设计约束（父任务补充）：
//   · **不重造输入引擎**：文本、光标、选区、IME、undo、唯一副本全部复用
//     `detail::TextInput`（R5）。本文件只做外壳/状态/装饰，不碰 text_。
//   · TextInput 的 chrome 被压成透明（0 宽边框 + 透明填充），外壳自己画 1px 边框 /
//     圆角 6 / 五态环。文字视区由 TextInput 的 SurfaceStyle padding 推导。
//   · 文字基线：TextInput 的 TextBounds 固定从 bounds.top+20 开始，所以内层 TextInput
//     的 bounds 上移 20：外壳 36 高时文字框正好 36 高，不引入第二套排版。
//   · 颜色只取 tokens；hover/focus/error 全部走 AnimateSlot（90–180ms，R23）。
//
// 线程契约：只在渲染/输入线程使用（与所有控件一致）。

#include "fusion/ui/components/data/text_layout_cache.hpp"
#include "fusion/ui/components/inputs/text_input.hpp"
#include "fusion/ui/core/ui_component.hpp"
#include "fusion/ui/theme/theme.hpp"


#include <d2d1_1.h>
#include <dwrite.h>

namespace fusion::ui::detail {

	// ------------------------------------------------------------------
	// 颜色/文本小工具（只在 input 族内部使用，避免和已有 helper 重名）
	// ------------------------------------------------------------------
	inline D2D1_COLOR_F InputMixColor(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) {
		t = (std::clamp)(t, 0.0f, 1.0f);
		return D2D1::ColorF(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
			a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
	}

	inline D2D1_COLOR_F InputWithAlpha(D2D1_COLOR_F color, float alpha) {
		color.a = (std::clamp)(alpha, 0.0f, 1.0f);
		return color;
	}

	inline D2D1_COLOR_F InputTransparent() {
		return D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f);
	}

	inline float InputMeasureTextWidth(IDWriteFactory* factory, IDWriteTextFormat* format, std::wstring_view text) {
		if (factory == nullptr || format == nullptr || text.empty()) {
			return 0.0f;
		}
		Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
		if (FAILED(factory->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), format,
				4096.0f, 128.0f, &layout)) || !layout) {
			return 0.0f;
		}
		DWRITE_TEXT_METRICS metrics{};
		layout->GetMetrics(&metrics);
		return metrics.widthIncludingTrailingWhitespace;
	}

	// 行级文本：单行 + CharacterEllipsis + 垂直居中（R28：列表行必须省略而不是硬裁）。
	inline void InputDrawRowText(ID2D1DeviceContext* context, IDWriteFactory* factory,
		IDWriteTextFormat* format, std::wstring_view text, const D2D1_RECT_F& rect,
		ID2D1Brush* brush) {
		if (context == nullptr || factory == nullptr || format == nullptr || brush == nullptr
			|| rect.right <= rect.left || rect.bottom <= rect.top) {
			return;
		}
		Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
		if (FAILED(factory->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), format,
				rect.right - rect.left, rect.bottom - rect.top, &layout)) || !layout) {
			return;
		}
		layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
		layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
		layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
		DWRITE_TRIMMING trimming{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
		Microsoft::WRL::ComPtr<IDWriteInlineObject> ellipsis;
		if (SUCCEEDED(factory->CreateEllipsisTrimmingSign(format, &ellipsis)) && ellipsis) {
			layout->SetTrimming(&trimming, ellipsis.Get());
		}
		context->DrawTextLayout(D2D1::Point2F(rect.left, rect.top), layout.Get(), brush,
			D2D1_DRAW_TEXT_OPTIONS_CLIP);
	}

	// ------------------------------------------------------------------
	// Input 选项
	// ------------------------------------------------------------------
	struct InputOptions {
		std::wstring placeholder;
		std::wstring text;
		std::wstring prefix;
		std::wstring suffix;
		std::wstring prefixIcon;
		std::wstring suffixIcon;
		bool clearable = false;
		bool multiline = false;
		bool editable = true;
		int minRows = 3;
		int maxRows = 8;
	};

	// ------------------------------------------------------------------
	// TextInputSurface：Input / Textarea / Combobox 共用的输入框外壳。
	// ------------------------------------------------------------------
	class TextInputSurface : public UIComponent {
	public:
		TextInputSurface(InputOptions options, Microsoft::WRL::ComPtr<IDWriteFactory> factory,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> bodyFormat,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat,
			std::function<void()> onTextChanged)
			: options_(std::move(options)),
			  factory_(std::move(factory)),
			  bodyFormat_(std::move(bodyFormat)),
			  iconFormat_(std::move(iconFormat)),
			  onTextChanged_(std::move(onTextChanged)),
			  input_(L"", options_.placeholder, options_.text, factory_, bodyFormat_,
				  InputTransparent(), InputTransparent(), TextColor(), MutedColor(),
				  InputWithAlpha(::fusion::ui::facade::ActiveThemeTokens().selection, 0.0f),
				  options_.multiline,
				  [this](const TextChange&) { HandleInnerChange(); }) {
			RegisterAnimationSlot(L"inputHover", 0.0f);
			RegisterAnimationSlot(L"inputFocus", 0.0f);
			RegisterAnimationSlot(L"inputError", 0.0f);
			input_.enabled = options_.editable;
			SyncGeometry();
		}

		// 阶段 4：外壳构造时还没有 format（由 InitializeLook 注入），这里后补。
		void SetFormats(Microsoft::WRL::ComPtr<IDWriteTextFormat> bodyFormat,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat) {
			bodyFormat_ = std::move(bodyFormat);
			iconFormat_ = std::move(iconFormat);
		}

		~TextInputSurface() override = default;

		TextInputSurface(const TextInputSurface&) = delete;
		TextInputSurface& operator=(const TextInputSurface&) = delete;

		// ---- 文本（R5：唯一副本仍然只在 TextInput::text_）----
		[[nodiscard]] std::wstring Text() const {
			auto read = input_.LockRead();
			return std::wstring(read.Text());
		}
		void SetText(std::wstring_view value) {
			input_.TsfSetState(value, value.size(), value.size());
			MarkContentChanged();
		}
		[[nodiscard]] bool HasText() const { return !Text().empty(); }
		void ClearText() {
			if (!HasText()) {
				return;
			}
			SetText(L"");
		}

		// ---- 状态 ----
		[[nodiscard]] bool Multiline() const { return options_.multiline; }
		[[nodiscard]] bool Error() const { return error_; }
		void SetError(bool error) {
			if (error_ == error) {
				return;
			}
			error_ = error;
			AnimateSlot(L"inputError", error ? 1.0f : 0.0f, 0.12);
			MarkContentChanged();
		}
		[[nodiscard]] bool Editable() const { return options_.editable; }
		void SetEditable(bool editable) {
			if (options_.editable == editable) {
				return;
			}
			options_.editable = editable;
			input_.enabled = editable;
			MarkContentChanged();
		}
		void SetPlaceholder(std::wstring placeholder) {
			options_.placeholder = std::move(placeholder);
			// TextInput 的 placeholder 在构造期固定，这里通过重新赋属性不可行；
			// 交给外观层不做热更新（占位符属于构造参数）。
			MarkContentChanged();
		}
		[[nodiscard]] const InputOptions& OptionsRef() const { return options_; }
		[[nodiscard]] TextInput& Input() { return input_; }
		[[nodiscard]] const TextInput& Input() const { return input_; }
		// 宿主取 IME 插入符来源：外壳本身不是文本引擎，内嵌的 input_ 才是。
		TextInput* ImeTextInput() override { return &input_; }

		// ---- 观测量（自检用）----
		[[nodiscard]] float HoverStateProgress() const { return AnimationSlotValue(L"inputHover", 0.0f); }
		[[nodiscard]] float FocusStateProgress() const { return AnimationSlotValue(L"inputFocus", 0.0f); }
		[[nodiscard]] float ErrorStateProgress() const { return AnimationSlotValue(L"inputError", 0.0f); }
		[[nodiscard]] D2D1_RECT_F FieldRect() const { return bounds_; }
		[[nodiscard]] D2D1_RECT_F InnerBoundsForTest() const { return input_.Bounds(); }
		[[nodiscard]] D2D1_RECT_F TextContentRect() const {
			const float padLeft = InnerPadLeft();
			const float padRight = InnerPadRight();
			return D2D1::RectF(bounds_.left + padLeft, bounds_.top + 8.0f,
				(bounds_.right - padRight), bounds_.bottom - 8.0f);
		}
		[[nodiscard]] D2D1_RECT_F ClearRect() const {
			if (!options_.clearable || !HasText()) {
				return D2D1::RectF();
			}
			const float cy = (bounds_.top + bounds_.bottom) * 0.5f;
			const float right = bounds_.right - 12.0f;
			return D2D1::RectF(right - 18.0f, cy - 10.0f, right, cy + 10.0f);
		}
		[[nodiscard]] virtual float DesiredHeight(float availableWidth) const {
			(void)availableWidth;
			return options_.multiline ? 0.0f : (bounds_.bottom - bounds_.top);
		}
		[[nodiscard]] virtual std::wstring EmptyTextForTest() const { return {}; }
		void SetLayoutRequestSink(std::function<void()> sink) { layoutRequest_ = std::move(sink); }

		// ---- UIComponent ----
		bool IsFocusable() const override { return true; }
		bool SupportsCachedRendering() const override { return false; }
		bool IsDynamic() const override { return Focused() || input_.Focused() || IsAnimating(); }
		bool IsAnimating() const override {
			return UIComponent::IsAnimating() || input_.IsAnimating();
		}
		bool WantsFrameTick() const override {
			return Focused() || IsAnimating() || input_.WantsFrameTick();
		}
		CursorKind Cursor() const override { return CursorKind::IBeam; }
		CursorKind CursorAt(D2D1_POINT_2F point) const override {
			if (!Enabled()) {
				return CursorKind::Arrow;
			}
			const D2D1_RECT_F clear = ClearRect();
			if (clear.right > clear.left && PointInRect(clear, point)) {
				return CursorKind::Hand;
			}
			if (PointInRect(bounds_, point)) {
				return CursorKind::IBeam;
			}
			return CursorKind::Arrow;
		}

		void Render(ID2D1DeviceContext* context) override {
			if (context == nullptr) {
				return;
			}
			SyncGeometry();
			DrawChrome(context);
			input_.Render(context);
			DrawDecorations(context);
		}

		void OnAttachAnimations() override {
			if (animator_ != nullptr) {
				input_.AttachAnimationSystem(animator_);
			}
		}

		void OnHover(bool hovered) override {
			// 自检钩子（与 ScrollBar 同语义）：钉住 hover 时忽略宿主按真实指针的覆盖。
			if (hoverPinned_) {
				return;
			}
			UIComponent::OnHover(hovered);
			AnimateSlot(L"inputHover", hovered ? 1.0f : 0.0f, 0.10);
			if (!hovered) {
				clearHovered_ = false;
			}
			MarkContentChanged();
		}
		void SetHoverPinnedForTest(bool pinned, bool hovered) {
			hoverPinned_ = pinned;
			if (pinned) {
				UIComponent::OnHover(hovered);
				AnimateSlot(L"inputHover", hovered ? 1.0f : 0.0f, 0.10);
				MarkContentChanged();
			}
		}

		void OnFocus(bool focused) override {
			UIComponent::OnFocus(focused);
			AnimateSlot(L"inputFocus", focused ? 1.0f : 0.0f, 0.09);
			input_.OnFocus(focused);
			MarkContentChanged();
		}

		void OnPointerDown(D2D1_POINT_2F point) override {
			if (!Enabled()) {
				return;
			}
			UIComponent::OnPointerDown(point);
			const D2D1_RECT_F clear = ClearRect();
			if (clear.right > clear.left && PointInRect(clear, point)) {
				clearPressed_ = true;
				return;
			}
			if (OnDecorationPointerDown(point)) {
				return;
			}
			dragging_ = true;
			input_.OnPointerDown(point);
		}

		void OnPointerMove(D2D1_POINT_2F point) override {
			if (dragging_) {
				input_.OnPointerMove(point);
				return;
			}
			const D2D1_RECT_F clear = ClearRect();
			const bool hovered = clear.right > clear.left && PointInRect(clear, point);
			if (hovered != clearHovered_) {
				clearHovered_ = hovered;
				MarkContentChanged();
			}
		}

		void OnPointerUp(D2D1_POINT_2F point) override {
			const bool wasClear = clearPressed_;
			clearPressed_ = false;
			UIComponent::OnPointerUp(point);
			if (wasClear) {
				const D2D1_RECT_F clear = ClearRect();
				if (clear.right > clear.left && PointInRect(clear, point)) {
					ClearText();
				}
				dragging_ = false;
				return;
			}
			if (dragging_) {
				input_.OnPointerUp(point);
				dragging_ = false;
			}
			OnDecorationPointerUp(point);
		}

		void OnPointerHover(D2D1_POINT_2F point) override {
			input_.OnPointerHover(point);
		}

		void OnKeyDown(WPARAM key, const KeyModifiers& modifiers) override {
			if (!Enabled()) {
				return;
			}
			if (OnSurfaceKeyDown(key, modifiers)) {
				return;
			}
			input_.OnKeyDown(key, modifiers);
		}

		void OnChar(wchar_t ch) override {
			if (!Enabled() || !options_.editable) {
				return;
			}
			input_.OnChar(ch);
		}

		void OnImeStart(HWND hwnd) override { input_.OnImeStart(hwnd); }
		void OnImeComposition(HWND hwnd, LPARAM lParam) override { input_.OnImeComposition(hwnd, lParam); }
		void OnImeEnd(HWND hwnd) override { input_.OnImeEnd(hwnd); }
		void RefreshImeWindowPosition(HWND hwnd) override { input_.RefreshImeWindowPosition(hwnd); }

	protected:
		// 输入内层文字变化（用户键入/粘贴/程序写 text 都会走）。
		virtual void OnInnerTextChanged() {}
		// 外壳装饰命中（clear 之外的按钮，如 combobox 的 chevron）。
		virtual bool OnDecorationPointerDown(D2D1_POINT_2F) { return false; }
		virtual void OnDecorationPointerUp(D2D1_POINT_2F) {}
		// 返回 true = 外壳消费（不再给 TextInput）。
		virtual bool OnSurfaceKeyDown(WPARAM, const KeyModifiers&) { return false; }
		virtual void DrawDecorations(ID2D1DeviceContext* context) { DrawDefaultDecorations(context); }
		// 多行内容比视区高时由子类给额外高度（Textarea）。
		[[nodiscard]] virtual float InnerExtraHeight() const { return 0.0f; }
		[[nodiscard]] virtual bool DrawsContentClip() const { return false; }
		[[nodiscard]] D2D1_COLOR_F RingColor() const {
			const auto& tokens = ::fusion::ui::facade::ActiveThemeTokens();
			return error_ ? tokens.destructive : tokens.ring;
		}
		[[nodiscard]] float InnerPadLeft() const {
			float extent = 0.0f;
			if (!options_.prefixIcon.empty()) {
				extent += 20.0f;
			}
			if (!options_.prefix.empty()) {
				extent += InputMeasureTextWidth(factory_.Get(), bodyFormat_.Get(), options_.prefix);
				if (!options_.prefixIcon.empty()) {
					extent += 4.0f;
				}
			}
			return 12.0f + (extent > 0.0f ? extent + 6.0f : 0.0f);
		}
		[[nodiscard]] float InnerPadRight() const {
			float extent = 0.0f;
			if (!options_.suffixIcon.empty()) {
				extent += 20.0f;
			}
			if (!options_.suffix.empty()) {
				extent += InputMeasureTextWidth(factory_.Get(), bodyFormat_.Get(), options_.suffix);
				if (!options_.suffixIcon.empty()) {
					extent += 4.0f;
				}
			}
			if (extent > 0.0f) {
				extent += 6.0f;
			}
			if (options_.clearable) {
				extent += 24.0f;
			}
			return 12.0f + extent;
		}

		void SyncGeometry() {
			// TextInput::TextBounds = bounds.top + 20 .. bounds.bottom；上移 20 让文字框
			// 正好等于外壳的 36(Input)/视区(Textarea) 高。
			const float extra = InnerExtraHeight();
			const D2D1_RECT_F inner = D2D1::RectF(bounds_.left, bounds_.top - 20.0f,
				bounds_.right, bounds_.bottom + extra);
			if (!RectEqualValue(input_.Bounds(), inner)) {
				input_.bounds = inner;
			}
			SurfaceStyle style = SurfaceStyle::Uniform(0.0f, InputTransparent(), 6.0f,
				EdgeInsets{ 8.0f, InnerPadRight(), 8.0f, InnerPadLeft() });
			input_.SetSurfaceStyle(style);
			if (Scheduler() != nullptr && input_.Scheduler() != Scheduler()) {
				input_.AttachFrameScheduler(Scheduler());
			}
		}

		void DrawChrome(ID2D1DeviceContext* context) {
			const auto& tokens = ::fusion::ui::facade::ActiveThemeTokens();
			const float hover = HoverStateProgress();
			const float focus = FocusStateProgress();
			const float error = ErrorStateProgress();
			const bool enabled = Enabled();
			const float radius = tokens.radiusMd > 0.0f ? tokens.radiusMd : 6.0f;

			D2D1_COLOR_F background = enabled ? tokens.background
				: InputMixColor(tokens.background, tokens.muted, 0.7f);
			D2D1_COLOR_F border = tokens.input;
			border = InputMixColor(border, tokens.mutedForeground, 0.35f * hover);
			border = InputMixColor(border, tokens.destructive, 0.9f * error);
			border = InputMixColor(border, tokens.ring, 0.85f * focus);
			if (!enabled) {
				border = InputWithAlpha(tokens.border, 0.6f);
			}

			auto* fillBrush = PrepareSharedBrush(context, SharedBrushSlot::Primary, background);
			if (fillBrush != nullptr) {
				context->FillRoundedRectangle(D2D1::RoundedRect(bounds_, radius, radius), fillBrush);
			}
			// focus ring：外扩 1.5、2px；error 用 destructive；只有进度 >0 才画。
			const float ringAlpha = (std::max)(focus * 0.55f, error * 0.45f);
			if (enabled && ringAlpha > 0.02f) {
				const D2D1_RECT_F ring = D2D1::RectF(bounds_.left - 1.5f, bounds_.top - 1.5f,
					bounds_.right + 1.5f, bounds_.bottom + 1.5f);
				auto* ringBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
					InputWithAlpha(RingColor(), ringAlpha));
				if (ringBrush != nullptr) {
					context->DrawRoundedRectangle(
						D2D1::RoundedRect(ring, radius + 1.5f, radius + 1.5f), ringBrush, 2.0f);
				}
			}
			auto* borderBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, border);
			if (borderBrush != nullptr) {
				context->DrawRoundedRectangle(D2D1::RoundedRect(bounds_, radius, radius), borderBrush, 1.0f);
			}
		}

		void DrawDefaultDecorations(ID2D1DeviceContext* context) {
			const auto& tokens = ::fusion::ui::facade::ActiveThemeTokens();
			const float cy = (bounds_.top + bounds_.bottom) * 0.5f;
			ID2D1SolidColorBrush* muted = PrepareSharedBrush(context, SharedBrushSlot::Secondary,
				Enabled() ? tokens.mutedForeground : InputWithAlpha(tokens.mutedForeground, 0.5f));
			if (muted == nullptr) {
				return;
			}
			float left = bounds_.left + 12.0f;
			if (!options_.prefixIcon.empty() && iconFormat_ != nullptr) {
				if (auto* layout = DecoLayout(options_.prefixIcon, true, 20.0f, 20.0f)) {
					context->DrawTextLayout(D2D1::Point2F(left, cy - 10.0f), layout, muted,
						D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
				left += 20.0f;
				if (!options_.prefix.empty()) {
					left += 4.0f;
				}
			}
			if (!options_.prefix.empty() && bodyFormat_ != nullptr) {
				const float width = InputMeasureTextWidth(factory_.Get(), bodyFormat_.Get(), options_.prefix);
				if (auto* layout = DecoLayout(options_.prefix, false, width + 1.0f, 20.0f)) {
					context->DrawTextLayout(D2D1::Point2F(left, cy - 10.0f), layout, muted,
						D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
			}

			float right = bounds_.right - 12.0f;
			const D2D1_RECT_F clear = ClearRect();
			if (clear.right > clear.left) {
				auto* clearBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
					clearHovered_ ? tokens.foreground : tokens.mutedForeground);
				if (clearBrush != nullptr && iconFormat_ != nullptr) {
					if (auto* layout = DecoLayout(L"\uE711", true, clear.right - clear.left, clear.bottom - clear.top)) {
						context->DrawTextLayout(D2D1::Point2F(clear.left, clear.top), layout, clearBrush,
							D2D1_DRAW_TEXT_OPTIONS_CLIP);
					}
				}
				right -= 24.0f;
			}
			if (!options_.suffixIcon.empty()) {
				right -= 20.0f;
				if (auto* layout = DecoLayout(options_.suffixIcon, true, 20.0f, 20.0f)) {
					context->DrawTextLayout(D2D1::Point2F(right, cy - 10.0f), layout, muted,
						D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
				right -= options_.suffix.empty() ? 0.0f : 4.0f;
			}
			if (!options_.suffix.empty()) {
				const float width = InputMeasureTextWidth(factory_.Get(), bodyFormat_.Get(), options_.suffix);
				right -= width;
				if (auto* layout = DecoLayout(options_.suffix, false, width + 1.0f, 20.0f)) {
					context->DrawTextLayout(D2D1::Point2F(right, cy - 10.0f), layout, muted,
						D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
			}
		}

		// R1：前后缀/图标/clear 的 layout 缓存（最多 8 条，控件内复用）。
		IDWriteTextLayout* DecoLayout(const std::wstring& text, bool icon, float width, float height) {
			IDWriteTextFormat* format = icon ? iconFormat_.Get() : bodyFormat_.Get();
			if (format == nullptr || factory_ == nullptr) {
				return nullptr;
			}
			for (auto& entry : decoCache_) {
				if (entry.text == text && entry.icon == icon
					&& std::fabs(entry.width - width) <= 0.5f && std::fabs(entry.height - height) <= 0.5f) {
					return entry.layout.Get();
				}
			}
			Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
			if (FAILED(factory_->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), format,
					width, height, &layout)) || !layout) {
				return nullptr;
			}
			layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
			layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
			layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
			if (decoCache_.size() >= 8) {
				decoCache_.erase(decoCache_.begin());
			}
			decoCache_.push_back(DecoEntry{ text, icon, width, height, std::move(layout) });
			return decoCache_.back().layout.Get();
		}

		void HandleInnerChange() {
			MarkContentChanged();
			OnInnerTextChanged();
			if (onTextChanged_) {
				onTextChanged_();
			}
		}

		[[nodiscard]] static D2D1_COLOR_F TextColor() {
			return ::fusion::ui::facade::ActiveThemeTokens().foreground;
		}
		[[nodiscard]] static D2D1_COLOR_F MutedColor() {
			return ::fusion::ui::facade::ActiveThemeTokens().mutedForeground;
		}

		InputOptions options_;
		Microsoft::WRL::ComPtr<IDWriteFactory> factory_;
		Microsoft::WRL::ComPtr<IDWriteTextFormat> bodyFormat_;
		Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat_;
		std::function<void()> onTextChanged_;
		std::function<void()> layoutRequest_;
		TextInput input_;
		bool error_ = false;
		bool clearPressed_ = false;
		bool clearHovered_ = false;
		bool dragging_ = false;
		bool hoverPinned_ = false;
		struct DecoEntry {
			std::wstring text;
			bool icon = false;
			float width = 0.0f;
			float height = 0.0f;
			Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
		};
		std::vector<DecoEntry> decoCache_;
	};

	// ------------------------------------------------------------------
	// InputField：单行 Input（36 高 / px12 / 圆角 6 / 1px 边框 / 五态）
	// ------------------------------------------------------------------
	class InputField final : public TextInputSurface {
	public:
		// ---- 三件套（R62 / 阶段 4）----
		//  末尾三个 ComPtr 是**构造期依赖**（宽度度量用 bodyFormat，见坑 11），
		//  由 facade 在 Base(...) 之前填好。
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
			Size width{};
			Size height{};
			Microsoft::WRL::ComPtr<IDWriteFactory> factory;
			Microsoft::WRL::ComPtr<IDWriteTextFormat> bodyFormat;
			Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat;
		};

		struct Slots {};
		struct Events { ::ui::Signal<> changed; };

		static constexpr bool kAcceptsChildren = false;

		template <class Context>
		InputField(Options& options, Slots&, Events& events, const Context&)
			: TextInputSurface(ToLegacy(options), options.factory, options.bodyFormat,
				  options.iconFormat, [&events]() { events.changed.Emit(); }) {
			enabled = !options.disabled;
		}

		static InputOptions ToLegacy(const Options& options) {
			InputOptions legacy;
			legacy.text = options.text;
			legacy.placeholder = options.placeholder;
			legacy.prefix = options.prefix;
			legacy.suffix = options.suffix;
			legacy.prefixIcon = options.prefixIcon;
			legacy.suffixIcon = options.suffixIcon;
			legacy.clearable = options.clearable;
			legacy.editable = !options.disabled;
			return legacy;
		}

		InputField(InputOptions options, Microsoft::WRL::ComPtr<IDWriteFactory> factory,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> bodyFormat,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat,
			std::function<void()> onTextChanged)
			: TextInputSurface(std::move(options), std::move(factory), std::move(bodyFormat),
				  std::move(iconFormat), std::move(onTextChanged)) {}

		[[nodiscard]] float DesiredHeight(float availableWidth) const override {
			(void)availableWidth;
			return options_.multiline ? 0.0f : (bounds_.bottom - bounds_.top);
		}
	};

} // namespace fusion::ui::detail

#endif  // FUSION_UI_COMPONENTS_INPUTS_INPUT_FIELD_HPP
