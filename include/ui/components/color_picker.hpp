#pragma once

// R17.5 ColorPicker —— 色块 + SV 面板 + 色相/alpha 滑块 + hex 输入 + 最近色
// （detail 实现；公开 facade 见 color_picker_facade.hpp）。
//
// 组成（全部 DIP，尺寸按 R18 token 的 controlHeight / radius 派生）：
//   · 字段（36 DIP 高）：当前色块（alpha 棋盘格底）+ hex 文本 + 展开箭头；
//   · 弹层（Popup lane，压诊断）：预览色块 + 当前值读数、SV 面板（水平饱和度 /
//     垂直明度，圆形 thumb）、色相滑块（0–360 连续渐变）、alpha 滑块
//     （0–1，棋盘格底 + 该色透明→不透明渐变）、hex 输入框、最近使用色 8 个。
//
// 状态（R4）：`color`（ColorProperty）、`mode`（RGB/HSV/Both，默认 Both）。
// 动作带括号：Open / Close / AddRecentColor / commitHex / cycleFocus。
// 最近色：AddRecentColor / RecentColors()，最多 8 个、去重、最新在前。
//
// 键盘（R17.5）：
//   · Tab 在 SV → Hue → Alpha → Hex 间切换（宿主把 Tab 用于控件间焦点遍历，
//     本控件在 OnKeyDown 里处理同一按键；facade 的 cycleFocus() 走同一段代码）；
//   · 方向键微调 ±1（Shift ±10）：SV 调 S/V、Hue 调角度、Alpha 调不透明度；
//     Hex 区左右移动插入符、Backspace/Delete 编辑；
//   · Enter 提交 hex（合法 → 应用；非法 → 回退旧值并计数）；
//   · Esc 逐级：先取消 hex 编辑，再关闭弹层；关闭态 Enter/Space/Alt+↓ 打开。
//
// 命中（R15）：字段/预览/SV/两个滑块/hex/最近色各自命中；全部经 `LocalPoint()`，
// 弹层缩放用同一变换的解析逆（UnscaledPopupPoint）；拖动实时写 color，跟手无延迟。
//
// 动效（R23，全部 AnimateSlot / UIAnimation）：
//   · 弹层 160ms 淡入 + 0.98→1 缩放（同一 opacity 乘到每个图元）；退出 120ms；
//   · 悬停 100ms（motionHover）——SV/hue/alpha/hex/预览/最近色各自一个槽；
//   · thumb 拖动直接写值，无补间（跟手）；纯视觉状态不重建命中索引。
//
// 主题（R19）：构造时只拿 token 语义色，绘制期一律经 PrepareSharedBrush /
// DrawSurfaceBorder 解析成当前生效主题的同角色颜色；用户颜色单独用
// 非主题解析的 brush 绘制，避免"用户正好选了 token 色"被主题重映射。
//
// 线程契约（R4）：
//   | 操作                       | 允许线程 | 同步机制            | 最坏阻塞     |
//   | color / mode 写            | 任意     | Property 既有写路径 | 一次赋值     |
//   | Open()/Close()/动作        | 帧线程   | 普通成员            | O(1)         |
//   | Render / 命中 / 键盘       | 渲染线程 | 普通成员            | O(最近色 8)  |
//   | OnColorChanged             | 输入线程 | Signal 快照 + 令牌  | 回调执行时间 |
//
// 文本：hex 编辑缓冲区是本控件唯一副本（≤10 字符），不做整篇拷贝（R5）。

#include "ui/color.hpp"
#include "ui/components/common.hpp"
#include "ui/components/text_layout_cache.hpp"
#include "ui/core/ui_component.hpp"
#include "ui/events.hpp"
#include "ui/theme.hpp"
#include "utils/aver.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ui {
	// R17.5：公开 API 用 ui::ColorF（与 ui::rgb/rgba 的返回类型一致）。
	using ColorF = D2D1_COLOR_F;
} // namespace ui

namespace fusion::ui {
	namespace detail {

		enum class ColorMode {
			RGB = 0,
			HSV = 1,
			Both = 2,
		};

		// 命中/焦点分区（RecnetColor 的具体下标由 RecentIndexAt 给出）。
		enum class ColorPickerPart {
			None = 0,
			Field,
			Popup,
			Preview,
			Sv,
			Hue,
			Alpha,
			Hex,
			RecentColor,
		};

		struct ColorPickerOptions {
			ColorMode mode = ColorMode::Both;
			bool alpha = true;
			bool showRecent = true;

			friend bool operator==(const ColorPickerOptions&, const ColorPickerOptions&) = default;
		};

		// ---------------- 颜色数学（HSV / sRGB 互转 / CIE76 ΔE） ----------------
		struct HsvColor {
			float h = 0.0f;   // 0–360
			float s = 0.0f;   // 0–1
			float v = 0.0f;   // 0–1
		};

		inline float WrapHue(float hue) {
			float value = std::fmod(hue, 360.0f);
			if (value < 0.0f) {
				value += 360.0f;
			}
			return value;
		}

		[[nodiscard]] inline HsvColor RgbToHsv(const D2D1_COLOR_F& color) {
			const float r = (std::clamp)(color.r, 0.0f, 1.0f);
			const float g = (std::clamp)(color.g, 0.0f, 1.0f);
			const float b = (std::clamp)(color.b, 0.0f, 1.0f);
			const float maxValue = (std::max)({ r, g, b });
			const float minValue = (std::min)({ r, g, b });
			const float delta = maxValue - minValue;
			HsvColor hsv{};
			hsv.v = maxValue;
			hsv.s = maxValue <= 1e-6f ? 0.0f : delta / maxValue;
			if (delta <= 1e-6f) {
				hsv.h = 0.0f;
			}
			else if (maxValue == r) {
				hsv.h = 60.0f * std::fmod((g - b) / delta, 6.0f);
			}
			else if (maxValue == g) {
				hsv.h = 60.0f * (((b - r) / delta) + 2.0f);
			}
			else {
				hsv.h = 60.0f * (((r - g) / delta) + 4.0f);
			}
			hsv.h = WrapHue(hsv.h);
			return hsv;
		}

		[[nodiscard]] inline D2D1_COLOR_F HsvToRgb(const HsvColor& hsv, float alpha = 1.0f) {
			const float h = WrapHue(hsv.h);
			const float s = (std::clamp)(hsv.s, 0.0f, 1.0f);
			const float v = (std::clamp)(hsv.v, 0.0f, 1.0f);
			const float c = v * s;
			const float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
			const float m = v - c;
			float r = 0.0f;
			float g = 0.0f;
			float b = 0.0f;
			if (h < 60.0f) {
				r = c; g = x;
			}
			else if (h < 120.0f) {
				r = x; g = c;
			}
			else if (h < 180.0f) {
				g = c; b = x;
			}
			else if (h < 240.0f) {
				g = x; b = c;
			}
			else if (h < 300.0f) {
				r = x; b = c;
			}
			else {
				r = c; b = x;
			}
			return D2D1::ColorF(r + m, g + m, b + m, (std::clamp)(alpha, 0.0f, 1.0f));
		}

		namespace color_math {

			inline float SrgbToLinear(float channel) {
				const float value = (std::clamp)(channel, 0.0f, 1.0f);
				return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
			}

			inline float LabCurve(float value) {
				return value > 0.008856f ? std::cbrt(value) : (7.787f * value + 16.0f / 116.0f);
			}

		} // namespace color_math

		// CIE76 ΔE（D65 白点）。用于验收"HSV↔RGB 往返误差"。
		[[nodiscard]] inline float DeltaE76(const D2D1_COLOR_F& lhs, const D2D1_COLOR_F& rhs) {
			const auto toLab = [](const D2D1_COLOR_F& color, float& l, float& a, float& b) {
				const float r = color_math::SrgbToLinear(color.r);
				const float g = color_math::SrgbToLinear(color.g);
				const float blue = color_math::SrgbToLinear(color.b);
				const float x = (r * 0.4124564f + g * 0.3575761f + blue * 0.1804375f) / 0.95047f;
				const float y = (r * 0.2126729f + g * 0.7151522f + blue * 0.0721750f);
				const float z = (r * 0.0193339f + g * 0.1191920f + blue * 0.9503041f) / 1.08883f;
				const float fx = color_math::LabCurve(x);
				const float fy = color_math::LabCurve(y);
				const float fz = color_math::LabCurve(z);
				l = 116.0f * fy - 16.0f;
				a = 500.0f * (fx - fy);
				b = 200.0f * (fy - fz);
			};
			float l1 = 0.0f;
			float a1 = 0.0f;
			float b1 = 0.0f;
			float l2 = 0.0f;
			float a2 = 0.0f;
			float b2 = 0.0f;
			toLab(lhs, l1, a1, b1);
			toLab(rhs, l2, a2, b2);
			const float dl = l1 - l2;
			const float da = a1 - a2;
			const float db = b1 - b2;
			return std::sqrt(dl * dl + da * da + db * db);
		}

		// ---------------- hex 解析 / 格式化（ui::rgb / ui::rgba） ----------------
		inline bool ParseHexColor(std::wstring_view text, D2D1_COLOR_F& out) {
			if (!text.empty() && text.front() == L'#') {
				text.remove_prefix(1);
			}
			if (text.size() != 6 && text.size() != 8) {
				return false;
			}
			std::uint32_t value = 0;
			for (const wchar_t ch : text) {
				int digit = -1;
				if (ch >= L'0' && ch <= L'9') {
					digit = static_cast<int>(ch - L'0');
				}
				else if (ch >= L'a' && ch <= L'f') {
					digit = 10 + static_cast<int>(ch - L'a');
				}
				else if (ch >= L'A' && ch <= L'F') {
					digit = 10 + static_cast<int>(ch - L'A');
				}
				if (digit < 0) {
					return false;
				}
				value = value * 16u + static_cast<std::uint32_t>(digit);
			}
			out = text.size() == 6 ? ::ui::rgb(value) : ::ui::rgba(value);
			return true;
		}

		// alpha < 1 → #AARRGGBB，否则 #RRGGBB（与 ParseHexColor 严格往返）。
		[[nodiscard]] inline std::wstring FormatHexColor(const D2D1_COLOR_F& color) {
			const auto byte = [](float value) {
				return static_cast<unsigned>((std::clamp)(std::lround((std::clamp)(value, 0.0f, 1.0f) * 255.0f), 0L, 255L));
			};
			const unsigned r = byte(color.r);
			const unsigned g = byte(color.g);
			const unsigned b = byte(color.b);
			const unsigned a = byte(color.a);
			const std::uint32_t rgb = (r << 16) | (g << 8) | b;
			if (a >= 255u) {
				return std::format(L"#{:06X}", rgb);
			}
			return std::format(L"#{:02X}{:06X}", a, rgb);
		}

		// ---------------- ColorPicker ----------------
		class ColorPicker final : public UIComponent {
		public:
			using Options = ColorPickerOptions;
			using ColorF = D2D1_COLOR_F;

			ColorPicker(Options options,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				ComPtr<IDWriteTextFormat> smallFormat,
				::ui::ThemeTokens tokens);

			// ---- 对外状态（R4/R17.5）----
			ColorProperty color;
			Property<ColorMode> mode;

			// ---- 动作（带括号）----
			void Open();
			void Close();
			void AddRecentColor(const ColorF& value);
			void commitHex();
			void cycleFocus();
			void focusPart(ColorPickerPart part);
			[[nodiscard]] std::vector<ColorF> RecentColors() const;

			[[nodiscard]] ::ui::Connection OnColorChanged(std::function<void(const ColorF&)> callback) {
				return onColorChanged_.Connect(std::move(callback));
			}

			// ---- UIComponent ----
			bool IsDynamic() const override { return WantsFrameTick(); }
			bool IsFocusable() const override { return true; }
			bool WantsFrameTick() const override;
			bool HasOpenPopup() const override { return open_ || openAnimation_.Value() > 0.01f; }
			bool CapturePointerOutsidePopup() const override { return true; }
			bool HitTest(ID2D1Factory1* factory, D2D1_POINT_2F point) const override;
			bool PopupHitTest(D2D1_POINT_2F point) const override { return HitTest(nullptr, point); }
			void OnAttachAnimations() override;
			void OnFocus(bool focused) override;
			void OnPointerDown(D2D1_POINT_2F point) override;
			void OnPointerMove(D2D1_POINT_2F point) override;
			void OnPointerUp(D2D1_POINT_2F point) override;
			void OnPointerHover(D2D1_POINT_2F point) override;
			void OnKeyDown(WPARAM key, const KeyModifiers& modifiers) override;
			void OnChar(wchar_t ch) override;
			CursorKind CursorAt(D2D1_POINT_2F point) const override;
			void Render(ID2D1DeviceContext* context) override;

			// ---- 只读观测 / 几何探针（测试用，客户端 DIP 坐标）----
			[[nodiscard]] const Options& OptionsValue() const { return options_; }
			[[nodiscard]] bool IsOpen() const { return open_; }
			[[nodiscard]] float OpenAmountForTest() const { return (std::clamp)(openAnimation_.Value(), 0.0f, 1.0f); }
			[[nodiscard]] ColorF Value() const { return color.Get(); }
			[[nodiscard]] HsvColor HsvForTest() const { return hsv_; }
			[[nodiscard]] float HueForTest() const { return hsv_.h; }
			[[nodiscard]] float SaturationForTest() const { return hsv_.s; }
			[[nodiscard]] float ValueForTest() const { return hsv_.v; }
			[[nodiscard]] float AlphaForTest() const { return alpha_; }
			[[nodiscard]] ColorPickerPart FocusPartForTest() const { return focusPart_; }
			[[nodiscard]] bool EditingForTest() const { return editing_; }
			[[nodiscard]] std::wstring EditBufferForTest() const { return hexBuffer_; }
			[[nodiscard]] int RevertCount() const { return reverts_; }
			[[nodiscard]] std::wstring FieldTextForTest() const { return FieldText(); }
			[[nodiscard]] std::wstring ReadoutForTest() const { return ReadoutText(); }
			[[nodiscard]] size_t RecentCountForTest() const { return recentCount_; }
			[[nodiscard]] D2D1_RECT_F FieldRect() const { return bounds_; }
			[[nodiscard]] D2D1_RECT_F PopupRect() const { return ComputeLayout().popup; }
			[[nodiscard]] D2D1_RECT_F PreviewSwatchRect() const { return ComputeLayout().previewSwatch; }
			[[nodiscard]] D2D1_RECT_F SvRect() const { return ComputeLayout().sv; }
			[[nodiscard]] D2D1_RECT_F HueTrackRect() const { return ComputeLayout().hue; }
			[[nodiscard]] D2D1_RECT_F AlphaTrackRect() const { return ComputeLayout().alpha; }
			[[nodiscard]] D2D1_RECT_F HexRect() const { return ComputeLayout().hex; }
			[[nodiscard]] D2D1_RECT_F RecentRect() const { return ComputeLayout().recent; }
			[[nodiscard]] D2D1_RECT_F RecentColorRect(size_t index) const;
			[[nodiscard]] bool HasAlphaTrackForTest() const { return options_.alpha; }
			[[nodiscard]] bool HasRecentForTest() const { return options_.showRecent; }
			[[nodiscard]] D2D1_POINT_2F SvThumbCenter() const;
			[[nodiscard]] D2D1_POINT_2F HueThumbCenter() const;
			[[nodiscard]] D2D1_POINT_2F AlphaThumbCenter() const;
			[[nodiscard]] D2D1_POINT_2F PointForSv(float saturation, float value) const;
			[[nodiscard]] D2D1_POINT_2F PointForHue(float hue) const;
			[[nodiscard]] D2D1_POINT_2F PointForAlpha(float alpha) const;
			[[nodiscard]] ColorPickerPart HitPartForTest(D2D1_POINT_2F clientPoint) const;
			[[nodiscard]] int RecentIndexAt(D2D1_POINT_2F localPoint) const;

			// 固定几何（DIP）。
			static constexpr float kPopupWidth = 264.0f;
			static constexpr float kPopupGap = 6.0f;
			static constexpr float kPopupPadding = 12.0f;
			static constexpr float kRadius = 6.0f;
			static constexpr float kPopupRadius = 8.0f;
			static constexpr float kPreviewHeight = 40.0f;
			static constexpr float kPreviewSwatchWidth = 96.0f;
			static constexpr float kSvHeight = 150.0f;
			static constexpr float kTrackHeight = 12.0f;
			static constexpr float kHexHeight = 36.0f;
			static constexpr float kRecentSize = 24.0f;
			static constexpr float kRecentGap = 6.0f;
			static constexpr float kSvThumbRadius = 8.0f;
			static constexpr float kTrackThumbRadius = 6.0f;
			static constexpr size_t kRecentCapacity = 8;
			static constexpr size_t kMaxHexLength = 10;

		private:
			struct ChildLayout {
				D2D1_RECT_F popup{};
				D2D1_RECT_F preview{};
				D2D1_RECT_F previewSwatch{};
				D2D1_RECT_F readout{};
				D2D1_RECT_F sv{};
				D2D1_RECT_F hue{};
				D2D1_RECT_F alpha{};
				D2D1_RECT_F hex{};
				D2D1_RECT_F recent{};
			};

			struct TextCache {
				ComPtr<IDWriteTextLayout> layout;
				std::wstring text;
				D2D1_SIZE_F size{};
			};

			[[nodiscard]] ChildLayout ComputeLayout() const;
			[[nodiscard]] D2D1_RECT_F FieldSwatchRect() const;
			[[nodiscard]] std::wstring FieldText() const;
			[[nodiscard]] std::wstring ReadoutText() const;
			[[nodiscard]] std::wstring HexDisplayText() const;
			[[nodiscard]] float PopupScale() const;
			[[nodiscard]] float PopupOpacity() const;
			[[nodiscard]] D2D1_POINT_2F UnscaledPopupPoint(D2D1_POINT_2F point) const;
			[[nodiscard]] D2D1_POINT_2F ScaledPopupPoint(D2D1_POINT_2F point) const;
			[[nodiscard]] ColorPickerPart HitPartLocal(D2D1_POINT_2F localPoint) const;

			void OnExternalColorWrite();
			void OnExternalModeWrite();
			void ApplyColorFromRgb(const ColorF& next, bool addRecent, bool emit);
			void ApplyColorFromHsv(bool addRecent, bool emit);
			void SyncHexBuffer();
			void BeginEditing();
			void CancelEditing();
			void ApplyDrag(D2D1_POINT_2F clientPoint);
			void SelectRecent(size_t index);
			[[nodiscard]] bool SameRecentColor(const ColorF& lhs, const ColorF& rhs) const;

			void EnsureUserBrush(ID2D1DeviceContext* context);
			void EnsureGradients(ID2D1DeviceContext* context, const ChildLayout& layout);
			void DrawCheckerboard(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float tile, float opacity);
			void DrawUserColor(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& value);
			void DrawSwatch(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius);
			void DrawThumb(ID2D1DeviceContext* context, D2D1_POINT_2F center, float radius,
				const D2D1_COLOR_F& fill, const D2D1_COLOR_F& ring, float extra);
			void DrawCachedText(ID2D1DeviceContext* context, IDWriteTextFormat* format, TextCache& cache,
				const std::wstring& text, const D2D1_RECT_F& rect, const D2D1_COLOR_F& color, HorizontalAlign align);
			void DrawCaret(ID2D1DeviceContext* context, const D2D1_RECT_F& textRect, const D2D1_COLOR_F& color);
			void DrawField(ID2D1DeviceContext* context);
			void DrawPopup(ID2D1DeviceContext* context);
			void DrawFocusRing(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius, ColorPickerPart part);

			Options options_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ComPtr<IDWriteTextFormat> smallFormat_;
			::ui::ThemeTokens tokens_{};

			bool open_ = false;
			UIAnimation openAnimation_{};
			HsvColor hsv_{};
			float alpha_ = 1.0f;
			ColorPickerPart focusPart_ = ColorPickerPart::Sv;
			ColorPickerPart hoverPart_ = ColorPickerPart::None;
			ColorPickerPart pressedPart_ = ColorPickerPart::None;
			ColorPickerPart dragPart_ = ColorPickerPart::None;
			int hoverRecent_ = -1;
			int pressedRecent_ = -1;
			bool pressedField_ = false;
			bool dragActive_ = false;
			bool editing_ = false;
			bool selectAll_ = true;
			size_t editCaret_ = 0;
			int reverts_ = 0;
			std::wstring hexBuffer_;

			std::array<ColorF, kRecentCapacity> recent_{};
			size_t recentCount_ = 0;

			TextCache fieldText_;
			TextCache readoutText_;
			TextCache hexText_;

			ComPtr<ID2D1SolidColorBrush> userBrush_;
			ComPtr<ID2D1LinearGradientBrush> svSaturationBrush_;
			ComPtr<ID2D1LinearGradientBrush> svValueBrush_;
			ComPtr<ID2D1LinearGradientBrush> hueBrush_;
			ComPtr<ID2D1LinearGradientBrush> alphaBrush_;
			float gradientHue_ = -1.0f;
			D2D1_RECT_F gradientSv_{};
			D2D1_RECT_F gradientHueRect_{};
			D2D1_RECT_F gradientAlphaRect_{};
			D2D1_COLOR_F gradientAlphaColor_{};

			::ui::Signal<ColorF> onColorChanged_;
		};

	} // namespace detail
} // namespace fusion::ui

// ======================================================================
// 实现（header-heavy 惯例）
// ======================================================================
namespace fusion::ui {
	namespace detail {

		inline ColorPicker::ColorPicker(Options options,
			ComPtr<IDWriteFactory> dwriteFactory,
			ComPtr<IDWriteTextFormat> format,
			ComPtr<IDWriteTextFormat> smallFormat,
			::ui::ThemeTokens tokens)
			: color(D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f), [this]() { OnExternalColorWrite(); }),
			  mode(ColorMode::Both, [this]() { OnExternalModeWrite(); }),
			  options_(std::move(options)),
			  dwriteFactory_(std::move(dwriteFactory)),
			  format_(std::move(format)),
			  smallFormat_(std::move(smallFormat)),
			  tokens_(tokens) {
			if (!options_.alpha) {
				color.ValueRef().a = 1.0f;
			}
			mode.ValueRef() = options_.mode;
			hsv_ = RgbToHsv(color.Get());
			alpha_ = color.Get().a;
			SyncHexBuffer();
			MarkContentChanged();
		}

		inline void ColorPicker::OnAttachAnimations() {
			if (animator_) {
				animator_->Attach(openAnimation_, open_ ? 1.0f : 0.0f);
			}
			// 悬停槽必须在这里一次注册：AttachAnimationSystem 之后 AnimateSlot
			// 懒创建的槽拿不到 IUIAnimationVariable（不会动）。
			for (const wchar_t* key : { L"hoverSv", L"hoverHue", L"hoverAlpha", L"hoverHex", L"hoverPreview" }) {
				RegisterAnimationSlot(key, 0.0f);
			}
			for (size_t index = 0; index < kRecentCapacity; ++index) {
				RegisterAnimationSlot(std::format(L"hoverRecent{}", index), 0.0f);
			}
			MarkContentChanged();
		}

		inline bool ColorPicker::WantsFrameTick() const {
			return IsAnimating() || openAnimation_.IsAnimating() || open_ || editing_;
		}

		inline float ColorPicker::PopupOpacity() const {
			return (std::clamp)(openAnimation_.Value(), 0.0f, 1.0f);
		}

		inline float ColorPicker::PopupScale() const {
			return 0.98f + 0.02f * PopupOpacity();
		}

		inline ColorPicker::ChildLayout ColorPicker::ComputeLayout() const {
			ChildLayout layout{};
			const float height = kPopupPadding * 2.0f
				+ kPreviewHeight
				+ 10.0f
				+ kSvHeight
				+ 10.0f
				+ kTrackHeight
				+ (options_.alpha ? 8.0f + kTrackHeight : 0.0f)
				+ 8.0f
				+ kHexHeight
				+ (options_.showRecent ? 8.0f + kRecentSize : 0.0f);
			layout.popup = D2D1::RectF(bounds_.left, bounds_.bottom + kPopupGap,
				bounds_.left + kPopupWidth, bounds_.bottom + kPopupGap + height);
			float top = layout.popup.top + kPopupPadding;
			const float left = layout.popup.left + kPopupPadding;
			const float right = layout.popup.right - kPopupPadding;

			layout.preview = D2D1::RectF(left, top, right, top + kPreviewHeight);
			layout.previewSwatch = D2D1::RectF(left, top, left + kPreviewSwatchWidth, top + kPreviewHeight);
			layout.readout = D2D1::RectF(layout.previewSwatch.right + 8.0f, top, right, top + kPreviewHeight);
			top = layout.preview.bottom + 10.0f;

			layout.sv = D2D1::RectF(left, top, right, top + kSvHeight);
			top = layout.sv.bottom + 10.0f;

			layout.hue = D2D1::RectF(left, top, right, top + kTrackHeight);
			top = layout.hue.bottom + (options_.alpha ? 8.0f : 0.0f);

			layout.alpha = options_.alpha
				? D2D1::RectF(left, top, right, top + kTrackHeight)
				: D2D1::RectF(left, top, left, top);
			if (options_.alpha) {
				top = layout.alpha.bottom;
			}
			top += 8.0f;

			layout.hex = D2D1::RectF(left, top, right, top + kHexHeight);
			top = layout.hex.bottom + (options_.showRecent ? 8.0f : 0.0f);

			layout.recent = options_.showRecent
				? D2D1::RectF(left, top, right, top + kRecentSize)
				: D2D1::RectF(left, top, left, top);
			return layout;
		}

		inline D2D1_RECT_F ColorPicker::FieldSwatchRect() const {
			return D2D1::RectF(bounds_.left + 4.0f, bounds_.top + 4.0f,
				bounds_.left + 44.0f, bounds_.bottom - 4.0f);
		}

		inline std::wstring ColorPicker::FieldText() const {
			return FormatHexColor(color.Get());
		}

		inline std::wstring ColorPicker::ReadoutText() const {
			const ColorF value = color.Get();
			const auto byte = [](float channel) {
				return static_cast<int>((std::clamp)(std::lround((std::clamp)(channel, 0.0f, 1.0f) * 255.0f), 0L, 255L));
			};
			const int alphaByte = byte(value.a);
			switch (static_cast<ColorMode>(mode.Get())) {
			case ColorMode::RGB: {
				std::wstring text = std::format(L"R {}  G {}  B {}", byte(value.r), byte(value.g), byte(value.b));
				if (alphaByte < 255) {
					text += std::format(L"  A {}", alphaByte);
				}
				return text;
			}
			case ColorMode::HSV: {
				std::wstring text = std::format(L"H {:.0f}  S {:.0f}  V {:.0f}",
					hsv_.h, hsv_.s * 100.0f, hsv_.v * 100.0f);
				if (alphaByte < 255) {
					text += std::format(L"  A {:.0f}", alpha_ * 100.0f);
				}
				return text;
			}
			case ColorMode::Both:
			default:
				return std::format(L"H {:.0f}  S {:.0f}  V {:.0f}  A {:.0f}",
					hsv_.h, hsv_.s * 100.0f, hsv_.v * 100.0f, alpha_ * 100.0f);
			}
		}

		inline std::wstring ColorPicker::HexDisplayText() const {
			return editing_ ? hexBuffer_ : FormatHexColor(color.Get());
		}

		inline D2D1_POINT_2F ColorPicker::UnscaledPopupPoint(D2D1_POINT_2F point) const {
			const D2D1_RECT_F popup = PopupRect();
			const float scale = PopupScale();
			const D2D1_POINT_2F anchor{ popup.left, popup.top };
			return D2D1::Point2F(anchor.x + (point.x - anchor.x) / scale,
				anchor.y + (point.y - anchor.y) / scale);
		}

		inline D2D1_POINT_2F ColorPicker::ScaledPopupPoint(D2D1_POINT_2F point) const {
			const D2D1_RECT_F popup = PopupRect();
			const float scale = PopupScale();
			return D2D1::Point2F(popup.left + (point.x - popup.left) * scale,
				popup.top + (point.y - popup.top) * scale);
		}

		inline bool ColorPicker::HitTest(ID2D1Factory1* factory, D2D1_POINT_2F point) const {
			(void)factory;
			if (!visible_ || !enabled_) {
				return false;
			}
			if (PointInRect(bounds_, LocalPoint(point))) {
				return true;
			}
			if (!HasOpenPopup()) {
				return false;
			}
			return PointInRect(PopupRect(), UnscaledPopupPoint(point));
		}

		inline D2D1_RECT_F ColorPicker::RecentColorRect(size_t index) const {
			const ChildLayout layout = ComputeLayout();
			if (!options_.showRecent || index >= kRecentCapacity) {
				return D2D1::RectF(layout.recent.left, layout.recent.top, layout.recent.left, layout.recent.top);
			}
			const float left = layout.recent.left + static_cast<float>(index) * (kRecentSize + kRecentGap);
			return D2D1::RectF(left, layout.recent.top, left + kRecentSize, layout.recent.bottom);
		}

		inline D2D1_POINT_2F ColorPicker::SvThumbCenter() const {
			const D2D1_RECT_F sv = SvRect();
			const float usableWidth = (std::max)(1.0f, (sv.right - sv.left) - 2.0f * kSvThumbRadius);
			const float usableHeight = (std::max)(1.0f, (sv.bottom - sv.top) - 2.0f * kSvThumbRadius);
			return D2D1::Point2F(sv.left + kSvThumbRadius + (std::clamp)(hsv_.s, 0.0f, 1.0f) * usableWidth,
				sv.top + kSvThumbRadius + (1.0f - (std::clamp)(hsv_.v, 0.0f, 1.0f)) * usableHeight);
		}

		inline D2D1_POINT_2F ColorPicker::HueThumbCenter() const {
			const D2D1_RECT_F hue = HueTrackRect();
			const float usableWidth = (std::max)(1.0f, (hue.right - hue.left) - 2.0f * kTrackThumbRadius);
			return D2D1::Point2F(hue.left + kTrackThumbRadius + (WrapHue(hsv_.h) / 360.0f) * usableWidth,
				(hue.top + hue.bottom) * 0.5f);
		}

		inline D2D1_POINT_2F ColorPicker::AlphaThumbCenter() const {
			const D2D1_RECT_F alpha = AlphaTrackRect();
			if (!options_.alpha) {
				return D2D1::Point2F(alpha.left, alpha.top);
			}
			const float usableWidth = (std::max)(1.0f, (alpha.right - alpha.left) - 2.0f * kTrackThumbRadius);
			return D2D1::Point2F(alpha.left + kTrackThumbRadius + (std::clamp)(alpha_, 0.0f, 1.0f) * usableWidth,
				(alpha.top + alpha.bottom) * 0.5f);
		}

		inline D2D1_POINT_2F ColorPicker::PointForSv(float saturation, float value) const {
			const D2D1_RECT_F sv = SvRect();
			const float usableWidth = (std::max)(1.0f, (sv.right - sv.left) - 2.0f * kSvThumbRadius);
			const float usableHeight = (std::max)(1.0f, (sv.bottom - sv.top) - 2.0f * kSvThumbRadius);
			return D2D1::Point2F(sv.left + kSvThumbRadius + (std::clamp)(saturation, 0.0f, 1.0f) * usableWidth,
				sv.top + kSvThumbRadius + (1.0f - (std::clamp)(value, 0.0f, 1.0f)) * usableHeight);
		}

		inline D2D1_POINT_2F ColorPicker::PointForHue(float hue) const {
			const D2D1_RECT_F rect = HueTrackRect();
			const float usableWidth = (std::max)(1.0f, (rect.right - rect.left) - 2.0f * kTrackThumbRadius);
			return D2D1::Point2F(rect.left + kTrackThumbRadius + (WrapHue(hue) / 360.0f) * usableWidth,
				(rect.top + rect.bottom) * 0.5f);
		}

		inline D2D1_POINT_2F ColorPicker::PointForAlpha(float alpha) const {
			const D2D1_RECT_F rect = AlphaTrackRect();
			const float usableWidth = (std::max)(1.0f, (rect.right - rect.left) - 2.0f * kTrackThumbRadius);
			return D2D1::Point2F(rect.left + kTrackThumbRadius + (std::clamp)(alpha, 0.0f, 1.0f) * usableWidth,
				(rect.top + rect.bottom) * 0.5f);
		}

		inline int ColorPicker::RecentIndexAt(D2D1_POINT_2F localPoint) const {
			if (!options_.showRecent) {
				return -1;
			}
			for (size_t index = 0; index < kRecentCapacity; ++index) {
				if (PointInRect(RecentColorRect(index), localPoint)) {
					return static_cast<int>(index);
				}
			}
			return -1;
		}

		inline ColorPickerPart ColorPicker::HitPartLocal(D2D1_POINT_2F localPoint) const {
			if (HasOpenPopup()) {
				const D2D1_POINT_2F popupPoint = UnscaledPopupPoint(localPoint);
				if (PointInRect(PopupRect(), popupPoint)) {
					const ChildLayout layout = ComputeLayout();
					if (PointInRect(layout.previewSwatch, popupPoint)) {
						return ColorPickerPart::Preview;
					}
					if (PointInRect(layout.sv, popupPoint)) {
						return ColorPickerPart::Sv;
					}
					const D2D1_RECT_F hueHit = D2D1::RectF(layout.hue.left, layout.hue.top - 6.0f,
						layout.hue.right, layout.hue.bottom + 6.0f);
					if (PointInRect(hueHit, popupPoint)) {
						return ColorPickerPart::Hue;
					}
					if (options_.alpha) {
						const D2D1_RECT_F alphaHit = D2D1::RectF(layout.alpha.left, layout.alpha.top - 6.0f,
							layout.alpha.right, layout.alpha.bottom + 6.0f);
						if (PointInRect(alphaHit, popupPoint)) {
							return ColorPickerPart::Alpha;
						}
					}
					if (PointInRect(layout.hex, popupPoint)) {
						return ColorPickerPart::Hex;
					}
					if (RecentIndexAt(popupPoint) >= 0) {
						return ColorPickerPart::RecentColor;
					}
					return ColorPickerPart::Popup;
				}
			}
			if (PointInRect(bounds_, localPoint)) {
				return ColorPickerPart::Field;
			}
			return ColorPickerPart::None;
		}

		inline ColorPickerPart ColorPicker::HitPartForTest(D2D1_POINT_2F clientPoint) const {
			return HitPartLocal(LocalPoint(clientPoint));
		}

		// ---------------- 值 ----------------
		inline bool ColorPicker::SameRecentColor(const ColorF& lhs, const ColorF& rhs) const {
			return ColorEqualValue(lhs, rhs);
		}

		inline void ColorPicker::SyncHexBuffer() {
			hexBuffer_ = FormatHexColor(color.Get());
			editCaret_ = hexBuffer_.size();
			selectAll_ = false;
		}

		inline void ColorPicker::OnExternalColorWrite() {
			ColorF next = color.Get();
			if (!options_.alpha) {
				next.a = 1.0f;
				if (!ColorEqualValue(next, color.Get())) {
					color.ValueRef() = next;
				}
			}
			hsv_ = RgbToHsv(next);
			alpha_ = next.a;
			if (!editing_) {
				SyncHexBuffer();
			}
			MarkContentChanged();
			if (focused_) {
				MarkDirty();
			}
		}

		inline void ColorPicker::OnExternalModeWrite() {
			MarkContentChanged();
		}

		inline void ColorPicker::ApplyColorFromRgb(const ColorF& nextColor, bool addRecent, bool emit) {
			ColorF next = nextColor;
			next.r = (std::clamp)(next.r, 0.0f, 1.0f);
			next.g = (std::clamp)(next.g, 0.0f, 1.0f);
			next.b = (std::clamp)(next.b, 0.0f, 1.0f);
			next.a = options_.alpha ? (std::clamp)(next.a, 0.0f, 1.0f) : 1.0f;
			const ColorF old = color.Get();
			const bool changed = !ColorEqualValue(old, next);
			if (changed) {
				color.ValueRef() = next;
			}
			hsv_ = RgbToHsv(next);
			alpha_ = next.a;
			if (!editing_) {
				SyncHexBuffer();
			}
			if (changed) {
				MarkContentChanged();
				if (emit) {
					onColorChanged_.Emit(next);
				}
			}
			if (addRecent) {
				AddRecentColor(next);
			}
		}

		inline void ColorPicker::ApplyColorFromHsv(bool addRecent, bool emit) {
			hsv_.h = WrapHue(hsv_.h);
			hsv_.s = (std::clamp)(hsv_.s, 0.0f, 1.0f);
			hsv_.v = (std::clamp)(hsv_.v, 0.0f, 1.0f);
			alpha_ = options_.alpha ? (std::clamp)(alpha_, 0.0f, 1.0f) : 1.0f;
			const ColorF next = HsvToRgb(hsv_, alpha_);
			const ColorF old = color.Get();
			const bool changed = !ColorEqualValue(old, next);
			if (changed) {
				color.ValueRef() = next;
			}
			if (!editing_) {
				SyncHexBuffer();
			}
			if (changed) {
				MarkContentChanged();
				if (emit) {
					onColorChanged_.Emit(next);
				}
			}
			if (addRecent) {
				AddRecentColor(next);
			}
		}

		inline void ColorPicker::AddRecentColor(const ColorF& value) {
			if (recentCount_ > 0 && SameRecentColor(recent_.front(), value)) {
				return;   // 与最新一致：不重复插队
			}
			size_t found = recentCount_;
			for (size_t index = 0; index < recentCount_; ++index) {
				if (SameRecentColor(recent_[index], value)) {
					found = index;
					break;
				}
			}
			const size_t moveCount = found < recentCount_ ? found : recentCount_;
			const size_t lastIndex = (std::min)(moveCount, kRecentCapacity - 1);
			for (size_t index = lastIndex; index > 0; --index) {
				recent_[index] = recent_[index - 1];
			}
			recent_[0] = value;
			if (found >= recentCount_ && recentCount_ < kRecentCapacity) {
				++recentCount_;
			}
			MarkContentChanged();
		}

		inline std::vector<D2D1_COLOR_F> ColorPicker::RecentColors() const {
			std::vector<ColorF> result;
			result.reserve(recentCount_);
			for (size_t index = 0; index < recentCount_; ++index) {
				result.push_back(recent_[index]);
			}
			return result;
		}

		inline void ColorPicker::SelectRecent(size_t index) {
			if (index >= recentCount_) {
				return;
			}
			const ColorF value = recent_[index];
			ApplyColorFromRgb(value, true, true);
			focusPart_ = ColorPickerPart::RecentColor;
			pressedRecent_ = static_cast<int>(index);
			MarkContentChanged();
		}

		// ---------------- 动作 ----------------
		inline void ColorPicker::Open() {
			if (open_) {
				return;
			}
			open_ = true;
			focusPart_ = ColorPickerPart::Sv;
			editing_ = false;
			SyncHexBuffer();
			Animate(openAnimation_, 1.0f, 0.16, 0.3, 0.3);
			MarkContentChanged();
		}

		inline void ColorPicker::Close() {
			if (!open_ && !HasOpenPopup()) {
				return;
			}
			open_ = false;
			editing_ = false;
			dragActive_ = false;
			dragPart_ = ColorPickerPart::None;
			pressedPart_ = ColorPickerPart::None;
			pressedField_ = false;
			hoverPart_ = ColorPickerPart::None;
			hoverRecent_ = -1;
			for (const wchar_t* key : { L"hoverSv", L"hoverHue", L"hoverAlpha", L"hoverHex", L"hoverPreview" }) {
				AnimateSlot(key, 0.0f, 0.10, 0.3, 0.3);
			}
			for (size_t index = 0; index < kRecentCapacity; ++index) {
				AnimateSlot(std::format(L"hoverRecent{}", index), 0.0f, 0.10, 0.3, 0.3);
			}
			Animate(openAnimation_, 0.0f, 0.12, 0.3, 0.3);
			MarkContentChanged();
		}

		inline void ColorPicker::BeginEditing() {
			editing_ = true;
			hexBuffer_ = FormatHexColor(color.Get());
			editCaret_ = hexBuffer_.size();
			selectAll_ = true;
			focusPart_ = ColorPickerPart::Hex;
			MarkContentChanged();
		}

		inline void ColorPicker::CancelEditing() {
			editing_ = false;
			selectAll_ = false;
			SyncHexBuffer();
			MarkContentChanged();
		}

		inline void ColorPicker::commitHex() {
			ColorF parsed{};
			if (ParseHexColor(hexBuffer_, parsed)) {
				ApplyColorFromRgb(parsed, true, true);
				editing_ = false;
				selectAll_ = false;
				SyncHexBuffer();
			}
			else {
				++reverts_;
				// 非法：回退旧值、缓冲回填；保持编辑态让用户改。
				SyncHexBuffer();
				selectAll_ = true;
				editing_ = true;
			}
			MarkContentChanged();
		}

		inline void ColorPicker::focusPart(ColorPickerPart part) {
			if (focusPart_ == part) {
				return;
			}
			focusPart_ = part;
			MarkContentChanged();
		}

		inline void ColorPicker::cycleFocus() {
			switch (focusPart_) {
			case ColorPickerPart::Sv:
				focusPart_ = ColorPickerPart::Hue;
				break;
			case ColorPickerPart::Hue:
				focusPart_ = options_.alpha ? ColorPickerPart::Alpha : ColorPickerPart::Hex;
				break;
			case ColorPickerPart::Alpha:
				focusPart_ = ColorPickerPart::Hex;
				break;
			case ColorPickerPart::Hex:
			default:
				focusPart_ = ColorPickerPart::Sv;
				break;
			}
			MarkContentChanged();
		}

		inline void ColorPicker::OnFocus(bool focused) {
			UIComponent::OnFocus(focused);
			if (focused) {
				if (focusPart_ == ColorPickerPart::None) {
					focusPart_ = ColorPickerPart::Sv;
				}
			}
			else {
				CancelEditing();
				hoverPart_ = ColorPickerPart::None;
				hoverRecent_ = -1;
			}
			MarkContentChanged();
		}

		// ---------------- 指针 ----------------
		inline void ColorPicker::ApplyDrag(D2D1_POINT_2F clientPoint) {
			const D2D1_POINT_2F point = UnscaledPopupPoint(LocalPoint(clientPoint));
			const ChildLayout layout = ComputeLayout();
			switch (dragPart_) {
			case ColorPickerPart::Sv: {
				const float usableWidth = (std::max)(1.0f, (layout.sv.right - layout.sv.left) - 2.0f * kSvThumbRadius);
				const float usableHeight = (std::max)(1.0f, (layout.sv.bottom - layout.sv.top) - 2.0f * kSvThumbRadius);
				hsv_.s = (std::clamp)((point.x - (layout.sv.left + kSvThumbRadius)) / usableWidth, 0.0f, 1.0f);
				hsv_.v = 1.0f - (std::clamp)((point.y - (layout.sv.top + kSvThumbRadius)) / usableHeight, 0.0f, 1.0f);
				ApplyColorFromHsv(false, true);
				break;
			}
			case ColorPickerPart::Hue: {
				const float usableWidth = (std::max)(1.0f, (layout.hue.right - layout.hue.left) - 2.0f * kTrackThumbRadius);
				hsv_.h = 360.0f * (std::clamp)((point.x - (layout.hue.left + kTrackThumbRadius)) / usableWidth, 0.0f, 1.0f);
				ApplyColorFromHsv(false, true);
				break;
			}
			case ColorPickerPart::Alpha: {
				const float usableWidth = (std::max)(1.0f, (layout.alpha.right - layout.alpha.left) - 2.0f * kTrackThumbRadius);
				alpha_ = (std::clamp)((point.x - (layout.alpha.left + kTrackThumbRadius)) / usableWidth, 0.0f, 1.0f);
				ApplyColorFromHsv(false, true);
				break;
			}
			default:
				break;
			}
			MarkContentChanged();
		}

		inline void ColorPicker::OnPointerDown(D2D1_POINT_2F point) {
			if (!enabled_) {
				return;
			}
			if (ContainsPoint(point)) {
				UIComponent::OnPointerDown(point);
				pressedField_ = true;
				pressedPart_ = ColorPickerPart::Field;
				MarkContentChanged();
				return;
			}
			if (!HasOpenPopup()) {
				pressedPart_ = ColorPickerPart::None;
				return;
			}
			const D2D1_POINT_2F localPoint = LocalPoint(point);
			const D2D1_POINT_2F popupPoint = UnscaledPopupPoint(localPoint);
			if (!PointInRect(PopupRect(), popupPoint)) {
				pressedPart_ = ColorPickerPart::None;
				return;
			}
			const ChildLayout layout = ComputeLayout();
			ColorPickerPart part = HitPartLocal(localPoint);
			pressedPart_ = part;
			UIComponent::OnPointerDown(point);
			switch (part) {
			case ColorPickerPart::Preview:
				BeginEditing();
				break;
			case ColorPickerPart::Hex:
				BeginEditing();
				break;
			case ColorPickerPart::Sv:
			case ColorPickerPart::Hue:
			case ColorPickerPart::Alpha:
				focusPart_ = part;
				dragPart_ = part;
				dragActive_ = true;
				ApplyDrag(point);
				break;
			case ColorPickerPart::RecentColor:
				pressedRecent_ = RecentIndexAt(popupPoint);
				focusPart_ = ColorPickerPart::RecentColor;
				break;
			default:
				(void)layout;
				break;
			}
			MarkContentChanged();
		}

		inline void ColorPicker::OnPointerMove(D2D1_POINT_2F point) {
			if (dragActive_ && dragPart_ != ColorPickerPart::None) {
				ApplyDrag(point);
			}
		}

		inline void ColorPicker::OnPointerUp(D2D1_POINT_2F point) {
			UIComponent::OnPointerUp(point);
			if (dragActive_) {
				dragActive_ = false;
				dragPart_ = ColorPickerPart::None;
				ApplyColorFromHsv(true, true);
				pressedPart_ = ColorPickerPart::None;
				MarkContentChanged();
				return;
			}
			if (pressedField_) {
				pressedField_ = false;
				pressedPart_ = ColorPickerPart::None;
				if (HasOpenPopup()) {
					Close();
				}
				else {
					Open();
				}
				return;
			}
			if (HasOpenPopup()) {
				const D2D1_POINT_2F popupPoint = UnscaledPopupPoint(LocalPoint(point));
				if (PointInRect(PopupRect(), popupPoint)) {
					if (pressedPart_ == ColorPickerPart::RecentColor && pressedRecent_ >= 0
						&& PointInRect(RecentColorRect(static_cast<size_t>(pressedRecent_)), popupPoint)) {
						SelectRecent(static_cast<size_t>(pressedRecent_));
					}
				}
				else {
					Close();
				}
			}
			pressedPart_ = ColorPickerPart::None;
			pressedRecent_ = -1;
		}

		inline void ColorPicker::OnPointerHover(D2D1_POINT_2F point) {
			if (!enabled_ || !HasOpenPopup()) {
				return;
			}
			const D2D1_POINT_2F local = LocalPoint(point);
			const D2D1_POINT_2F popupPoint = UnscaledPopupPoint(local);
			ColorPickerPart part = HitPartLocal(local);
			int recentIndex = -1;
			if (part == ColorPickerPart::RecentColor) {
				recentIndex = RecentIndexAt(popupPoint);
				if (recentIndex >= static_cast<int>(recentCount_)) {
					recentIndex = -1;
				}
			}
			if (part == ColorPickerPart::RecentColor) {
				if (recentIndex != hoverRecent_) {
					if (hoverRecent_ >= 0) {
						AnimateSlot(std::format(L"hoverRecent{}", hoverRecent_), 0.0f, 0.10, 0.3, 0.3);
					}
					hoverRecent_ = recentIndex;
					if (recentIndex >= 0) {
						AnimateSlot(std::format(L"hoverRecent{}", recentIndex), 1.0f, 0.10, 0.3, 0.3);
					}
					MarkContentChanged();
				}
				hoverPart_ = part;
				return;
			}
			if (part != hoverPart_) {
				auto target = [](ColorPickerPart value) -> const wchar_t* {
					switch (value) {
					case ColorPickerPart::Sv: return L"hoverSv";
					case ColorPickerPart::Hue: return L"hoverHue";
					case ColorPickerPart::Alpha: return L"hoverAlpha";
					case ColorPickerPart::Hex: return L"hoverHex";
					case ColorPickerPart::Preview: return L"hoverPreview";
					default: return nullptr;
					}
				};
				if (hoverRecent_ >= 0) {
					AnimateSlot(std::format(L"hoverRecent{}", hoverRecent_), 0.0f, 0.10, 0.3, 0.3);
					hoverRecent_ = -1;
				}
				if (const wchar_t* key = target(hoverPart_)) {
					AnimateSlot(key, 0.0f, 0.10, 0.3, 0.3);
				}
				if (const wchar_t* key = target(part)) {
					AnimateSlot(key, 1.0f, 0.10, 0.3, 0.3);
				}
				hoverPart_ = part;
				MarkContentChanged();
			}
		}

		// ---------------- 键盘 ----------------
		inline void ColorPicker::OnKeyDown(WPARAM key, const KeyModifiers& modifiers) {
			if (!enabled_) {
				return;
			}
			if (key == VK_TAB) {
				cycleFocus();
				return;
			}
			if (key == VK_ESCAPE) {
				// Esc 逐级：先取消 hex 编辑，再关闭弹层。
				if (editing_) {
					CancelEditing();
					return;
				}
				if (open_) {
					Close();
				}
				return;
			}
			if (!open_) {
				if (key == VK_RETURN || key == VK_SPACE || (key == VK_DOWN && modifiers.alt)) {
					Open();
				}
				return;
			}
			const float step = modifiers.shift ? 10.0f : 1.0f;
			switch (focusPart_) {
			case ColorPickerPart::Sv: {
				if (key == VK_LEFT) {
					hsv_.s = (std::clamp)(hsv_.s - step / 100.0f, 0.0f, 1.0f);
					ApplyColorFromHsv(false, true);
				}
				else if (key == VK_RIGHT) {
					hsv_.s = (std::clamp)(hsv_.s + step / 100.0f, 0.0f, 1.0f);
					ApplyColorFromHsv(false, true);
				}
				else if (key == VK_UP) {
					hsv_.v = (std::clamp)(hsv_.v + step / 100.0f, 0.0f, 1.0f);
					ApplyColorFromHsv(false, true);
				}
				else if (key == VK_DOWN) {
					hsv_.v = (std::clamp)(hsv_.v - step / 100.0f, 0.0f, 1.0f);
					ApplyColorFromHsv(false, true);
				}
				break;
			}
			case ColorPickerPart::Hue: {
				if (key == VK_LEFT || key == VK_DOWN) {
					hsv_.h = WrapHue(hsv_.h - step);
					ApplyColorFromHsv(false, true);
				}
				else if (key == VK_RIGHT || key == VK_UP) {
					hsv_.h = WrapHue(hsv_.h + step);
					ApplyColorFromHsv(false, true);
				}
				break;
			}
			case ColorPickerPart::Alpha: {
				if (key == VK_LEFT || key == VK_DOWN) {
					alpha_ = (std::clamp)(alpha_ - step / 100.0f, 0.0f, 1.0f);
					ApplyColorFromHsv(false, true);
				}
				else if (key == VK_RIGHT || key == VK_UP) {
					alpha_ = (std::clamp)(alpha_ + step / 100.0f, 0.0f, 1.0f);
					ApplyColorFromHsv(false, true);
				}
				break;
			}
			case ColorPickerPart::Hex: {
				if (key == VK_RETURN) {
					commitHex();
				}
				else if (key == VK_LEFT) {
					editCaret_ = selectAll_ ? 0 : (editCaret_ > 0 ? editCaret_ - 1 : 0);
					selectAll_ = false;
					MarkContentChanged();
				}
				else if (key == VK_RIGHT) {
					editCaret_ = selectAll_ ? hexBuffer_.size() : (std::min)(editCaret_ + 1, hexBuffer_.size());
					selectAll_ = false;
					MarkContentChanged();
				}
				else if (key == VK_HOME) {
					editCaret_ = 0;
					selectAll_ = false;
					MarkContentChanged();
				}
				else if (key == VK_END) {
					editCaret_ = hexBuffer_.size();
					selectAll_ = false;
					MarkContentChanged();
				}
				else if (key == VK_BACK) {
					if (!editing_) {
						BeginEditing();
					}
					if (selectAll_) {
						hexBuffer_.clear();
						editCaret_ = 0;
						selectAll_ = false;
					}
					else if (editCaret_ > 0) {
						hexBuffer_.erase(editCaret_ - 1, 1);
						--editCaret_;
					}
					MarkContentChanged();
				}
				else if (key == VK_DELETE) {
					if (editing_ && !selectAll_ && editCaret_ < hexBuffer_.size()) {
						hexBuffer_.erase(editCaret_, 1);
						MarkContentChanged();
					}
				}
				break;
			}
			default:
				break;
			}
		}

		inline void ColorPicker::OnChar(wchar_t ch) {
			if (!enabled_ || !open_ || focusPart_ != ColorPickerPart::Hex) {
				return;
			}
			const bool hexDigit = (ch >= L'0' && ch <= L'9') || (ch >= L'a' && ch <= L'f') || (ch >= L'A' && ch <= L'F');
			if (!hexDigit && ch != L'#') {
				return;
			}
			if (!editing_) {
				BeginEditing();
			}
			if (selectAll_) {
				hexBuffer_.clear();
				editCaret_ = 0;
				selectAll_ = false;
			}
			if (hexBuffer_.size() >= kMaxHexLength) {
				return;
			}
			hexBuffer_.insert(hexBuffer_.begin() + static_cast<std::ptrdiff_t>(editCaret_), ch);
			++editCaret_;
			MarkContentChanged();
		}

		inline CursorKind ColorPicker::CursorAt(D2D1_POINT_2F point) const {
			const D2D1_POINT_2F local = LocalPoint(point);
			const ColorPickerPart part = HitPartLocal(local);
			switch (part) {
			case ColorPickerPart::Field:
			case ColorPickerPart::Hex:
				return CursorKind::IBeam;
			case ColorPickerPart::Preview:
			case ColorPickerPart::Sv:
			case ColorPickerPart::Hue:
			case ColorPickerPart::Alpha:
			case ColorPickerPart::RecentColor:
				return CursorKind::Hand;
			default:
				return CursorKind::Arrow;
			}
		}

		// ---------------- 绘制 ----------------
		inline void ColorPicker::EnsureUserBrush(ID2D1DeviceContext* context) {
			if (!context) {
				return;
			}
			if (!userBrush_) {
				context->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f), &userBrush_);
			}
		}

		inline void DrawCheckerboardImpl(ID2D1DeviceContext* context, const D2D1_RECT_F& rect,
			float tile, float opacity, const D2D1_COLOR_F& even, const D2D1_COLOR_F& odd) {
			if (!context || rect.right <= rect.left || rect.bottom <= rect.top) {
				return;
			}
			const D2D1_RECT_F clippedBase = rect;
			context->FillRectangle(clippedBase, PrepareSharedBrush(context, SharedBrushSlot::Primary, even, opacity));
			const float size = (std::max)(2.0f, tile);
			const int rows = static_cast<int>(std::ceil((rect.bottom - rect.top) / size));
			const int columns = static_cast<int>(std::ceil((rect.right - rect.left) / size));
			for (int row = 0; row < rows; ++row) {
				for (int column = 0; column < columns; ++column) {
					if (((row + column) & 1) == 0) {
						continue;
					}
					const float x = rect.left + static_cast<float>(column) * size;
					const float y = rect.top + static_cast<float>(row) * size;
					const D2D1_RECT_F cell = D2D1::RectF(x, y,
						(std::min)(x + size, rect.right), (std::min)(y + size, rect.bottom));
					context->FillRectangle(cell, PrepareSharedBrush(context, SharedBrushSlot::Secondary, odd, opacity));
				}
			}
		}

		inline void ColorPicker::DrawCheckerboard(ID2D1DeviceContext* context, const D2D1_RECT_F& rect,
			float tile, float opacity) {
			DrawCheckerboardImpl(context, rect, tile, opacity, tokens_.muted, tokens_.background);
		}

		inline void ColorPicker::DrawUserColor(ID2D1DeviceContext* context, const D2D1_RECT_F& rect,
			float radius, const D2D1_COLOR_F& value) {
			if (!context || rect.right <= rect.left || rect.bottom <= rect.top) {
				return;
			}
			EnsureUserBrush(context);
			if (!userBrush_) {
				return;
			}
			// 用户颜色不走 ResolveThemeColor：否则恰好等于某个 token 的颜色
			// （如纯白/纯黑）会被主题重映射成别的颜色。
			userBrush_->SetColor(value);
			context->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), userBrush_.Get());
		}

		inline void ColorPicker::DrawSwatch(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, float radius) {
			if (!context || rect.right <= rect.left || rect.bottom <= rect.top) {
				return;
			}
			DrawCheckerboard(context, rect, 8.0f, 1.0f);
			DrawUserColor(context, rect, radius, color.Get());
			context->DrawRoundedRectangle(D2D1::RoundedRect(rect, radius, radius),
				PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.border, 1.0f), 1.0f);
		}

		inline void ColorPicker::DrawThumb(ID2D1DeviceContext* context, D2D1_POINT_2F center, float radius,
			const D2D1_COLOR_F& fill, const D2D1_COLOR_F& ring, float extra) {
			if (!context) {
				return;
			}
			context->FillEllipse(D2D1::Ellipse(center, radius, radius),
				PrepareSharedBrush(context, SharedBrushSlot::Primary, fill, 1.0f));
			context->DrawEllipse(D2D1::Ellipse(center, radius, radius),
				PrepareSharedBrush(context, SharedBrushSlot::Secondary, ring, 1.0f), 1.4f + extra);
		}

		inline void ColorPicker::DrawCachedText(ID2D1DeviceContext* context, IDWriteTextFormat* format,
			TextCache& cache, const std::wstring& text, const D2D1_RECT_F& rect,
			const D2D1_COLOR_F& color, HorizontalAlign align) {
			if (!context || !format || rect.right <= rect.left || rect.bottom <= rect.top) {
				return;
			}
			const D2D1_SIZE_F size = D2D1::SizeF((std::max)(1.0f, rect.right - rect.left),
				(std::max)(1.0f, rect.bottom - rect.top));
			if (!cache.layout || cache.text != text
				|| cache.size.width != size.width || cache.size.height != size.height) {
				TextStyle style = CaptureTextStyle(format, color);
				style.horizontalAlign = align;
				style.verticalAlign = VerticalAlign::Center;
				cache.layout = CreateStyledTextLayout(dwriteFactory_.Get(), format, text,
					size.width, size.height, &style);
				cache.text = text;
				cache.size = size;
			}
			if (cache.layout) {
				context->DrawTextLayout(D2D1::Point2F(rect.left, rect.top), cache.layout.Get(),
					PrepareSharedBrush(context, SharedBrushSlot::Tertiary, color), D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}
		}

		inline void ColorPicker::DrawCaret(ID2D1DeviceContext* context, const D2D1_RECT_F& textRect,
			const D2D1_COLOR_F& color) {
			if (!dwriteFactory_ || !format_) {
				return;
			}
			const size_t caret = (std::min)(editCaret_, hexBuffer_.size());
			const std::wstring prefix = hexBuffer_.substr(0, caret);
			TextStyle style = CaptureTextStyle(format_.Get(), color);
			style.horizontalAlign = HorizontalAlign::Left;
			style.verticalAlign = VerticalAlign::Center;
			const DWRITE_TEXT_METRICS metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(),
				prefix, &style, DWRITE_WORD_WRAPPING_NO_WRAP);
			const float centerY = (textRect.top + textRect.bottom) * 0.5f;
			const float x = (std::clamp)(textRect.left + metrics.width, textRect.left,
				(std::max)(textRect.left, textRect.right - 1.0f));
			context->DrawLine(D2D1::Point2F(x, centerY - 9.0f), D2D1::Point2F(x, centerY + 9.0f),
				PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.foreground), 1.0f);
		}

		inline void ColorPicker::DrawFocusRing(ID2D1DeviceContext* context, const D2D1_RECT_F& rect,
			float radius, ColorPickerPart part) {
			if (!context || !focused_ || focusPart_ != part) {
				return;
			}
			const float focus = (std::clamp)(FocusProgress(), 0.0f, 1.0f);
			if (focus <= 0.01f) {
				return;
			}
			const D2D1_RECT_F ring = D2D1::RectF(rect.left - 2.0f, rect.top - 2.0f,
				rect.right + 2.0f, rect.bottom + 2.0f);
			context->DrawRoundedRectangle(D2D1::RoundedRect(ring, radius + 2.0f, radius + 2.0f),
				PrepareSharedBrush(context, SharedBrushSlot::Tertiary, tokens_.ring, 0.35f + 0.65f * focus),
				1.5f);
		}

		inline void ColorPicker::DrawField(ID2D1DeviceContext* context) {
			const D2D1_RECT_F field = bounds_;
			context->FillRoundedRectangle(D2D1::RoundedRect(field, kRadius, kRadius),
				PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.background));
			const D2D1_RECT_F swatch = FieldSwatchRect();
			DrawCheckerboard(context, swatch, 6.0f, 1.0f);
			DrawUserColor(context, swatch, 4.0f, color.Get());
			context->DrawRoundedRectangle(D2D1::RoundedRect(swatch, 4.0f, 4.0f),
				PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.border), 1.0f);

			const D2D1_RECT_F textRect = D2D1::RectF(swatch.right + 8.0f, field.top,
				field.right - 26.0f, field.bottom);
			DrawCachedText(context, format_.Get(), fieldText_, FieldText(), textRect,
				tokens_.foreground, HorizontalAlign::Left);

			const D2D1_POINT_2F center = D2D1::Point2F(field.right - 14.0f, (field.top + field.bottom) * 0.5f);
			ID2D1SolidColorBrush* chevron = PrepareSharedBrush(context, SharedBrushSlot::Secondary,
				tokens_.mutedForeground, 0.9f);
			context->DrawLine(D2D1::Point2F(center.x - 4.5f, center.y - 2.0f),
				D2D1::Point2F(center.x, center.y + 2.5f), chevron, 1.3f);
			context->DrawLine(D2D1::Point2F(center.x, center.y + 2.5f),
				D2D1::Point2F(center.x + 4.5f, center.y - 2.0f), chevron, 1.3f);

			context->DrawRoundedRectangle(D2D1::RoundedRect(field, kRadius, kRadius),
				PrepareSharedBrush(context, SharedBrushSlot::Tertiary, tokens_.border, 1.0f), 1.0f);
			const float focus = (std::clamp)(FocusProgress(), 0.0f, 1.0f);
			if (focus > 0.01f) {
				const D2D1_RECT_F ring = D2D1::RectF(field.left - 1.0f, field.top - 1.0f,
					field.right + 1.0f, field.bottom + 1.0f);
				context->DrawRoundedRectangle(D2D1::RoundedRect(ring, kRadius + 1.0f, kRadius + 1.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.ring, focus), 1.5f);
			}
		}

		inline ComPtr<ID2D1LinearGradientBrush> MakeLinearGradientBrush(ID2D1DeviceContext* context,
			D2D1_POINT_2F start, D2D1_POINT_2F end, std::span<const D2D1_GRADIENT_STOP> stops) {
			if (!context || stops.empty()) {
				return {};
			}
			ComPtr<ID2D1GradientStopCollection> collection;
			if (FAILED(context->CreateGradientStopCollection(stops.data(), static_cast<UINT32>(stops.size()),
				D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, &collection)) || !collection) {
				return {};
			}
			ComPtr<ID2D1LinearGradientBrush> brush;
			if (FAILED(context->CreateLinearGradientBrush(
				D2D1::LinearGradientBrushProperties(start, end), collection.Get(), &brush)) || !brush) {
				return {};
			}
			return brush;
		}

		inline void ColorPicker::EnsureGradients(ID2D1DeviceContext* context, const ChildLayout& layout) {
			if (!context) {
				return;
			}
			EnsureUserBrush(context);
			const bool svRectChanged = std::fabs(gradientSv_.left - layout.sv.left) > 0.01f
				|| std::fabs(gradientSv_.top - layout.sv.top) > 0.01f
				|| std::fabs(gradientSv_.right - layout.sv.right) > 0.01f
				|| std::fabs(gradientSv_.bottom - layout.sv.bottom) > 0.01f;
			const bool hueChanged = std::fabs(gradientHue_ - hsv_.h) > 0.001f;
			if (svRectChanged || hueChanged || !svSaturationBrush_ || !hueBrush_ || !svValueBrush_) {
				const D2D1_GRADIENT_STOP saturationStops[2] = {
					{ 0.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f) },
					{ 1.0f, HsvToRgb(HsvColor{ hsv_.h, 1.0f, 1.0f }, 1.0f) },
				};
				svSaturationBrush_ = MakeLinearGradientBrush(context,
					D2D1::Point2F(layout.sv.left, layout.sv.top),
					D2D1::Point2F(layout.sv.right, layout.sv.top), saturationStops);
				const D2D1_GRADIENT_STOP valueStops[2] = {
					{ 0.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) },
					{ 1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f) },
				};
				svValueBrush_ = MakeLinearGradientBrush(context,
					D2D1::Point2F(layout.sv.left, layout.sv.top),
					D2D1::Point2F(layout.sv.left, layout.sv.bottom), valueStops);
				D2D1_GRADIENT_STOP hueStops[7]{};
				for (int index = 0; index < 7; ++index) {
					hueStops[index].position = static_cast<float>(index) / 6.0f;
					hueStops[index].color = HsvToRgb(HsvColor{ 60.0f * static_cast<float>(index), 1.0f, 1.0f }, 1.0f);
				}
				hueBrush_ = MakeLinearGradientBrush(context,
					D2D1::Point2F(layout.hue.left, layout.hue.top),
					D2D1::Point2F(layout.hue.right, layout.hue.top), hueStops);
				gradientSv_ = layout.sv;
				gradientHue_ = hsv_.h;
			}
			if (!hueBrush_ || std::fabs(gradientHueRect_.left - layout.hue.left) > 0.01f) {
				D2D1_GRADIENT_STOP hueStops[7]{};
				for (int index = 0; index < 7; ++index) {
					hueStops[index].position = static_cast<float>(index) / 6.0f;
					hueStops[index].color = HsvToRgb(HsvColor{ 60.0f * static_cast<float>(index), 1.0f, 1.0f }, 1.0f);
				}
				hueBrush_ = MakeLinearGradientBrush(context,
					D2D1::Point2F(layout.hue.left, layout.hue.top),
					D2D1::Point2F(layout.hue.right, layout.hue.top), hueStops);
				gradientHueRect_ = layout.hue;
			}
			if (options_.alpha) {
				const D2D1_COLOR_F rgb = HsvToRgb(HsvColor{ hsv_.h, hsv_.s, hsv_.v }, 1.0f);
				const bool alphaChanged = std::fabs(gradientAlphaRect_.left - layout.alpha.left) > 0.01f
					|| std::fabs(gradientAlphaRect_.right - layout.alpha.right) > 0.01f
					|| !ColorEqualValue(gradientAlphaColor_, rgb)
					|| !alphaBrush_;
				if (alphaChanged) {
					D2D1_GRADIENT_STOP alphaStops[2] = {
						{ 0.0f, D2D1::ColorF(rgb.r, rgb.g, rgb.b, 0.0f) },
						{ 1.0f, D2D1::ColorF(rgb.r, rgb.g, rgb.b, 1.0f) },
					};
					alphaBrush_ = MakeLinearGradientBrush(context,
						D2D1::Point2F(layout.alpha.left, layout.alpha.top),
						D2D1::Point2F(layout.alpha.right, layout.alpha.top), alphaStops);
					gradientAlphaRect_ = layout.alpha;
					gradientAlphaColor_ = rgb;
				}
			}
		}

		inline void ColorPicker::DrawPopup(ID2D1DeviceContext* context) {
			const float opacity = PopupOpacity();
			if (opacity <= 0.001f) {
				return;
			}
			const ChildLayout layout = ComputeLayout();
			const float scale = PopupScale();
			const D2D1_POINT_2F anchor{ layout.popup.left, layout.popup.top };
			EnsureGradients(context, layout);

			D2D1_MATRIX_3X2_F previousTransform{};
			context->GetTransform(&previousTransform);
			context->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale, anchor) * previousTransform);

			// 阴影（md 语义用 border 低透明度近似）+ 表面。
			context->FillRoundedRectangle(
				D2D1::RoundedRect(D2D1::RectF(layout.popup.left, layout.popup.top + 2.0f,
					layout.popup.right, layout.popup.bottom + 2.0f), kPopupRadius, kPopupRadius),
				PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.border, 0.35f * opacity));
			context->FillRoundedRectangle(D2D1::RoundedRect(layout.popup, kPopupRadius, kPopupRadius),
				PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.popover, opacity));
			context->DrawRoundedRectangle(D2D1::RoundedRect(layout.popup, kPopupRadius, kPopupRadius),
				PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.border, opacity), 1.0f);

			// 预览色块 + 读数。
			DrawCheckerboard(context, layout.previewSwatch, 8.0f, opacity);
			DrawUserColor(context, layout.previewSwatch, 4.0f,
				D2D1::ColorF(color.Get().r, color.Get().g, color.Get().b, color.Get().a * opacity));
			context->DrawRoundedRectangle(D2D1::RoundedRect(layout.previewSwatch, 4.0f, 4.0f),
				PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.border, opacity), 1.0f);
			DrawCachedText(context, smallFormat_.Get(), readoutText_, ReadoutText(), layout.readout,
				tokens_.mutedForeground, HorizontalAlign::Left);

			// SV 面板：饱和度（水平）+ 明度（垂直）。
			if (svSaturationBrush_) {
				context->FillRoundedRectangle(D2D1::RoundedRect(layout.sv, 6.0f, 6.0f), svSaturationBrush_.Get());
			}
			if (svValueBrush_) {
				context->FillRoundedRectangle(D2D1::RoundedRect(layout.sv, 6.0f, 6.0f), svValueBrush_.Get());
			}
			context->DrawRoundedRectangle(D2D1::RoundedRect(layout.sv, 6.0f, 6.0f),
				PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.border, opacity), 1.0f);
			const float svHover = (std::clamp)(AnimationSlotValue(L"hoverSv", 0.0f), 0.0f, 1.0f);
			DrawThumb(context, SvThumbCenter(), kSvThumbRadius, tokens_.background, tokens_.foreground,
				0.6f * svHover);

			// 色相滑块。
			if (hueBrush_) {
				context->FillRoundedRectangle(D2D1::RoundedRect(layout.hue, 6.0f, 6.0f), hueBrush_.Get());
			}
			context->DrawRoundedRectangle(D2D1::RoundedRect(layout.hue, 6.0f, 6.0f),
				PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.border, opacity), 1.0f);
			const float hueHover = (std::clamp)(AnimationSlotValue(L"hoverHue", 0.0f), 0.0f, 1.0f);
			DrawThumb(context, HueThumbCenter(), kTrackThumbRadius, tokens_.foreground, tokens_.background,
				0.6f * hueHover);

			// alpha 滑块（棋盘格 + 该色透明→不透明渐变）。
			if (options_.alpha) {
				DrawCheckerboard(context, layout.alpha, 6.0f, opacity);
				if (alphaBrush_) {
					context->FillRoundedRectangle(D2D1::RoundedRect(layout.alpha, 6.0f, 6.0f), alphaBrush_.Get());
				}
				context->DrawRoundedRectangle(D2D1::RoundedRect(layout.alpha, 6.0f, 6.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.border, opacity), 1.0f);
				const float alphaHover = (std::clamp)(AnimationSlotValue(L"hoverAlpha", 0.0f), 0.0f, 1.0f);
				DrawThumb(context, AlphaThumbCenter(), kTrackThumbRadius, tokens_.foreground, tokens_.background,
					0.6f * alphaHover);
			}

			// hex 输入框。
			context->FillRoundedRectangle(D2D1::RoundedRect(layout.hex, kRadius, kRadius),
				PrepareSharedBrush(context, SharedBrushSlot::Primary, tokens_.background, opacity));
			const bool hexFocused = focusPart_ == ColorPickerPart::Hex;
			context->DrawRoundedRectangle(D2D1::RoundedRect(layout.hex, kRadius, kRadius),
				PrepareSharedBrush(context, SharedBrushSlot::Secondary,
					hexFocused ? tokens_.ring : tokens_.input, opacity), hexFocused ? 1.5f : 1.0f);
			const D2D1_RECT_F hexTextRect = D2D1::RectF(layout.hex.left + 10.0f, layout.hex.top,
				layout.hex.right - 10.0f, layout.hex.bottom);
			DrawCachedText(context, format_.Get(), hexText_, HexDisplayText(), hexTextRect,
				tokens_.foreground, HorizontalAlign::Left);
			if (editing_ && focused_ && hexFocused) {
				DrawCaret(context, hexTextRect, tokens_.foreground);
			}

			// 最近使用色。
			if (options_.showRecent) {
				for (size_t index = 0; index < kRecentCapacity; ++index) {
					const D2D1_RECT_F cell = RecentColorRect(index);
					const bool hasColor = index < recentCount_;
					if (hasColor) {
						DrawCheckerboard(context, cell, 6.0f, opacity);
						DrawUserColor(context, cell, 4.0f,
							D2D1::ColorF(recent_[index].r, recent_[index].g, recent_[index].b,
								recent_[index].a * opacity));
						context->DrawRoundedRectangle(D2D1::RoundedRect(cell, 4.0f, 4.0f),
							PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.border, opacity), 1.0f);
					}
					else {
						context->DrawRoundedRectangle(D2D1::RoundedRect(cell, 4.0f, 4.0f),
							PrepareSharedBrush(context, SharedBrushSlot::Secondary, tokens_.border,
								0.45f * opacity), 1.0f);
					}
					const float hover = (std::clamp)(AnimationSlotValue(
						std::format(L"hoverRecent{}", index), 0.0f), 0.0f, 1.0f);
					if (hover > 0.01f) {
						const D2D1_RECT_F ring = D2D1::RectF(cell.left - 2.0f, cell.top - 2.0f,
							cell.right + 2.0f, cell.bottom + 2.0f);
						context->DrawRoundedRectangle(D2D1::RoundedRect(ring, 6.0f, 6.0f),
							PrepareSharedBrush(context, SharedBrushSlot::Tertiary, tokens_.ring, hover * opacity), 1.5f);
					}
				}
			}

			// 焦点环（只在对应分区聚焦时画）。
			DrawFocusRing(context, layout.sv, 6.0f, ColorPickerPart::Sv);
			DrawFocusRing(context, layout.hue, 6.0f, ColorPickerPart::Hue);
			if (options_.alpha) {
				DrawFocusRing(context, layout.alpha, 6.0f, ColorPickerPart::Alpha);
			}
			DrawFocusRing(context, layout.hex, kRadius, ColorPickerPart::Hex);
			DrawFocusRing(context, layout.previewSwatch, 4.0f, ColorPickerPart::Preview);

			context->SetTransform(previousTransform);
		}

		inline void ColorPicker::Render(ID2D1DeviceContext* context) {
			if (!context) {
				return;
			}
			if (bounds_.right - bounds_.left <= 1.0f || bounds_.bottom - bounds_.top <= 1.0f) {
				return;
			}
			DrawField(context);
			if (open_ || openAnimation_.Value() > 0.001f) {
				DrawPopup(context);
			}
		}

	} // namespace detail
} // namespace fusion::ui