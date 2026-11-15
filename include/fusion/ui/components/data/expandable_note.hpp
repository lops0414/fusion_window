#ifndef FUSION_UI_COMPONENTS_DATA_EXPANDABLE_NOTE_HPP
#define FUSION_UI_COMPONENTS_DATA_EXPANDABLE_NOTE_HPP

// ExpandableNote：可折叠说明块。

#include "fusion/ui/components/text/text_block.hpp"
#include "fusion/ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class ExpandableNote final : public UIComponent {
		public:
			ExpandableNote(std::wstring title, std::wstring body, ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> titleFormat, ComPtr<IDWriteTextFormat> bodyFormat, const D2D1_COLOR_F& surfaceColor, const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& textColor, const D2D1_COLOR_F& mutedColor)
				: title_(std::move(title), [this]() { MarkContentChanged(); }),
				body_(std::move(body), [this]() { MarkContentChanged(); }),
				dwriteFactory_(std::move(dwriteFactory)),
				titleFormat_(std::move(titleFormat)),
				bodyFormat_(std::move(bodyFormat)),
				surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				textColor_(MakeColorProperty(textColor, [this]() { MarkContentChanged(); })),
				mutedColor_(MakeColorProperty(mutedColor, [this]() { MarkContentChanged(); })),
				titleStyle_(MakeTextStyleProperty(CaptureTextStyle(titleFormat_.Get(), textColor), [this]() { MarkContentChanged(); })),
				bodyStyle_(MakeTextStyleProperty(CaptureTextStyle(bodyFormat_.Get(), mutedColor), [this]() { MarkContentChanged(); })),
				expanded_(true, [this]() { SyncExpandAnimation(); }),
				title(title_),
				body(body_),
				titleStyle(titleStyle_),
				bodyStyle(bodyStyle_),
				expanded(expanded_) {
				// 表面：旧硬编码是 `RoundedRect(bounds_, 12, 12)` + 1px 描边，
				// 头部 8/14、底部 12 的内边距统一进 SurfaceStyle；箭头/正文仍是内容绘制。
				surface_ = SurfaceStyle::Uniform(1.0f, outlineColor, 12.0f,
					EdgeInsets{ 8.0f, 14.0f, 12.0f, 14.0f });
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Hand; }

			// 探针/诊断读取展开补间值（0=收起，1=展开）。
			float ExpandAmount() const { return AnimationSlotValue(L"expand", 0.0f); }

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"expand", expanded_ ? 1.0f : 0.0f);
			}

			void Render(ID2D1DeviceContext* context) override {
				// 表面：填充/边框由 SurfaceStyle 驱动；焦点时描边 1→2、alpha 0.4→0.9。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, bounds_, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				DrawSurfaceBorder(context, bounds_,
					frame.Scaled(1.0f + FocusProgress(), 0.4f + 0.5f * FocusProgress()),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));
				auto* outlineBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.4f + 0.5f * FocusProgress());
				auto* textBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, titleStyle_->color);
				const D2D1_RECT_F inner = SurfaceViewport(bounds_, frame);
				const D2D1_RECT_F headerRect = D2D1::RectF(inner.left, inner.top, inner.right - 14.0f, inner.top + 22.0f);
				DrawStyledText(context, dwriteFactory_.Get(), titleFormat_.Get(), textBrush, title_.Get(), headerRect, &titleStyle_.Get());
				const float expand = AnimationSlotValue(L"expand", 0.0f);
				const float arrowCenterX = bounds_.right - 16.0f;
				const float arrowCenterY = bounds_.top + 18.0f;
				const float arrowLift = 3.0f * expand;
				context->DrawLine(D2D1::Point2F(arrowCenterX - 5.0f, arrowCenterY - 2.0f + arrowLift), D2D1::Point2F(arrowCenterX, arrowCenterY + 3.0f - arrowLift), outlineBrush, 1.5f);
				context->DrawLine(D2D1::Point2F(arrowCenterX, arrowCenterY + 3.0f - arrowLift), D2D1::Point2F(arrowCenterX + 5.0f, arrowCenterY - 2.0f + arrowLift), outlineBrush, 1.5f);
				if (expand <= 0.01f) {
					return;
				}
				const D2D1_RECT_F bodyRect = D2D1::RectF(inner.left, bounds_.top + 34.0f, inner.right, inner.bottom);
				const float visibleHeight = (bodyRect.bottom - bodyRect.top) * expand;
				const D2D1_RECT_F clip = D2D1::RectF(bodyRect.left, bodyRect.top, bodyRect.right, bodyRect.top + visibleHeight);
				context->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				TextStyle animatedBodyStyle = bodyStyle_;
				animatedBodyStyle.color.a *= expand;
				auto* mutedBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, bodyStyle_->color, expand);
				DrawStyledText(context, dwriteFactory_.Get(), bodyFormat_.Get(), mutedBrush, body_.Get(), bodyRect, &animatedBodyStyle, {}, DWRITE_WORD_WRAPPING_WRAP);
				context->PopAxisAlignedClip();
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); }

			void OnPointerUp(D2D1_POINT_2F point) override {
				const bool shouldToggle = pressed_ && !ConsumeClickSuppression() && ContainsPoint(point);
				UIComponent::OnPointerUp(point);
				if (shouldToggle) {
					// 展开/收起的补间由 expanded_ 的属性回调统一启动，
					// 外部直接写 expanded 也是同一段渐变。
					expanded_ = !expanded_;
				}
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_SPACE || key == VK_RETURN) {
					expanded_ = !expanded_;
				}
			}

			Property<std::wstring>& title;
			Property<std::wstring>& body;
			TextStyleProperty& titleStyle;
			TextStyleProperty& bodyStyle;
			Property<bool>& expanded;

		private:
			// 展开/收起唯一的补间入口：0.16s / 0.3 / 0.3，与其它控件统一。
			void SyncExpandAnimation() {
				AnimateSlot(L"expand", expanded_ ? 1.0f : 0.0f, 0.16, 0.3, 0.3);
			}

			Property<std::wstring> title_;
			Property<std::wstring> body_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> titleFormat_;
			ComPtr<IDWriteTextFormat> bodyFormat_;
			ColorProperty surfaceColor_;
			ColorProperty outlineColor_;
			ColorProperty textColor_;
			ColorProperty mutedColor_;
			TextStyleProperty titleStyle_;
			TextStyleProperty bodyStyle_;
			Property<bool> expanded_;
			// 表面样式（外框/圆角/内边距）。箭头与正文排版不属于表面。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 12.0f,
				EdgeInsets{ 8.0f, 14.0f, 12.0f, 14.0f });

		public:
			// 逐边/逐角定制入口：控件外框不再硬编码。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};


	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_EXPANDABLE_NOTE_HPP
