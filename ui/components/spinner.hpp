#pragma once

// Spinner：持续旋转的加载指示器（Radix 风格，accent 弧线）。

#include "ui/components/tabs.hpp"

namespace fusion::ui {
	namespace detail {

		class Spinner final : public UIComponent {
		public:
			Spinner(ComPtr<ID2D1Factory1> d2dFactory,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& trackColor,
				float strokeWidth = 3.0f)
				: d2dFactory_(std::move(d2dFactory)),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  trackColor_(MakeColorProperty(trackColor, [this]() { MarkContentChanged(); })),
				  strokeWidth_(strokeWidth) {
			}

			// 一直在转：让宿主持续重绘。
			bool IsAnimating() const override { return true; }
			bool IsDynamic() const override { return true; }

			void Render(ID2D1DeviceContext* context) override {
				const float size = (std::min)(bounds_.right - bounds_.left, bounds_.bottom - bounds_.top);
				const float radius = size * 0.5f - strokeWidth_;
				if (radius <= 0.0f) {
					return;
				}
				const D2D1_POINT_2F center = D2D1::Point2F((bounds_.left + bounds_.right) * 0.5f, (bounds_.top + bounds_.bottom) * 0.5f);
				context->DrawEllipse(D2D1::Ellipse(center, radius, radius), PrepareSharedBrush(context, SharedBrushSlot::Primary, trackColor_, 0.5f), strokeWidth_);
				const double seconds = static_cast<double>(GetTickCount64()) * 0.001;
				const float start = static_cast<float>(seconds * 2.4) * 3.14159265f * 2.0f;
				ComPtr<ID2D1PathGeometry> path;
				if (FAILED(d2dFactory_->CreatePathGeometry(&path)) || !path) {
					return;
				}
				ComPtr<ID2D1GeometrySink> sink;
				if (FAILED(path->Open(&sink)) || !sink) {
					return;
				}
				sink->BeginFigure(center, D2D1_FIGURE_BEGIN_FILLED);
				sink->AddArc(D2D1::ArcSegment(
					D2D1::Point2F(center.x + radius * std::cos(start), center.y + radius * std::sin(start)),
					D2D1::SizeF(radius, radius), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
				sink->EndFigure(D2D1_FIGURE_END_OPEN);
				sink->Close();
				context->DrawGeometry(path.Get(), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_), strokeWidth_);
			}

		private:
			ComPtr<ID2D1Factory1> d2dFactory_;
			ColorProperty accentColor_;
			ColorProperty trackColor_;
			float strokeWidth_ = 3.0f;
		};

	} // namespace detail
} // namespace fusion::ui