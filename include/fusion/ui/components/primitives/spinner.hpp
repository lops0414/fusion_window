#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_SPINNER_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_SPINNER_HPP

// Spinner：持续旋转的加载指示器（Radix 风格：淡轨道圆 + accent 弧）。
//
// 弧几何只建一次（单位圆上的 270° 弧），每帧靠变换矩阵旋转，
// 避免每帧 CreatePathGeometry 带来的分配与重建开销。

#include "fusion/ui/components/data/tabs.hpp"


namespace fusion::ui {
	namespace detail {

		class Spinner final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			struct Options {
				float strokeWidth = 3.0f;   // 构造期常量
				Property<D2D1_COLOR_F> accentColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> trackColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height{};
			};

			struct Slots {};
			struct Events {};

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			Spinner(Options& options, Slots&, Events&, const Context& context)
				: options_(options),
				  d2dFactory_(context.d2dFactory),
				  accentColor_(options.accentColor),
				  trackColor_(options.trackColor),
				  strokeWidth_(options.strokeWidth) {
				WireProperties();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Spinner(ComPtr<ID2D1Factory1> d2dFactory, const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& trackColor, float strokeWidth = 3.0f)
				: storage_(std::in_place),
				  options_(storage_->options),
				  d2dFactory_(std::move(d2dFactory)),
				  accentColor_(options_.accentColor),
				  trackColor_(options_.trackColor),
				  strokeWidth_(strokeWidth) {
				options_.strokeWidth = strokeWidth;
				StoreIfUnset(options_.accentColor, accentColor);
				StoreIfUnset(options_.trackColor, trackColor);
				WireProperties();
			}

			void InitializeLook(const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& trackColor) {
				StoreIfUnset(options_.accentColor, accentColor);
				StoreIfUnset(options_.trackColor, trackColor);
			}

			static void StoreIfUnset(Property<D2D1_COLOR_F>& property, const D2D1_COLOR_F& value) {
				if (property.Get().a <= 0.0f) {
					property.StoreSilently(value);
				}
			}

			// 一直在转：让宿主持续重绘。
			bool IsAnimating() const override { return true; }
			bool IsDynamic() const override { return true; }

			void Render(ID2D1DeviceContext* context) override {
				const float size = (std::min)(bounds_.right - bounds_.left, bounds_.bottom - bounds_.top);
				const float radius = size * 0.5f - strokeWidth_ * 0.5f;
				if (radius <= 0.5f) {
					return;
				}
				const D2D1_POINT_2F center = D2D1::Point2F((bounds_.left + bounds_.right) * 0.5f, (bounds_.top + bounds_.bottom) * 0.5f);
				context->DrawEllipse(D2D1::Ellipse(center, radius, radius),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, trackColor_, 0.35f), strokeWidth_);

				if (!EnsureArc(context)) {
					return;
				}
				const double seconds = static_cast<double>(GetTickCount64()) * 0.001;
				const float degrees = static_cast<float>(seconds * 2.4) * 360.0f;
				const auto transform = D2D1::Matrix3x2F::Scale(radius, radius)
					* D2D1::Matrix3x2F::Rotation(degrees)
					* D2D1::Matrix3x2F::Translation(center.x, center.y);
				D2D1_MATRIX_3X2_F previous{};
				context->GetTransform(&previous);
				context->SetTransform(transform);
				// 几何被缩放了 radius 倍，线宽要按比例传回真实像素。
				context->DrawGeometry(arc_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_), strokeWidth_ / radius);
				// 必须还原宿主的环境变换：写死 Identity 会把后续兄弟控件画到错误坐标。
				context->SetTransform(previous);
			}

		private:
			bool EnsureArc(ID2D1DeviceContext* context) {
				if (arc_) {
					return true;
				}
				// 几何是工厂域对象：必须由**绘制上下文所属的同一个工厂实例**创建。
				// 两套工厂并用时，DrawGeometry 会让这一帧 EndDraw 返回
				// D2DERR_WRONG_FACTORY，之后录进命令列表的内容整段丢失（兄弟们跟着消失）。
				ComPtr<ID2D1Factory> contextFactory;
				if (context) {
					context->GetFactory(&contextFactory);
				}
				aver::verify(d2dFactory_ && contextFactory.Get() == d2dFactory_.Get(),
					"Spinner 的 PathGeometry 与绘制上下文必须来自同一个 ID2D1Factory 实例，否则整帧会 D2DERR_WRONG_FACTORY");
				if (FAILED(d2dFactory_->CreatePathGeometry(&arc_)) || !arc_) {
					return false;
				}
				ComPtr<ID2D1GeometrySink> sink;
				if (FAILED(arc_->Open(&sink)) || !sink) {
					arc_.Reset();
					return false;
				}
				// 单位圆上从 0° 顺时针扫 270°（终点在正上方，y 轴向下）。
				sink->BeginFigure(D2D1::Point2F(1.0f, 0.0f), D2D1_FIGURE_BEGIN_FILLED);
				sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(0.0f, -1.0f), D2D1::SizeF(1.0f, 1.0f), 0.0f,
					D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
				sink->EndFigure(D2D1_FIGURE_END_OPEN);
				sink->Close();
				return true;
			}

			ComPtr<ID2D1Factory1> d2dFactory_;
			ComPtr<ID2D1PathGeometry> arc_;
			void WireProperties() {
				accentColor_.AddOnDirty([this] { MarkContentChanged(); });
				trackColor_.AddOnDirty([this] { MarkContentChanged(); });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Property<D2D1_COLOR_F>& accentColor_;   // = options_.accentColor
			Property<D2D1_COLOR_F>& trackColor_;    // = options_.trackColor
			float strokeWidth_ = 3.0f;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_SPINNER_HPP
