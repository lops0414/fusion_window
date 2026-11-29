#ifndef FUSION_UI_COMPONENTS_INPUTS_TEXTAREA_HPP
#define FUSION_UI_COMPONENTS_INPUTS_TEXTAREA_HPP

// Textarea：多行输入（复用 `detail::TextInput` 多行，R5 唯一副本）+ minRows/maxRows
// + 高度自适应上限后滚动。
//
// 滚动模型（R24/R35/R43）：
//   · 内层 TextInput 的 bounds 被撑到"内容总高"，因此它自己的滚动/滚动条永远不触发；
//   · 外壳裁到视口 + 平移到 scrollY，滚轮/统一 `ui::ScrollBar` 只改外壳的 scrollY；
//   · 右侧固定预留 `ScrollBar::ReserveExtent()`（8 DIP），文字绘制/clip/命中都用
//     ContentRect()，条不会压到内容。
//   · resize 手柄：右下角 12×12 的视觉/命中区（可选，默认开），只改 preferredHeight。

#include "fusion/ui/components/inputs/input_field.hpp"
#include "fusion/ui/components/data/scroll_bar.hpp"


namespace fusion::ui::detail {

	struct TextareaOptions {
		std::wstring placeholder;
		std::wstring text;
		int minRows = 3;
		int maxRows = 8;
		bool resizable = true;
		bool editable = true;
	};

	class Textarea final : public TextInputSurface, public ScrollableContent {
	public:
		// ---- 三件套（R62 / 阶段 4）----
		//  最后三个 ComPtr 是**构造期依赖**：高度依赖文本布局（`DesiredHeight` 用
		//  `input_.ContentSize`），所以 format 必须在构造时就有，不能事后 SetFormats。
		//  由 facade 在 `Base(...)` 之前填好（见 Textarea facade 的 FillFormats）。
		struct Options {
			std::wstring text;
			std::wstring placeholder;
			int minRows = 3;
			int maxRows = 8;
			bool resizable = true;
			bool disabled = false;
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
		Textarea(Options& options, Slots&, Events& events, const Context&)
			: TextInputSurface(MakeInputOptions(ToLegacy(options)), options.factory,
				  options.bodyFormat, options.iconFormat,
				  [&events]() { events.changed.Emit(); }),
			  textareaOptions_(ToLegacy(options)) {
			RegisterAnimationSlot(L"textareaReveal", 0.0f);
			scrollBar_.Bind(this);
			scrollBar_.SetAlwaysVisible(false);
		}

		static TextareaOptions ToLegacy(const Options& options) {
			TextareaOptions legacy;
			legacy.text = options.text;
			legacy.placeholder = options.placeholder;
			legacy.minRows = options.minRows;
			legacy.maxRows = options.maxRows;
			legacy.resizable = options.resizable;
			legacy.editable = !options.disabled;
			return legacy;
		}

		Textarea(TextareaOptions options, Microsoft::WRL::ComPtr<IDWriteFactory> factory,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> bodyFormat,
			Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat,
			std::function<void()> onTextChanged)
			: TextInputSurface(MakeInputOptions(options), std::move(factory), std::move(bodyFormat),
				  std::move(iconFormat), std::move(onTextChanged)),
			  textareaOptions_(std::move(options)) {
			RegisterAnimationSlot(L"textareaReveal", 0.0f);
			scrollBar_.Bind(this);
			scrollBar_.SetAlwaysVisible(false);
		}

		~Textarea() override = default;

		[[nodiscard]] int MinRows() const { return textareaOptions_.minRows; }
		[[nodiscard]] int MaxRows() const { return textareaOptions_.maxRows; }
		void SetRows(int minRows, int maxRows) {
			textareaOptions_.minRows = (std::max)(1, minRows);
			textareaOptions_.maxRows = (std::max)(textareaOptions_.minRows, maxRows);
			MarkContentChanged();
			if (layoutRequest_) {
				layoutRequest_();
			}
		}

		// 布局：内容高 = 文本高 + 上下 padding；夹在 [minRows,maxRows] × 行高 + padding。
		[[nodiscard]] float DesiredHeight(float availableWidth) const override {
			const float width = availableWidth > 1.0f ? availableWidth : (bounds_.right - bounds_.left);
			const float textWidth = (std::max)(1.0f, width - 12.0f - 12.0f - kReserve);
			const float textHeight = input_.ContentSize(textWidth).height;
			const float minHeight = static_cast<float>(textareaOptions_.minRows) * kRowHeight + 2.0f * kPadY;
			const float maxHeight = static_cast<float>(textareaOptions_.maxRows) * kRowHeight + 2.0f * kPadY;
			return (std::clamp)(textHeight + 2.0f * kPadY, minHeight, maxHeight);
		}

		// ---- 观测 ----
		[[nodiscard]] float ViewportHeightForTest() const { return bounds_.bottom - bounds_.top; }
		[[nodiscard]] float ContentHeightForTest() const { return MeasuredContentHeight(); }
		[[nodiscard]] float ScrollYForTest() const { return scrollY_; }
		[[nodiscard]] float ReserveForTest() const { return scrollBar_.ReserveExtent(); }
		[[nodiscard]] float ContentRightForTest() const { return ContentRect().right; }
		[[nodiscard]] bool OverflowsForTest() const {
			return MeasuredContentHeight() > ViewportHeightForTest() + 0.5f;
		}
		[[nodiscard]] bool BarBoundForTest() const { return scrollBar_.Content() == this; }
		[[nodiscard]] bool BarVisibleForTest() const { return scrollBar_.VisibleForTest(); }
		[[nodiscard]] ScrollBar& BarForTest() { return scrollBar_; }
		[[nodiscard]] const ScrollBar& BarForTest() const { return scrollBar_; }

		// 统一 ScrollBar 拖动/滚轮/键盘都要能看到条。
		void ScrollBy(float delta) {
			SetScrollY(scrollY_ + delta);
		}

		// ---- UIComponent ----
		bool IsDynamic() const override {
			return TextInputSurface::IsDynamic() || scrollBar_.WantsFrameTick();
		}
		bool WantsFrameTick() const override {
			return TextInputSurface::WantsFrameTick() || scrollBar_.WantsFrameTick();
		}
		CursorKind CursorAt(D2D1_POINT_2F point) const override {
			if (textareaOptions_.resizable && Enabled() && PointInRect(ResizeHandleRect(), point)) {
				return CursorKind::SizeNWSE;
			}
			if (scrollBar_.HitBar(point)) {
				return CursorKind::SizeWE;
			}
			return TextInputSurface::CursorAt(point);
		}

		void Render(ID2D1DeviceContext* context) override {
			if (context == nullptr) {
				return;
			}
			SyncGeometry();
			DrawChrome(context);

			const D2D1_RECT_F viewport = ContentRect();
			context->PushAxisAlignedClip(viewport, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
			D2D1_MATRIX_3X2_F previous{};
			context->GetTransform(&previous);
			context->SetTransform(D2D1::Matrix3x2F::Translation(0.0f, -scrollY_) * previous);
			input_.Render(context);
			context->SetTransform(previous);
			context->PopAxisAlignedClip();

			if (textareaOptions_.resizable && Enabled()) {
				DrawResizeHandle(context);
			}
			scrollBar_.bounds = BarBounds();
			scrollBar_.Render(context);
		}

		void OnAttachAnimations() override {
			TextInputSurface::OnAttachAnimations();
			if (animator_ != nullptr) {
				scrollBar_.AttachAnimationSystem(animator_);
			}
			scrollBar_.SetFocused(Focused());
		}

		void OnHover(bool hovered) override {
			TextInputSurface::OnHover(hovered);
			scrollBar_.SetHostHovered(hovered && OverflowsForTest());
		}

		void OnFocus(bool focused) override {
			TextInputSurface::OnFocus(focused);
			scrollBar_.SetFocused(focused);
		}

		bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
			if (!OverflowsForTest() || !PointInRect(bounds_, point)) {
				return false;
			}
			const float previous = scrollY_;
			ScrollBy(delta > 0 ? -3.0f * kRowHeight : 3.0f * kRowHeight);
			return !NearlyEqual(previous, scrollY_, 0.05f);
		}

		void OnPointerDown(D2D1_POINT_2F point) override {
			if (!Enabled()) {
				return;
			}
			if (textareaOptions_.resizable && PointInRect(ResizeHandleRect(), point)) {
				resizing_ = true;
				resizeStartY_ = point.y;
				resizeStartHeight_ = bounds_.bottom - bounds_.top;
				return;
			}
			if (OverflowsForTest() && scrollBar_.HitBar(point)) {
				scrollBar_.SetHostHovered(true);
				scrollBar_.OnPointerDown(point);
				barPressed_ = true;
				return;
			}
			if (!PointInRect(ContentRect(), point)) {
				return;
			}
			TextInputSurface::OnPointerDown(ToContentPoint(point));
		}

		void OnPointerMove(D2D1_POINT_2F point) override {
			if (resizing_) {
				const float desired = (std::max)(static_cast<float>(textareaOptions_.minRows) * kRowHeight,
					resizeStartHeight_ + (point.y - resizeStartY_));
				if (preferredHeightSink_) {
					preferredHeightSink_(desired);
				}
				return;
			}
			if (barPressed_) {
				scrollBar_.OnPointerMove(point);
				MarkContentChanged();
				return;
			}
			if (OverflowsForTest()) {
				scrollBar_.SetHostHovered(scrollBar_.HitBar(point));
			}
			TextInputSurface::OnPointerMove(ToContentPoint(point));
		}

		void OnPointerUp(D2D1_POINT_2F point) override {
			if (resizing_) {
				resizing_ = false;
				return;
			}
			if (barPressed_) {
				scrollBar_.OnPointerUp(point);
				barPressed_ = false;
				return;
			}
			TextInputSurface::OnPointerUp(ToContentPoint(point));
		}

		// ---- R24 ScrollableContent（统一 ScrollBar 只改这里）----
		[[nodiscard]] float ContentHeight() const override { return MeasuredContentHeight(); }
		[[nodiscard]] float ViewportHeight() const override {
			return (std::max)(1.0f, bounds_.bottom - bounds_.top);
		}
		[[nodiscard]] float ScrollY() const override { return scrollY_; }
		void SetScrollY(float value) override {
			const float maxScroll = (std::max)(0.0f, MeasuredContentHeight() - ViewportHeight());
			const float clamped = (std::clamp)(value, 0.0f, maxScroll);
			if (NearlyEqual(clamped, scrollY_, 0.01f)) {
				return;
			}
			scrollY_ = clamped;
			scrollBar_.ContentScrolled();
			MarkContentChanged();
		}
		void OnScrollbarPage(int direction) override {
			SetScrollY(scrollY_ + static_cast<float>(direction) * ViewportHeight());
		}
		void OnScrollbarReveal() override { scrollBar_.ContentScrolled(); }

		// resize 手柄写 preferredHeight（只改布局高度，不碰文本）。
		void SetPreferredHeightSink(std::function<void(float)> sink) {
			preferredHeightSink_ = std::move(sink);
		}

	protected:
		[[nodiscard]] float InnerExtraHeight() const override {
			return (std::max)(0.0f, MeasuredContentHeight() - ViewportHeight());
		}
		void OnInnerTextChanged() override {
			if (layoutRequest_) {
				layoutRequest_();
			}
			MarkContentChanged();
		}

	private:
		static constexpr float kRowHeight = 18.0f;
		static constexpr float kPadY = 8.0f;
		static constexpr float kReserve = kScrollbarReserveExtent;

		static InputOptions MakeInputOptions(const TextareaOptions& options) {
			InputOptions input;
			input.placeholder = options.placeholder;
			input.text = options.text;
			input.multiline = true;
			input.editable = options.editable;
			return input;
		}

		[[nodiscard]] float MeasuredContentHeight() const {
			const float width = (std::max)(1.0f, (bounds_.right - bounds_.left) - 12.0f - 12.0f - kReserve);
			const float textHeight = input_.ContentSize(width).height;
			return (std::max)(ViewportHeightForTest(), textHeight + 2.0f * kPadY);
		}
		[[nodiscard]] D2D1_RECT_F ContentRect() const {
			return D2D1::RectF(bounds_.left, bounds_.top,
				(std::max)(bounds_.left + 1.0f, bounds_.right - kReserve), bounds_.bottom);
		}
		[[nodiscard]] D2D1_RECT_F BarBounds() const {
			return D2D1::RectF((std::max)(bounds_.left + 1.0f, bounds_.right - kReserve), bounds_.top + 2.0f,
				bounds_.right, bounds_.bottom - 2.0f);
		}
		[[nodiscard]] D2D1_RECT_F ResizeHandleRect() const {
			return D2D1::RectF(bounds_.right - 14.0f, bounds_.bottom - 14.0f, bounds_.right, bounds_.bottom);
		}
		[[nodiscard]] D2D1_POINT_2F ToContentPoint(D2D1_POINT_2F point) const {
			return D2D1::Point2F(point.x, point.y + scrollY_);
		}
		void DrawResizeHandle(ID2D1DeviceContext* context) {
			const auto& tokens = ::fusion::ui::facade::ActiveThemeTokens();
			const D2D1_RECT_F handle = ResizeHandleRect();
			auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Secondary,
				InputWithAlpha(tokens.mutedForeground, 0.55f));
			if (brush == nullptr) {
				return;
			}
			for (int index = 0; index < 3; ++index) {
				const float offset = 4.0f + static_cast<float>(index) * 3.0f;
				context->DrawLine(D2D1::Point2F(handle.right - offset, handle.bottom - 2.0f),
					D2D1::Point2F(handle.right - 2.0f, handle.bottom - offset), brush, 1.0f);
			}
		}

		TextareaOptions textareaOptions_;
		ScrollBar scrollBar_{};
		float scrollY_ = 0.0f;
		bool resizing_ = false;
		bool barPressed_ = false;
		float resizeStartY_ = 0.0f;
		float resizeStartHeight_ = 0.0f;
		std::function<void(float)> preferredHeightSink_;
	};

} // namespace fusion::ui::detail

#endif  // FUSION_UI_COMPONENTS_INPUTS_TEXTAREA_HPP
