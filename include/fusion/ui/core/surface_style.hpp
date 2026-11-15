#ifndef FUSION_UI_CORE_SURFACE_STYLE_HPP
#define FUSION_UI_CORE_SURFACE_STYLE_HPP

// 表面样式：把"边框渲染 / 视区渲染 / 视区到四边的间隔"从各控件的硬编码里抽出来。
//
// 以前每个控件都是自己写 `D2D1::RoundedRect(bounds_, 12, 12)` + 一套常量内边距，
// 边框宽度/颜色/圆角/内边距彼此耦合、都不能分边设置。这里把它们拆成纯数据：
//   - BorderStyle：四边各自的宽度/颜色/是否可见 + 四角各自的圆角半径
//   - EdgeInsets：视区到边框**内侧**的四边间隔
//   - SurfaceStyle = 上面两者；`SurfaceViewport()` 由两者算出真正的内容视区
// 控件只负责用 `DrawSurfaceBorder()` 画边框、用 `SurfaceViewport()` 拿内容矩形。

#include <windows.h>
#include <d2d1.h>

#include <array>
#include <algorithm>

#include "fusion/ui/theme/theme_color_map.hpp"

namespace fusion::ui {

	// 一侧边框。宽度 <= 0 或 visible=false 视为不画。
	struct BorderEdge {
		float width = 1.0f;
		D2D1_COLOR_F color = D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f);
		bool visible = true;

		[[nodiscard]] bool Draws() const { return visible && width > 0.0f; }
	};

	// 四角圆角半径（左上 / 右上 / 右下 / 左下），按外框坐标算。
	struct CornerRadius {
		float topLeft = 12.0f;
		float topRight = 12.0f;
		float bottomRight = 12.0f;
		float bottomLeft = 12.0f;

		[[nodiscard]] bool Uniform() const {
			return topLeft == topRight && topRight == bottomRight && bottomRight == bottomLeft;
		}
	};

	// 视区到边框内侧的间隔（四边独立）。
	struct EdgeInsets {
		float top = 10.0f;
		float right = 10.0f;
		float bottom = 10.0f;
		float left = 10.0f;

		[[nodiscard]] bool Uniform() const {
			return top == right && right == bottom && bottom == left;
		}
	};

	// 边序号：0 上 / 1 右 / 2 下 / 3 左。
	inline constexpr int kBorderTop = 0;
	inline constexpr int kBorderRight = 1;
	inline constexpr int kBorderBottom = 2;
	inline constexpr int kBorderLeft = 3;

	struct SurfaceStyle {
		std::array<BorderEdge, 4> edges{};
		CornerRadius radius{};
		EdgeInsets padding{};

		// 四边完全一致（宽度、颜色、可见性都相同）时可以直接走一条圆角矩形的快路径。
		[[nodiscard]] bool EdgesUniform() const {
			const BorderEdge& first = edges[kBorderTop];
			for (int i = 1; i < 4; ++i) {
				const BorderEdge& e = edges[static_cast<size_t>(i)];
				if (e.visible != first.visible || e.width != first.width
					|| e.color.r != first.color.r || e.color.g != first.color.g
					|| e.color.b != first.color.b || e.color.a != first.color.a) {
					return false;
				}
			}
			return true;
		}

		// 按比例缩放四边宽度与颜色透明度：焦点/悬停这类状态调制不复写各边的差异，
		// 只在这个副本上做（控件保存的 `surface_` 始终是"静态外观"）。
		[[nodiscard]] SurfaceStyle Scaled(float widthScale, float alphaScale) const {
			SurfaceStyle out = *this;
			for (auto& edge : out.edges) {
				edge.width *= widthScale;
				edge.color.a *= alphaScale;
			}
			return out;
		}

		// 只改四边宽度（不透明度的另一种调制）。
		[[nodiscard]] SurfaceStyle WithEdgeWidth(float width) const {
			SurfaceStyle out = *this;
			for (auto& edge : out.edges) {
				edge.width = width;
			}
			return out;
		}

		// 常用构造：四边同宽同色 + 四角同半径 + 四边同内边距（等于原来的硬编码外观）。
		static SurfaceStyle Uniform(float borderWidth, D2D1_COLOR_F borderColor, float cornerRadius, EdgeInsets pad) {
			SurfaceStyle style;
			for (auto& edge : style.edges) {
				edge.width = borderWidth;
				edge.color = borderColor;
				edge.visible = true;
			}
			style.radius = CornerRadius{ cornerRadius, cornerRadius, cornerRadius, cornerRadius };
			style.padding = pad;
			return style;
		}
	};


	// 边框颜色跟随控件自己的颜色属性：**仅在四边一致时**生效。
	// 调用方一旦逐边设置过颜色（`EdgesUniform()` 为 false），就不再跟随——
	// 那是用户显式指定的外观，不能被属性的刷新覆盖掉。
	inline void SyncSurfaceColor(SurfaceStyle& style, D2D1_COLOR_F color) {
		if (!style.EdgesUniform()) {
			return;
		}
		for (auto& edge : style.edges) {
			edge.color = color;
		}
	}

	// 内容视区 = 外框 - 四边边框宽度 - 四边内边距。四边各自独立。
	[[nodiscard]] inline D2D1_RECT_F SurfaceViewport(const D2D1_RECT_F& bounds, const SurfaceStyle& style) {
		const BorderEdge& top = style.edges[kBorderTop];
		const BorderEdge& right = style.edges[kBorderRight];
		const BorderEdge& bottom = style.edges[kBorderBottom];
		const BorderEdge& left = style.edges[kBorderLeft];
		const float insetLeft = (left.Draws() ? left.width : 0.0f) + style.padding.left;
		const float insetTop = (top.Draws() ? top.width : 0.0f) + style.padding.top;
		const float insetRight = (right.Draws() ? right.width : 0.0f) + style.padding.right;
		const float insetBottom = (bottom.Draws() ? bottom.width : 0.0f) + style.padding.bottom;
		D2D1_RECT_F viewport = bounds;
		viewport.left += insetLeft;
		viewport.top += insetTop;
		viewport.right -= insetRight;
		viewport.bottom -= insetBottom;
		// 极端情况下（边框+内边距超过外框）不能出现反向矩形。
		viewport.right = (std::max)(viewport.right, viewport.left);
		viewport.bottom = (std::max)(viewport.bottom, viewport.top);
		return viewport;
	}

	// 填充表面：四角半径一致时画圆角矩形（与旧外观一致），否则退化为矩形
	// ——D2D 的圆角矩形不支持四角不同半径，想要逐角必须用几何体，这里不做。
	inline void FillSurface(ID2D1DeviceContext* context, const D2D1_RECT_F& bounds,
		const SurfaceStyle& style, ID2D1Brush* brush) {
		if (!context || !brush) {
			return;
		}
		if (style.radius.Uniform() && style.radius.topLeft > 0.0f) {
			const float r = style.radius.topLeft;
			context->FillRoundedRectangle(D2D1::RoundedRect(bounds, r, r), brush);
		}
		else {
			context->FillRectangle(bounds, brush);
		}
	}

	// 把外框按四边边框宽度向**内**收，得到"边框内侧"矩形（画边用）。
	[[nodiscard]] inline D2D1_RECT_F SurfaceBorderRect(const D2D1_RECT_F& bounds) {
		return bounds;
	}

	// 画边框。两种路径：
	//   1) 四边一致 → 一条圆角矩形描边（与旧外观逐像素一致、也最省）；
	//   2) 四边不一致 → 逐边画线（圆角处留空），每条边用自己的宽度与颜色。
	// brush 由调用方提供（控件级复用），函数内部逐边改色。
	// centerStroke = true 时描边**居中**在 bounds 上（与解耦前的
	// `DrawRoundedRectangle(RoundedRect(bounds, r, r), brush, width)` 逐像素一致）；
	// false 时向内缩半个线宽（描边整体落在框内）。
	// 输入框这类"聚焦加粗"的控件必须用居中：内缩会把整条边框塞进白底里，
	// 视觉上比原来粗一圈。
	inline void DrawSurfaceBorder(ID2D1DeviceContext* context, const D2D1_RECT_F& bounds,
		const SurfaceStyle& style, ID2D1SolidColorBrush* brush, bool centerStroke = false) {
		if (!context || !brush) {
			return;
		}
		if (style.EdgesUniform()) {
			const BorderEdge& edge = style.edges[kBorderTop];
			if (!edge.Draws()) {
				return;
			}
			const float radius = (std::max)(0.0f, style.radius.topLeft);
			brush->SetColor(::ui::detail::ResolveThemeColor(edge.color));
			if (radius > 0.0f) {
				const float half = centerStroke ? 0.0f : edge.width * 0.5f;
				const D2D1_RECT_F stroke = D2D1::RectF(
					bounds.left + half, bounds.top + half, bounds.right - half, bounds.bottom - half);
				context->DrawRoundedRectangle(
					D2D1::RoundedRect(stroke, (std::max)(0.0f, radius - half), (std::max)(0.0f, radius - half)),
					brush, edge.width);
			}
			else {
				context->DrawRectangle(bounds, brush, edge.width);
			}
			return;
		}

		// 非一致：逐边画。水平边避开圆角，垂直边同理（圆角未补画，属于"方角"退化）。
		const float r = (std::max)(style.radius.topLeft, style.radius.topRight);
		(void)r;
		const auto drawHorizontal = [&](int edgeIndex, float y) {
			const BorderEdge& e = style.edges[static_cast<size_t>(edgeIndex)];
			if (!e.Draws()) {
				return;
			}
			brush->SetColor(::ui::detail::ResolveThemeColor(e.color));
			context->DrawLine(D2D1::Point2F(bounds.left, y), D2D1::Point2F(bounds.right, y), brush, e.width);
		};
		const auto drawVertical = [&](int edgeIndex, float x) {
			const BorderEdge& e = style.edges[static_cast<size_t>(edgeIndex)];
			if (!e.Draws()) {
				return;
			}
			brush->SetColor(::ui::detail::ResolveThemeColor(e.color));
			context->DrawLine(D2D1::Point2F(x, bounds.top), D2D1::Point2F(x, bounds.bottom), brush, e.width);
		};
		const BorderEdge& topEdge = style.edges[kBorderTop];
		const BorderEdge& rightEdge = style.edges[kBorderRight];
		const BorderEdge& bottomEdge = style.edges[kBorderBottom];
		const BorderEdge& leftEdge = style.edges[kBorderLeft];
		const auto halfOf = [centerStroke](const BorderEdge& e) {
			return (centerStroke || !e.Draws()) ? 0.0f : e.width * 0.5f;
		};
		drawHorizontal(kBorderTop, bounds.top + halfOf(topEdge));
		drawHorizontal(kBorderBottom, bounds.bottom - halfOf(bottomEdge));
		drawVertical(kBorderLeft, bounds.left + halfOf(leftEdge));
		drawVertical(kBorderRight, bounds.right - halfOf(rightEdge));
	}

} // namespace fusion::ui

#endif  // FUSION_UI_CORE_SURFACE_STYLE_HPP
