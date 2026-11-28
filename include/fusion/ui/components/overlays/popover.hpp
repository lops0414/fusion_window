#ifndef FUSION_UI_COMPONENTS_OVERLAYS_POPOVER_HPP
#define FUSION_UI_COMPONENTS_OVERLAYS_POPOVER_HPP
#include <d2d1_1helper.h>

// Overlay lane（R7 Popup lane）的共享底座 + Popover。
//
// 设计要点：
//   · 每个弹层都是**整窗大小**的浮层组件，自己算 surface 矩形；点外部由宿主
//     的 modal 路由（CapturePointerOutsidePopup）送进来，弹层负责关自己。
//   · 打开即捕获（HasOpenPopup + CapturePointerOutsidePopup），动画期间仍算打开
//     （alpha > 0.01），关闭动画跑完才退回普通层。
//   · 160ms 进出走 AnimateSlot（R23：从当前进度反向）；hover 100ms。
//   · 弹层进 Popup lane（facade 置 popupLane=true，z=2000），压诊断浮层。
//   · z 契约：内容 < ScrollBar Lane < Popup Lane < 诊断 pass（诊断先画、Popup 后画）。
//
// 焦点：宿主（host.hpp）目前没有 WantsTab/FocusScope 栈，本 track 用
// FocusBridge 注入"查询当前焦点 + 设置焦点"两个回调（overlay_test 每帧安装）。
// 弹层打开时把焦点迁到自己，关闭时还给打开者；Tab 由组件内部作用域循环。
// 宿主侧 R32 落地后，把 FocusBridge 换成宿主 API 即可，组件逻辑不变。

#include "fusion/ui/core/ui_component.hpp"
#include "fusion/ui/detail/popup.hpp"
#include "fusion/ui/theme/theme.hpp"

#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wrl.h>


namespace fusion::ui::detail::overlay {

	using Microsoft::WRL::ComPtr;

	enum class Placement {
		Bottom,
		Top,
		Right,
		Left,
		BottomStart,
		BottomEnd,
	};

	inline float Clamp01(float value) {
		return (std::clamp)(value, 0.0f, 1.0f);
	}

	inline D2D1_COLOR_F WithAlpha(const D2D1_COLOR_F& color, float alpha) {
		D2D1_COLOR_F result = color;
		result.a *= Clamp01(alpha);
		return result;
	}

	// 夹到 [lo, hi]；hi < lo 时返回 lo（视口比内容还小时不产生反向矩形）。
	inline float ClampAxis(float value, float lo, float hi) {
		if (hi < lo) {
			return lo;
		}
		return (std::clamp)(value, lo, hi);
	}

	// 注意：不能叫 InsetRect —— Windows 头把它定义成宏。
	inline D2D1_RECT_F InsetBy(const D2D1_RECT_F& rect, float dx, float dy) {
		return D2D1::RectF(rect.left + dx, rect.top + dy, rect.right - dx, rect.bottom - dy);
	}

	inline ComPtr<ID2D1SolidColorBrush> MakeBrush(ID2D1DeviceContext* context, const D2D1_COLOR_F& color) {
		ComPtr<ID2D1SolidColorBrush> brush;
		if (context != nullptr && color.a > 0.001f) {
			(void)context->CreateSolidColorBrush(color, &brush);
		}
		return brush;
	}

	inline void FillRounded(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius,
		const D2D1_COLOR_F& color) {
		if (context == nullptr || color.a <= 0.001f) {
			return;
		}
		const auto brush = MakeBrush(context, color);
		if (brush) {
			context->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush.Get());
		}
	}

	inline void StrokeRounded(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius,
		const D2D1_COLOR_F& color, float width = 1.0f) {
		if (context == nullptr || color.a <= 0.001f) {
			return;
		}
		const auto brush = MakeBrush(context, color);
		if (brush) {
			context->DrawRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush.Get(), width);
		}
	}

	inline void DrawTextLine(ID2D1DeviceContext* context, IDWriteTextFormat* format,
		const std::wstring& text, const D2D1_RECT_F& rect, const D2D1_COLOR_F& color, float alpha) {
		if (context == nullptr || format == nullptr || text.empty()) {
			return;
		}
		const auto brush = MakeBrush(context, WithAlpha(color, alpha));
		if (!brush) {
			return;
		}
		context->DrawTextW(text.c_str(), static_cast<UINT32>(text.size()), format, rect,
			brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP, DWRITE_MEASURING_MODE_NATURAL);
	}

	// 文本格式集合：由 facade 用 WidgetContext 建好（R16 FontRegistry），组件只读。
	struct OverlayStyle {
		::ui::ThemeTokens tokens{};
		// 文本测量用（Popover 面板高度 = 内容实测高 + 2×padding，不许用常量猜）。
		ComPtr<IDWriteFactory> dwrite;
		ComPtr<IDWriteTextFormat> title;
		ComPtr<IDWriteTextFormat> heading;
		ComPtr<IDWriteTextFormat> body;
		ComPtr<IDWriteTextFormat> bodyWrap;
		// 注意：字段不能叫 small —— rpcndr.h 有 `#define small char`。
		ComPtr<IDWriteTextFormat> smallText;
		ComPtr<IDWriteTextFormat> smallRight;
		ComPtr<IDWriteTextFormat> button;
		ComPtr<IDWriteTextFormat> mono;
	};

	// 宿主焦点桥（见文件头注释）。
	struct FocusBridge {
		UIComponent* focused = nullptr;
		std::function<void(UIComponent*)> focus;
	};

	inline FocusBridge& Bridge() {
		static FocusBridge bridge;
		return bridge;
	}

	inline void SetFocusBridge(UIComponent* focused, std::function<void(UIComponent*)> focus) {
		Bridge().focused = focused;
		Bridge().focus = std::move(focus);
	}

	// 当前打开的弹层数：OverlayTrigger 用它决定自己是否参与 Tab 遍历，
	// 保证 Dialog 打开时 Tab 只落在对话框内（R32 作用域的宿主侧替代）。
	inline int& OpenOverlayCount() {
		static int count = 0;
		return count;
	}

	// ------------------------------------------------------------------
	// 弹层基类
	// ------------------------------------------------------------------
	class OverlayBase : public UIComponent {
	public:
		explicit OverlayBase(OverlayStyle style)
			: style_(std::move(style)) {
			zIndex = 2000;
		}

		// 阶段 4：外壳构造时还没有 OverlayStyle（由 InitializeLook 注入），这里后补。
		void SetStyle(OverlayStyle style) {
			style_ = std::move(style);
			MarkCacheDirty();
			MarkDirty();
		}

		~OverlayBase() override = default;

		// ---- 宿主契约 ----
		bool IsDynamic() const override { return true; }
		bool SupportsCachedRendering() const override { return false; }
		bool CapturePointerOutsidePopup() const override { return true; }
		bool HasOpenPopup() const override { return open_ || OpenAlpha() > 0.01f; }
		bool PopupHitTest(D2D1_POINT_2F point) const override {
			return HasOpenPopup() && ContainsSurfacePoint(point);
		}
		// 弹层打开期间整窗占位（modal 语义）；关闭后完全让开。
		bool HitTest(ID2D1Factory1*, D2D1_POINT_2F) const override { return HasOpenPopup(); }
		// 打开状态下可聚焦（点击弹层内部后宿主焦点停在弹层上，Esc/键盘才可用）。
		// 关闭时 false：不出现在 Tab 遍历的可聚焦集合里。
		bool IsFocusable() const override { return HasOpenPopup(); }
		CursorKind CursorAt(D2D1_POINT_2F) const override { return open_ ? CursorKind::Arrow : CursorKind::None; }

		// ---- 状态 ----
		[[nodiscard]] bool IsOpen() const { return open_; }
		[[nodiscard]] float OpenAlpha() const {
			return Clamp01(AnimationSlotValue(L"open", open_ ? 1.0f : 0.0f));
		}
		[[nodiscard]] float HoverAlpha() const {
			return Clamp01(AnimationSlotValue(L"hover", 0.0f));
		}
		[[nodiscard]] float SubmenuAlpha() const {
			return Clamp01(AnimationSlotValue(L"submenu", 0.0f));
		}

		void OnAttachAnimations() override {
			RegisterAnimationSlot(L"open", open_ ? 1.0f : 0.0f);
			RegisterAnimationSlot(L"hover", 0.0f);
			RegisterAnimationSlot(L"submenu", 0.0f);
			RegisterOverlayAnimations();
		}

		// ---- 动作（括号）----
		void Open() {
			if (open_) {
				return;
			}
			open_ = true;
			// R55：弹层同一 Popup lane，按打开序号置顶（后开的在最上）。
			BringPopupToFront();
			++OpenOverlayCount();
			FocusBridge& bridge = Bridge();
			focusReturn_ = bridge.focused != this ? bridge.focused : nullptr;
			focusIndex_ = InitialFocusIndex();
			OnOpened();
			AnimateSlot(L"open", 1.0f, 0.16);
			if (bridge.focus) {
				bridge.focus(this);
			}
			MarkCacheDirty();
			MarkDirty();
		}

		void Close() {
			if (!open_) {
				return;
			}
			open_ = false;
			if (OpenOverlayCount() > 0) {
				--OpenOverlayCount();
			}
			OnClosing();
			AnimateSlot(L"open", 0.0f, 0.12);
			RestoreFocus();
			MarkCacheDirty();
			MarkDirty();
		}

		// ---- 指针 ----
		void OnPointerDown(D2D1_POINT_2F point) override {
			if (!HasOpenPopup()) {
				return;
			}
			UIComponent::OnPointerDown(point);
			if (!ContainsSurfacePoint(point)) {
				if (OnOutsidePointerDown(point)) {
					return;
				}
				if (closeOnOutside_) {
					Close();
				}
				return;
			}
			OnSurfaceDown(ToSurfacePoint(point));
		}

		void OnPointerUp(D2D1_POINT_2F point) override {
			if (!HasOpenPopup()) {
				return;
			}
			if (ContainsSurfacePoint(point)) {
				OnSurfaceUp(ToSurfacePoint(point));
			}
			else {
				OnOutsidePointerUp(point);
			}
			UIComponent::OnPointerUp(point);
		}

		void OnPointerHover(D2D1_POINT_2F point) override {
			if (!HasOpenPopup()) {
				return;
			}
			UIComponent::OnPointerHover(point);
			// 传原始指针（未按 surface 缩放）：子菜单在主 surface 之外，由派生类判。
			OnSurfaceHover(ToSurfacePoint(point));
		}

		// ---- 键盘 ----
		void OnKeyDown(WPARAM key, const KeyModifiers& modifiers) override {
			if (!open_) {
				return;
			}
			if (key == VK_ESCAPE) {
				OnEscape();
				MarkCacheDirty();
				MarkDirty();
				return;
			}
			if (key == VK_TAB) {
				CycleFocus(modifiers.shift ? -1 : 1);
				return;
			}
			OnOverlayKey(key, modifiers);
		}

		void OnChar(wchar_t character) override {
			if (!open_) {
				return;
			}
			// 普通窗口的 TranslateMessage 会把 Tab 也翻译成 WM_CHAR('\t')；
			// 宿主 Tab 遍历在焦点唯一（Dialog 作用域）时不挪焦点，这条路径负责循环。
			if (character == L'\t') {
				CycleFocus(1);
				return;
			}
			OnOverlayChar(character);
		}

		void Render(ID2D1DeviceContext* context) override {
			if (context == nullptr) {
				return;
			}
			const float alpha = OpenAlpha();
			if (alpha <= 0.01f) {
				return;
			}
			DrawBackdrop(context, alpha);
			const D2D1_RECT_F surface = SurfaceRect();
			if (surface.right - surface.left <= 0.5f || surface.bottom - surface.top <= 0.5f) {
				return;
			}
			D2D1_MATRIX_3X2_F previous{};
			context->GetTransform(&previous);
			const float scale = SurfaceScale();
			if (std::fabs(scale - 1.0f) > 0.0005f) {
				const D2D1_POINT_2F center = SurfaceCenter();
				context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, center) * previous);
			}
			// R55：统一弹层表面（R47 柔和阴影 + popover 底 + 1px border + 圆角 8）。
			// 这里不再有第二处"画阴影"的多层实心圆角矩形。
			const float radius = SurfaceRadius();
			::fusion::ui::detail::DrawPopupSurface(context, surface, radius, style_.tokens, alpha);
			context->PushAxisAlignedClip(surface, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
			DrawContent(context, surface, alpha);
			context->PopAxisAlignedClip();
			context->SetTransform(previous);
			// 子菜单/浮出的第二层不受主 surface 裁剪。
			DrawSurfaceOverlay(context, surface, alpha);
		}

		// ---- 几何（测试可读）----
		[[nodiscard]] virtual D2D1_RECT_F SurfaceRect() const = 0;
		[[nodiscard]] virtual float SurfaceRadius() const { return 8.0f; }
		[[nodiscard]] virtual float SurfaceScale() const { return 1.0f; }
		[[nodiscard]] D2D1_POINT_2F SurfaceCenter() const {
			const D2D1_RECT_F surface = SurfaceRect();
			return D2D1::Point2F((surface.left + surface.right) * 0.5f, (surface.top + surface.bottom) * 0.5f);
		}

		[[nodiscard]] bool ContainsSurfacePoint(D2D1_POINT_2F point) const {
			return PointInRect(SurfaceRect(), ToSurfacePoint(point));
		}

		// 指针 -> surface 本地（未缩放）坐标：动画中的命中与渲染同帧（R15）。
		[[nodiscard]] D2D1_POINT_2F ToSurfacePoint(D2D1_POINT_2F point) const {
			const float scale = SurfaceScale();
			if (std::fabs(scale - 1.0f) <= 0.0005f) {
				return point;
			}
			const D2D1_POINT_2F center = SurfaceCenter();
			return D2D1::Point2F(center.x + (point.x - center.x) / scale,
				center.y + (point.y - center.y) / scale);
		}

	protected:
		// ---- 派生钩子 ----
		virtual void RegisterOverlayAnimations() {}
		virtual void OnOpened() {}
		virtual void OnClosing() {}
		virtual void DrawBackdrop(ID2D1DeviceContext*, float) {}
		virtual void DrawContent(ID2D1DeviceContext* context, const D2D1_RECT_F& surface, float alpha) = 0;
		virtual void DrawSurfaceOverlay(ID2D1DeviceContext*, const D2D1_RECT_F&, float) {}
		virtual void OnSurfaceDown(D2D1_POINT_2F) {}
		virtual void OnSurfaceUp(D2D1_POINT_2F) {}
		virtual void OnSurfaceHover(D2D1_POINT_2F) {}
		// 返回 true = 已在 surface 之外消费（例如点了菜单子菜单），不再关闭。
		virtual bool OnOutsidePointerDown(D2D1_POINT_2F) { return false; }
		virtual void OnOutsidePointerUp(D2D1_POINT_2F) {}
		virtual void OnEscape() { Close(); }
		virtual void OnOverlayKey(WPARAM, const KeyModifiers&) {}
		virtual void OnOverlayChar(wchar_t) {}
		virtual int InitialFocusIndex() const { return 0; }
		virtual int FocusItemCount() const { return 0; }
		virtual void OnFocusIndexChanged() {}

		void CycleFocus(int delta) {
			const int count = FocusItemCount();
			if (count <= 0) {
				return;
			}
			const int step = delta >= 0 ? 1 : -1;
			focusIndex_ = (focusIndex_ + step + count) % count;
			OnFocusIndexChanged();
			MarkCacheDirty();
			MarkDirty();
		}

		[[nodiscard]] int FocusIndex() const { return focusIndex_; }

		void RestoreFocus() {
			if (focusReturn_ != nullptr && focusReturn_ != this) {
				if (const FocusBridge& bridge = Bridge(); bridge.focus) {
					bridge.focus(focusReturn_);
				}
			}
			focusReturn_ = nullptr;
		}

		void RequestHoverState(bool hovered) {
			AnimateSlot(L"hover", hovered ? 1.0f : 0.0f, 0.10);
			MarkCacheDirty();
			MarkDirty();
		}

		OverlayStyle style_;
		bool open_ = false;
		bool closeOnOutside_ = true;
		int focusIndex_ = 0;
		UIComponent* focusReturn_ = nullptr;
	};

	// ------------------------------------------------------------------
	// OverlayTrigger：非模态的"打开弹层"按钮（不抢 Dialog 的 Tab 作用域）。
	// 弹层打开期间 IsFocusable()=false，宿主 Tab 遍历只剩 Dialog 自己；
	// 关闭后恢复，Tab 回到普通控件顺序。
	// ------------------------------------------------------------------
	class OverlayTrigger : public UIComponent {
	public:
		// ---- 三件套（R62 / 阶段 4）----
		//  text 在外壳上是**只读**（setter 是空实现），所以按值放 Options 即可。
		struct Options {
			std::wstring text;
			D2D1_SIZE_F viewport{ 960.0f, 680.0f };
			Size width{};
			Size height{};
		};

		struct Slots {};
		struct Events { ::ui::Signal<> click; };

		static constexpr bool kAcceptsChildren = false;

		template <class Context>
		OverlayTrigger(Options& options, Slots&, Events& events, const Context&)
			: text_(options.text), events_(events) {
			zIndex = 2;
			onClick_ = [this]() { events_.click.Emit(); };
		}

		void InitializeLook(OverlayStyle style) { style_ = std::move(style); }

		// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
		OverlayTrigger(std::wstring text, OverlayStyle style, std::function<void()> onClick)
			: text_(std::move(text)), events_(legacyEvents_), style_(std::move(style)),
			  onClick_(std::move(onClick)) {
			zIndex = 2;
		}

		bool IsDynamic() const override { return true; }
		bool SupportsCachedRendering() const override { return false; }
		bool IsFocusable() const override { return OpenOverlayCount() == 0; }
		CursorKind CursorAt(D2D1_POINT_2F) const override { return CursorKind::Hand; }

		void Render(ID2D1DeviceContext* context) override {
			const float hover = Clamp01(AnimationSlotValue(L"triggerHover", 0.0f));
			const float radius = 6.0f;
			const D2D1_COLOR_F background = hover > 0.001f
				? D2D1::ColorF(
					style_.tokens.secondary.r * (1.0f - hover) + style_.tokens.accent.r * hover,
					style_.tokens.secondary.g * (1.0f - hover) + style_.tokens.accent.g * hover,
					style_.tokens.secondary.b * (1.0f - hover) + style_.tokens.accent.b * hover,
					1.0f)
				: style_.tokens.secondary;
			FillRounded(context, bounds_, radius, background);
			StrokeRounded(context, bounds_, radius, style_.tokens.border);
			DrawTextLine(context, style_.button.Get(), text_,
				D2D1::RectF(bounds_.left + 16.0f, bounds_.top, bounds_.right - 16.0f, bounds_.bottom),
				style_.tokens.foreground, 1.0f);
			if (Focused()) {
				StrokeRounded(context, InsetBy(bounds_, 1.5f, 1.5f), radius, style_.tokens.ring, 2.0f);
			}
		}

		void OnAttachAnimations() override {
			RegisterAnimationSlot(L"triggerHover", 0.0f);
		}

		void OnPointerDown(D2D1_POINT_2F point) override {
			UIComponent::OnPointerDown(point);
			pressed_ = true;
			MarkDirty();
		}

		void OnPointerUp(D2D1_POINT_2F point) override {
			const bool activate = pressed_ && PointInRect(bounds_, point);
			pressed_ = false;
			UIComponent::OnPointerUp(point);
			if (activate && onClick_) {
				onClick_();
			}
			MarkDirty();
		}

		void OnPointerHover(D2D1_POINT_2F point) override {
			UIComponent::OnPointerHover(point);
			const bool inside = PointInRect(bounds_, point);
			if (inside != hoveredTrigger_) {
				hoveredTrigger_ = inside;
				AnimateSlot(L"triggerHover", inside ? 1.0f : 0.0f, 0.10);
				MarkDirty();
			}
		}

		void OnKeyDown(WPARAM key, const KeyModifiers&) override {
			if (key == VK_SPACE || key == VK_RETURN) {
				if (onClick_) {
					onClick_();
					MarkDirty();
				}
			}
		}

		[[nodiscard]] const std::wstring& Text() const { return text_; }

	private:
		std::wstring text_;
		Events legacyEvents_;   // 仅"旧构造"路径使用
		Events& events_;
		OverlayStyle style_;
		std::function<void()> onClick_;
		bool pressed_ = false;
		bool hoveredTrigger_ = false;
	};

	// 单行/多行文本的实测高度（DWrite 行高，不是"字号×行数"猜出来的）。
	// 返回 false = 测量失败（调用方退化为估算，不允许因此裁掉正文）。
	inline bool MeasureTextBlock(IDWriteFactory* factory, IDWriteTextFormat* format,
		const std::wstring& text, float maxWidth, float& height, float& lastLineBottom) {
		height = 0.0f;
		lastLineBottom = 0.0f;
		if (factory == nullptr || format == nullptr || text.empty() || maxWidth <= 1.0f) {
			return false;
		}
		ComPtr<IDWriteTextLayout> layout;
		if (FAILED(factory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
				format, maxWidth, 100000.0f, &layout)) || !layout) {
			return false;
		}
		DWRITE_TEXT_METRICS metrics{};
		if (FAILED(layout->GetMetrics(&metrics))) {
			return false;
		}
		if (metrics.height > 0.0f) {
			height = metrics.height;
		}
		// 版面总高即最后一行底边（DWRITE_LINE_METRICS 不带行顶，行高之和 = 版面高）。
		lastLineBottom = height;
		return height > 0.0f;
	}

	// 文本测量失败时的保守估算：CJK 按 1em、其余按 0.55em，行高 1.4em。
	inline float EstimateTextBlockHeight(const std::wstring& text, float maxWidth, float fontSize) {
		if (text.empty() || maxWidth <= 1.0f) {
			return 0.0f;
		}
		const float lineHeight = fontSize * 1.4f;
		float lineWidth = 0.0f;
		int lines = 1;
		for (const wchar_t character : text) {
			const float advance = character > 0x2E80 ? fontSize : fontSize * 0.55f;
			if (lineWidth + advance > maxWidth && lineWidth > 0.0f) {
				++lines;
				lineWidth = 0.0f;
			}
			lineWidth += advance;
		}
		return lineHeight * static_cast<float>(lines);
	}

	// R47/R55：Popover 面板的内容内边距（shadcn p-4 = 16DIP）。
	// 注意它与 Select 列表的 4DIP 内容内缩是两件事：面板表面（tokens.popover /
	// 1px tokens.border / 圆角 8 / 阴影）由同一个 detail::DrawPopupSurface 绘制。
	inline constexpr float kPopoverPadding = 16.0f;
	inline constexpr float kPopoverTitleGap = 6.0f;

	// ------------------------------------------------------------------
	// Popover：锚点跟随 + placement + 160ms 进出。
	// ------------------------------------------------------------------
	class Popover final : public OverlayBase {
	public:
		// ---- 三件套（R62 / 阶段 4）----
		struct Options {
			Property<std::wstring> title{};
			Property<std::wstring> description{};
			Size width{ 280.0f };              // R62 一等尺寸（面板宽度）
			D2D1_RECT_F anchor{};
			Placement placement = Placement::Bottom;
			D2D1_SIZE_F viewport{ 960.0f, 680.0f };
		};

		struct Slots {};
		struct Events {};

		static constexpr bool kAcceptsChildren = true;

		template <class Context>
		Popover(Options& options, Slots&, Events&, const Context&)
			: OverlayBase(OverlayStyle{}),
			  options_(options),
			  title_(options.title),
			  description_(options.description),
			  width_(options.width.value > 80.0f ? options.width.value : 280.0f),
			  anchor_(options.anchor),
			  placement_(options.placement) {
			WireProperties();
		}

		// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
		Popover(OverlayStyle style, std::wstring title, std::wstring description, float width,
			D2D1_RECT_F anchor, Placement placement)
			: OverlayBase(std::move(style)),
			  storage_(std::in_place),
			  options_(storage_->options),
			  title_(options_.title),
			  description_(options_.description),
			  width_(width > 80.0f ? width : 280.0f),
			  anchor_(anchor),
			  placement_(placement) {
			options_.title = std::move(title);
			options_.description = std::move(description);
			options_.width = Size{ width > 80.0f ? width : 280.0f };
			options_.anchor = anchor;
			options_.placement = placement;
			WireProperties();
		}

	public:
		void InitializeLook(OverlayStyle style) { SetStyle(std::move(style)); }

	private:
		void WireProperties() {
			title_.AddOnDirty([this]() { MarkCacheDirty(); MarkDirty(); });
			description_.AddOnDirty([this]() { MarkCacheDirty(); MarkDirty(); });
		}

		struct OwnedStorage {
			Options options;
			Slots slots;
			Events events;
		};
		std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
		Options& options_;
		Property<std::wstring>& title_;          // = options_.title
		Property<std::wstring>& description_;    // = options_.description

	public:

		void SetAnchor(const D2D1_RECT_F& anchor) {
			anchor_ = anchor;
			MarkCacheDirty();
			MarkDirty();
			MarkGeometryChanged();
		}

		void SetPlacement(Placement placement) {
			placement_ = placement;
			MarkCacheDirty();
			MarkDirty();
		}

		void Follow(UIComponent* widget) {
			anchorWidget_ = widget;
			MarkCacheDirty();
			MarkDirty();
		}

		[[nodiscard]] D2D1_RECT_F SurfaceRect() const override {
			const D2D1_RECT_F viewport = bounds_;
			D2D1_RECT_F anchor = anchorWidget_ != nullptr ? anchorWidget_->Bounds() : anchor_;
			if (anchor.right <= anchor.left || anchor.bottom <= anchor.top) {
				anchor = D2D1::RectF(viewport.left + 32.0f, viewport.top + 32.0f,
					viewport.left + 33.0f, viewport.top + 33.0f);
			}
			const float width = width_;
			const float height = DesiredHeight();
			const float gap = 6.0f;
			const float margin = 8.0f;
			Placement placement = placement_;
			const bool roomBottom = anchor.bottom + gap + height <= viewport.bottom - margin;
			const bool roomTop = anchor.top - gap - height >= viewport.top + margin;
			if ((placement == Placement::Bottom || placement == Placement::BottomStart
					|| placement == Placement::BottomEnd)
				&& !roomBottom) {
				placement = Placement::Top;
			}
			else if (placement == Placement::Top && !roomTop) {
				placement = Placement::Bottom;
			}
			float left = anchor.left;
			float top = anchor.bottom + gap;
			switch (placement) {
			case Placement::Bottom:
			case Placement::BottomStart:
			case Placement::BottomEnd:
				top = anchor.bottom + gap;
				left = placement == Placement::BottomEnd ? anchor.right - width : anchor.left;
				break;
			case Placement::Top:
				top = anchor.top - gap - height;
				left = anchor.left;
				break;
			case Placement::Right:
				left = anchor.right + gap;
				top = anchor.top;
				break;
			case Placement::Left:
				left = anchor.left - gap - width;
				top = anchor.top;
				break;
			}
			left = ClampAxis(left, viewport.left + margin, viewport.right - margin - width);
			top = ClampAxis(top, viewport.top + margin, viewport.bottom - margin - height);
			return D2D1::RectF(left, top, left + width, top + height);
		}

		// R47/R55：面板内容框。高度来自 DWrite 实测（不是写死的 24/20），
		// 保证"正文最后一行"完整落在面板内：bottom ≤ surface.bottom − padding。
		struct ContentLayout {
			D2D1_RECT_F title{};
			D2D1_RECT_F description{};
			bool hasDescription = false;
		};

		[[nodiscard]] ContentLayout ComputeContentLayout(const D2D1_RECT_F& surface) const {
			EnsureContentMetrics();
			ContentLayout layout;
			const float padding = kPopoverPadding;
			const float contentWidth = (std::max)(1.0f, width_ - padding * 2.0f);
			const float titleHeight = title_.Get().empty() ? 0.0f : titleHeight_;
			layout.title = D2D1::RectF(surface.left + padding, surface.top + padding,
				surface.left + padding + contentWidth, surface.top + padding + titleHeight);
			if (!description_.Get().empty()) {
				layout.hasDescription = true;
				const float top = layout.title.bottom + (title_.Get().empty() ? 0.0f : kPopoverTitleGap);
				layout.description = D2D1::RectF(surface.left + padding, top,
					surface.left + padding + contentWidth, top + descriptionHeight_);
			}
			return layout;
		}

		[[nodiscard]] float DesiredHeight() const {
			EnsureContentMetrics();
			const float padding = kPopoverPadding;
			float height = padding * 2.0f + (title_.Get().empty() ? 0.0f : titleHeight_);
			if (!description_.Get().empty()) {
				height += (title_.Get().empty() ? 0.0f : kPopoverTitleGap) + descriptionHeight_;
			}
			return (std::max)(height, padding * 2.0f);
		}

		// ---- 几何（测试可读：面板高度/正文 bbox 的取证入口）----
		[[nodiscard]] float ContentPaddingForTest() const { return kPopoverPadding; }
		[[nodiscard]] float TitleHeightForTest() const {
			EnsureContentMetrics();
			return titleHeight_;
		}
		[[nodiscard]] float DescriptionHeightForTest() const {
			EnsureContentMetrics();
			return descriptionHeight_;
		}
		[[nodiscard]] float DescriptionLastLineBottomForTest() const {
			EnsureContentMetrics();
			return descriptionLastLineBottom_;
		}
		[[nodiscard]] ContentLayout ContentLayoutForTest() const {
			return ComputeContentLayout(SurfaceRect());
		}

		[[nodiscard]] float SurfaceRadius() const override {
			return ::fusion::ui::detail::kPopupSurfaceRadius;
		}

	protected:
		void DrawContent(ID2D1DeviceContext* context, const D2D1_RECT_F& surface, float alpha) override {
			const ContentLayout layout = ComputeContentLayout(surface);
			if (!title_.Get().empty()) {
				DrawTextLine(context, style_.title.Get(), title_, layout.title,
					style_.tokens.foreground, alpha);
			}
			if (layout.hasDescription) {
				DrawTextLine(context, style_.bodyWrap.Get(), description_, layout.description,
					style_.tokens.mutedForeground, alpha);
			}
		}

	private:
		// 文本高度只测一次（文本/宽度在构造后不变）；SurfaceRect 每帧被读多次，
		// 不允许每帧新建 IDWriteTextLayout（R5/R23：渲染路径零额外分配）。
		void EnsureContentMetrics() const {
			if (metricsReady_) {
				return;
			}
			metricsReady_ = true;
			const float contentWidth = (std::max)(1.0f, width_ - kPopoverPadding * 2.0f);
			titleHeight_ = 0.0f;
			descriptionHeight_ = 0.0f;
			descriptionLastLineBottom_ = 0.0f;
			if (!title_.Get().empty()) {
				float lastLineBottom = 0.0f;
				if (!MeasureTextBlock(style_.dwrite.Get(), style_.title.Get(), title_, contentWidth,
						titleHeight_, lastLineBottom)) {
					titleHeight_ = EstimateTextBlockHeight(title_, contentWidth, 16.0f);
				}
			}
			if (!description_.Get().empty()) {
				float lastLineBottom = 0.0f;
				if (!MeasureTextBlock(style_.dwrite.Get(), style_.bodyWrap.Get(), description_,
						contentWidth, descriptionHeight_, lastLineBottom)) {
					descriptionHeight_ = EstimateTextBlockHeight(description_, contentWidth, 14.0f);
					descriptionLastLineBottom_ = descriptionHeight_;
				}
				else {
					descriptionLastLineBottom_ = lastLineBottom;
				}
			}
			// 内容高度至少覆盖一行，避免空文本产生零高面板。
			titleHeight_ = (std::max)(titleHeight_, title_.Get().empty() ? 0.0f : 1.0f);
			descriptionHeight_ = (std::max)(descriptionHeight_, description_.Get().empty() ? 0.0f : 1.0f);
		}

		float width_ = 280.0f;
		D2D1_RECT_F anchor_{};
		Placement placement_ = Placement::Bottom;
		UIComponent* anchorWidget_ = nullptr;
		mutable bool metricsReady_ = false;
		mutable float titleHeight_ = 0.0f;
		mutable float descriptionHeight_ = 0.0f;
		mutable float descriptionLastLineBottom_ = 0.0f;
	};

} // namespace fusion::ui::detail::overlay

#endif  // FUSION_UI_COMPONENTS_OVERLAYS_POPOVER_HPP
