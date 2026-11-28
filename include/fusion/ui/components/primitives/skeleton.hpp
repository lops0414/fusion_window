#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_SKELETON_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_SKELETON_HPP

// Skeleton：骨架屏（shadcn skeleton）。
//
// 规格：muted 填充 + shimmer 1200ms 无限循环（R23 `motionShimmer`，UIAnimation 后端
// `ui::animate` 无限轮次）；可设宽高/圆角。动画只改视觉（一条移动高光），不动布局。
// reduced-motion 时静态灰块（R23 唯一允许的瞬时终值）。

#include "fusion/ui/core/animation.hpp"
#include "fusion/ui/components/primitives/label.hpp"

namespace fusion::ui {
	namespace detail {

		class Skeleton final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			struct Options {
				// 顺序 = 调用点惯用顺序（.width → .height → .radius）。
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height = 16.0f;
				Property<float> radius{ 6.0f };
				// a == 0 → 跟随主题（muted / mutedForeground）
				Property<D2D1_COLOR_F> fill{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> shimmerColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
			};

			struct Slots {};
			struct Events {};

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			Skeleton(Options& options, Slots&, Events&, const Context&)
				: options_(options),
				  fill_(options.fill),
				  shimmerColor_(options.shimmerColor),
				  radius_(options.radius),
				  shimmerDriver_([this]() { return shimmerValue_; },
					  [this](float value) {
						  shimmerValue_ = (std::clamp)(value, 0.0f, 1.0f);
						  MarkCacheDirty();
					  }) {
				WireProperties();
			}

			// 框架引导：主题色由 facade 解析后注入（a == 0 时生效）。
			void InitializeLook(const D2D1_COLOR_F& fillColor, const D2D1_COLOR_F& shimmerColor) {
				if (options_.fill.Get().a <= 0.0f) {
					options_.fill.StoreSilently(fillColor);
				}
				if (options_.shimmerColor.Get().a <= 0.0f) {
					options_.shimmerColor.StoreSilently(shimmerColor);
				}
			}

			// 持续 shimmer：宿主据此持续排帧（reduced-motion 下静止）。
			[[nodiscard]] bool IsAnimating() const override {
				return !::ui::AnimationRuntime::ReducedMotion();
			}

			[[nodiscard]] bool IsDynamic() const override { return true; }

			[[nodiscard]] bool SupportsCachedRendering() const override { return false; }

			void OnAttachAnimations() override {
				if (shimmerStarted_ || ::ui::AnimationRuntime::ReducedMotion()) {
					return;
				}
				shimmerStarted_ = true;
				// R23 motionShimmer：1200ms Linear 无限。走 ui::animate（UIAnimation 后端），
				// 禁止每帧手写插值。
				shimmerAnimation_ = ::ui::animate_for(this, shimmerDriver_,
					{ ::ui::KeyframeOf<float>{ 0.0f, 0.0f }, ::ui::KeyframeOf<float>{ 1.0f, 1.0f } },
					{ .duration = 1.2, .easing = ::ui::Easing::Linear, .iterations = ::ui::kForever });
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!context) {
					return;
				}
				const float radius = (std::max)(0.0f, static_cast<float>(radius_));
				prims::FillRounded(context, bounds_, radius, fill_);
				if (::ui::AnimationRuntime::ReducedMotion()) {
					return;
				}
				// 高光带：从左到右循环，宽 = 40% 控件宽；三层不同 alpha 模拟柔和边缘。
				const float width = bounds_.right - bounds_.left;
				const float height = bounds_.bottom - bounds_.top;
				if (width <= 1.0f || height <= 1.0f) {
					return;
				}
				const float bandWidth = (std::max)(8.0f, width * 0.40f);
				const float travel = width + bandWidth;
				const float center = bounds_.left - bandWidth * 0.5f + travel * shimmerValue_;
				const float alphas[3] = { 0.05f, 0.10f, 0.16f };
				const float scales[3] = { 1.0f, 0.66f, 0.32f };
				for (int index = 0; index < 3; ++index) {
					const float band = bandWidth * scales[index];
					const D2D1_RECT_F rect = D2D1::RectF(center - band * 0.5f, bounds_.top,
						center + band * 0.5f, bounds_.bottom);
					const D2D1_RECT_F clipped = D2D1::RectF(
						(std::max)(rect.left, bounds_.left), rect.top,
						(std::min)(rect.right, bounds_.right), rect.bottom);
					const float bandRadius = (std::min)(radius, band * 0.5f);
					prims::FillRounded(context, clipped, bandRadius, shimmerColor_, alphas[index], SharedBrushSlot::Secondary);
				}
			}

			// 诊断/自检：当前 shimmer 进度（0..1）。
			[[nodiscard]] float ShimmerProgress() const { return shimmerValue_; }

			// facade 转发用：圆角是可写状态（默认 6）。
			[[nodiscard]] Property<float>& RadiusProperty() { return radius_; }
			[[nodiscard]] const Property<float>& RadiusProperty() const { return radius_; }

		private:
			void WireProperties() {
				radius_.AddOnDirty([this] { MarkContentChanged(); });
				fill_.AddOnDirty([this] { MarkContentChanged(); });
				shimmerColor_.AddOnDirty([this] { MarkContentChanged(); });
			}

			Options& options_;
			Property<D2D1_COLOR_F>& fill_;          // = options_.fill
			Property<D2D1_COLOR_F>& shimmerColor_;  // = options_.shimmerColor
			Property<float>& radius_;               // = options_.radius
			 Property<float&> shimmerDriver_;
			::ui::Animation shimmerAnimation_{};
			float shimmerValue_ = 0.0f;
			bool shimmerStarted_ = false;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_SKELETON_HPP
