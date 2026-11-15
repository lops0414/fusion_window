#ifndef FUSION_GALLERY_CANVAS_DEMO_HPP
#define FUSION_GALLERY_CANVAS_DEMO_HPP

// R45：Canvas（54 号叶子）的 gallery 演示。
//
// 页面用真实 `ui::Canvas`（CanvasRenderingContext2D）画一帧能力演示：
//   · 背景网格（1px border 线）
//   · 线性渐变条（Canvas 目前没有 createLinearGradient 对象 API，这里用 48 段
//     fillRect 做等价的带状渐变；颜色仍全部来自 tokens）
//   · 旋转的矩形 + 圆（translate/rotate + fillRect/arc）
//   · globalAlpha 叠加
//   · clip() 角落条纹区
//   · globalCompositeOperation=lighter 的双圆叠加
//
// 默认静态（画一帧即停，R48 静止零重绘）；Play 按钮由 CanvasDemoDriver 每帧
// 重画旋转角，Pause 后立即停止要帧、保留最后一帧。

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

#include "fusion/ui/gfx/canvas.hpp"
#include "fusion/ui/core/ui_component.hpp"
#include "fusion/ui/theme/theme_color_map.hpp"

namespace gallery {

	namespace canvas_demo {

		inline D2D1_COLOR_F MixColor(const D2D1_COLOR_F& lhs, const D2D1_COLOR_F& rhs, float t) {
			const float k = (std::clamp)(t, 0.0f, 1.0f);
			return D2D1::ColorF(
				lhs.r + (rhs.r - lhs.r) * k,
				lhs.g + (rhs.g - lhs.g) * k,
				lhs.b + (rhs.b - lhs.b) * k,
				lhs.a + (rhs.a - lhs.a) * k);
		}

		inline D2D1_COLOR_F WithAlpha(D2D1_COLOR_F color, float alpha) {
			color.a = (std::clamp)(alpha, 0.0f, 1.0f);
			return color;
		}

		// 画一帧演示（angle 只驱动"旋转的矩形 + 圆"）。
		inline void DrawScene(::ui::Canvas& canvas, float width, float height, float angle) {
			auto& ctx = canvas.ctx;
			const ::ui::ThemeTokens tokens = ::ui::detail::ActiveThemeTokens();
			ctx.reset();

			// 背景
			ctx.fillStyle = tokens.background;
			ctx.fillRect(0.0f, 0.0f, width, height);

			// 1px 网格（tokens.border，40% alpha，纯装饰）
			ctx.fillStyle = WithAlpha(tokens.border, 0.40f);
			constexpr float kGrid = 24.0f;
			for (float x = 0.0f; x <= width; x += kGrid) {
				ctx.fillRect(x, 0.0f, 1.0f, height);
			}
			for (float y = 0.0f; y <= height; y += kGrid) {
				ctx.fillRect(0.0f, y, width, 1.0f);
			}

			// 带状线性渐变（primary → ring）。Canvas API 暂无 gradient 对象，
			// 用 48 段 fillRect 近似；视觉上是一条连续渐变带。
			constexpr int kBandCount = 48;
			const float bandX = 24.0f;
			const float bandY = 22.0f;
			const float bandW = 240.0f;
			const float bandH = 30.0f;
			const float bandStep = bandW / static_cast<float>(kBandCount);
			for (int i = 0; i < kBandCount; ++i) {
				const float t = static_cast<float>(i) / static_cast<float>(kBandCount - 1);
				ctx.fillStyle = MixColor(tokens.primary, tokens.ring, t);
				ctx.fillRect(bandX + static_cast<float>(i) * bandStep, bandY, bandStep + 1.0f, bandH);
			}
			// 渐变色块外框
			ctx.strokeStyle = tokens.border;
			ctx.lineWidth = 1.0f;
			ctx.strokeRect(bandX, bandY, bandW, bandH);

			// clip()：右下角条纹区（只在矩形内绘制斜线）
			const float clipX = width - 190.0f;
			const float clipY = height - 120.0f;
			ctx.save();
			ctx.beginPath();
			ctx.rect(clipX, clipY, 166.0f, 96.0f);
			ctx.clip();
			ctx.strokeStyle = tokens.mutedForeground;
			ctx.lineWidth = 1.0f;
			for (float offset = -100.0f; offset < 180.0f; offset += 10.0f) {
				ctx.beginPath();
				ctx.moveTo(clipX + offset, clipY);
				ctx.lineTo(clipX + offset + 96.0f, clipY + 96.0f);
				ctx.stroke();
			}
			ctx.restore();
			ctx.strokeStyle = tokens.border;
			ctx.strokeRect(clipX, clipY, 166.0f, 96.0f);

			// globalAlpha 叠加：两个同色方块，第二个半透明压在第一个上。
			ctx.globalAlpha = 1.0f;
			ctx.fillStyle = tokens.primary;
			ctx.fillRect(300.0f, 236.0f, 74.0f, 54.0f);
			ctx.globalAlpha = 0.45f;
			ctx.fillStyle = tokens.primary;
			ctx.fillRect(332.0f, 254.0f, 74.0f, 54.0f);
			ctx.globalAlpha = 1.0f;

			// globalCompositeOperation=lighter：两个半透明圆的叠加处更亮。
			ctx.globalCompositeOperation = std::wstring(L"lighter");
			ctx.fillStyle = WithAlpha(tokens.primary, 0.55f);
			ctx.beginPath();
			ctx.arc(470.0f, 264.0f, 40.0f, 0.0f, 6.2831853f);
			ctx.fill();
			ctx.fillStyle = WithAlpha(tokens.ring, 0.55f);
			ctx.beginPath();
			ctx.arc(506.0f, 264.0f, 40.0f, 0.0f, 6.2831853f);
			ctx.fill();
			ctx.globalCompositeOperation = std::wstring(L"source-over");

			// 旋转的矩形 + 圆（translate/rotate + fillRect/arc）
			ctx.save();
			ctx.translate(width * 0.62f, height * 0.52f);
			ctx.rotate(angle);
			ctx.fillStyle = WithAlpha(tokens.primary, 0.85f);
			ctx.fillRect(-64.0f, -34.0f, 128.0f, 68.0f);
			ctx.restore();
			ctx.beginPath();
			ctx.arc(width * 0.62f, height * 0.52f, 46.0f, 0.0f, 6.2831853f);
			ctx.fillStyle = WithAlpha(tokens.ring, 0.60f);
			ctx.fill();
		}

	} // namespace canvas_demo

	// 每帧驱动：Play 时 WantsFrameTick=true，重画一帧并让 Canvas 失效；
	// Pause 立即返回 false → 宿主停帧（R48）。组件本身不绘制、不参与命中。
	class CanvasDemoDriver final : public fusion::ui::UIComponent {
	public:
		CanvasDemoDriver(::ui::Canvas* canvas, float width, float height)
			: canvas_(canvas), width_(width), height_(height) {
			bounds = D2D1::RectF(0.0f, 0.0f, 1.0f, 1.0f);
			zIndex = 0;
		}

		[[nodiscard]] bool IsDynamic() const override { return true; }
		[[nodiscard]] bool SupportsCachedRendering() const override { return false; }
		[[nodiscard]] bool WantsFrameTick() const override { return playing_; }
		[[nodiscard]] bool IsFocusable() const override { return false; }
		bool HitTest(ID2D1Factory1*, D2D1_POINT_2F) const override { return false; }
		[[nodiscard]] fusion::ui::CursorKind CursorAt(D2D1_POINT_2F) const override {
			return fusion::ui::CursorKind::None;
		}

		// Play / Pause；返回切换后的状态。
		bool Toggle() {
			playing_ = !playing_;
			if (!playing_) {
				// 暂停：用当前角度再画一帧，保证画面停在用户按下的那一瞬。
				DrawNow();
			}
			return playing_;
		}

		[[nodiscard]] bool Playing() const { return playing_; }

		void Render(ID2D1DeviceContext*) override {
			if (!playing_ || canvas_ == nullptr) {
				return;
			}
			angle_ += 0.030f;
			if (angle_ > 6.2831853f) {
				angle_ -= 6.2831853f;
			}
			DrawNow();
		}

	private:
		void DrawNow() {
			if (canvas_ == nullptr) {
				return;
			}
			canvas_demo::DrawScene(*canvas_, width_, height_, angle_);
			canvas_->MarkDirty();
		}

		::ui::Canvas* canvas_ = nullptr;
		float width_ = 320.0f;
		float height_ = 200.0f;
		float angle_ = 0.0f;
		bool playing_ = false;
	};

} // namespace gallery

#endif  // FUSION_GALLERY_CANVAS_DEMO_HPP
