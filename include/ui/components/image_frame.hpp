#pragma once

// ImageFrame：图片占位框。

#include "ui/components/button.hpp"
#include "ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class ImageFrame final : public UIComponent {
		public:
			ImageFrame(const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& mutedColor)
				: outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  mutedColor_(MakeColorProperty(mutedColor, [this]() { MarkContentChanged(); })),
				  scrollX_(0.0f, [this]() { MarkCacheDirty(); }),
				  scrollY_(0.0f, [this]() { MarkCacheDirty(); }),
				  hScrollBar_(ScrollOrientation::Horizontal, mutedColor, accentColor, outlineColor, 0.0f, 1.0f / 1.65f, nullptr),
				  vScrollBar_(ScrollOrientation::Vertical, mutedColor, accentColor, outlineColor, 0.0f, 1.0f / 1.75f, nullptr),
				  scrollX(scrollX_),
				  scrollY(scrollY_) {
				hScrollBar_.SetSuppressOutline(true);
				vScrollBar_.SetSuppressOutline(true);
				// 表面：旧硬编码是 `RoundedRect(bounds_, 14, 14)` 填充 + 1px 描边；
				// 内容视区（图片/遮罩/滚动条）的四边 12px 内边距由 SurfaceStyle 驱动。
				surface_ = SurfaceStyle::Uniform(1.0f, outlineColor, 14.0f,
					EdgeInsets{ 12.0f, 12.0f, 12.0f, 12.0f });
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Arrow; }
			bool IsAnimating() const override {
				return UIComponent::IsAnimating() || hScrollBar_.IsAnimating() || vScrollBar_.IsAnimating();
			}
			bool WantsFrameTick() const override {
				return IsAnimating()
					|| HorizontalScrollRevealActive() || VerticalScrollRevealActive()
					|| HorizontalScrollNeedsFadeOut() || VerticalScrollNeedsFadeOut();
			}

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"horizontalScrollbarVisibility", 0.0f);
				RegisterAnimationSlot(L"verticalScrollbarVisibility", 0.0f);
				hScrollBar_.AttachAnimationSystem(animator_);
				vScrollBar_.AttachAnimationSystem(animator_);
			}

			void ApplyScrollOffset(float x, float y) {
				scrollX_ = Clamp01(x);
				scrollY_ = Clamp01(y);
				MarkCacheDirty();
			}

			void Render(ID2D1DeviceContext* context) override {
				const auto metrics = ComputeMetrics();
				UpdateScrollBarAnimations(metrics);
				// 表面：填充/边框由 SurfaceStyle 驱动；图片/遮罩绘制本身不动，只用它算内容视区。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, bounds_, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, mutedColor_));
				const float offsetX = (metrics.contentWidth - metrics.viewportWidth) * scrollX_;
				const float offsetY = (metrics.contentHeight - metrics.viewportHeight) * scrollY_;
				context->PushAxisAlignedClip(metrics.viewport, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				for (int row = 0; row < 5; ++row) {
					for (int col = 0; col < 8; ++col) {
						const float tileW = metrics.contentWidth / 8.0f;
						const float tileH = metrics.contentHeight / 5.0f;
						const float left = metrics.viewport.left + tileW * col - offsetX;
						const float top = metrics.viewport.top + tileH * row - offsetY;
						const float alpha = ((row + col) % 2 == 0) ? 0.18f : 0.08f;
						context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left, top, left + tileW - 8.0f, top + tileH - 8.0f), 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, alpha));
					}
				}
				auto* accentBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.78f);
				context->DrawLine(D2D1::Point2F(metrics.viewport.left + 16.0f - offsetX, metrics.viewport.top + metrics.contentHeight * 0.72f - offsetY), D2D1::Point2F(metrics.viewport.left + metrics.contentWidth * 0.45f - offsetX, metrics.viewport.top + metrics.contentHeight * 0.34f - offsetY), accentBrush, 2.0f);
				context->DrawLine(D2D1::Point2F(metrics.viewport.left + metrics.contentWidth * 0.45f - offsetX, metrics.viewport.top + metrics.contentHeight * 0.34f - offsetY), D2D1::Point2F(metrics.viewport.left + metrics.contentWidth - 16.0f - offsetX, metrics.viewport.top + metrics.contentHeight * 0.64f - offsetY), accentBrush, 2.0f);
				context->PopAxisAlignedClip();

				const D2D1_RECT_F baseViewport = SurfaceViewport(bounds_, surface_);
				if (metrics.renderHorizontal) {
					hScrollBar_.bounds = D2D1::RectF(baseViewport.left, baseViewport.bottom - kScrollGutter, baseViewport.right, baseViewport.bottom);
					hScrollBar_.SetPageSize(1.0f / 1.65f);
					hScrollBar_.SetVisibilityOpacity(metrics.horizontalOpacity);
					hScrollBar_.SetExternalState(horizontalScrollHovered_ || dragMode_ == DragMode::Horizontal, dragMode_ == DragMode::Horizontal);
					hScrollBar_.ApplyExternalValue(scrollX_);
					hScrollBar_.Render(context);
				}
				if (metrics.renderVertical) {
					vScrollBar_.bounds = D2D1::RectF(baseViewport.right - kScrollGutter, baseViewport.top, baseViewport.right, baseViewport.bottom);
					vScrollBar_.SetPageSize(1.0f / 1.75f);
					vScrollBar_.SetVisibilityOpacity(metrics.verticalOpacity);
					vScrollBar_.SetExternalState(verticalScrollHovered_ || dragMode_ == DragMode::Vertical, dragMode_ == DragMode::Vertical);
					vScrollBar_.ApplyExternalValue(scrollY_);
					vScrollBar_.Render(context);
				}
				DrawSurfaceBorder(context, bounds_, frame.Scaled(1.0f, 0.55f),
					PrepareSharedBrush(context, SharedBrushSlot::Tertiary, outlineColor_, 1.0f));
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				const auto metrics = ComputeMetrics();
				dragMode_ = DragMode::None;
				if (metrics.showHorizontal && metrics.horizontalScroll.HitThumb(point)) {
					dragMode_ = DragMode::Horizontal;
					TouchHorizontalScrollReveal();
				}
				else if (metrics.showVertical && metrics.verticalScroll.HitThumb(point)) {
					dragMode_ = DragMode::Vertical;
					TouchVerticalScrollReveal();
				}
				if (dragMode_ != DragMode::None) {
					dragOrigin_ = point;
					originScrollX_ = scrollX_;
					originScrollY_ = scrollY_;
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				if (!pressed_ || dragMode_ == DragMode::None) {
					return;
				}
				const auto metrics = ComputeMetrics();
				if (dragMode_ == DragMode::Horizontal) {
					TouchHorizontalScrollReveal();
					const auto track = metrics.horizontalScroll.TrackBounds();
					const auto thumb = metrics.horizontalScroll.ThumbBounds();
					const float trackWidth = (std::max)(1.0f, (track.right - track.left) - (thumb.right - thumb.left));
					ApplyScrollOffset(Clamp01(originScrollX_ + (point.x - dragOrigin_.x) / trackWidth), scrollY_);
					return;
				}
				TouchVerticalScrollReveal();
				const auto track = metrics.verticalScroll.TrackBounds();
				const auto thumb = metrics.verticalScroll.ThumbBounds();
				const float trackHeight = (std::max)(1.0f, (track.bottom - track.top) - (thumb.bottom - thumb.top));
				ApplyScrollOffset(scrollX_, Clamp01(originScrollY_ + (point.y - dragOrigin_.y) / trackHeight));
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				dragMode_ = DragMode::None;
				UIComponent::OnPointerUp(point);
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered && dragMode_ == DragMode::None) {
					AssignAndDirty(horizontalScrollHovered_, false);
					AssignAndDirty(verticalScrollHovered_, false);
				}
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!PointInRect(bounds_, point)) {
					return false;
				}
				const float previous = scrollY_;
				ApplyScrollOffset(scrollX_, Clamp01(scrollY_ + (delta > 0 ? -0.05f : 0.05f)));
				const bool changed = !NearlyEqual(previous, scrollY_, 0.0001f);
				if (changed) {
					TouchVerticalScrollReveal();
				}
				return changed;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_LEFT) ApplyScrollOffset(Clamp01(scrollX_ - 0.04f), scrollY_);
				if (key == VK_RIGHT) ApplyScrollOffset(Clamp01(scrollX_ + 0.04f), scrollY_);
				if (key == VK_UP) ApplyScrollOffset(scrollX_, Clamp01(scrollY_ - 0.04f));
				if (key == VK_DOWN) ApplyScrollOffset(scrollX_, Clamp01(scrollY_ + 0.04f));
			}

			Property<float>& scrollX;
			Property<float>& scrollY;

		private:
			struct Metrics {
				D2D1_RECT_F viewport{ D2D1::RectF() };
				float viewportWidth = 0.0f;
				float viewportHeight = 0.0f;
				float contentWidth = 0.0f;
				float contentHeight = 0.0f;
				bool showHorizontal = false;
				bool showVertical = false;
				bool renderHorizontal = false;
				bool renderVertical = false;
				float horizontalOpacity = 0.0f;
				float verticalOpacity = 0.0f;
				ScrollbarState horizontalScroll{ ScrollOrientation::Horizontal };
				ScrollbarState verticalScroll{ ScrollOrientation::Vertical };
			};

			enum class DragMode {
				None,
				Horizontal,
				Vertical,
			};

			Metrics ComputeMetrics() const {
				Metrics metrics;
				const D2D1_RECT_F baseViewport = SurfaceViewport(bounds_, surface_);
				metrics.viewport = baseViewport;
				const float rawWidth = (std::max)(1.0f, baseViewport.right - baseViewport.left);
				const float rawHeight = (std::max)(1.0f, baseViewport.bottom - baseViewport.top);
				metrics.contentWidth = rawWidth * 1.65f;
				metrics.contentHeight = rawHeight * 1.75f;
				metrics.showHorizontal = metrics.contentWidth > rawWidth + 1.0f;
				metrics.showVertical = metrics.contentHeight > rawHeight + 1.0f;
				metrics.horizontalOpacity = HorizontalScrollOpacity();
				metrics.verticalOpacity = VerticalScrollOpacity();
				metrics.renderHorizontal = metrics.showHorizontal || metrics.horizontalOpacity > 0.01f;
				metrics.renderVertical = metrics.showVertical || metrics.verticalOpacity > 0.01f;
				if (metrics.renderVertical) {
					metrics.viewport.right -= kScrollGutter;
				}
				if (metrics.renderHorizontal) {
					metrics.viewport.bottom -= kScrollGutter;
				}
				metrics.viewportWidth = (std::max)(1.0f, metrics.viewport.right - metrics.viewport.left);
				metrics.viewportHeight = (std::max)(1.0f, metrics.viewport.bottom - metrics.viewport.top);
				if (metrics.renderHorizontal) {
					metrics.horizontalScroll.viewport = baseViewport;
					metrics.horizontalScroll.contentExtent = metrics.contentWidth;
					metrics.horizontalScroll.offset = scrollX_ * (std::max)(0.0f, metrics.contentWidth - metrics.viewportWidth);
					metrics.horizontalScroll.hovered = horizontalScrollHovered_ || dragMode_ == DragMode::Horizontal;
					metrics.horizontalScroll.dragging = dragMode_ == DragMode::Horizontal;
				}
				if (metrics.renderVertical) {
					metrics.verticalScroll.viewport = baseViewport;
					metrics.verticalScroll.contentExtent = metrics.contentHeight;
					metrics.verticalScroll.offset = scrollY_ * (std::max)(0.0f, metrics.contentHeight - metrics.viewportHeight);
					metrics.verticalScroll.hovered = verticalScrollHovered_ || dragMode_ == DragMode::Vertical;
					metrics.verticalScroll.dragging = dragMode_ == DragMode::Vertical;
				}
				return metrics;
			}

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				const auto metrics = ComputeMetrics();
				AssignAndDirty(horizontalScrollHovered_, metrics.showHorizontal && metrics.horizontalScroll.HitTrack(point));
				AssignAndDirty(verticalScrollHovered_, metrics.showVertical && metrics.verticalScroll.HitTrack(point));
				if (horizontalScrollHovered_) {
					TouchHorizontalScrollReveal();
				}
				if (verticalScrollHovered_) {
					TouchVerticalScrollReveal();
				}
				if (horizontalScrollHovered_ || verticalScrollHovered_) {
					return CursorKind::Arrow;
				}
				return CursorKind::Arrow;
			}

			float HorizontalScrollOpacity() const {
				return AnimationSlotValue(L"horizontalScrollbarVisibility", 0.0f);
			}

			float VerticalScrollOpacity() const {
				return AnimationSlotValue(L"verticalScrollbarVisibility", 0.0f);
			}

			bool HorizontalScrollRevealActive() const {
				return horizontalScrollRevealUntil_ > std::chrono::steady_clock::now();
			}

			bool VerticalScrollRevealActive() const {
				return verticalScrollRevealUntil_ > std::chrono::steady_clock::now();
			}

			bool HorizontalScrollNeedsFadeOut() const {
				return HorizontalScrollOpacity() > 0.01f && !horizontalScrollHovered_
					&& !HorizontalScrollRevealActive() && dragMode_ != DragMode::Horizontal;
			}

			bool VerticalScrollNeedsFadeOut() const {
				return VerticalScrollOpacity() > 0.01f && !verticalScrollHovered_
					&& !VerticalScrollRevealActive() && dragMode_ != DragMode::Vertical;
			}

			void TouchHorizontalScrollReveal() const {
				horizontalScrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(650);
			}

			void TouchVerticalScrollReveal() const {
				verticalScrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(650);
			}

			void UpdateScrollBarAnimations(const Metrics& metrics) {
				const bool horizontalVisible = metrics.showHorizontal && (horizontalScrollHovered_ || dragMode_ == DragMode::Horizontal || HorizontalScrollRevealActive() || hovered_);
				const bool verticalVisible = metrics.showVertical && (verticalScrollHovered_ || dragMode_ == DragMode::Vertical || VerticalScrollRevealActive() || hovered_);
				if (horizontalVisible != horizontalScrollBarVisibleTarget_) {
					horizontalScrollBarVisibleTarget_ = horizontalVisible;
					AnimateSlotLinear(L"horizontalScrollbarVisibility", horizontalVisible ? 1.0f : 0.0f, 0.16);
				}
				if (verticalVisible != verticalScrollBarVisibleTarget_) {
					verticalScrollBarVisibleTarget_ = verticalVisible;
					AnimateSlotLinear(L"verticalScrollbarVisibility", verticalVisible ? 1.0f : 0.0f, 0.16);
				}
			}

			ColorProperty outlineColor_;
			ColorProperty accentColor_;
			ColorProperty mutedColor_;
			// 表面样式（外框/圆角/内边距）。公开入口见 SetSurfaceStyle。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 14.0f,
				EdgeInsets{ 12.0f, 12.0f, 12.0f, 12.0f });
			Property<float> scrollX_;
			Property<float> scrollY_;
			ScrollBar hScrollBar_;
			ScrollBar vScrollBar_;
			mutable bool horizontalScrollHovered_ = false;
			mutable bool verticalScrollHovered_ = false;
			bool horizontalScrollBarVisibleTarget_ = false;
			bool verticalScrollBarVisibleTarget_ = false;
			mutable std::chrono::steady_clock::time_point horizontalScrollRevealUntil_{};
			mutable std::chrono::steady_clock::time_point verticalScrollRevealUntil_{};
			DragMode dragMode_ = DragMode::None;
			D2D1_POINT_2F dragOrigin_{ 0.0f, 0.0f };
			float originScrollX_ = 0.0f;
			float originScrollY_ = 0.0f;
			static constexpr float kScrollGutter = 18.0f;

		public:
			// 逐边/逐角定制入口：外框不再硬编码（图片遮罩与滚动条仍按原样绘制）。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};


	} // namespace detail
} // namespace fusion::ui