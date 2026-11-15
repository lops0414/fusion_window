#ifndef FUSION_GALLERY_WINUI_ICONS_HPP
#define FUSION_GALLERY_WINUI_ICONS_HPP

// 照着 WinUI 3 Gallery 截图一比一复刻的自绘视图。
//
// 为什么自绘而不是拼组件：截图里的图标（20+ 个 Fluent 线条图标）、hero 渐变、
// 卡片网格都需要像素级控制，组件库现有的 TextBlock/Button 无法表达。这里用
// 一个 UIComponent 覆盖整窗，内部按"设计坐标 1148x695"绘制，再等比缩放到窗口。
//
// 设计坐标锚点（照截图量的）：
//   左栏宽 232，标题栏高 36，内容区 x 从 262 开始
//   hero 卡片 y 62..245，6 张入口卡 y 268..390，样本网格从 y 455 起

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "fusion/ui/api/native_ui.hpp"

namespace gallery {

	namespace gd = fusion::ui::detail;
	using Microsoft::WRL::ComPtr;
	using fusion::ui::CursorKind;
	using fusion::ui::KeyModifiers;

	enum class Icon {
		None,
		Back,
		App,
		Minimize,
		Maximize,
		Close,
		Hamburger,
		Search,
		Home,
		Palette,
		Accessibility,
		Samples,
		BasicInput,
		Collections,
		DateTime,
		Dialogs,
		Layout,
		Media,
		Menus,
		Motion,
		Navigation,
		Scrolling,
		Status,
		Styles,
		System,
		Settings,
		ChevronDown,
		ChevronRight,
		BoxBlue,
		GridBlue,
		GitHub,
		Toolbox,
		Blocks,
		Braces,
		Camera,
		Clipboard,
		File,
		Items,
		Map,
		Pad,
		Scroll,
		Selector,
	};

	namespace paint {

		inline D2D1_COLOR_F Rgb(int r, int g, int b, float a = 1.0f) {
			return D2D1::ColorF(static_cast<float>(r) / 255.0f, static_cast<float>(g) / 255.0f, static_cast<float>(b) / 255.0f, a);
		}

		inline ID2D1SolidColorBrush* Brush(ID2D1DeviceContext* ctx, ComPtr<ID2D1SolidColorBrush>& slot, const D2D1_COLOR_F& color) {
			if (!slot) {
				ctx->CreateSolidColorBrush(color, &slot);
			}
			if (slot) {
				slot->SetColor(color);
			}
			return slot.Get();
		}

	}

	// 线条图标：统一 1.4px 描边、圆头圆角，风格对齐 Fluent 图标。
	class IconPainter {
	public:
		IconPainter(ID2D1DeviceContext* ctx, ComPtr<ID2D1SolidColorBrush>& brush)
			: ctx_(ctx), brush_(brush) {
		}

		void Draw(Icon icon, const D2D1_RECT_F& r, const D2D1_COLOR_F& color, float stroke = 1.4f) {
			auto* b = paint::Brush(ctx_, brush_, color);
			if (!b) {
				return;
			}
			const float w = r.right - r.left;
			const float h = r.bottom - r.top;
			const float cx = (r.left + r.right) * 0.5f;
			const float cy = (r.top + r.bottom) * 0.5f;
			const float s = (std::min)(w, h);
			auto x = [&](float t) { return r.left + w * t; };
			auto y = [&](float t) { return r.top + h * t; };
			const float k = s * 0.5f;

			switch (icon) {
			case Icon::Back:
			case Icon::ChevronRight:
				ctx_->DrawLine(D2D1::Point2F(x(0.62f), y(0.18f)), D2D1::Point2F(x(0.34f), y(0.5f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.34f), y(0.5f)), D2D1::Point2F(x(0.62f), y(0.82f)), b, stroke);
				break;
			case Icon::ChevronDown:
				ctx_->DrawLine(D2D1::Point2F(x(0.2f), y(0.4f)), D2D1::Point2F(x(0.5f), y(0.68f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.5f), y(0.68f)), D2D1::Point2F(x(0.8f), y(0.4f)), b, stroke);
				break;
			case Icon::Minimize:
				ctx_->DrawLine(D2D1::Point2F(x(0.2f), y(0.5f)), D2D1::Point2F(x(0.8f), y(0.5f)), b, stroke);
				break;
			case Icon::Maximize:
				ctx_->DrawRectangle(D2D1::RectF(x(0.2f), y(0.2f), x(0.8f), y(0.8f)), b, stroke);
				break;
			case Icon::Close:
				ctx_->DrawLine(D2D1::Point2F(x(0.24f), y(0.24f)), D2D1::Point2F(x(0.76f), y(0.76f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.76f), y(0.24f)), D2D1::Point2F(x(0.24f), y(0.76f)), b, stroke);
				break;
			case Icon::Hamburger:
				for (int i = 0; i < 3; ++i) {
					const float t = 0.28f + 0.22f * static_cast<float>(i);
					ctx_->DrawLine(D2D1::Point2F(x(0.15f), y(t)), D2D1::Point2F(x(0.85f), y(t)), b, stroke);
				}
				break;
			case Icon::Search:
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x(0.44f), y(0.44f)), k * 0.3f, k * 0.3f), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.65f), y(0.65f)), D2D1::Point2F(x(0.85f), y(0.85f)), b, stroke);
				break;
			case Icon::App:
			case Icon::BoxBlue: {
				auto* fill = paint::Brush(ctx_, brush2_, color);
				ctx_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x(0.08f), y(0.08f), x(0.92f), y(0.92f)), s * 0.18f, s * 0.18f), fill);
				auto* white = paint::Brush(ctx_, brush3_, D2D1::ColorF(D2D1::ColorF::White));
				ctx_->DrawLine(D2D1::Point2F(x(0.3f), y(0.5f)), D2D1::Point2F(x(0.7f), y(0.5f)), white, stroke * 1.2f);
				ctx_->DrawLine(D2D1::Point2F(x(0.5f), y(0.3f)), D2D1::Point2F(x(0.5f), y(0.7f)), white, stroke * 1.2f);
				break;
			}
			case Icon::Home:
				ctx_->DrawLine(D2D1::Point2F(x(0.14f), y(0.48f)), D2D1::Point2F(x(0.5f), y(0.16f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.5f), y(0.16f)), D2D1::Point2F(x(0.86f), y(0.48f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.24f), y(0.44f)), D2D1::Point2F(x(0.24f), y(0.84f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.76f), y(0.44f)), D2D1::Point2F(x(0.76f), y(0.84f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.24f), y(0.84f)), D2D1::Point2F(x(0.76f), y(0.84f)), b, stroke);
				break;
			case Icon::Palette:
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), k * 0.72f, k * 0.72f), b, stroke);
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x(0.36f), y(0.42f)), k * 0.1f, k * 0.1f), b, stroke);
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x(0.62f), y(0.38f)), k * 0.1f, k * 0.1f), b, stroke);
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x(0.68f), y(0.66f)), k * 0.1f, k * 0.1f), b, stroke);
				break;
			case Icon::Accessibility:
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, y(0.24f)), k * 0.14f, k * 0.14f), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.5f), y(0.36f)), D2D1::Point2F(x(0.5f), y(0.62f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.24f), y(0.44f)), D2D1::Point2F(x(0.76f), y(0.44f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.5f), y(0.62f)), D2D1::Point2F(x(0.32f), y(0.86f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.5f), y(0.62f)), D2D1::Point2F(x(0.68f), y(0.86f)), b, stroke);
				break;
			case Icon::Samples:
			case Icon::Collections:
				ctx_->DrawRectangle(D2D1::RectF(x(0.16f), y(0.16f), x(0.46f), y(0.46f)), b, stroke);
				ctx_->DrawRectangle(D2D1::RectF(x(0.54f), y(0.16f), x(0.84f), y(0.46f)), b, stroke);
				ctx_->DrawRectangle(D2D1::RectF(x(0.16f), y(0.54f), x(0.46f), y(0.84f)), b, stroke);
				ctx_->DrawRectangle(D2D1::RectF(x(0.54f), y(0.54f), x(0.84f), y(0.84f)), b, stroke);
				break;
			case Icon::BasicInput:
				ctx_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x(0.1f), y(0.3f), x(0.9f), y(0.74f)), s * 0.08f, s * 0.08f), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.28f), y(0.42f)), D2D1::Point2F(x(0.72f), y(0.42f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.3f), y(0.62f)), D2D1::Point2F(x(0.7f), y(0.62f)), b, stroke);
				break;
			case Icon::DateTime:
				ctx_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x(0.14f), y(0.2f), x(0.86f), y(0.84f)), s * 0.08f, s * 0.08f), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.14f), y(0.4f)), D2D1::Point2F(x(0.86f), y(0.4f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.32f), y(0.12f)), D2D1::Point2F(x(0.32f), y(0.26f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.68f), y(0.12f)), D2D1::Point2F(x(0.68f), y(0.26f)), b, stroke);
				break;
			case Icon::Dialogs:
				ctx_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x(0.1f), y(0.24f), x(0.7f), y(0.7f)), s * 0.08f, s * 0.08f), b, stroke);
				ctx_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x(0.3f), y(0.42f), x(0.9f), y(0.86f)), s * 0.08f, s * 0.08f), b, stroke);
				break;
			case Icon::Layout:
				ctx_->DrawRectangle(D2D1::RectF(x(0.12f), y(0.16f), x(0.88f), y(0.84f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.38f), y(0.16f)), D2D1::Point2F(x(0.38f), y(0.84f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.38f), y(0.5f)), D2D1::Point2F(x(0.88f), y(0.5f)), b, stroke);
				break;
			case Icon::Media:
				ctx_->DrawRectangle(D2D1::RectF(x(0.12f), y(0.2f), x(0.88f), y(0.8f)), b, stroke);
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x(0.32f), y(0.38f)), k * 0.1f, k * 0.1f), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.16f), y(0.74f)), D2D1::Point2F(x(0.44f), y(0.5f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.44f), y(0.5f)), D2D1::Point2F(x(0.84f), y(0.76f)), b, stroke);
				break;
			case Icon::Menus:
				for (int i = 0; i < 3; ++i) {
					const float t = 0.28f + 0.22f * static_cast<float>(i);
					ctx_->DrawLine(D2D1::Point2F(x(0.14f), y(t)), D2D1::Point2F(x(0.86f), y(t)), b, stroke);
				}
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x(0.24f), y(0.28f)), k * 0.06f, k * 0.06f), b, stroke);
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x(0.24f), y(0.5f)), k * 0.06f, k * 0.06f), b, stroke);
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x(0.24f), y(0.72f)), k * 0.06f, k * 0.06f), b, stroke);
				break;
			case Icon::Motion:
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), k * 0.7f, k * 0.7f), b, stroke * 0.8f);
				ctx_->DrawLine(D2D1::Point2F(x(0.5f), y(0.22f)), D2D1::Point2F(x(0.66f), y(0.5f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.66f), y(0.5f)), D2D1::Point2F(x(0.5f), y(0.78f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.5f), y(0.78f)), D2D1::Point2F(x(0.34f), y(0.5f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.34f), y(0.5f)), D2D1::Point2F(x(0.5f), y(0.22f)), b, stroke);
				break;
			case Icon::Navigation:
				ctx_->DrawLine(D2D1::Point2F(x(0.2f), y(0.5f)), D2D1::Point2F(x(0.8f), y(0.5f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.56f), y(0.26f)), D2D1::Point2F(x(0.8f), y(0.5f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.8f), y(0.5f)), D2D1::Point2F(x(0.56f), y(0.74f)), b, stroke);
				break;
			case Icon::Scrolling:
				ctx_->DrawLine(D2D1::Point2F(x(0.5f), y(0.14f)), D2D1::Point2F(x(0.5f), y(0.86f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.32f), y(0.32f)), D2D1::Point2F(x(0.5f), y(0.14f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.68f), y(0.32f)), D2D1::Point2F(x(0.5f), y(0.14f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.32f), y(0.68f)), D2D1::Point2F(x(0.5f), y(0.86f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.68f), y(0.68f)), D2D1::Point2F(x(0.5f), y(0.86f)), b, stroke);
				break;
			case Icon::Status:
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), k * 0.7f, k * 0.7f), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.5f), y(0.46f)), D2D1::Point2F(x(0.5f), y(0.7f)), b, stroke);
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x(0.5f), y(0.32f)), k * 0.06f, k * 0.06f), b, stroke);
				break;
			case Icon::Styles:
				ctx_->DrawLine(D2D1::Point2F(x(0.2f), y(0.76f)), D2D1::Point2F(x(0.62f), y(0.2f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.34f), y(0.86f)), D2D1::Point2F(x(0.76f), y(0.3f)), b, stroke);
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x(0.76f), y(0.76f)), k * 0.16f, k * 0.16f), b, stroke);
				break;
			case Icon::System:
				ctx_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x(0.1f), y(0.18f), x(0.9f), y(0.68f)), s * 0.06f, s * 0.06f), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.5f), y(0.68f)), D2D1::Point2F(x(0.5f), y(0.84f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.32f), y(0.86f)), D2D1::Point2F(x(0.68f), y(0.86f)), b, stroke);
				break;
			case Icon::Settings:
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), k * 0.3f, k * 0.3f), b, stroke);
				for (int i = 0; i < 8; ++i) {
					const float a = static_cast<float>(i) * 3.14159265f / 4.0f;
					const float c = std::cos(a);
					const float sn = std::sin(a);
					ctx_->DrawLine(D2D1::Point2F(cx + c * k * 0.45f, cy + sn * k * 0.45f),
						D2D1::Point2F(cx + c * k * 0.7f, cy + sn * k * 0.7f), b, stroke);
				}
				break;
			case Icon::GitHub:
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), k * 0.68f, k * 0.68f), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.4f), y(0.7f)), D2D1::Point2F(x(0.4f), y(0.84f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.6f), y(0.7f)), D2D1::Point2F(x(0.6f), y(0.84f)), b, stroke);
				break;
			case Icon::Toolbox:
				ctx_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x(0.1f), y(0.42f), x(0.9f), y(0.84f)), s * 0.08f, s * 0.08f), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.36f), y(0.42f)), D2D1::Point2F(x(0.36f), y(0.28f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.36f), y(0.28f)), D2D1::Point2F(x(0.64f), y(0.28f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.64f), y(0.28f)), D2D1::Point2F(x(0.64f), y(0.42f)), b, stroke);
				break;
			case Icon::Blocks:
				ctx_->DrawRectangle(D2D1::RectF(x(0.6f), y(0.6f), x(0.86f), y(0.86f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.14f), y(0.76f)), D2D1::Point2F(x(0.46f), y(0.2f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.46f), y(0.2f)), D2D1::Point2F(x(0.7f), y(0.52f)), b, stroke);
				break;
			case Icon::Braces:
				ctx_->DrawLine(D2D1::Point2F(x(0.42f), y(0.18f)), D2D1::Point2F(x(0.3f), y(0.3f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.3f), y(0.3f)), D2D1::Point2F(x(0.3f), y(0.44f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.3f), y(0.44f)), D2D1::Point2F(x(0.22f), y(0.5f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.22f), y(0.5f)), D2D1::Point2F(x(0.3f), y(0.56f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.3f), y(0.56f)), D2D1::Point2F(x(0.3f), y(0.7f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.3f), y(0.7f)), D2D1::Point2F(x(0.42f), y(0.82f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.58f), y(0.18f)), D2D1::Point2F(x(0.7f), y(0.3f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.7f), y(0.3f)), D2D1::Point2F(x(0.7f), y(0.44f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.7f), y(0.44f)), D2D1::Point2F(x(0.78f), y(0.5f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.78f), y(0.5f)), D2D1::Point2F(x(0.7f), y(0.56f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.7f), y(0.56f)), D2D1::Point2F(x(0.7f), y(0.7f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.7f), y(0.7f)), D2D1::Point2F(x(0.58f), y(0.82f)), b, stroke);
				break;
			case Icon::Camera:
				ctx_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x(0.1f), y(0.28f), x(0.9f), y(0.82f)), s * 0.1f, s * 0.1f), b, stroke);
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, y(0.55f)), k * 0.26f, k * 0.26f), b, stroke);
				break;
			case Icon::Clipboard:
				ctx_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x(0.2f), y(0.2f), x(0.8f), y(0.86f)), s * 0.08f, s * 0.08f), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.36f), y(0.2f)), D2D1::Point2F(x(0.36f), y(0.12f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.64f), y(0.2f)), D2D1::Point2F(x(0.64f), y(0.12f)), b, stroke);
				break;
			case Icon::File:
				ctx_->DrawLine(D2D1::Point2F(x(0.28f), y(0.14f)), D2D1::Point2F(x(0.62f), y(0.14f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.62f), y(0.14f)), D2D1::Point2F(x(0.82f), y(0.34f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.82f), y(0.34f)), D2D1::Point2F(x(0.82f), y(0.86f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.82f), y(0.86f)), D2D1::Point2F(x(0.28f), y(0.86f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.28f), y(0.86f)), D2D1::Point2F(x(0.28f), y(0.14f)), b, stroke);
				break;
			case Icon::Items:
				ctx_->DrawRectangle(D2D1::RectF(x(0.14f), y(0.14f), x(0.5f), y(0.5f)), b, stroke);
				ctx_->DrawRectangle(D2D1::RectF(x(0.56f), y(0.14f), x(0.88f), y(0.5f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.2f), y(0.68f)), D2D1::Point2F(x(0.88f), y(0.68f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.2f), y(0.84f)), D2D1::Point2F(x(0.66f), y(0.84f)), b, stroke);
				break;
			case Icon::Map:
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), k * 0.68f, k * 0.68f), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.16f), y(0.5f)), D2D1::Point2F(x(0.84f), y(0.5f)), b, stroke);
				ctx_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), k * 0.3f, k * 0.66f), b, stroke);
				break;
			case Icon::Pad:
				ctx_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x(0.1f), y(0.2f), x(0.9f), y(0.8f)), s * 0.1f, s * 0.1f), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.22f), y(0.86f)), D2D1::Point2F(x(0.22f), y(0.94f)), b, stroke);
				break;
			case Icon::Scroll:
				ctx_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x(0.12f), y(0.16f), x(0.88f), y(0.84f)), s * 0.08f, s * 0.08f), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.12f), y(0.3f)), D2D1::Point2F(x(0.88f), y(0.3f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.24f), y(0.4f)), D2D1::Point2F(x(0.24f), y(0.76f)), b, stroke);
				break;
			case Icon::Selector:
				ctx_->DrawLine(D2D1::Point2F(x(0.14f), y(0.5f)), D2D1::Point2F(x(0.86f), y(0.5f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.36f), y(0.5f)), D2D1::Point2F(x(0.36f), y(0.76f)), b, stroke);
				ctx_->DrawLine(D2D1::Point2F(x(0.64f), y(0.5f)), D2D1::Point2F(x(0.64f), y(0.76f)), b, stroke);
				break;
			default:
				break;
			}
		}

	private:
		ID2D1DeviceContext* ctx_;
		ComPtr<ID2D1SolidColorBrush>& brush_;
		ComPtr<ID2D1SolidColorBrush> brush2_;
		ComPtr<ID2D1SolidColorBrush> brush3_;
	};

}

#endif  // FUSION_GALLERY_WINUI_ICONS_HPP
