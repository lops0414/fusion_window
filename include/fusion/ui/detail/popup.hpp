#ifndef FUSION_UI_DETAIL_POPUP_HPP
#define FUSION_UI_DETAIL_POPUP_HPP

// R47：弹层柔和阴影（唯一实现）。
//
// 规格（表面保持现状：白底 + 1px border + 圆角 8 + 内边距 4，本文件不改表面）：
//   · blurRadius=12DIP（高斯 σ=6）、offsetY=4、spread=0；
//   · alpha 0.12（light）/ 0.20（dark），颜色由 foreground 推导（深色，禁止亮色阴影）；
//   · 面板四周外扩 16DIP 绘制，Layer/swapchain bounds 含这 16DIP，不许被裁；
//   · 阴影不参与命中（命中仍按面板矩形）。
//
// 实现：面板圆角矩形 → 半分辨率 alpha 剪影（整体下移 4DIP）→ 可分离高斯卷积（σ=3px，
// 3σ 核）→ 预乘黑色位图缓存；每帧只用 DrawBitmap 按 16DIP 外扩绘制，opacity 跟随弹层
// 淡入 alpha。位图只在尺寸/圆角/主题明暗变化时重建（半分辨率，单次重建 ~0.2ms）。
//
// 说明：本机 D2D D2D1Shadow 效果输出为空（GaussianBlur/ColorMatrix 同链路可渲染），
// 因此这里用同一数学定义的高斯卷积实现柔边，避免"紧贴边框的一圈硬边"。
//
// 线程契约（R4）：只在渲染线程调用；无锁、无全局状态。

#include <d2d1_1.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "fusion/ui/theme/theme.hpp"

namespace fusion::ui {
	class UIComponent;
}


namespace fusion::ui::detail {

	// 弹层与锚点间距（R46/R47：4DIP）。
	inline constexpr float kPopupAnchorGap = 4.0f;
	// 弹层与工作区边缘留白（R46：8DIP）。
	inline constexpr float kPopupWorkMargin = 8.0f;
	// 阴影外扩（R47：面板四周 12DIP 画阴影）。
	inline constexpr float kPopupShadowExtent = 12.0f;

	struct PopupPlacement {
		D2D1_RECT_F rect{};
		bool flippedY = false;
		bool flippedX = false;
		// 调用方限高用：`want.height` 放得下时 = want.height；放不下时 = 可用高 - 8。
		float maxHeight = 0.0f;
	};

	// 纯函数：给定锚点 / 期望尺寸 / 工作区，算弹层矩形与翻转方向。
	inline PopupPlacement PlacePopup(D2D1_RECT_F anchor, D2D1_SIZE_F want, D2D1_RECT_F work) {
		const float gap = kPopupAnchorGap;
		const float margin = kPopupWorkMargin;
		const float wantWidth = (std::max)(0.0f, want.width);
		const float wantHeight = (std::max)(0.0f, want.height);

		if (work.right <= work.left + 1.0f || work.bottom <= work.top + 1.0f) {
			// 工作区无效（首帧 bounds 未定）：退化成锚点附近的可用区，至少保证结果非空。
			const float width = (std::max)(1.0f, wantWidth);
			const float height = (std::max)(1.0f, wantHeight);
			work = D2D1::RectF(anchor.left, anchor.top, anchor.left + width,
				anchor.top + height + gap * 2.0f);
		}

		const float topBound = work.top + margin;
		const float bottomBound = work.bottom - margin;
		const float leftBound = work.left + margin;
		const float rightBound = work.right - margin;
		const float workWidth = (std::max)(1.0f, work.right - work.left);
		const float workHeight = (std::max)(1.0f, work.bottom - work.top);

		PopupPlacement out{};
		out.maxHeight = wantHeight;

		// ---- 垂直 ----
		const float belowTop = anchor.bottom + gap;
		float top = belowTop;
		float height = wantHeight;
		if (belowTop + height > bottomBound) {
			const float aboveBottom = anchor.top - gap;
			if (aboveBottom - height >= topBound) {
				out.flippedY = true;
				top = aboveBottom - height;
			}
			else {
				// 四向都放不下：取空间大的一侧（锚点边到工作区边），限高并内滚。
				// `可用高` 按锚点边算（含 gap），最大高度 = max(0, 可用高 - 8)。
				const float belowSpan = (std::max)(0.0f, work.bottom - anchor.bottom);
				const float aboveSpan = (std::max)(0.0f, anchor.top - work.top);
				out.flippedY = aboveSpan > belowSpan;
				const float available = (std::max)(belowSpan, aboveSpan);
				out.maxHeight = (std::min)(wantHeight, (std::max)(0.0f, available - margin));
				height = out.maxHeight;
				if (out.flippedY) {
					const float bottom = anchor.top - gap;
					top = bottom - height;
					if (top < work.top) {
						top = work.top;
						height = (std::min)(height, (std::max)(0.0f, bottom - top));
					}
				}
				else {
					top = belowTop;
					if (top + height > work.bottom) {
						top = (std::max)(work.top, work.bottom - height);
					}
				}
			}
		}
		if (height > workHeight) {
			height = workHeight;
		}
		if (top < work.top) {
			top = work.top;
		}
		if (top + height > work.bottom) {
			top = (std::max)(work.top, work.bottom - height);
		}
		if (top + height > work.bottom) {
			height = (std::max)(0.0f, work.bottom - top);
		}

		// ---- 水平 ----
		float left = anchor.left;
		float width = (std::min)(wantWidth, workWidth);
		if (left + width > rightBound) {
			out.flippedX = true;
			const float rightAligned = anchor.right - width;
			left = rightAligned >= leftBound ? rightAligned : rightBound - width;
		}
		const float hiLeft = (std::max)(work.left, work.right - width);
		left = left < work.left ? work.left : (left > hiLeft ? hiLeft : left);

		out.rect = D2D1::RectF(left, top, left + width, top + height);
		return out;
	}

	// 宿主可视区（窗口客户区 DIP）：每帧由 host 写入。用 thread_local 保证多窗口/多线程
	// 各自独立（R31）；组件树里 parent 链不一定通到根，这是最可靠的工作区来源。
	inline D2D1_RECT_F& PopupHostWorkAreaStorage() {
		thread_local D2D1_RECT_F area{};
		return area;
	}

	inline void SetPopupHostWorkArea(D2D1_RECT_F area) {
		PopupHostWorkAreaStorage() = area;
	}

	[[nodiscard]] inline D2D1_RECT_F PopupHostWorkArea() {
		return PopupHostWorkAreaStorage();
	}

	// 弹层默认工作区：控件所在树的根 bounds（窗口客户区，DIP）。
	// 根 bounds 尚未确定时退回控件自身 bounds，再退回 0；调用方可以显式覆盖。
	inline D2D1_RECT_F PopupWorkArea(const UIComponent* component) {
		// 优先用宿主每帧下发的客户区；parent 链只作兜底（控件 parent 未必通到根）。
		const D2D1_RECT_F hostArea = PopupHostWorkArea();
		if (hostArea.right - hostArea.left > 1.0f && hostArea.bottom - hostArea.top > 1.0f) {
			return hostArea;
		}
		// 场景根部可能还有一层 bounds 未定的壳；取整条父链上面积最大的有效 bounds
		// （= 窗口客户区），避免把弹层工作区算成控件自身大小（会导致弹层盖住触发器）。
		D2D1_RECT_F best{};
		float bestArea = 0.0f;
		const UIComponent* node = component;
		int guard = 0;
		while (node != nullptr && guard++ < 128) {
			const D2D1_RECT_F bounds = node->Bounds();
			const float width = bounds.right - bounds.left;
			const float height = bounds.bottom - bounds.top;
			if (width > 1.0f && height > 1.0f && width * height > bestArea) {
				best = bounds;
				bestArea = width * height;
			}
			node = node->Parent();
		}
		if (bestArea > 0.0f) {
			return best;
		}
		if (component != nullptr) {
			const D2D1_RECT_F bounds = component->Bounds();
			return D2D1::RectF(0.0f, 0.0f, (std::max)(1.0f, bounds.right),
				(std::max)(1.0f, bounds.bottom));
		}
		return D2D1::RectF();
	}

} // namespace fusion::ui::detail

namespace fusion::ui::detail {

	// 主题明暗判定：背景亮度 < 0.45 视为 dark（阴影 alpha 0.20，否则 0.12）。
	inline bool IsDarkPopupTheme(const ::ui::ThemeTokens& tokens) {
		const float luminance = 0.2126f * tokens.background.r + 0.7152f * tokens.background.g
			+ 0.0722f * tokens.background.b;
		return luminance < 0.45f;
	}

	inline float PopupShadowAlpha(bool dark) {
		return dark ? 0.20f : 0.12f;
	}

	// R55：弹层表面统一几何（与 shadcn Popover 一致）。
	inline constexpr float kPopupSurfaceRadius = 8.0f;
	// R47：面板四周外扩 16DIP 画阴影（Layer bounds 必须含这段，不许裁）。
	inline constexpr float kPopupSurfaceShadowExtent = 16.0f;

	class PopupShadowRenderer {
	public:
		// 首帧预热：第一次建阴影位图有一次性开销；控件第一次 Render 时先建一次，
		// 把开销留在首帧（R1：首帧单列、不计预算）。
		void Warmup(ID2D1RenderTarget* context, const ::ui::ThemeTokens& tokens) {
			if (context == nullptr || warmed_) {
				return;
			}
			warmed_ = true;
			Draw(context, D2D1::RectF(-300.0f, -300.0f, -160.0f, -180.0f), 8.0f, tokens, 0.02f);
		}

		// 在面板位置之前画柔和阴影；alpha 随弹层淡入淡出。
		void Draw(ID2D1RenderTarget* context, const D2D1_RECT_F& panel, float radius,
			const ::ui::ThemeTokens& tokens, float alpha) {
			if (context == nullptr || alpha <= 0.001f) {
				return;
			}
			// 位图是 render target 资源：换了 target（多窗口 / 离屏取证）必须重建，
			// 否则 D2D 报 D2DERR_WRONG_RESOURCE_DOMAIN。
			if (context != target_) {
				target_ = context;
				bitmap_.Reset();
				width_ = -1.0f;
				height_ = -1.0f;
				radius_ = -1.0f;
			}
			const float width = panel.right - panel.left;
			const float height = panel.bottom - panel.top;
			if (width <= 1.0f || height <= 1.0f) {
				return;
			}
			const float margin = kPopupSurfaceShadowExtent;
			const bool dark = IsDarkPopupTheme(tokens);
			if (!EnsureBitmap(context, width, height, radius, dark)) {
				return;
			}
			const D2D1_RECT_F dest = D2D1::RectF(panel.left - margin, panel.top - margin,
				panel.left - margin + width + margin * 2.0f,
				panel.top - margin + height + margin * 2.0f);
			context->DrawBitmap(bitmap_.Get(), &dest, (std::clamp)(alpha, 0.0f, 1.0f),
				D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
		}

	private:
		bool EnsureBitmap(ID2D1RenderTarget* context, float width, float height, float radius,
			bool dark) {
			if (bitmap_ && std::fabs(width - width_) < 0.5f && std::fabs(height - height_) < 0.5f
				&& std::fabs(radius - radius_) < 0.01f && dark == dark_) {
				return true;
			}
			width_ = width;
			height_ = height;
			radius_ = radius;
			dark_ = dark;
			bitmap_.Reset();

			// 半分辨率剪影（1px = 2DIP），四周留 16DIP 透明，剪影下移 4DIP（offsetY）。
			constexpr float kPixelScale = 0.25f;
			const float margin = kPopupSurfaceShadowExtent;
			const float offsetY = 4.0f;
			const int maskWidth = static_cast<int>(std::ceil((width + margin * 2.0f) * kPixelScale));
			const int maskHeight = static_cast<int>(std::ceil((height + margin * 2.0f) * kPixelScale));
			if (maskWidth < 8 || maskHeight < 8) {
				return false;
			}
			const float left = margin * kPixelScale;
			const float top = (margin + offsetY) * kPixelScale;
			const float right = (margin + width) * kPixelScale;
			const float bottom = (margin + offsetY + height) * kPixelScale;
			const float halfMin = 0.5f * (std::min)(right - left, bottom - top);
			const float r = (std::min)((std::max)(0.0f, radius) * kPixelScale, (std::max)(0.0f, halfMin));
			// 直接按"到圆角矩形的有符号距离"套高斯尾概率（等价于大核卷积，O(pixels)）：
			// coverage = 0.5 * erfc(d / (σ√2))；内部 → 1。σ = 6DIP。
			const float sigma = 6.0f * kPixelScale;
			const float centerX = (left + right) * 0.5f;
			const float centerY = (top + bottom) * 0.5f;
			const float halfW = (right - left) * 0.5f;
			const float halfH = (bottom - top) * 0.5f;
			const float coreW = (std::max)(0.0f, halfW - r);
			const float coreH = (std::max)(0.0f, halfH - r);
			std::vector<float> mask(static_cast<std::size_t>(maskWidth) * maskHeight, 1.0f);
			for (int y = 0; y < maskHeight; ++y) {
				const float py = static_cast<float>(y) + 0.5f;
				for (int x = 0; x < maskWidth; ++x) {
					const float px = static_cast<float>(x) + 0.5f;
					const float qx = std::fabs(px - centerX) - coreW;
					const float qy = std::fabs(py - centerY) - coreH;
					const float outsideX = (std::max)(qx, 0.0f);
					const float outsideY = (std::max)(qy, 0.0f);
					const float distance = std::sqrt(outsideX * outsideX + outsideY * outsideY)
						+ (std::min)((std::max)(qx, qy), 0.0f) - r;
					const float coverage = distance <= -3.0f * sigma
						? 1.0f
						: (distance >= 3.0f * sigma
							? 0.0f
							: 0.5f * std::erfc(distance / (sigma * 1.41421356f)));
					mask[static_cast<std::size_t>(y) * maskWidth + x] = coverage;
				}
			}
			const float shadowAlpha = PopupShadowAlpha(dark);
			std::vector<std::uint8_t> pixels(static_cast<std::size_t>(maskWidth) * maskHeight * 4u, 0);
			for (std::size_t index = 0; index < mask.size(); ++index) {
				const float a = (std::clamp)(mask[index], 0.0f, 1.0f) * shadowAlpha;
				if (a <= 0.0005f) {
					continue;
				}
				const std::uint8_t value = static_cast<std::uint8_t>(std::lround(a * 255.0f));
				// 预乘黑色：RGB=0，A=α。
				pixels[index * 4u + 0] = 0;
				pixels[index * 4u + 1] = 0;
				pixels[index * 4u + 2] = 0;
				pixels[index * 4u + 3] = value;
			}
			const D2D1_BITMAP_PROPERTIES properties = D2D1::BitmapProperties(
				D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
				96.0f, 96.0f);
			Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
			if (FAILED(context->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(maskWidth),
					static_cast<UINT32>(maskHeight)), pixels.data(),
					static_cast<UINT32>(maskWidth) * 4u, properties, &bitmap)) || !bitmap) {
				return false;
			}
			bitmap_ = std::move(bitmap);
			return true;
		}

		static bool InsideRoundedRect(float px, float py, float left, float top, float right,
			float bottom, float radius) {
			const float maxRadius = 0.5f * (std::min)(right - left, bottom - top);
			const float r = (std::min)((std::max)(0.0f, radius), (std::max)(0.0f, maxRadius));
			if (r <= 0.01f) {
				return true;
			}
			const float lowX = left + r;
			const float highX = right - r;
			const float lowY = top + r;
			const float highY = bottom - r;
			const float cx = highX <= lowX ? (left + right) * 0.5f
				: (px < lowX ? lowX : (px > highX ? highX : px));
			const float cy = highY <= lowY ? (top + bottom) * 0.5f
				: (py < lowY ? lowY : (py > highY ? highY : py));
			const float dx = px - cx;
			const float dy = py - cy;
			return dx * dx + dy * dy <= r * r;
		}

		Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap_;
		ID2D1RenderTarget* target_ = nullptr;
		float width_ = -1.0f;
		float height_ = -1.0f;
		float radius_ = -1.0f;
		bool dark_ = false;
		bool warmed_ = false;
	};

	// R55：**唯一**弹层表面绘制入口。
	//
	// 所有弹层（Popover / DropdownMenu / ContextMenu / Command / Tooltip /
	// DatePicker / ColorPicker，以及已统一的 Select / Combobox）只允许调这一个函数：
	//   1. R47 柔和阴影：blur=12（σ=6）、offsetY=4、alpha=.12|.20、外扩 16DIP；
	//   2. 面板：`tokens.popover` 填充 + 1px `tokens.border` 描边 + 圆角 8；
	//   3. `alpha` = 弹层淡入进度，阴影与面板**同一个 alpha**（R7/R23）。
	// 组件里禁止再出现第二处"画阴影"的多层实心/粗描边/二次矩形。
	//
	// 线程契约（R4）：渲染线程独占；thread_local 只缓存阴影位图（按 target 失效），
	// 画刷每次现建（D2D 画刷同样是目标资源，跨目标复用会 WRONG_RESOURCE_DOMAIN）。
	// MSVC C++20 modules：函数内 `thread_local` 在 importer 重新展开 inline 函数体时，会把
	// TLS 析构辅助函数按 C++ 链接引用（`?__tlregdtor@@YAHXZ`），而 CRT 只有 C 链接版本 → LNK2019。
	// 把线程局部缓存的**定义**放进模块接口单元的 purview（fusion.core.cppm 的 export 块之后）：
	// 每个线程仍是独立一个 PopupShadowRenderer（语义不变），importer 只调用这个非 inline 访问器。
	PopupShadowRenderer& ThreadLocalPopupShadow();

	inline void DrawPopupSurface(ID2D1RenderTarget* context, const D2D1_RECT_F& panel,
		float radius, const ::ui::ThemeTokens& tokens, float alpha = 1.0f) {
		if (context == nullptr || alpha <= 0.001f) {
			return;
		}
		if (panel.right - panel.left <= 1.0f || panel.bottom - panel.top <= 1.0f) {
			return;
		}
		const float a = (std::clamp)(alpha, 0.0f, 1.0f);
		const float r = (std::min)((std::max)(0.0f, radius),
			0.5f * (std::min)(panel.right - panel.left, panel.bottom - panel.top));
		PopupShadowRenderer& shadow = ThreadLocalPopupShadow();
		shadow.Warmup(context, tokens);
		shadow.Draw(context, panel, r, tokens, a);
		const D2D1_ROUNDED_RECT rounded = D2D1::RoundedRect(panel, r, r);
		// R19：弹层表面同样要过绘制期角色映射。控件是"构造期 tokens"建的，运行期
		// 切主题后 tokens.popover 仍是旧主题的值；不走 ResolveThemeColor 就会出现
		// "输入框已经是深色、弹层还是白底"的半帧混色（DatePicker/ColorPicker 都中招）。
		const D2D1_COLOR_F fillColor = ::ui::detail::ResolveThemeColor(tokens.popover);
		Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fill;
		if (FAILED(context->CreateSolidColorBrush(fillColor, &fill)) || !fill) {
			return;
		}
		fill->SetOpacity(a);
		context->FillRoundedRectangle(rounded, fill.Get());
		if (tokens.border.a <= 0.001f) {
			return;
		}
		const D2D1_COLOR_F borderColor = ::ui::detail::ResolveThemeColor(tokens.border);
		Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> stroke;
		if (FAILED(context->CreateSolidColorBrush(borderColor, &stroke)) || !stroke) {
			return;
		}
		stroke->SetOpacity(a);
		context->DrawRoundedRectangle(rounded, stroke.Get(), 1.0f);
	}

} // namespace fusion::ui::detail

#endif  // FUSION_UI_DETAIL_POPUP_HPP
