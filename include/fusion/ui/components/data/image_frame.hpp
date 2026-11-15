#ifndef FUSION_UI_COMPONENTS_DATA_IMAGE_FRAME_HPP
#define FUSION_UI_COMPONENTS_DATA_IMAGE_FRAME_HPP

// ImageFrame：图片占位框（可平移预览）。
//
// R24/R38：横/竖两条滚动条都是 `ui::ScrollBar`（自动隐藏、预留 10 DIP、统一拖动/翻页）；
// 本控件不再自绘 thumb/track，只提供 ScrollableContent 量。

#include "fusion/ui/components/primitives/button.hpp"
#include "fusion/ui/components/data/scroll_bar.hpp"
#include "fusion/ui/core/surface_style.hpp"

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
				  scrollX(scrollX_),
				  scrollY(scrollY_) {
				surface_ = SurfaceStyle::Uniform(1.0f, outlineColor, 14.0f,
					EdgeInsets{ 12.0f, 12.0f, 12.0f, 12.0f });
				horizontal_.owner = this;
				vertical_.owner = this;
				hScrollBar_.Bind(&horizontal_);
				vScrollBar_.Bind(&vertical_);
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Arrow; }
			bool IsAnimating() const override {
				return UIComponent::IsAnimating() || hScrollBar_.WantsHostFrameTick() || vScrollBar_.WantsHostFrameTick();
			}
			bool WantsFrameTick() const override { return IsAnimating(); }

			void OnAttachAnimations() override {
				hScrollBar_.AttachAnimationSystem(animator_);
				vScrollBar_.AttachAnimationSystem(animator_);
			}

			void ApplyScrollOffset(float x, float y) {
				scrollX_ = Clamp01(x);
				scrollY_ = Clamp01(y);
				MarkCacheDirty();
			}

			void Render(ID2D1DeviceContext* context) override {
				// 表面：填充/边框由 SurfaceStyle 驱动。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, bounds_, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, mutedColor_));
				const D2D1_RECT_F baseViewport = SurfaceViewport(bounds_, surface_);
				const float contentWidth = ContentWidthValue();
				const float contentHeight = ContentHeightValue();
				const float viewportWidth = ViewportWidthValue();
				const float viewportHeight = ViewportHeightValue();
				const float offsetX = (contentWidth - viewportWidth) * scrollX_;
				const float offsetY = (contentHeight - viewportHeight) * scrollY_;
				D2D1_RECT_F clip = baseViewport;
				if (ShowVertical()) {
					clip.right -= vScrollBar_.ReserveExtent();
				}
				if (ShowHorizontal()) {
					clip.bottom -= hScrollBar_.ReserveExtent();
				}
				context->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				for (int row = 0; row < 5; ++row) {
					for (int col = 0; col < 8; ++col) {
						const float tileW = contentWidth / 8.0f;
						const float tileH = contentHeight / 5.0f;
						const float left = baseViewport.left + tileW * col - offsetX;
						const float top = baseViewport.top + tileH * row - offsetY;
						const float alpha = ((row + col) % 2 == 0) ? 0.18f : 0.08f;
						context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(left, top, left + tileW - 8.0f, top + tileH - 8.0f), 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, alpha));
					}
				}
				auto* accentBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.78f);
				context->DrawLine(D2D1::Point2F(baseViewport.left + 16.0f - offsetX, baseViewport.top + contentHeight * 0.72f - offsetY), D2D1::Point2F(baseViewport.left + contentWidth * 0.45f - offsetX, baseViewport.top + contentHeight * 0.34f - offsetY), accentBrush, 2.0f);
				context->DrawLine(D2D1::Point2F(baseViewport.left + contentWidth * 0.45f - offsetX, baseViewport.top + contentHeight * 0.34f - offsetY), D2D1::Point2F(baseViewport.left + contentWidth - 16.0f - offsetX, baseViewport.top + contentHeight * 0.64f - offsetY), accentBrush, 2.0f);
				context->PopAxisAlignedClip();

				// R24：唯一滚动条实现（自动隐藏 + 预留 10 DIP）。
				hScrollBar_.bounds = HorizontalBarBounds();
				hScrollBar_.Render(context);
				vScrollBar_.bounds = VerticalBarBounds();
				vScrollBar_.Render(context);
				DrawSurfaceBorder(context, bounds_, frame.Scaled(1.0f, 0.55f),
					PrepareSharedBrush(context, SharedBrushSlot::Tertiary, outlineColor_, 1.0f));
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				hScrollBar_.bounds = HorizontalBarBounds();
				vScrollBar_.bounds = VerticalBarBounds();
				hScrollBar_.SetHostHovered(ContainsPoint(point));
				vScrollBar_.SetHostHovered(ContainsPoint(point));
				const D2D1_POINT_2F local = LocalPoint(point);
				if (hScrollBar_.VisibleForTest() && hScrollBar_.HitBar(local)) {
					hScrollBar_.OnPointerDown(point);
					CapturePointer(ActivePointerId());
					MarkCacheDirty();
					return;
				}
				if (vScrollBar_.VisibleForTest() && vScrollBar_.HitBar(local)) {
					vScrollBar_.OnPointerDown(point);
					CapturePointer(ActivePointerId());
					MarkCacheDirty();
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				hScrollBar_.bounds = HorizontalBarBounds();
				vScrollBar_.bounds = VerticalBarBounds();
				const bool inside = ContainsPoint(point);
				hScrollBar_.SetHostHovered(inside);
				vScrollBar_.SetHostHovered(inside);
				const D2D1_POINT_2F local = LocalPoint(point);
				if (hScrollBar_.DraggingForTest()) {
					hScrollBar_.OnPointerMove(point);
					MarkCacheDirty();
					return;
				}
				if (vScrollBar_.DraggingForTest()) {
					vScrollBar_.OnPointerMove(point);
					MarkCacheDirty();
					return;
				}
				hScrollBar_.OnHover(hScrollBar_.VisibleForTest() && hScrollBar_.HitBar(local));
				vScrollBar_.OnHover(vScrollBar_.VisibleForTest() && vScrollBar_.HitBar(local));
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				hScrollBar_.bounds = HorizontalBarBounds();
				vScrollBar_.bounds = VerticalBarBounds();
				hScrollBar_.OnPointerUp(point);
				vScrollBar_.OnPointerUp(point);
				ReleasePointer(ActivePointerId());
				UIComponent::OnPointerUp(point);
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				hScrollBar_.SetHostHovered(hovered);
				vScrollBar_.SetHostHovered(hovered);
				if (!hovered) {
					if (!hScrollBar_.DraggingForTest()) {
						hScrollBar_.OnHover(false);
					}
					if (!vScrollBar_.DraggingForTest()) {
						vScrollBar_.OnHover(false);
					}
				}
			}

			void OnFocus(bool focused) override {
				UIComponent::OnFocus(focused);
				hScrollBar_.SetFocused(focused);
				vScrollBar_.SetFocused(focused);
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!ContainsPoint(point) || !ShowVertical()) {
					return false;
				}
				const float previous = scrollY_;
				const float maxScroll = (std::max)(0.0f, ContentHeightValue() - ViewportHeightValue());
				const float step = maxScroll > 0.0f ? (delta > 0 ? -0.05f : 0.05f) : 0.0f;
				ApplyScrollOffset(scrollX_, Clamp01(scrollY_ + step));
				const bool changed = !NearlyEqual(previous, scrollY_, 0.0001f);
				if (changed) {
					vScrollBar_.ContentScrolled();
				}
				return changed;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				const float stepX = (std::max)(0.0f, ContentWidthValue() - ViewportWidthValue()) > 0.0f ? 0.04f : 0.0f;
				const float stepY = (std::max)(0.0f, ContentHeightValue() - ViewportHeightValue()) > 0.0f ? 0.04f : 0.0f;
				if (key == VK_LEFT) ApplyScrollOffset(Clamp01(scrollX_ - stepX), scrollY_);
				if (key == VK_RIGHT) ApplyScrollOffset(Clamp01(scrollX_ + stepX), scrollY_);
				if (key == VK_UP) ApplyScrollOffset(scrollX_, Clamp01(scrollY_ - stepY));
				if (key == VK_DOWN) ApplyScrollOffset(scrollX_, Clamp01(scrollY_ + stepY));
				if (key == VK_LEFT || key == VK_RIGHT) {
					hScrollBar_.ContentScrolled();
				}
				if (key == VK_UP || key == VK_DOWN) {
					vScrollBar_.ContentScrolled();
				}
			}

			Property<float>& scrollX;
			Property<float>& scrollY;

			// ---- R24/R35 探针 ----
			[[nodiscard]] D2D1_RECT_F HorizontalBarBounds() const {
				const D2D1_RECT_F base = SurfaceViewport(bounds_, surface_);
				return D2D1::RectF(base.left, bounds_.bottom - 12.0f, base.right, bounds_.bottom - 1.0f);
			}
			[[nodiscard]] D2D1_RECT_F VerticalBarBounds() const {
				const D2D1_RECT_F base = SurfaceViewport(bounds_, surface_);
				return D2D1::RectF(bounds_.right - 12.0f, base.top, bounds_.right - 1.0f, base.bottom);
			}
			[[nodiscard]] UnifiedScrollBar& horizontalBarForTest() { return hScrollBar_; }
			[[nodiscard]] UnifiedScrollBar& verticalBarForTest() { return vScrollBar_; }

		private:
			float BaseViewportWidth() const {
				const D2D1_RECT_F base = SurfaceViewport(bounds_, surface_);
				return (std::max)(1.0f, base.right - base.left);
			}
			float BaseViewportHeight() const {
				const D2D1_RECT_F base = SurfaceViewport(bounds_, surface_);
				return (std::max)(1.0f, base.bottom - base.top);
			}
			float ContentWidthValue() const { return BaseViewportWidth() * 1.65f; }
			float ContentHeightValue() const { return BaseViewportHeight() * 1.75f; }
			bool ShowHorizontal() const { return ContentWidthValue() > BaseViewportWidth() + 1.0f; }
			bool ShowVertical() const { return ContentHeightValue() > BaseViewportHeight() + 1.0f; }
			float ViewportWidthValue() const {
				return (std::max)(1.0f, BaseViewportWidth() - (ShowVertical() ? vScrollBar_.ReserveExtent() : 0.0f));
			}
			float ViewportHeightValue() const {
				return (std::max)(1.0f, BaseViewportHeight() - (ShowHorizontal() ? hScrollBar_.ReserveExtent() : 0.0f));
			}

			struct HorizontalContent final : ScrollableContent {
				ImageFrame* owner = nullptr;
				[[nodiscard]] float ContentHeight() const override { return owner->ContentWidthValue(); }
				[[nodiscard]] float ViewportHeight() const override { return owner->ViewportWidthValue(); }
				[[nodiscard]] float ScrollY() const override {
					return owner->scrollX_ * (std::max)(0.0f, owner->ContentWidthValue() - owner->ViewportWidthValue());
				}
				void SetScrollY(float value) override {
					const float maxScroll = (std::max)(0.0f, owner->ContentWidthValue() - owner->ViewportWidthValue());
					owner->scrollX_ = maxScroll > 0.01f ? (std::clamp)(value / maxScroll, 0.0f, 1.0f) : 0.0f;
					owner->MarkCacheDirty();
				}
				void OnScrollbarReveal() override { owner->hScrollBar_.ContentScrolled(); }
			};

			struct VerticalContent final : ScrollableContent {
				ImageFrame* owner = nullptr;
				[[nodiscard]] float ContentHeight() const override { return owner->ContentHeightValue(); }
				[[nodiscard]] float ViewportHeight() const override { return owner->ViewportHeightValue(); }
				[[nodiscard]] float ScrollY() const override {
					return owner->scrollY_ * (std::max)(0.0f, owner->ContentHeightValue() - owner->ViewportHeightValue());
				}
				void SetScrollY(float value) override {
					const float maxScroll = (std::max)(0.0f, owner->ContentHeightValue() - owner->ViewportHeightValue());
					owner->scrollY_ = maxScroll > 0.01f ? (std::clamp)(value / maxScroll, 0.0f, 1.0f) : 0.0f;
					owner->MarkCacheDirty();
				}
				void OnScrollbarReveal() override { owner->vScrollBar_.ContentScrolled(); }
			};

			ColorProperty outlineColor_;
			ColorProperty accentColor_;
			ColorProperty mutedColor_;
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 14.0f,
				EdgeInsets{ 12.0f, 12.0f, 12.0f, 12.0f });
			Property<float> scrollX_;
			Property<float> scrollY_;
			// 成员顺序：先内容适配器，后滚动条（Bind 时取地址）。
			HorizontalContent horizontal_{};
			VerticalContent vertical_{};
			UnifiedScrollBar hScrollBar_{ UnifiedScrollBar::Options{ .vertical = false, .overlay = false } };
			UnifiedScrollBar vScrollBar_{ UnifiedScrollBar::Options{ .vertical = true, .overlay = false } };

		public:
			// 逐边/逐角定制入口：外框不再硬编码。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};


	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_IMAGE_FRAME_HPP
