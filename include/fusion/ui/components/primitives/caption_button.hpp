#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_CAPTION_BUTTON_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_CAPTION_BUTTON_HPP

// R13：Frameless 标题栏的字体图标三键 + App 图标（对齐 Win11 原生）。
//
// 两层：
//   · fusion::ui::detail::CaptionButton / CaptionIcon —— 真正画图的控件；
//   · ui::detail::CaptionButtonWidget / CaptionIconWidget —— Container::Add<T>
//     需要的 facade（只做组合，不改控件内部）。
//
// 控件行为：
//   · 三键是 Segoe Fluent Icons（缺字体回退 Segoe MDL2 Assets）字体图标：
//     最小化 E921 / 最大化 E922 / 还原 E923 / 关闭 E8BB；
//   · 常态背景透明、图标用主题前景色；最小化/最大化 hover 0xE5E5E5（深色主题
//     等价深灰）；关闭 hover 0xC42B1C + 图标 0xFFFFFF；按下关闭 0xB22A1D，其它键
//     更深灰，图标不透明度 0.5；
//   · hover/press 是 120ms/100ms 的 UIAnimation 渐变（从当前进度反向），只改
//     颜色/alpha，不改布局。
//
// 注意（R7）：命中**不在这里判**。TitleBar 把控件真实 bounds 发布给
// platform/dwm.hpp，由它返回 HTSYSMENU/HTMINBUTTON/HTMAXBUTTON/HTCLOSE。
// 平台再把 NC 鼠标消息转成客户端消息送到这里，所以这里只关心视觉与状态机。
//
// 线程契约（R27）：
//   | 操作             | 允许线程       | 同步机制           | 最坏阻塞 |
//   | 构造             | 构造线程（Run 前） | 结构变更        | 一次 Add |
//   | Render（动画）   | 渲染线程       | UIAnimation 变量   | 0 |
//   | onClick 回调     | 输入派发线程   | 不持 GUI 锁        | 0 |

#include "platform/icon.hpp"
#include "fusion/ui/components/data/text_layout_cache.hpp"
#include "fusion/ui/core/ui_component.hpp"
#include "fusion/ui/theme/theme.hpp"
#include "fusion/ui/api/widgets.hpp"

#include <dwrite.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <fstream>
#include <functional>
#include <string>
#include <utility>

namespace fusion::ui::detail {

	enum class CaptionButtonKind {
		Minimize,
		Maximize,
		Close,
	};

	// 字体图标码位（Win11 原生）：最小化 E921、最大化 E922、还原 E923、关闭 E8BB。
	inline constexpr wchar_t kGlyphMinimize = L'\uE921';
	inline constexpr wchar_t kGlyphMaximize = L'\uE922';
	inline constexpr wchar_t kGlyphRestore = L'\uE923';
	inline constexpr wchar_t kGlyphClose = L'\uE8BB';

	// 字体族：优先 Segoe Fluent Icons，缺字体时回退 Segoe MDL2 Assets。
	[[nodiscard]] inline const std::wstring& CaptionGlyphFamily(IDWriteFactory* factory) {
		static const std::wstring family = [factory]() -> std::wstring {
			if (factory != nullptr) {
				ComPtr<IDWriteFontCollection> collection;
				if (SUCCEEDED(factory->GetSystemFontCollection(&collection, FALSE)) && collection) {
					for (const wchar_t* candidate : { L"Segoe Fluent Icons", L"Segoe MDL2 Assets" }) {
						UINT32 index = 0;
						BOOL exists = FALSE;
						if (SUCCEEDED(collection->FindFamilyName(candidate, &index, &exists)) && exists) {
							return candidate;
						}
					}
				}
			}
			return L"Segoe MDL2 Assets";
		}();
		return family;
	}

	[[nodiscard]] inline ComPtr<IDWriteTextFormat> CreateCaptionGlyphFormat(IDWriteFactory* factory) {
		ComPtr<IDWriteTextFormat> format;
		if (factory == nullptr) {
			return format;
		}
		const std::wstring& family = CaptionGlyphFamily(factory);
		if (FAILED(factory->CreateTextFormat(family.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL,
			DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 10.0f, L"en-us", &format))) {
			return nullptr;
		}
		format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
		format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
		format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
		return format;
	}

	[[nodiscard]] inline D2D1_COLOR_F HexColor(std::uint32_t hex, float alpha = 1.0f) {
		return D2D1::ColorF(
			static_cast<float>((hex >> 16) & 0xFFu) / 255.0f,
			static_cast<float>((hex >> 8) & 0xFFu) / 255.0f,
			static_cast<float>(hex & 0xFFu) / 255.0f,
			alpha);
	}

	// 颜色全部由 Theme 推导：
	//   · 前景 = 主题前景色（浅色黑 / 深色白，不写死）；
	//   · 深色判定 = 主题表面亮度，深色主题给等价深灰，不套用浅色值；
	//   · 关闭键 hover/press 是 Win11 的固定红（0xC42B1C / 0xB22A1D），图标纯白。
	struct CaptionColors {
		bool dark = false;
		D2D1_COLOR_F foreground{};
		D2D1_COLOR_F hoverFill{};
		D2D1_COLOR_F pressFill{};
		D2D1_COLOR_F closeHoverFill{};
		D2D1_COLOR_F closePressFill{};
		D2D1_COLOR_F closeGlyph{};
	};

	[[nodiscard]] inline CaptionColors MakeCaptionColors(const ::ui::Theme& theme) {
		CaptionColors colors;
		const float luminance = 0.2126f * theme.surfaceColor.r + 0.7152f * theme.surfaceColor.g + 0.0722f * theme.surfaceColor.b;
		colors.dark = luminance < 0.5f;
		colors.foreground = theme.textColor;
		if (colors.dark) {
			colors.hoverFill = HexColor(0x2D2D2D);
			colors.pressFill = HexColor(0x3A3A3A);
		}
		else {
			colors.hoverFill = HexColor(0xE5E5E5);
			colors.pressFill = HexColor(0xCFCFCF);
		}
		colors.closeHoverFill = HexColor(0xC42B1C);
		colors.closePressFill = HexColor(0xB22A1D);
		colors.closeGlyph = HexColor(0xFFFFFF);
		return colors;
	}

	[[nodiscard]] inline D2D1_COLOR_F MixColor(const D2D1_COLOR_F& from, const D2D1_COLOR_F& to, float progress) {
		const float t = (std::clamp)(progress, 0.0f, 1.0f);
		return D2D1::ColorF(
			from.r + (to.r - from.r) * t,
			from.g + (to.g - from.g) * t,
			from.b + (to.b - from.b) * t,
			from.a + (to.a - from.a) * t);
	}

	// hover/press 数值 trace（R6）：设了 FUSION_CAPTION_ANIM_TRACE 才写，逐行 flush。
	[[nodiscard]] inline std::ofstream* CaptionAnimTraceStream() {
		static std::ofstream stream = [] {
			std::ofstream file;
			if (const wchar_t* path = _wgetenv(L"FUSION_CAPTION_ANIM_TRACE")) {
				if (path[0] != L'\0') {
					file.open(path, std::ios::binary | std::ios::out | std::ios::trunc);
				}
			}
			return file;
		}();
		return stream.is_open() ? &stream : nullptr;
	}

	inline void TraceCaptionAnim(const char* kind, float hover, float press) {
		std::ofstream* stream = CaptionAnimTraceStream();
		if (stream == nullptr) {
			return;
		}
		*stream << std::format("t={} key={} hover={:.4f} press={:.4f}\n",
			GetTickCount64(), kind, hover, press);
		stream->flush();
	}

	// 输入事件 trace：确认 hover 进出确实到达控件（R13.b 的数值证据配套）。
	inline void TraceCaptionHoverEvent(const char* kind, bool hovered) {
		std::ofstream* stream = CaptionAnimTraceStream();
		if (stream == nullptr) {
			return;
		}
		*stream << std::format("t={} event=hover key={} value={}\n",
			GetTickCount64(), kind, hovered ? 1 : 0);
		stream->flush();
	}

	class CaptionButton final : public UIComponent {
	public:
		static constexpr double kHoverDurationSeconds = 0.12;   // R13.3：100–150ms
		static constexpr double kPressDurationSeconds = 0.10;

		CaptionButton(CaptionButtonKind kind, ComPtr<IDWriteFactory> dwriteFactory,
			ComPtr<IDWriteTextFormat> format, const CaptionColors& colors, HWND hwnd,
			std::function<void()> onClick)
			: kind_(kind),
			  dwriteFactory_(std::move(dwriteFactory)),
			  format_(std::move(format)),
			  colors_(colors),
			  hwnd_(hwnd),
			  onClick_(std::move(onClick)) {
		}

		bool IsDynamic() const override { return true; }
		bool IsFocusable() const override { return false; }
		CursorKind Cursor() const override { return CursorKind::Arrow; }

		void Render(ID2D1DeviceContext* context) override {
			if (publishLayout_) {
				publishLayout_();
			}
			const float hover = (std::clamp)(HoverProgress(), 0.0f, 1.0f);
			const float press = (std::clamp)(PressProgress(), 0.0f, 1.0f);
			TraceCaptionAnim(kind_ == CaptionButtonKind::Close ? "close"
				: (kind_ == CaptionButtonKind::Minimize ? "min" : "max"), hover, press);

			const bool closing = kind_ == CaptionButtonKind::Close;
			// 底色：常态 alpha=0（透明）；hover 从 0 渐变到目标色，press 再混更深一档。
			const D2D1_COLOR_F target = closing
				? MixColor(colors_.closeHoverFill, colors_.closePressFill, press)
				: MixColor(colors_.hoverFill, colors_.pressFill, press);
			if (hover > 0.001f) {
				D2D1_COLOR_F fill = target;
				fill.a = hover;
				context->FillRectangle(bounds_, PrepareSharedBrush(context, SharedBrushSlot::Primary, fill));
			}

			// 图标颜色：关闭键 hover 时过渡到纯白；其它键保持主题前景色。
			const D2D1_COLOR_F iconColor = closing
				? MixColor(colors_.foreground, colors_.closeGlyph, hover)
				: colors_.foreground;
			const float iconOpacity = 1.0f - 0.5f * press;
			ID2D1SolidColorBrush* brush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, iconColor, iconOpacity);
			if (brush == nullptr || format_ == nullptr) {
				return;
			}
			const wchar_t glyph = Glyph();
			const wchar_t text[2]{ glyph, L'\0' };
			auto* layout = layoutCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), text,
				bounds_.right - bounds_.left, bounds_.bottom - bounds_.top, nullptr);
			if (layout != nullptr) {
				context->DrawTextLayout(D2D1::Point2F(bounds_.left, bounds_.top), layout, brush,
					D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}
		}

		void OnHover(bool hovered) override {
			TraceCaptionHoverEvent(kind_ == CaptionButtonKind::Close ? "close"
				: (kind_ == CaptionButtonKind::Minimize ? "min" : "max"), hovered);
			if (hovered_ == hovered) {
				return;
			}
			hovered_ = hovered;
			Animate(hoverAnimation_, hovered_ ? 1.0f : 0.0f, kHoverDurationSeconds, 0.3, 0.3);
		}

		void OnPointerDown(D2D1_POINT_2F point) override {
			(void)point;
			if (pressed_) {
				return;
			}
			pressed_ = true;
			Animate(pressAnimation_, 1.0f, kPressDurationSeconds, 0.3, 0.3);
		}

		void OnPointerUp(D2D1_POINT_2F point) override {
			const bool fire = pressed_ && ContainsPoint(point);
			if (pressed_) {
				pressed_ = false;
				Animate(pressAnimation_, 0.0f, kPressDurationSeconds, 0.3, 0.3);
			}
			if (fire && onClick_) {
				onClick_();
			}
		}

		// TitleBar 注入：每帧渲染时把 icon/三键实际 bounds 发布给 platform。
		void SetPublishLayout(std::function<void()> publish) { publishLayout_ = std::move(publish); }

	private:
		[[nodiscard]] wchar_t Glyph() const {
			switch (kind_) {
			case CaptionButtonKind::Minimize:
				return kGlyphMinimize;
			case CaptionButtonKind::Maximize:
				return (hwnd_ != nullptr && IsZoomed(hwnd_) != FALSE) ? kGlyphRestore : kGlyphMaximize;
			case CaptionButtonKind::Close:
			default:
				return kGlyphClose;
			}
		}

		CaptionButtonKind kind_ = CaptionButtonKind::Close;
		ComPtr<IDWriteFactory> dwriteFactory_;
		ComPtr<IDWriteTextFormat> format_;
		CaptionColors colors_{};
		HWND hwnd_ = nullptr;
		std::function<void()> onClick_;
		std::function<void()> publishLayout_;
		mutable TextLayoutCache layoutCache_;
	};

	// 左侧 App 图标：只画位图，命中由平台返回 HTSYSMENU（单击/双击交系统）。
	class CaptionIcon final : public UIComponent {
	public:
		CaptionIcon(HICON icon, int iconPixels, int leftMarginPixels, float dpiScale)
			: icon_(icon),
			  iconPixels_(iconPixels > 0 ? iconPixels : 16),
			  leftMarginPixels_(leftMarginPixels > 0 ? leftMarginPixels : 0),
			  dpiScale_(dpiScale > 0.0f ? dpiScale : 1.0f) {
		}

		bool IsDynamic() const override { return false; }
		bool IsFocusable() const override { return false; }
		CursorKind Cursor() const override { return CursorKind::Arrow; }

		// 图标实际绘制矩形（DIP）。TitleBar 把这块作为 HTSYSMENU 命中区发布。
		[[nodiscard]] D2D1_RECT_F IconRect() const {
			const float size = static_cast<float>(iconPixels_) / dpiScale_;
			const float left = bounds_.left + static_cast<float>(leftMarginPixels_) / dpiScale_;
			const float top = bounds_.top + ((bounds_.bottom - bounds_.top) - size) * 0.5f;
			return D2D1::RectF(left, top, left + size, top + size);
		}

		void Render(ID2D1DeviceContext* context) override {
			if (publishLayout_) {
				publishLayout_();
			}
			if (context == nullptr || icon_ == nullptr) {
				return;
			}
			if (!bitmap_) {
				bitmap_ = platform::icon::CreateIconBitmap(context, icon_, iconPixels_);
			}
			if (!bitmap_) {
				return;
			}
			const D2D1_RECT_F target = IconRect();
			context->DrawBitmap(bitmap_.Get(), &target, 1.0f,
				D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
		}

		void SetPublishLayout(std::function<void()> publish) { publishLayout_ = std::move(publish); }

	private:
		HICON icon_ = nullptr;
		int iconPixels_ = 16;
		int leftMarginPixels_ = 0;
		float dpiScale_ = 1.0f;
		std::function<void()> publishLayout_;
		ComPtr<ID2D1Bitmap1> bitmap_;
	};

} // namespace fusion::ui::detail

namespace ui::detail {

	// ------------------------------------------------------------------
	// facade：Container::Add<T> 需要 WidgetFacade + Options。
	// ------------------------------------------------------------------
	class CaptionButtonWidget final : public WidgetFacade {
	public:
		struct Options {
			fusion::ui::detail::CaptionButtonKind kind = fusion::ui::detail::CaptionButtonKind::Close;
			HWND hwnd = nullptr;
			Size width = 46.0f;
			// 0 = 由 TitleBar 按系统标准 caption 高度显式写入；控件不自带默认值。
			Size height = 0.0f;
		};

		CaptionButtonWidget(const WidgetContext& context, Options options)
			: options_(options),
			  widget_(std::make_unique<fusion::ui::detail::CaptionButton>(options_.kind,
				  context.dwriteFactory,
				  fusion::ui::detail::CreateCaptionGlyphFormat(context.dwriteFactory.Get()),
				  fusion::ui::detail::MakeCaptionColors(context.theme), options_.hwnd,
				  [this] { onClick_.Emit(); })) {
			component_ = widget_.get();
			InitPreferredHeight(context, options_.height.value);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		Connection OnClick(std::function<void()> callback) {
			return onClick_.Connect(std::move(callback));
		}

		[[nodiscard]] fusion::ui::detail::CaptionButton* Raw() const {
			return static_cast<fusion::ui::detail::CaptionButton*>(component_);
		}

		void SetPublishLayout(std::function<void()> publish) {
			if (widget_) {
				widget_->SetPublishLayout(std::move(publish));
			}
		}

	private:
		Options options_;
		std::unique_ptr<fusion::ui::detail::CaptionButton> widget_;
		Signal<> onClick_;
	};

	class CaptionIconWidget final : public WidgetFacade {
	public:
		struct Options {
			HWND hwnd = nullptr;
			int iconPixels = 16;
			int leftMarginPixels = 6;
			float dpiScale = 1.0f;
			Size width = 30.0f;
			// 0 = 由 TitleBar 按系统标准 caption 高度显式写入。
			Size height = 0.0f;
		};

		CaptionIconWidget(const WidgetContext& context, Options options)
			: options_(options),
			  widget_(std::make_unique<fusion::ui::detail::CaptionIcon>(
				  fusion::platform::icon::WindowIcon(options_.hwnd), options_.iconPixels,
				  options_.leftMarginPixels, options_.dpiScale)) {
			component_ = widget_.get();
			InitPreferredHeight(context, options_.height.value);
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override { return std::move(widget_); }

		[[nodiscard]] fusion::ui::detail::CaptionIcon* Raw() const {
			return static_cast<fusion::ui::detail::CaptionIcon*>(component_);
		}

		[[nodiscard]] D2D1_RECT_F IconRect() const {
			// 注意：Share 给宿主后 widget_ 会被 move 走，这里必须走 component_ 裸指针。
			const auto* icon = static_cast<const fusion::ui::detail::CaptionIcon*>(component_);
			return icon != nullptr ? icon->IconRect() : D2D1::RectF();
		}

		void SetPublishLayout(std::function<void()> publish) {
			if (widget_) {
				widget_->SetPublishLayout(std::move(publish));
			}
		}

	private:
		Options options_;
		std::unique_ptr<fusion::ui::detail::CaptionIcon> widget_;
	};

} // namespace ui::detail

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_CAPTION_BUTTON_HPP
