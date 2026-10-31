#pragma once

// ScrollBar：滚动条（ScrollArea/ListBox/TextInput 复用）。

#include "ui/components/expandable_note.hpp"

namespace fusion::ui {
	namespace detail {

		class ScrollBar final : public UIComponent {
		public:
			ScrollBar(ScrollOrientation orientation,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor,
				float value,
				float pageSize,
				std::function<void(float)> onChanged)
				: orientation_(orientation), surfaceColor_(surfaceColor), accentColor_(accentColor), outlineColor_(outlineColor), value_(Clamp01(value), [this]() { MarkCacheDirty(); }), pageSize_(Clamp01(pageSize)), onChanged_(std::move(onChanged)) {
			}

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Arrow; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || valueAnimation_.IsAnimating(); }

			float Value() const {
				return value_;
			}

			void ApplyExternalValue(float value) {
				ApplyValue(value, false);
			}

			void SetPageSize(float pageSize) {
				pageSize_ = (std::max)(0.05f, (std::min)(1.0f, pageSize));
			}

			void SetVisibilityOpacity(float alpha) {
				visibilityOpacity_ = (std::clamp)(alpha, 0.0f, 1.0f);
			}

			void SetSuppressOutline(bool suppress) {
				suppressOutline_ = suppress;
			}

			void SetInset(float inset) { inset_ = inset; }

			void SetEdgePadding(float edgePadding) { edgePadding_ = edgePadding; }

			void SetExternalState(bool hovered, bool dragging) {
				useExternalState_ = true;
				externalHovered_ = hovered;
				externalDragging_ = dragging;
			}

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(valueAnimation_, value_);
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				if (visibilityOpacity_ < 0.01f) return;
				if (!suppressOutline_) {
					context->DrawRoundedRectangle(D2D1::RoundedRect(bounds_, 10.0f, 10.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, (0.5f + 0.5f * FocusProgress()) * visibilityOpacity_), focused_ ? 1.4f : 1.0f);
				}
				RenderStandardScrollbar(context, MakeScrollState(), accentColor_, outlineColor_, visibilityOpacity_);
			}

			void OnPointerDown(D2D1_POINT_2F point) override { UIComponent::OnPointerDown(point); UpdateValue(point); }
			void OnPointerMove(D2D1_POINT_2F point) override { if (pressed_) UpdateValue(point); }
			void OnPointerUp(D2D1_POINT_2F point) override { if (pressed_) UpdateValue(point); UIComponent::OnPointerUp(point); }
			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!PointInRect(bounds_, point)) {
					return false;
				}
				ApplyValue(value_ + (delta > 0 ? -0.05f : 0.05f));
				return true;
			}
			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				if (key == VK_LEFT || key == VK_UP) ApplyValue(value_ - 0.03f);
				if (key == VK_RIGHT || key == VK_DOWN) ApplyValue(value_ + 0.03f);
			}

		private:
			ScrollbarState MakeScrollState() const {
				ScrollbarState state{ orientation_ };
				state.viewport = bounds_;
				const float viewportExtent = orientation_ == ScrollOrientation::Horizontal ? (bounds_.right - bounds_.left) : (bounds_.bottom - bounds_.top);
				state.contentExtent = viewportExtent / (std::max)(pageSize_, 0.15f);
				state.offset = valueAnimation_.Value() * (std::max)(0.0f, state.contentExtent - viewportExtent);
				state.inset = inset_;
				state.edgePadding = edgePadding_;
				state.hovered = useExternalState_ ? externalHovered_ : (hovered_ || pressed_);
				state.dragging = useExternalState_ ? externalDragging_ : pressed_;
				return state;
			}

			void UpdateValue(D2D1_POINT_2F point) {
				if (orientation_ == ScrollOrientation::Horizontal) {
					float width = (std::max)(1.0f, bounds_.right - bounds_.left);
					ApplyValue((point.x - bounds_.left) / width);
					return;
				}
				float height = (std::max)(1.0f, bounds_.bottom - bounds_.top);
				ApplyValue((point.y - bounds_.top) / height);
			}

			void ApplyValue(float value, bool notify = true) {
				value_ = Clamp01(value);
				Animate(valueAnimation_, value_, 0.12);
				if (notify && onChanged_) onChanged_(value_);
			}

			ScrollOrientation orientation_ = ScrollOrientation::Horizontal;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F accentColor_{};
			D2D1_COLOR_F outlineColor_{};
			Property<float> value_{};
			float pageSize_ = 0.2f;
			float visibilityOpacity_ = 1.0f;
			float inset_ = 2.0f;
			float edgePadding_ = 2.0f;
			bool suppressOutline_ = false;
			bool useExternalState_ = false;
			bool externalHovered_ = false;
			bool externalDragging_ = false;
			UIAnimation valueAnimation_{};
			std::function<void(float)> onChanged_;
		};


	} // namespace detail
} // namespace fusion::ui