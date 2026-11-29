#ifndef FUSION_UI_COMPONENTS_DATA_TEXT_LAYOUT_CACHE_HPP
#define FUSION_UI_COMPONENTS_DATA_TEXT_LAYOUT_CACHE_HPP
#include <d2d1_1helper.h>

// 文本 layout 缓存（控件共用，避免同帧悬垂）。

#include "fusion/ui/components/data/common.hpp"
#include "fusion/ui/theme/theme_color_map.hpp"

namespace fusion::ui {
	namespace detail {

		class TextLayoutCache {
		public:
			IDWriteTextLayout* GetOrCreate(
				IDWriteFactory* factory,
				IDWriteTextFormat* format,
				std::wstring_view text,
				float width,
				float height,
				const TextStyle* style = nullptr,
				std::span<const StyledTextRange> ranges = {},
				DWRITE_WORD_WRAPPING wrapping = DWRITE_WORD_WRAPPING_NO_WRAP) {
				const float effectiveWidth = (std::max)(1.0f, width);
				const float effectiveHeight = (std::max)(1.0f, height);
				const bool hasStyle = style != nullptr;
				if (dirty_) {
					entries_.clear();
					dirty_ = false;
				}
				for (auto& entry : entries_) {
					if (entry.factory == factory && entry.format == format && entry.text == text
						&& NearlyEqual(entry.width, effectiveWidth) && NearlyEqual(entry.height, effectiveHeight)
						&& entry.wrapping == wrapping && entry.hasStyle == hasStyle
						&& (!hasStyle || TextStyleEqual(entry.style, *style))
						&& StyledRangesEqual(entry.ranges, ranges)) {
						entry.tick = ++clock_;
						return entry.layout.Get();
					}
				}

				Entry entry;
				entry.factory = factory;
				entry.format = format;
				entry.text.assign(text.begin(), text.end());
				entry.width = effectiveWidth;
				entry.height = effectiveHeight;
				entry.wrapping = wrapping;
				entry.hasStyle = hasStyle;
				if (hasStyle) {
					entry.style = *style;
				}
				entry.ranges.assign(ranges.begin(), ranges.end());
				entry.layout = CreateStyledTextLayout(factory, format, entry.text, effectiveWidth, effectiveHeight, hasStyle ? &entry.style : nullptr, entry.ranges);
				if (entry.layout) {
					entry.layout->SetWordWrapping(wrapping);
				}
				entry.tick = ++clock_;
				entries_.push_back(std::move(entry));
				if (entries_.size() > kCapacity) {
					auto oldest = std::min_element(entries_.begin(), entries_.end(),
						[](const Entry& a, const Entry& b) { return a.tick < b.tick; });
					entries_.erase(oldest);
				}
				return entries_.back().layout.Get();
			}

			void Invalidate() {
				dirty_ = true;
			}

		private:
			struct Entry {
				ComPtr<IDWriteTextLayout> layout;
				std::wstring text;
				std::vector<StyledTextRange> ranges;
				TextStyle style{};
				IDWriteFactory* factory = nullptr;
				IDWriteTextFormat* format = nullptr;
				float width = 0.0f;
				float height = 0.0f;
				DWRITE_WORD_WRAPPING wrapping = DWRITE_WORD_WRAPPING_NO_WRAP;
				bool hasStyle = false;
				uint64_t tick = 0;
			};

			static constexpr size_t kCapacity = 4;
			std::vector<Entry> entries_;
			uint64_t clock_ = 0;
			bool dirty_ = false;
		};

		struct ScrollbarState {
			ScrollOrientation orientation = ScrollOrientation::Vertical;
			D2D1_RECT_F viewport{ D2D1::RectF() };
			float contentExtent = 0.0f;
			float offset = 0.0f;
			float inset = 10.0f;
			float edgePadding = 2.0f;
			float baseThickness = 8.0f;
			float hoverThickness = 8.0f;
			float minThumbExtent = 24.0f;
			bool hovered = false;
			bool dragging = false;

			float ViewportExtent() const {
				return orientation == ScrollOrientation::Vertical ? (std::max)(1.0f, viewport.bottom - viewport.top) : (std::max)(1.0f, viewport.right - viewport.left);
			}

			float MaxOffset() const {
				return (std::max)(0.0f, contentExtent - ViewportExtent());
			}

			bool Visible() const {
				return MaxOffset() > 0.5f;
			}

			float Thickness() const {
				return dragging || hovered ? hoverThickness : baseThickness;
			}

			D2D1_RECT_F TrackBounds() const {
				const float thickness = Thickness();
				if (orientation == ScrollOrientation::Vertical) {
					const float right = viewport.right - edgePadding;
					return D2D1::RectF(right - thickness, viewport.top + inset, right, viewport.bottom - inset);
				}
				const float bottom = viewport.bottom - edgePadding;
				return D2D1::RectF(viewport.left + inset, bottom - thickness, viewport.right - inset, bottom);
			}

			D2D1_RECT_F ThumbBounds() const {
				const auto track = TrackBounds();
				const float trackExtent = orientation == ScrollOrientation::Vertical ? (std::max)(1.0f, track.bottom - track.top) : (std::max)(1.0f, track.right - track.left);
				const float viewportExtent = ViewportExtent();
				const float effectiveContent = (std::max)(contentExtent, viewportExtent);
				const float thumbExtent = (std::max)(minThumbExtent, trackExtent * (viewportExtent / effectiveContent));
				const float maxOffset = MaxOffset();
				const float normalized = maxOffset <= 0.0f ? 0.0f : (std::clamp)(offset / maxOffset, 0.0f, 1.0f);
				if (orientation == ScrollOrientation::Vertical) {
					const float thumbTop = track.top + (trackExtent - thumbExtent) * normalized;
					return D2D1::RectF(track.left, thumbTop, track.right, thumbTop + thumbExtent);
				}
				const float thumbLeft = track.left + (trackExtent - thumbExtent) * normalized;
				return D2D1::RectF(thumbLeft, track.top, thumbLeft + thumbExtent, track.bottom);
			}

			bool HitTrack(D2D1_POINT_2F point) const {
				return Visible() && UIComponent::PointInRect(TrackBounds(), point);
			}

			bool HitThumb(D2D1_POINT_2F point) const {
				return Visible() && UIComponent::PointInRect(ThumbBounds(), point);
			}
		};

		inline float ScrollbarOffsetForPointer(const ScrollbarState& state, float axisPoint) {
			const auto track = state.TrackBounds();
			const auto thumb = state.ThumbBounds();
			const float maxOffset = state.MaxOffset();
			if (maxOffset <= 0.0f) {
				return 0.0f;
			}
			const float trackStart = state.orientation == ScrollOrientation::Vertical ? track.top : track.left;
			const float trackEnd = state.orientation == ScrollOrientation::Vertical ? track.bottom : track.right;
			const float thumbExtent = state.orientation == ScrollOrientation::Vertical ? (thumb.bottom - thumb.top) : (thumb.right - thumb.left);
			const float usableExtent = (std::max)(1.0f, (trackEnd - trackStart) - thumbExtent);
			const float thumbStart = (std::clamp)(axisPoint - thumbExtent * 0.5f, trackStart, trackEnd - thumbExtent);
			return ((thumbStart - trackStart) / usableExtent) * maxOffset;
		}

		enum class SharedBrushSlot {
			Primary = 0,
			Secondary = 1,
			Tertiary = 2,
		};

		inline std::array<ComPtr<ID2D1SolidColorBrush>, 3>& SharedBrushPool() {
			static std::array<ComPtr<ID2D1SolidColorBrush>, 3> brushes;
			return brushes;
		}

		inline void EnsureSharedBrushPool(ID2D1DeviceContext* context) {
			if (!context) {
				return;
			}
			auto& brushes = SharedBrushPool();
			for (auto& brush : brushes) {
				if (!brush) {
					context->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f), &brush);
				}
			}
		}

		inline D2D1_COLOR_F ApplyBrushOpacity(D2D1_COLOR_F color, float opacity) {
			color.a *= (std::clamp)(opacity, 0.0f, 1.0f);
			return color;
		}

		inline ID2D1SolidColorBrush* PrepareSharedBrush(ID2D1DeviceContext* context, SharedBrushSlot slot, const D2D1_COLOR_F& color, float opacity = 1.0f) {
			if (!context) {
				return nullptr;
			}
			EnsureSharedBrushPool(context);
			auto& brush = SharedBrushPool()[static_cast<size_t>(slot)];
			if (!brush) {
				return nullptr;
			}
			brush->SetOpacity(1.0f);
			// R19：绘制期把"构造期 token 颜色"映射成当前生效主题的同角色颜色，
			// 纯颜色切换不需要重建控件/重排；子树作用域由宿主在绘制前设置 active。
			brush->SetColor(ApplyBrushOpacity(::fusion::ui::facade::ResolveThemeColor(color), opacity));
			return brush.Get();
		}

		inline void DrawRadixScrollbar(ID2D1DeviceContext* context, const ScrollbarState& state, ID2D1SolidColorBrush* thumbSource, ID2D1SolidColorBrush* trackSource, float visibility = 1.0f) {
			if (!context || !state.Visible() || !thumbSource || !trackSource || visibility <= 0.001f) {
				return;
			}
			const auto track = state.TrackBounds();
			auto thumb = state.ThumbBounds();
			const auto trackColor = trackSource->GetColor();
			const auto thumbColor = thumbSource->GetColor();
			const float trackOpacity = (state.dragging ? 0.22f : (state.hovered ? 0.18f : 0.14f)) * visibility;
			const float thumbOpacity = (state.dragging ? 0.84f : (state.hovered ? 0.74f : 0.62f)) * visibility;
			if (state.orientation == ScrollOrientation::Vertical) {
				thumb.left += 0.5f;
				thumb.right -= 0.5f;
			}
			else {
				thumb.top += 0.5f;
				thumb.bottom -= 0.5f;
			}
			const auto roundedRect = [](const D2D1_RECT_F& rect) {
				const float width = (std::max)(0.0f, rect.right - rect.left);
				const float height = (std::max)(0.0f, rect.bottom - rect.top);
				const float radius = (std::max)(1.0f, (std::min)(width, height) * 0.5f);
				return D2D1::RoundedRect(rect, radius, radius);
				};
			auto* trackBrush = PrepareSharedBrush(context, SharedBrushSlot::Primary, trackColor, trackOpacity);
			auto* thumbBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, thumbColor, thumbOpacity);
			if (!trackBrush || !thumbBrush) {
				return;
			}
			context->FillRoundedRectangle(roundedRect(track), trackBrush);
			context->FillRoundedRectangle(roundedRect(thumb), thumbBrush);
		}

		inline void RenderStandardScrollbar(ID2D1DeviceContext* context, const ScrollbarState& state, const D2D1_COLOR_F& thumbColor, const D2D1_COLOR_F& trackColor, float visibility = 1.0f) {
			if (!context || visibility <= 0.001f || !state.Visible()) {
				return;
			}
			auto* thumbBrush = PrepareSharedBrush(context, SharedBrushSlot::Primary, thumbColor);
			auto* trackBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, trackColor);
			DrawRadixScrollbar(context, state, thumbBrush, trackBrush, visibility);
		}

		inline D2D1_RECT_F InflateRect(const D2D1_RECT_F& rect, float inset) {
			return D2D1::RectF(rect.left + inset, rect.top + inset, rect.right - inset, rect.bottom - inset);
		}

		inline float MeasureTextWidth(IDWriteFactory* factory, IDWriteTextFormat* format, std::wstring_view text) {
			if (!factory || !format || text.empty()) {
				return 0.0f;
			}
			ComPtr<IDWriteTextLayout> layout;
			if (FAILED(factory->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), format, 4096.0f, 4096.0f, &layout)) || !layout) {
				return 0.0f;
			}
			DWRITE_TEXT_METRICS metrics{};
			layout->GetMetrics(&metrics);
			return metrics.widthIncludingTrailingWhitespace;
		}

		inline ComPtr<IDWriteTextLayout> CreateTextLayout(IDWriteFactory* factory, IDWriteTextFormat* format, std::wstring_view text, float width, float height) {
			if (!factory || !format) {
				return nullptr;
			}
			ComPtr<IDWriteTextLayout> layout;
			if (FAILED(factory->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), format, (std::max)(width, 1.0f), (std::max)(height, 1.0f), &layout))) {
				return nullptr;
			}
			return layout;
		}

		// format 实际解析出的 family（回退链首选不存在时，这里已经不是 spec.families[0]）。
		inline std::wstring FormatFamilyName(IDWriteTextFormat* format) {
			if (!format) {
				return {};   // 取不到 family：留空由调用方回退（R19：组件源码不硬编码字体名）
			}
			const UINT32 length = format->GetFontFamilyNameLength();
			std::wstring family(length + 1, L'\0');
			if (length > 0) {
				format->GetFontFamilyName(family.data(), length + 1);
				family.resize(length);
				return family;
			}
			return {};   // 取不到 family：留空由调用方回退（R19：组件源码不硬编码字体名）
		}

		inline TextStyle CaptureTextStyle(IDWriteTextFormat* format, ID2D1SolidColorBrush* brush) {
			TextStyle style;
			if (format) {
				UINT32 length = format->GetFontFamilyNameLength();
				std::wstring family(length + 1, L'\0');
				if (length > 0) {
					format->GetFontFamilyName(family.data(), length + 1);
					family.resize(length);
				}
				else {
					// 取不到 family 时留空：ApplyTextStyleToLayout 会回退到
					// TextStyle.fontFamily / FontSpec，不再在这里硬编码字体名（R19）。
					family.clear();
				}
				style.font.families = { family };
				style.font.size = format->GetFontSize();
				style.font.weight = format->GetFontWeight();
				style.font.style = format->GetFontStyle();
				style.font.stretch = format->GetFontStretch();
				UINT32 localeLength = format->GetLocaleNameLength();
				style.locale.resize(localeLength + 1);
				if (localeLength > 0) {
					format->GetLocaleName(style.locale.data(), localeLength + 1);
					style.locale.resize(localeLength);
				}
				else {
					style.locale = L"en-us";
				}
				style.SyncFontToLegacyMirror();
			}
			if (brush) {
				style.color = brush->GetColor();
			}
			return style;
		}

		inline TextStyle CaptureTextStyle(IDWriteTextFormat* format, const D2D1_COLOR_F& color) {
			TextStyle style = CaptureTextStyle(format, static_cast<ID2D1SolidColorBrush*>(nullptr));
			style.color = color;
			return style;
		}

		// R16：facade 的 font 属性初值（family/weight/style/stretch/size）。
		inline FontSpec CaptureFontSpec(IDWriteTextFormat* format) {
			return CaptureTextStyle(format, static_cast<ID2D1SolidColorBrush*>(nullptr)).font;
		}

		inline void ApplyTextStyleToLayout(IDWriteTextLayout* layout, const TextStyle& style, const DWRITE_TEXT_RANGE& range) {
			if (!layout) {
				return;
			}
			// R16：字体不再由渲染路径 CreateTextFormat；family/size/weight 全部落到
			// layout 的 run 区间上（同一段落内混排多字体也走这里）。
			const std::wstring& family = !style.font.families.empty() ? style.font.families.front() : style.fontFamily;
			const float size = style.font.size > 0.0f ? style.font.size : style.fontSize;
			const DWRITE_FONT_WEIGHT weight = style.font.weight != DWRITE_FONT_WEIGHT_NORMAL ? style.font.weight : style.weight;
			const DWRITE_FONT_STYLE fontStyle = style.font.style != DWRITE_FONT_STYLE_NORMAL ? style.font.style : style.style;
			const DWRITE_FONT_STRETCH stretch = style.font.stretch != DWRITE_FONT_STRETCH_NORMAL ? style.font.stretch : style.stretch;
			if (!family.empty()) {
				layout->SetFontFamilyName(family.c_str(), range);
			}
			layout->SetFontSize(size, range);
			layout->SetFontWeight(weight, range);
			layout->SetFontStyle(fontStyle, range);
			layout->SetFontStretch(stretch, range);
			layout->SetUnderline(style.underline, range);
			layout->SetStrikethrough(style.strikethrough, range);
			if (range.startPosition == 0) {
				switch (style.horizontalAlign) {
				case HorizontalAlign::Left:
					layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
					break;
				case HorizontalAlign::Right:
					layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
					break;
				default:
					layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
					break;
				}
				switch (style.verticalAlign) {
				case VerticalAlign::Top:
					layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
					break;
				case VerticalAlign::Bottom:
					layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_FAR);
					break;
				default:
					layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
					break;
				}
			}
		}

		inline ComPtr<IDWriteTextLayout> CreateStyledTextLayout(
			IDWriteFactory* factory,
			IDWriteTextFormat* fallbackFormat,
			std::wstring_view text,
			float width,
			float height,
			const TextStyle* baseStyle,
			std::span<const StyledTextRange> ranges) {
			// R16：这里**不再** CreateTextFormat。fallbackFormat 必须已由
			// FontRegistry 解析并缓存；style/run 的字体差异全部用 layout 的
			// SetFontFamilyName/SetFontSize/SetFontWeight 区间设置。
			auto layout = CreateTextLayout(factory, fallbackFormat, text, width, height);
			if (!layout) {
				return nullptr;
			}
			if (baseStyle) {
				ApplyTextStyleToLayout(layout.Get(), *baseStyle, DWRITE_TEXT_RANGE{ 0, static_cast<UINT32>(text.size()) });
			}
			for (const auto& range : ranges) {
				if (range.length == 0 || range.start >= text.size()) {
					continue;
				}
				const UINT32 start = static_cast<UINT32>(range.start);
				const UINT32 length = static_cast<UINT32>((std::min)(range.length, text.size() - range.start));
				ApplyTextStyleToLayout(layout.Get(), range.style, DWRITE_TEXT_RANGE{ start, length });
			}
			return layout;
		}

		inline DWRITE_TEXT_METRICS MeasureTextMetrics(
			IDWriteFactory* factory,
			IDWriteTextFormat* fallbackFormat,
			std::wstring_view text,
			const TextStyle* style = nullptr,
			DWRITE_WORD_WRAPPING wrapping = DWRITE_WORD_WRAPPING_NO_WRAP) {
			DWRITE_TEXT_METRICS metrics{};
			auto layout = CreateStyledTextLayout(factory, fallbackFormat, text, 4096.0f, 4096.0f, style);
			if (!layout) {
				return metrics;
			}
			layout->SetWordWrapping(wrapping);
			layout->GetMetrics(&metrics);
			return metrics;
		}

		inline ComPtr<ID2D1SolidColorBrush> CreateBrush(ID2D1DeviceContext* context, const D2D1_COLOR_F& color) {
			if (!context) {
				return nullptr;
			}
			ComPtr<ID2D1SolidColorBrush> brush;
			context->CreateSolidColorBrush(color, &brush);
			return brush;
		}

		inline void DrawStyledText(
			ID2D1DeviceContext* context,
			IDWriteFactory* factory,
			IDWriteTextFormat* fallbackFormat,
			ID2D1SolidColorBrush* fallbackBrush,
			std::wstring_view text,
			const D2D1_RECT_F& rect,
			const TextStyle* style = nullptr,
			std::span<const StyledTextRange> ranges = {},
			DWRITE_WORD_WRAPPING wrapping = DWRITE_WORD_WRAPPING_NO_WRAP) {
			if (!context || !fallbackFormat || !fallbackBrush || rect.right <= rect.left || rect.bottom <= rect.top) {
				return;
			}
			if (factory) {
				auto layout = CreateStyledTextLayout(factory, fallbackFormat, text, rect.right - rect.left, rect.bottom - rect.top, style, ranges);
				if (layout) {
					layout->SetWordWrapping(wrapping);
					ID2D1SolidColorBrush* drawBrush = fallbackBrush;
					if (style) {
						auto* overrideBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, style->color);
						drawBrush = overrideBrush ? overrideBrush : fallbackBrush;
					}
					context->DrawTextLayout(D2D1::Point2F(rect.left, rect.top), layout.Get(), drawBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
					return;
				}
			}
			context->DrawTextW(text.data(), static_cast<UINT32>(text.size()), fallbackFormat, rect, fallbackBrush);
		}

		inline DWRITE_TEXT_ALIGNMENT ToDWrite(HorizontalAlign align) {
			switch (align) {
			case HorizontalAlign::Left:
				return DWRITE_TEXT_ALIGNMENT_LEADING;
			case HorizontalAlign::Right:
				return DWRITE_TEXT_ALIGNMENT_TRAILING;
			default:
				return DWRITE_TEXT_ALIGNMENT_CENTER;
			}
		}

		inline DWRITE_PARAGRAPH_ALIGNMENT ToDWrite(VerticalAlign align) {
			switch (align) {
			case VerticalAlign::Top:
				return DWRITE_PARAGRAPH_ALIGNMENT_NEAR;
			case VerticalAlign::Bottom:
				return DWRITE_PARAGRAPH_ALIGNMENT_FAR;
			default:
				return DWRITE_PARAGRAPH_ALIGNMENT_CENTER;
			}
		}

		inline std::wstring GetClipboardText() {
			std::wstring text;
			if (!OpenClipboard(nullptr)) {
				return text;
			}
			HANDLE data = GetClipboardData(CF_UNICODETEXT);
			if (data) {
				const auto* buffer = static_cast<const wchar_t*>(GlobalLock(data));
				if (buffer) {
					text = buffer;
					GlobalUnlock(data);
				}
			}
			CloseClipboard();
			return text;
		}

		inline bool WriteClipboardText(std::wstring_view text) {
			if (!OpenClipboard(nullptr)) {
				return false;
			}
			EmptyClipboard();
			const SIZE_T bytes = (text.size() + 1) * sizeof(wchar_t);
			HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
			if (!memory) {
				CloseClipboard();
				return false;
			}
			auto* buffer = static_cast<wchar_t*>(GlobalLock(memory));
			if (!buffer) {
				GlobalFree(memory);
				CloseClipboard();
				return false;
			}
			memcpy(buffer, text.data(), text.size() * sizeof(wchar_t));
			buffer[text.size()] = L'\0';
			GlobalUnlock(memory);
			if (!SetClipboardData(CF_UNICODETEXT, memory)) {
				GlobalFree(memory);
				CloseClipboard();
				return false;
			}
			CloseClipboard();
			return true;
		}


	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_TEXT_LAYOUT_CACHE_HPP
