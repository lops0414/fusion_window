#pragma once

// Tabs：横向标签页，选中项 accent 文字 + 下划线（Radix Tabs）。

#include "ui/components/separator.hpp"

namespace fusion::ui {
	namespace detail {

		class Tabs final : public UIComponent {
		public:
			Tabs(std::vector<std::wstring> items,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& mutedTextColor,
				int initialIndex,
				std::function<void(int)> onChanged)
				: items_(std::move(items)),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  accentColor_(MakeColorProperty(accentColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  selected_(initialIndex, [this]() { MarkCacheDirty(); }),
				  onChanged_(std::move(onChanged)),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  mutedStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), mutedTextColor), [this]() { MarkContentChanged(); })),
				  selected(selected_) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }

			void Render(ID2D1DeviceContext* context) override {
				const size_t count = items_.size();
				if (count == 0) {
					return;
				}
				const float width = (bounds_.right - bounds_.left) / static_cast<float>(count);
				context->DrawLine(D2D1::Point2F(bounds_.left, bounds_.bottom - 0.5f), D2D1::Point2F(bounds_.right, bounds_.bottom - 0.5f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, outlineColor_), 1.0f);
				for (size_t index = 0; index < count; ++index) {
					const D2D1_RECT_F item = D2D1::RectF(bounds_.left + width * static_cast<float>(index), bounds_.top,
						bounds_.left + width * static_cast<float>(index + 1), bounds_.bottom);
					const bool active = static_cast<int>(index) == selected_.Get();
					if (static_cast<int>(index) == hover_) {
						context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(item.left + 4.0f, item.top + 6.0f, item.right - 4.0f, item.bottom - 6.0f), 6.0f, 6.0f),
							PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.25f));
					}
					TextStyle style = (active ? textStyle_ : mutedStyle_).Get();
					style.horizontalAlign = HorizontalAlign::Center;
					style.verticalAlign = VerticalAlign::Center;
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(),
						PrepareSharedBrush(context, SharedBrushSlot::Tertiary, style.color), items_[index], item, &style);
					if (active) {
						context->FillRectangle(D2D1::RectF(item.left + 12.0f, bounds_.bottom - 2.0f, item.right - 12.0f, bounds_.bottom),
							PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_));
					}
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				const int next = IndexAt(point);
				if (next != hover_) {
					hover_ = next;
					MarkCacheDirty();
				}
				UIComponent::OnPointerMove(point);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				const int index = IndexAt(point);
				if (pressed_ && index >= 0) {
					selected_ = index;
					if (onChanged_) {
						onChanged_(index);
					}
				}
				UIComponent::OnPointerUp(point);
			}

			CursorKind CursorAt(D2D1_POINT_2F) const override { return CursorKind::Hand; }

			Property<int>& selected;

		private:
			int IndexAt(D2D1_POINT_2F point) const {
				if (items_.empty() || !PointInRect(bounds_, point)) {
					return -1;
				}
				const float width = (bounds_.right - bounds_.left) / static_cast<float>(items_.size());
				const int index = static_cast<int>((point.x - bounds_.left) / width);
				return index >= 0 && index < static_cast<int>(items_.size()) ? index : -1;
			}

			std::vector<std::wstring> items_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty accentColor_;
			ColorProperty outlineColor_;
			Property<int> selected_;
			std::function<void(int)> onChanged_;
			TextStyleProperty textStyle_;
			TextStyleProperty mutedStyle_;
			int hover_ = -1;
		};

	} // namespace detail
} // namespace fusion::ui