#ifndef FUSION_UI_DETAIL_POPUP_PLACEMENT_HPP
#define FUSION_UI_DETAIL_POPUP_PLACEMENT_HPP

// R46：弹层自适应方向（纯函数，无状态）。
//
// 所有弹层（Select / Combobox / DropdownMenu / ContextMenu / Popover / Command /
// DatePicker / Tooltip）统一走 `PlacePopup(anchor, want, work)`：
//   1. 先放下方：top = anchor.bottom + gap(4)，bottom = top + want.h；
//   2. `bottom > work.bottom - 8` → 翻到上方：bottom = anchor.top - gap，top = bottom - want.h；
//   3. 上方仍越界 → 取空间大的一侧并限高 `maxHeight = max(0, 可用高 - 8)`，调用方据
//      `maxHeight` 给列表限高并内滚（统一 ScrollBar，R24/R35）；
//   4. 水平：左对齐 anchor.left；`right > work.right - 8` → 右对齐 anchor.right 或翻左；
//   5. 结果夹在 work 内，最小高度 0。
//
// 线程契约（R4）：
//   | 操作             | 允许线程 | 同步机制 | 最坏阻塞 |
//   | PlacePopup       | 任意     | 无状态   | O(1)     |
//   | PopupWorkArea    | 渲染线程 | 只读 bounds | O(树高) |
//
// 浮层工作区默认取控件所在树的根 bounds（= 窗口客户区，DIP）；宿主也可以显式覆盖
// （嵌入滚动容器里的弹层用容器可视区，避免弹到容器外）。

#include "ui/core/ui_component.hpp"

#include <algorithm>
#include <cmath>

namespace fusion::ui::detail {

	// 弹层与锚点间距（R46/R47：4DIP）。
	inline constexpr float kPopupAnchorGap = 4.0f;
	// 弹层与工作区边缘留白（R46：8DIP）。
	inline constexpr float kPopupWorkMargin = 8.0f;
	// 阴影外扩（R47：面板四周 12DIP 画阴影）。
	inline constexpr float kPopupShadowExtent = 12.0f;

	struct PopupPlacement {
		D2D1_RECT_F rect{};
		bool flippedY = false;
		bool flippedX = false;
		// 调用方限高用：`want.height` 放得下时 = want.height；放不下时 = 可用高 - 8。
		float maxHeight = 0.0f;
	};

	// 纯函数：给定锚点 / 期望尺寸 / 工作区，算弹层矩形与翻转方向。
	inline PopupPlacement PlacePopup(D2D1_RECT_F anchor, D2D1_SIZE_F want, D2D1_RECT_F work) {
		const float gap = kPopupAnchorGap;
		const float margin = kPopupWorkMargin;
		const float wantWidth = (std::max)(0.0f, want.width);
		const float wantHeight = (std::max)(0.0f, want.height);

		if (work.right <= work.left + 1.0f || work.bottom <= work.top + 1.0f) {
			// 工作区无效（首帧 bounds 未定）：退化成锚点附近的可用区，至少保证结果非空。
			const float width = (std::max)(1.0f, wantWidth);
			const float height = (std::max)(1.0f, wantHeight);
			work = D2D1::RectF(anchor.left, anchor.top, anchor.left + width,
				anchor.top + height + gap * 2.0f);
		}

		const float topBound = work.top + margin;
		const float bottomBound = work.bottom - margin;
		const float leftBound = work.left + margin;
		const float rightBound = work.right - margin;
		const float workWidth = (std::max)(1.0f, work.right - work.left);
		const float workHeight = (std::max)(1.0f, work.bottom - work.top);

		PopupPlacement out{};
		out.maxHeight = wantHeight;

		// ---- 垂直 ----
		const float belowTop = anchor.bottom + gap;
		float top = belowTop;
		float height = wantHeight;
		if (belowTop + height > bottomBound) {
			const float aboveBottom = anchor.top - gap;
			if (aboveBottom - height >= topBound) {
				out.flippedY = true;
				top = aboveBottom - height;
			}
			else {
				// 四向都放不下：取空间大的一侧（锚点边到工作区边），限高并内滚。
				// `可用高` 按锚点边算（含 gap），最大高度 = max(0, 可用高 - 8)。
				const float belowSpan = (std::max)(0.0f, work.bottom - anchor.bottom);
				const float aboveSpan = (std::max)(0.0f, anchor.top - work.top);
				out.flippedY = aboveSpan > belowSpan;
				const float available = (std::max)(belowSpan, aboveSpan);
				out.maxHeight = (std::min)(wantHeight, (std::max)(0.0f, available - margin));
				height = out.maxHeight;
				if (out.flippedY) {
					const float bottom = anchor.top - gap;
					top = bottom - height;
					if (top < work.top) {
						top = work.top;
						height = (std::min)(height, (std::max)(0.0f, bottom - top));
					}
				}
				else {
					top = belowTop;
					if (top + height > work.bottom) {
						top = (std::max)(work.top, work.bottom - height);
					}
				}
			}
		}
		if (height > workHeight) {
			height = workHeight;
		}
		if (top < work.top) {
			top = work.top;
		}
		if (top + height > work.bottom) {
			top = (std::max)(work.top, work.bottom - height);
		}
		if (top + height > work.bottom) {
			height = (std::max)(0.0f, work.bottom - top);
		}

		// ---- 水平 ----
		float left = anchor.left;
		float width = (std::min)(wantWidth, workWidth);
		if (left + width > rightBound) {
			out.flippedX = true;
			const float rightAligned = anchor.right - width;
			left = rightAligned >= leftBound ? rightAligned : rightBound - width;
		}
		const float hiLeft = (std::max)(work.left, work.right - width);
		left = left < work.left ? work.left : (left > hiLeft ? hiLeft : left);

		out.rect = D2D1::RectF(left, top, left + width, top + height);
		return out;
	}

	// 宿主可视区（窗口客户区 DIP）：每帧由 host 写入。用 thread_local 保证多窗口/多线程
	// 各自独立（R31）；组件树里 parent 链不一定通到根，这是最可靠的工作区来源。
	inline D2D1_RECT_F& PopupHostWorkAreaStorage() {
		thread_local D2D1_RECT_F area{};
		return area;
	}

	inline void SetPopupHostWorkArea(D2D1_RECT_F area) {
		PopupHostWorkAreaStorage() = area;
	}

	[[nodiscard]] inline D2D1_RECT_F PopupHostWorkArea() {
		return PopupHostWorkAreaStorage();
	}

	// 弹层默认工作区：控件所在树的根 bounds（窗口客户区，DIP）。
	// 根 bounds 尚未确定时退回控件自身 bounds，再退回 0；调用方可以显式覆盖。
	inline D2D1_RECT_F PopupWorkArea(const UIComponent* component) {
		// 优先用宿主每帧下发的客户区；parent 链只作兜底（控件 parent 未必通到根）。
		const D2D1_RECT_F hostArea = PopupHostWorkArea();
		if (hostArea.right - hostArea.left > 1.0f && hostArea.bottom - hostArea.top > 1.0f) {
			return hostArea;
		}
		// 场景根部可能还有一层 bounds 未定的壳；取整条父链上面积最大的有效 bounds
		// （= 窗口客户区），避免把弹层工作区算成控件自身大小（会导致弹层盖住触发器）。
		D2D1_RECT_F best{};
		float bestArea = 0.0f;
		const UIComponent* node = component;
		int guard = 0;
		while (node != nullptr && guard++ < 128) {
			const D2D1_RECT_F bounds = node->Bounds();
			const float width = bounds.right - bounds.left;
			const float height = bounds.bottom - bounds.top;
			if (width > 1.0f && height > 1.0f && width * height > bestArea) {
				best = bounds;
				bestArea = width * height;
			}
			node = node->Parent();
		}
		if (bestArea > 0.0f) {
			return best;
		}
		if (component != nullptr) {
			const D2D1_RECT_F bounds = component->Bounds();
			return D2D1::RectF(0.0f, 0.0f, (std::max)(1.0f, bounds.right),
				(std::max)(1.0f, bounds.bottom));
		}
		return D2D1::RectF();
	}

} // namespace fusion::ui::detail

#endif  // FUSION_UI_DETAIL_POPUP_PLACEMENT_HPP
