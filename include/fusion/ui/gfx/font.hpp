#ifndef FUSION_UI_GFX_FONT_HPP
#define FUSION_UI_GFX_FONT_HPP

// R16：字体值类型。任何控件/富文本 run 只允许用 FontSpec 描述字体，
// 不许再传裸 family 字符串；format 对象由 FontRegistry 统一缓存（见
// ui/detail/font_registry.hpp），渲染路径禁止自己 CreateTextFormat。

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

namespace fusion::ui {

	// 一条完整字体描述：
	//   families —— 回退链，families[0] 是首选；空 = 用 App 的 DefaultFont。
	//   weight/style/stretch —— DWrite 枚举。
	//   size —— DIP（不是像素）。
	//   features —— 可选 OpenType feature（tabular figures 等），参与缓存 key。
	struct FontSpec {
		std::vector<std::wstring> families{};
		DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;
		DWRITE_FONT_STYLE style = DWRITE_FONT_STYLE_NORMAL;
		DWRITE_FONT_STRETCH stretch = DWRITE_FONT_STRETCH_NORMAL;
		float size = 14.0f;
		std::vector<DWRITE_FONT_FEATURE> features{};

		[[nodiscard]] const std::wstring& PrimaryFamily() const {
			static const std::wstring empty{};
			return families.empty() ? empty : families.front();
		}
	};

	inline bool FontSpecEqual(const FontSpec& lhs, const FontSpec& rhs) {
		return lhs.families == rhs.families
			&& lhs.weight == rhs.weight
			&& lhs.style == rhs.style
			&& lhs.stretch == rhs.stretch
			&& std::abs(lhs.size - rhs.size) <= 0.001f
			&& lhs.features.size() == rhs.features.size()
			&& std::equal(lhs.features.begin(), lhs.features.end(), rhs.features.begin(),
				[](const DWRITE_FONT_FEATURE& a, const DWRITE_FONT_FEATURE& b) {
					return a.nameTag == b.nameTag && a.parameter == b.parameter;
				});
	}

	inline bool operator==(const FontSpec& lhs, const FontSpec& rhs) {
		return FontSpecEqual(lhs, rhs);
	}

	inline bool operator!=(const FontSpec& lhs, const FontSpec& rhs) {
		return !FontSpecEqual(lhs, rhs);
	}

	struct FontSpecEqualComparator {
		bool operator()(const FontSpec& lhs, const FontSpec& rhs) const {
			return FontSpecEqual(lhs, rhs);
		}
	};

	// FontRegistry 的统计快照。计数是累计值，跨线程读取只做 atomic load。
	struct FontStats {
		std::uint64_t cacheHits = 0;
		std::uint64_t cacheMisses = 0;
		std::uint64_t fallbackHits = 0;
		std::uint64_t missingGlyphs = 0;
	};

	// Registry 持有的 format 句柄。
	//   · 可空（默认构造 / Resolve 失败）；
	//   · 不可悬垂：内部 shared_ptr 持有 IDWriteTextFormat，Registry 先销毁也安全；
	//   · 拷贝/赋值只是引用计数 +1，不做堆分配，命中缓存路径不创建 format。
	class FontHandle {
	public:
		FontHandle() = default;
		explicit FontHandle(std::shared_ptr<IDWriteTextFormat> format) : format_(std::move(format)) {}

		explicit operator bool() const { return format_ != nullptr; }
		[[nodiscard]] bool Valid() const { return format_ != nullptr; }
		[[nodiscard]] IDWriteTextFormat* Get() const { return format_.get(); }
		[[nodiscard]] IDWriteTextFormat* operator->() const { return format_.get(); }
		[[nodiscard]] const std::shared_ptr<IDWriteTextFormat>& Owner() const { return format_; }

	private:
		std::shared_ptr<IDWriteTextFormat> format_{};
	};

	// 富文本 run（R16.4）：同一段落内可各带 FontSpec/颜色/链接。
	struct TextRun {
		std::wstring text;
		FontSpec font{};
		D2D1_COLOR_F color = D2D1::ColorF(0.09f, 0.09f, 0.11f, 1.0f);
		bool link = false;
		// link=true 时点击回传的目标标识（不复制正文，R5/R23）。
		std::wstring linkTarget{};
	};

} // namespace fusion::ui

#endif  // FUSION_UI_GFX_FONT_HPP
