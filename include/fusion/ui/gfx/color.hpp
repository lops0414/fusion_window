#ifndef FUSION_UI_GFX_COLOR_HPP
#define FUSION_UI_GFX_COLOR_HPP

// ui::rgb / ui::rgba —— 颜色构造的唯一入口（全部返回 D2D1_COLOR_F）。
//
//   ui::rgb(0xC42B1C)            // 0xRRGGBB，alpha = 1
//   ui::rgba(0xFFC42B1C)         // 0xAARRGGBB
//   ui::rgb(196, 43, 28)         // 分量 0–255，alpha = 1
//   ui::rgba(196, 43, 28, 1.0f)  // 分量 0–255 + 浮点 alpha（0–1）
//   ui::rgba(196, 43, 28, 255)   // 分量 0–255 + 整数 alpha（0–255，可选重载）
//
// 约定：
//   · 0xRRGGBB / 0xAARRGGBB 按位取整，不做预乘；alpha = 1 表示不透明。
//   · int 分量按 0–255 解释并夹取；float alpha 按 0–1 夹取。
//   · 纯函数、无状态：任意线程调用，不持锁、不分配。
//
// 迁移说明：app.hpp 历史上自带一份 rgb(uint32)，api/1b 会改成 include 本文件，
// 之后 ui::rgb 只有这一份实现（本文件不包含 app.hpp，避免循环依赖）。


#include <d2d1.h>
#include <d2d1helper.h>


// ---- D2D 基础类型的相等比较（阶段 4 收尾 / 坑 12）----
//   `Property<D2D1_COLOR_F>` 的脏判定走 `lhs == rhs`，而 D2D1_COLOR_F 本身没有
//   operator==；缺了它 `DefaultEqual` 会退化成"恒不等"（每写必脏）。
//   放在全局命名空间，ADL 才能从 `common::Property<T>` 的模板里找到。
inline bool operator==(const D2D1_COLOR_F& lhs, const D2D1_COLOR_F& rhs) noexcept {
	return lhs.r == rhs.r && lhs.g == rhs.g && lhs.b == rhs.b && lhs.a == rhs.a;
}

inline bool operator==(const D2D1_RECT_F& lhs, const D2D1_RECT_F& rhs) noexcept {
	return lhs.left == rhs.left && lhs.top == rhs.top
		&& lhs.right == rhs.right && lhs.bottom == rhs.bottom;
}

inline bool operator==(const D2D1_SIZE_F& lhs, const D2D1_SIZE_F& rhs) noexcept {
	return lhs.width == rhs.width && lhs.height == rhs.height;
}

namespace fusion::ui {

	namespace color_detail {

		[[nodiscard]] inline float Channel(int value) {
			return static_cast<float>((std::clamp)(value, 0, 255)) / 255.0f;
		}

		[[nodiscard]] inline float Alpha(float value) {
			return (std::clamp)(value, 0.0f, 1.0f);
		}

		[[nodiscard]] inline float Bits0To255(std::uint32_t value) {
			return static_cast<float>(value & 0xFFu) / 255.0f;
		}

	} // namespace color_detail

	// 0xRRGGBB → 不透明颜色。
	[[nodiscard]] inline D2D1_COLOR_F rgb(std::uint32_t hex) {
		return D2D1::ColorF(
			color_detail::Bits0To255(hex >> 16),
			color_detail::Bits0To255(hex >> 8),
			color_detail::Bits0To255(hex),
			1.0f);
	}

	// 分量 0–255 → 不透明颜色。
	[[nodiscard]] inline D2D1_COLOR_F rgb(int r, int g, int b) {
		return D2D1::ColorF(
			color_detail::Channel(r),
			color_detail::Channel(g),
			color_detail::Channel(b),
			1.0f);
	}

	// 0xAARRGGBB → 带 alpha 的颜色（alpha 0x00 = 全透明，0xFF = 不透明）。
	[[nodiscard]] inline D2D1_COLOR_F rgba(std::uint32_t argb) {
		return D2D1::ColorF(
			color_detail::Bits0To255(argb >> 16),
			color_detail::Bits0To255(argb >> 8),
			color_detail::Bits0To255(argb),
			color_detail::Bits0To255(argb >> 24));
	}

	// 分量 0–255 + 浮点 alpha（0–1）。
	[[nodiscard]] inline D2D1_COLOR_F rgba(int r, int g, int b, float alpha) {
		return D2D1::ColorF(
			color_detail::Channel(r),
			color_detail::Channel(g),
			color_detail::Channel(b),
			color_detail::Alpha(alpha));
	}

	// 分量 0–255 + 整数 alpha（0–255）；rgba(r,g,b,255) 等价于 rgb(r,g,b)。
	[[nodiscard]] inline D2D1_COLOR_F rgba(int r, int g, int b, int alpha255) {
		return D2D1::ColorF(
			color_detail::Channel(r),
			color_detail::Channel(g),
			color_detail::Channel(b),
			color_detail::Channel(alpha255));
	}

} // namespace fusion::ui

#endif  // FUSION_UI_GFX_COLOR_HPP
