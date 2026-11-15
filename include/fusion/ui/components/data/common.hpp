#ifndef FUSION_UI_COMPONENTS_DATA_COMMON_HPP
#define FUSION_UI_COMPONENTS_DATA_COMMON_HPP

// detail 的公共设施：主题常量、颜色辅助、文本样式比较、brush/layout 工厂。

#include "fusion/ui/core/ui_component.hpp"

namespace fusion::ui {
	namespace detail {


		constexpr float kCardRadius = 14.0f;
		constexpr float kControlHeight = 36.0f;
		constexpr float kGalleryColumnWidth = 344.0f;
		constexpr float kSmallGap = 12.0f;
		constexpr float kLineHeight = 18.0f;

		inline D2D1_COLOR_F MakeColor(float r, float g, float b, float a = 1.0f) {
			return D2D1::ColorF(r, g, b, a);
		}

		inline float Clamp01(float value) {
			return (std::clamp)(value, 0.0f, 1.0f);
		}

		enum class ScrollOrientation {
			Horizontal,
			Vertical,
		};

		inline bool NearlyEqual(float lhs, float rhs, float epsilon = 0.25f) {
			return std::fabs(lhs - rhs) <= epsilon;
		}

		inline bool ColorEqual(const D2D1_COLOR_F& lhs, const D2D1_COLOR_F& rhs) {
			return NearlyEqual(lhs.r, rhs.r, 0.001f) && NearlyEqual(lhs.g, rhs.g, 0.001f) && NearlyEqual(lhs.b, rhs.b, 0.001f) && NearlyEqual(lhs.a, rhs.a, 0.001f);
		}

		inline bool TextStyleEqual(const TextStyle& lhs, const TextStyle& rhs) {
			return FontSpecEqual(lhs.font, rhs.font)
				&& lhs.weight == rhs.weight && lhs.style == rhs.style && lhs.stretch == rhs.stretch
				&& NearlyEqual(lhs.fontSize, rhs.fontSize, 0.01f)
				&& ColorEqual(lhs.color, rhs.color) && lhs.underline == rhs.underline && lhs.strikethrough == rhs.strikethrough && lhs.horizontalAlign == rhs.horizontalAlign && lhs.verticalAlign == rhs.verticalAlign && lhs.locale == rhs.locale;
		}

		inline bool StyledRangesEqual(std::span<const StyledTextRange> lhs, std::span<const StyledTextRange> rhs) {
			if (lhs.size() != rhs.size()) {
				return false;
			}
			for (size_t index = 0; index < lhs.size(); ++index) {
				if (lhs[index].start != rhs[index].start || lhs[index].length != rhs[index].length || lhs[index].link != rhs[index].link || !TextStyleEqual(lhs[index].style, rhs[index].style)) {
					return false;
				}
			}
			return true;
		}

		ComPtr<IDWriteTextLayout> CreateStyledTextLayout(
			IDWriteFactory* factory,
			IDWriteTextFormat* fallbackFormat,
			std::wstring_view text,
			float width,
			float height,
			const TextStyle* baseStyle,
			std::span<const StyledTextRange> ranges = {});

		ComPtr<ID2D1SolidColorBrush> CreateBrush(ID2D1DeviceContext* context, const D2D1_COLOR_F& color);

		// 缓存最近若干个 layout，而不是只保留一个。
		// 原因：调用方拿到的 IDWriteTextLayout* 是裸指针，一旦缓存把它 Reset 掉，
		// 同一帧内仍在使用的旧指针就悬垂，DWrite 内部会直接访问违例。
		// 保留 kCapacity 份可让同帧多次取不同参数的 layout 同时有效。

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_COMMON_HPP
