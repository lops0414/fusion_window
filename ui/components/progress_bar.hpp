#pragma once

// ProgressBar：由 UIAnimation 驱动的进度条。

#include "ui/components/slider.hpp"

namespace fusion::ui {
	namespace detail {

		class ProgressBar final : public UIComponent {
		public:
			ProgressBar(std::wstring label,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& textColor,
				UIAnimation* animation)
				: label_(std::move(label), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  animation_(animation),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  label(label_),
				  textStyle(textStyle_) {
			}

			bool IsDynamic() const override { return true; }
			bool SupportsCachedRendering() const override { return false; }

			// 没有动画槽时的静态进度（0..1）。
			void SetValue(float value) {
				const float clamped = Clamp01(value);
				if (NearlyEqual(staticValue_, clamped, 0.0001f)) {
					return;
				}
				staticValue_ = clamped;
				MarkContentChanged();
			}

			float Value() const { return animation_ ? Clamp01(animation_->Value()) : staticValue_; }

			void Render(ID2D1DeviceContext* context) override {
				float progress = Clamp01(animation_ ? animation_->Value() : staticValue_);
				const int progressPercent = static_cast<int>(progress * 100.0f);
				if (cachedProgressPercent_ != progressPercent) {
					std::wstringstream ss;
					ss << label_.Get() << L"  " << progressPercent << L"%";
					cachedProgressLabel_ = ss.str();
					cachedProgressPercent_ = progressPercent;
				}
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, textStyle_->color), cachedProgressLabel_, D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + 18.0f), &textStyle_.Get());
				D2D1_RECT_F track = D2D1::RectF(bounds_.left, bounds_.top + 20.0f, bounds_.right, bounds_.top + 32.0f);
				context->FillRoundedRectangle(D2D1::RoundedRect(track, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				D2D1_RECT_F fill = D2D1::RectF(track.left, track.top, track.left + (track.right - track.left) * progress, track.bottom);
				context->FillRoundedRectangle(D2D1::RoundedRect(fill, 8.0f, 8.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_));
			}

			Property<std::wstring>& label;
			TextStyleProperty& textStyle;

		private:
			Property<std::wstring> label_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty accentColor_;
			UIAnimation* animation_ = nullptr;
			float staticValue_ = 0.0f;
			TextStyleProperty textStyle_;
			mutable int cachedProgressPercent_ = -1;
			mutable std::wstring cachedProgressLabel_;
		};


	} // namespace detail
} // namespace fusion::ui