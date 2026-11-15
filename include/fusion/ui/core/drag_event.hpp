#ifndef FUSION_UI_CORE_DRAG_EVENT_HPP
#define FUSION_UI_CORE_DRAG_EVENT_HPP

// 拖拽事件（docs/EVENTS.md §2.5，v2 第 8a 步）。
//
// 语义与 Pointer Events + setPointerCapture 对齐：
//   · 按下后位移超过 dragThreshold（默认 4 DIP）才派发 OnDragStart，返回 false 取消；
//   · OnDrag 每个 move 一次，delta 相对上一次；OnDragEnd 的 cancelled 表示被 Esc /
//     捕获丢失 / 控件销毁终止；
//   · 捕获是**每指针**的：左键拖拽中右键按下不会打断，各自维护起点与增量；
//   · 捕获期间指针移出控件仍发给捕获者（FreeCell 拖牌跟手的前提）。
//
// 线程契约（R27）：事件在**输入线程**（窗口消息被宿主消费的那条线程）同步派发，
// 派发前不持任何锁；回调里改属性/位置只置脏，帧边界由宿主统一重排，不阻塞本帧。
// DragTarget 由 facade 实现（ui::WidgetFacade），UIComponent 只持有裸指针转发，
// 不做锁保护——它只在同一线程的输入派发与组件销毁路径上读写。

#include <cstddef>
#include <d2d1.h>

namespace ui {

	// 与 Web DragEvent/PointEvent 字段对齐。坐标单位是 DIP（客户端坐标），
	// offset 相对控件 bounds 左上角，start 是按下点，delta 相对上一次 move。
	struct DragEvent {
		// 标准字段（与 PointerEvent 同名）：position 是当前客户端坐标，
		// startPosition 是按下点，delta 是相对**上一次**派发的增量（DIP）。
		// x/y 分量保留为 clientX/… ，方便现有回调与文档公式直接使用。
		D2D1_POINT_2F position{};
		D2D1_POINT_2F startPosition{};
		D2D1_POINT_2F delta{};
		float clientX = 0.0f;
		float clientY = 0.0f;
		float offsetX = 0.0f;
		float offsetY = 0.0f;
		float startX = 0.0f;
		float startY = 0.0f;
		float deltaX = 0.0f;
		float deltaY = 0.0f;
		float totalX = 0.0f;
		float totalY = 0.0f;
		// Web MouseEvent.button：0=左键、1=中键、2=右键；
		// buttons：位掩码 1=左键、2=右键、4=中键。
		int button = 0;
		int buttons = 0;
		int pointerId = 1;
		bool ctrlKey = false;
		bool shiftKey = false;
		bool altKey = false;
		bool metaKey = false;
		// 由 Esc / 捕获丢失 / 控件销毁终止。
		bool cancelled = false;
		// 捕获是被别人抢走/目标销毁（OnDragEnd 里据此区分"用户松开"）。
		bool captureLost = false;
	};

	// 控件的拖拽契约（facade 实现；UIComponent 转发）。返回值语义：
	//   DragStart 返回 false = 取消本次拖拽（不派发 OnDrag / OnDragEnd）；
	//   DragMove 返回值当前不参与路由（保留与 Web 的 preventDefault 对齐）。
	class DragTarget {
	public:
		virtual ~DragTarget() = default;
		[[nodiscard]] virtual bool WantsDrag() const = 0;
		[[nodiscard]] virtual float DragThreshold() const = 0;
		virtual bool DragStart(const DragEvent& event) = 0;
		virtual bool DragMove(const DragEvent& event) = 0;
		virtual void DragEnd(const DragEvent& event) = 0;
	};

	// TextBlock 富文本命中结果（v2 第 8c 步）：runIndex 是 styledRanges 下标，
	// -1 = 该点不在任何 run 内；charOffset 是全文内的字符偏移。
	struct TextHitResult {
		int runIndex = -1;
		std::size_t charOffset = 0;
	};

} // namespace ui

#endif  // FUSION_UI_CORE_DRAG_EVENT_HPP
