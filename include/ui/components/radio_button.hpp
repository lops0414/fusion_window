#pragma once

// RadioButton：共享值的单选项。

#include "ui/components/checkbox.hpp"

namespace fusion::ui {
	namespace detail {

		class RadioButton final : public UIComponent {
		public:
			RadioButton(std::wstring text,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& outlineColor,
				std::shared_ptr<Property<int>> selectedValue,
				int ownValue,
				std::function<void(int)> onChanged)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  selectedValue_(std::move(selectedValue)),
				  ownValue_(ownValue),
				  onChanged_(std::move(onChanged)),
				  selected_(selectedValue_ && selectedValue_->Get() == ownValue_, [this]() { MarkCacheDirty(); }),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  text(text_),
				  selected(selected_),
				  textStyle(textStyle_) {
				if (selectedValue_) {
						selectedValue_->AddOnDirty([this]() { SyncSelectionState(); });
				}
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || selectionAnimation_.IsAnimating(); }

			// 探针/诊断读取当前选中圆点补间值（0=未选中，1=选中）。
			float SelectionAmount() const { return selectionAnimation_.Value(); }

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(selectionAnimation_, selected_ ? 1.0f : 0.0f);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				const float cx = bounds_.left + 11.0f;
				const float cy = bounds_.top + 18.0f;
				TextStyle effectiveStyle = textStyle_.Get();
				effectiveStyle.verticalAlign = VerticalAlign::Center;
				context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 10.0f, 10.0f), PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 10.0f, 10.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.55f + 0.45f * FocusProgress()), 1.0f + FocusProgress());
				const float selected = selectionAnimation_.Value();
				if (selected > 0.01f) {
					context->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 3.0f + selected * 2.0f, 3.0f + selected * 2.0f), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, accentColor_, 0.5f + 0.3f * selected + 0.2f * HoverProgress()));
				}
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, effectiveStyle.color), text_.Get(), D2D1::RectF(bounds_.left + 30.0f, bounds_.top, bounds_.right, bounds_.bottom), &effectiveStyle);
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); }
			void OnPointerUp(D2D1_POINT_2F point) override {
				if (pressed_ && PointInRect(bounds_, point)) {
					ActivateSelection();
				}
				UIComponent::OnPointerUp(point);
			}
			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_SPACE || key == VK_RETURN) {
					ActivateSelection();
				}
			}

			Property<std::wstring>& text;
			Property<bool>& selected;
			TextStyleProperty& textStyle;

		private:
			void SyncSelectionState() {
				const bool isSelected = selectedValue_ && selectedValue_->Get() == ownValue_;
				if (selected_ != isSelected) {
					selected_ = isSelected;
					Animate(selectionAnimation_, isSelected ? 1.0f : 0.0f, 0.16, 0.3, 0.3);
					return;
				}
				MarkCacheDirty();
			}

			void ActivateSelection() {
				const bool wasSelected = selectedValue_ && selectedValue_->Get() == ownValue_;
				if (selectedValue_) {
					(*selectedValue_) = ownValue_;
					if (wasSelected) {
						selectedValue_->Touch();
					}
				}
				if (onChanged_) {
					onChanged_(ownValue_);
				}
			}

			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty accentColor_;
			ColorProperty outlineColor_;
			TextStyleProperty textStyle_;
			std::shared_ptr<Property<int>> selectedValue_;
			int ownValue_ = 0;
			Property<bool> selected_;
			UIAnimation selectionAnimation_{};
			std::function<void(int)> onChanged_;
		};


	} // namespace detail
} // namespace fusion::ui