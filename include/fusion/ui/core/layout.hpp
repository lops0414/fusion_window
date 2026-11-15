#ifndef FUSION_UI_CORE_LAYOUT_HPP
#define FUSION_UI_CORE_LAYOUT_HPP

// 布局契约：LayoutBase / VerticalStackLayout / HorizontalStackLayout / AlignmentLayout。

#include "ui/core/ui_component.hpp"

namespace ui::detail {
	class LayerHost;
}

namespace fusion::ui {

	// 帧首布局入口（终稿 §四 4.2）：UiHost 只认识"一棵内容根"这个机制，
	// 不认识具体布局。场景把 ui::Container 树（或任意实现）交给宿主：
	//   · ArrangeViewport(viewport) —— 排整棵树，返回内容高度；
	//   · SyncScrollState()        —— 滚动条/滚轮改了自己的偏移、需要下一帧重排。
	class ContentRoot {
	public:
		virtual ~ContentRoot() = default;
		virtual float ArrangeViewport(const D2D1_RECT_F& viewport) = 0;
		virtual bool SyncScrollState() = 0;
		// 可选：把 ScrollBar Lane 的合成分层下发给内容根（默认不支持 = 空实现）。
		virtual void SetScrollBarLaneHost(::ui::detail::LayerHost*) {}
	};

	class LayoutBase {
	public:
		virtual ~LayoutBase() = default;
		virtual float Arrange(std::span<UIComponent*> items, const D2D1_RECT_F& bounds, float dpiScale, float scrollOffset = 0.0f) = 0;
	};

	class VerticalStackLayout final : public LayoutBase {
	public:
		VerticalStackLayout(float padding, float gap) : padding_(padding), gap_(gap) {}

		float Arrange(std::span<UIComponent*> items, const D2D1_RECT_F& bounds, float, float scrollOffset = 0.0f) override {
			float y = bounds.top + padding_ - scrollOffset;
			float contentHeight = padding_;
			bool hasVisibleItems = false;
			for (auto* item : items) {
				if (!item || !item->Visible()) {
					continue;
				}
				if (hasVisibleItems) {
					contentHeight += gap_;
				}
				const float availableWidth = (std::max)(1.0f, (bounds.right - bounds.left) - padding_ * 2.0f);
				const float intrinsicWidth = (std::max)(1.0f, item->Bounds().right - item->Bounds().left);
				const float height = (std::max)(1.0f, item->Bounds().bottom - item->Bounds().top);
				float arrangedWidth = availableWidth;
				float x = bounds.left + padding_;
				switch (item->HorizontalLayoutAlign()) {
				case LayoutHorizontalAlign::Left:
					arrangedWidth = (std::min)(intrinsicWidth, availableWidth);
					x = bounds.left + padding_;
					break;
				case LayoutHorizontalAlign::Center:
					arrangedWidth = (std::min)(intrinsicWidth, availableWidth);
					x = bounds.left + padding_ + (availableWidth - arrangedWidth) * 0.5f;
					break;
				case LayoutHorizontalAlign::Right:
					arrangedWidth = (std::min)(intrinsicWidth, availableWidth);
					x = bounds.right - padding_ - arrangedWidth;
					break;
				case LayoutHorizontalAlign::Stretch:
				default:
					arrangedWidth = availableWidth;
					x = bounds.left + padding_;
					break;
				}
				const D2D1_RECT_F arrangedBounds = D2D1::RectF(x, y, x + arrangedWidth, y + height);
				const auto& currentBounds = item->Bounds();
				if (std::fabs(currentBounds.left - arrangedBounds.left) > 0.01f
					|| std::fabs(currentBounds.top - arrangedBounds.top) > 0.01f
					|| std::fabs(currentBounds.right - arrangedBounds.right) > 0.01f
					|| std::fabs(currentBounds.bottom - arrangedBounds.bottom) > 0.01f) {
					item->SetLayoutManagedBounds(arrangedBounds);
				}
				y += height + gap_;
				contentHeight += height;
				hasVisibleItems = true;
			}
			return contentHeight + padding_;
		}

	private:
		float padding_ = 0.0f;
		float gap_ = 0.0f;
	};

	class HorizontalStackLayout final : public LayoutBase {
	public:
		HorizontalStackLayout(float padding, float gap) : padding_(padding), gap_(gap) {}

		float Arrange(std::span<UIComponent*> items, const D2D1_RECT_F& bounds, float, float scrollOffset = 0.0f) override {
			float x = bounds.left + padding_ - scrollOffset;
			float contentWidth = padding_;
			bool hasVisibleItems = false;
			for (auto* item : items) {
				if (!item || !item->Visible()) {
					continue;
				}
				if (hasVisibleItems) {
					contentWidth += gap_;
				}
				const float availableHeight = (std::max)(1.0f, (bounds.bottom - bounds.top) - padding_ * 2.0f);
				const float width = (std::max)(1.0f, item->Bounds().right - item->Bounds().left);
				const float intrinsicHeight = (std::max)(1.0f, item->Bounds().bottom - item->Bounds().top);
				float arrangedHeight = availableHeight;
				float y = bounds.top + padding_;
				switch (item->VerticalLayoutAlign()) {
				case LayoutVerticalAlign::Top:
					arrangedHeight = (std::min)(intrinsicHeight, availableHeight);
					y = bounds.top + padding_;
					break;
				case LayoutVerticalAlign::Center:
					arrangedHeight = (std::min)(intrinsicHeight, availableHeight);
					y = bounds.top + padding_ + (availableHeight - arrangedHeight) * 0.5f;
					break;
				case LayoutVerticalAlign::Bottom:
					arrangedHeight = (std::min)(intrinsicHeight, availableHeight);
					y = bounds.bottom - padding_ - arrangedHeight;
					break;
				case LayoutVerticalAlign::Stretch:
				default:
					arrangedHeight = availableHeight;
					y = bounds.top + padding_;
					break;
				}
				const D2D1_RECT_F arrangedBounds = D2D1::RectF(x, y, x + width, y + arrangedHeight);
				item->SetLayoutManagedBounds(arrangedBounds);
				x += width + gap_;
				contentWidth += width;
				hasVisibleItems = true;
			}
			return contentWidth + padding_;
		}

	private:
		float padding_ = 0.0f;
		float gap_ = 0.0f;
	};

	class AlignmentLayout final : public LayoutBase {
	public:
		AlignmentLayout(float padding, LayoutHorizontalAlign horizontalAlign, LayoutVerticalAlign verticalAlign)
			: padding_(padding), horizontalAlign_(horizontalAlign), verticalAlign_(verticalAlign) {}

		float Arrange(std::span<UIComponent*> items, const D2D1_RECT_F& bounds, float, float scrollOffset = 0.0f) override {
			float maxBottom = bounds.top + padding_;
			for (auto* item : items) {
				if (!item || !item->Visible()) {
					continue;
				}
				const float availableWidth = (std::max)(1.0f, (bounds.right - bounds.left) - padding_ * 2.0f);
				const float availableHeight = (std::max)(1.0f, (bounds.bottom - bounds.top) - padding_ * 2.0f);
				const float width = (std::min)((std::max)(1.0f, item->Bounds().right - item->Bounds().left), availableWidth);
				const float height = (std::min)((std::max)(1.0f, item->Bounds().bottom - item->Bounds().top), availableHeight);

				const auto resolveX = [&](LayoutHorizontalAlign align) {
					switch (align) {
					case LayoutHorizontalAlign::Left:
						return bounds.left + padding_;
					case LayoutHorizontalAlign::Center:
						return bounds.left + padding_ + (availableWidth - width) * 0.5f;
					case LayoutHorizontalAlign::Right:
						return bounds.right - padding_ - width;
					case LayoutHorizontalAlign::Stretch:
					default:
						return bounds.left + padding_;
					}
				};

				const auto resolveY = [&](LayoutVerticalAlign align) {
					switch (align) {
					case LayoutVerticalAlign::Top:
						return bounds.top + padding_ - scrollOffset;
					case LayoutVerticalAlign::Center:
						return bounds.top + padding_ + (availableHeight - height) * 0.5f - scrollOffset;
					case LayoutVerticalAlign::Bottom:
						return bounds.bottom - padding_ - height - scrollOffset;
					case LayoutVerticalAlign::Stretch:
					default:
						return bounds.top + padding_ - scrollOffset;
					}
				};

				const LayoutHorizontalAlign resolvedHorizontal = item->HorizontalLayoutAlign() == LayoutHorizontalAlign::Stretch ? horizontalAlign_ : item->HorizontalLayoutAlign();
				const LayoutVerticalAlign resolvedVertical = item->VerticalLayoutAlign() == LayoutVerticalAlign::Stretch ? verticalAlign_ : item->VerticalLayoutAlign();
				const float x = resolveX(resolvedHorizontal);
				const float y = resolveY(resolvedVertical);
				item->SetLayoutManagedBounds(D2D1::RectF(x, y, x + width, y + height));
				maxBottom = (std::max)(maxBottom, y + height);
			}
			return (maxBottom - bounds.top) + padding_;
		}

	private:
		float padding_ = 0.0f;
		LayoutHorizontalAlign horizontalAlign_ = LayoutHorizontalAlign::Left;
		LayoutVerticalAlign verticalAlign_ = LayoutVerticalAlign::Top;
	};


} // namespace fusion::ui

#endif  // FUSION_UI_CORE_LAYOUT_HPP
