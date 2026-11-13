#pragma once

// 宿主：UiHost（场景/布局/事件/渲染循环）+ RenderEngine + EventDispatcher。

#include "ui/components/data/expandable_note.hpp"

#include "ui/core/scene_graph.hpp"
#include "ui/detail/font_registry.hpp"
#include "ui/detail/animation_backend.hpp"
#include "ui/detail/popup_placement.hpp"
#include "ui/detail/theme_color_map.hpp"
#include "utils/aver.hpp"
#include "utils/console.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <ostream>
#include <unordered_map>
#include <string>

namespace fusion::ui {

	// R31 调试：输入命中链（默认关闭，设 FUSION_HOST_INPUT_TRACE=<path>）。
	inline std::ostream* HostInputTraceStream() {
		static std::ofstream stream = [] {
			std::ofstream file;
			if (const char* path = std::getenv("FUSION_HOST_INPUT_TRACE")) {
				file.open(path, std::ios::binary | std::ios::trunc);
			}
			return file;
		}();
		return stream.is_open() ? &stream : nullptr;
	}

	inline void HostInputTrace(const utils::log_format& fmt, auto&&... args) {
		if (std::ostream* stream = HostInputTraceStream()) {
			utils::console(*stream, fmt, std::forward<decltype(args)>(args)...);
		}
	}

	// 宿主窗口约定的自定义消息：应用发它来让 TextInput 同步 TextStore 状态。
	inline constexpr UINT kWmAppSyncTextStoreState = WM_APP + 0x4C;

// 渲染线程 -> 窗口线程：宿主侧改了文本，请窗口线程（TSF 线程）在文档锁会话里
// 把改动报给输入法。跨线程直接回调 ITextStoreACPSink 会把 ctfmon 拖死。
// 0x55 已经被 demo 的"模拟合成"测试消息占用了，这里用 0x56。
inline constexpr UINT kWmAppImeReportHostEdit = WM_APP + 0x56;
// 渲染线程 -> 窗口线程：把 RequestLock 期间排队、尚未授予的文档锁补授出去。
// 一次 RequestLock 只授予本次请求的那一个会话，排队的放到消息里授予。
inline constexpr UINT kWmAppImeGrantQueuedLock = WM_APP + 0x57;

	class UiHost;

	class DirtyManager {
	public:
		bool NeedsRedraw(bool layoutDirty, bool hasDirtyComponents, bool needsRenderOrderRefresh) const {
			return layoutDirty || zOrderDirty_ || dynamicDirty_ || hasDirtyComponents || needsRenderOrderRefresh;
		}

		void MarkZOrderDirty() {
			zOrderDirty_ = true;
		}

		void MarkDynamicDirty() {
			dynamicDirty_ = true;
		}

		void ClearDynamicDirty() {
			dynamicDirty_ = false;
		}

		void ClearZOrderDirty() {
			zOrderDirty_ = false;
		}

		bool& ZOrderDirtyRef() { return zOrderDirty_; }
		bool& DynamicDirtyRef() { return dynamicDirty_; }

		std::vector<UIComponent*>& SortedComponentsRef() { return sortedComponents_; }
		std::vector<UIComponent*>& LeftLayoutOrderRef() { return leftLayoutOrder_; }
		std::vector<UIComponent*>& RightLayoutOrderRef() { return rightLayoutOrder_; }
		std::vector<UIComponent*>& PendingHitIndexUpdatesRef() { return pendingHitIndexUpdates_; }

		void SyncLayoutOrders(const std::vector<std::unique_ptr<UIComponent>>& components) {
			auto existsInComponents = [&](UIComponent* candidate) {
				for (const auto& component : components) {
					if (component.get() == candidate) {
						return true;
					}
				}
				return false;
			};

			auto cleanup = [&](std::vector<UIComponent*>& items) {
				std::vector<UIComponent*> filtered;
				filtered.reserve(items.size());
				for (auto* item : items) {
					if (!item || !existsInComponents(item)) {
						continue;
					}
					if (std::find(filtered.begin(), filtered.end(), item) == filtered.end()) {
						filtered.push_back(item);
					}
				}
				items.swap(filtered);
			};

			cleanup(leftLayoutOrder_);
			cleanup(rightLayoutOrder_);
		}

	private:

		bool zOrderDirty_ = true;
		bool dynamicDirty_ = true;
		std::vector<UIComponent*> sortedComponents_;
		std::vector<UIComponent*> leftLayoutOrder_;
		std::vector<UIComponent*> rightLayoutOrder_;
		std::vector<UIComponent*> pendingHitIndexUpdates_;
	};

	template <typename THost>
	class EventDispatcher {
	public:
		UIComponent* ResolveModalComponent(const std::vector<std::unique_ptr<UIComponent>>& components, D2D1_POINT_2F point, bool captureOutside) const {
			UIComponent* best = nullptr;
			int bestZ = (std::numeric_limits<int>::min)();
			for (const auto& component : components) {
				if (!component || !component->Visible() || !component->HasOpenPopup()) {
					continue;
				}
				const bool popupHit = component->PopupHitTest(point);
				if (!captureOutside && !popupHit) {
					continue;
				}
				if (captureOutside && !component->CapturePointerOutsidePopup() && !popupHit) {
					continue;
				}
				if (component->ZIndex() >= bestZ) {
					best = component.get();
					bestZ = component->ZIndex();
				}
			}
			return best;
		}

		void HandleWin32Message(THost& host, HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) const {
			// 记下承载这棵场景的窗口：TextInput 的 IME 上下文必须绑到它，
			// 不能去读 GetActiveWindow() 那种进程级全局（多窗口时会把候选窗算到别的窗口去）。
			host.hwnd_ = hwnd;
			if (!host.graphics_.d2dFactory || host.components_.empty()) {
				return;
			}

			if (msg == WM_LBUTTONDOWN || msg == WM_IME_STARTCOMPOSITION || msg == WM_CHAR) {
				if (auto* focusedTextInput = dynamic_cast<detail::TextInput*>(host.focused_)) {
					focusedTextInput->BindImeWindow(hwnd);
				}
			}

			auto resolvePointerTarget = [&](D2D1_POINT_2F point, bool captureOutsideModal) -> UIComponent* {
				if (auto* modal = ResolveModalComponent(host.components_, point, captureOutsideModal)) {
					return modal;
				}
				return host.Pick(point);
			};

			auto cardScrollTarget = [&](D2D1_POINT_2F point) -> detail::ScrollArea* {
				// 浮层压在卡片上方时，先让浮层吃掉点击：否则右上角的小按钮
				// 正好和卡片滚动条顶部重叠，点按钮会变成拖动滚动条。
				if (host.diagnosticsOverlay_ && host.diagnosticsOverlay_->visible
					&& host.diagnosticsOverlay_->HitTest(nullptr, point)) {
					return nullptr;
				}
				if (host.rightCard_ && host.rightCard_->Visible() && host.rightCard_->HitScrollBar(point)) {
					return host.rightCard_;
				}
				if (host.leftCard_ && host.leftCard_->Visible() && host.leftCard_->HitScrollBar(point)) {
					return host.leftCard_;
				}
				return nullptr;
			};

			auto cardAtPoint = [&](D2D1_POINT_2F point) -> detail::ScrollArea* {
				if (host.rightCard_ && host.rightCard_->Visible() && UIComponent::PointInRect(host.rightCard_->Bounds(), point)) {
					return host.rightCard_;
				}
				if (host.leftCard_ && host.leftCard_->Visible() && UIComponent::PointInRect(host.leftCard_->Bounds(), point)) {
					return host.leftCard_;
				}
				return nullptr;
			};

			// 卡片 hover 只在"指针真的进入/离开卡片"时才算变化（R48：指针移动本身不算脏）。
			// CursorAt 仍随指针调用：滚动条的淡入/hover 要跟着指针位置走，但它是幂等的，
			// 状态没变不会起动画、不会请求帧。返回是否发生了卡片 hover 状态变化。
			auto updateCardHoverState = [&](D2D1_POINT_2F point, UIComponent* target) -> bool {
				bool changed = false;
				auto updateOneCard = [&](detail::ScrollArea* card) {
					if (!card || !card->Visible() || host.captured_ == card) {
						return;
					}
					if (target == card || UIComponent::PointInRect(card->Bounds(), point)) {
						card->CursorAt(point);
						if (host.hoveredCard_ != card) {
							host.hoveredCard_ = card;
							card->MarkDirty();
							changed = true;
						}
					}
					else if (host.hoveredCard_ == card) {
						host.hoveredCard_ = nullptr;
						card->OnHover(false);
						card->MarkDirty();
						changed = true;
					}
				};
				updateOneCard(host.leftCard_);
				updateOneCard(host.rightCard_);
				return changed;
			};

			D2D1_POINT_2F point = D2D1::Point2F();
			const bool hasMousePoint = msg == WM_MOUSEMOVE || msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP
				|| msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP || msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP
				|| msg == WM_MOUSEWHEEL;
			if (msg == WM_MOUSEWHEEL) {
				POINT screenPoint{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
				ScreenToClient(hwnd, &screenPoint);
				point = D2D1::Point2F(static_cast<float>(screenPoint.x) / host.dpiScale_, static_cast<float>(screenPoint.y) / host.dpiScale_);
			}
			else if (hasMousePoint) {
				point = D2D1::Point2F(static_cast<float>(GET_X_LPARAM(lParam)) / host.dpiScale_, static_cast<float>(GET_Y_LPARAM(lParam)) / host.dpiScale_);
			}
			if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP) {
				HostInputTrace("input: msg={} point=({:.1f},{:.1f}) viewport=({:.1f},{:.1f},{:.1f},{:.1f})\n",
					msg == WM_LBUTTONDOWN ? "down" : "up", point.x, point.y,
					host.VisibleUiBounds().left, host.VisibleUiBounds().top, host.VisibleUiBounds().right, host.VisibleUiBounds().bottom);
			}

			// 8a：DragEvent 的修饰键快照。不能用 GetKeyState——输入在渲染线程消费，
			// 该线程没有消息队列，取到恒为 0；GetAsyncKeyState 是进程级状态。
			auto currentModifiers = [] {
				KeyModifiers modifiers;
				modifiers.ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
				modifiers.shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
				modifiers.alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
				return modifiers;
			};
			auto pointerButtonDown = [](int pointerId, WPARAM state) {
				switch (pointerId) {
				case 1: return (state & MK_LBUTTON) != 0;
				case 2: return (state & MK_RBUTTON) != 0;
				case 3: return (state & MK_MBUTTON) != 0;
				default: return false;
				}
			};

			switch (msg) {
			case WM_MOUSEMOVE: {
				// 8a：拖拽先于"在不在视口内"处理——移出窗口/视口仍必须发给捕获者。
				const KeyModifiers dragModifiers = currentModifiers();
				for (int pointerId = 1; pointerId <= 3; ++pointerId) {
					if (pointerButtonDown(pointerId, wParam)) {
						host.MovePointerDrag(pointerId, point, dragModifiers);
					}
					else if (host.pointerDrags_[static_cast<std::size_t>(pointerId - 1)].active) {
						// 抬起消息丢了（例如捕获被系统抢走）：按取消收尾，不留悬挂拖拽。
						host.EndPointerDrag(pointerId, point, pointerId == 2 ? 2 : (pointerId == 3 ? 1 : 0),
							dragModifiers, true, false);
					}
				}
				// R48：WM_MOUSEMOVE 不再无条件标脏/出帧。只有 hover 目标真的变了、
				// 捕获拖拽在动、或卡片 hover/滚动量变了，才 MarkDirty + 请求一帧。
				// 其余情况只是指针在空白处移动：光标照常更新，画面一个像素都不画。
				const bool dragging = host.captured_ != nullptr || host.HasActivePointerDrag();
				if (!host.PointInViewport(point)) {
					const bool cardHoverChanged = updateCardHoverState(point, nullptr);
					const bool hoverChanged = host.hovered_ != nullptr;
					host.ClearHover();
					host.currentCursor_ = CursorKind::None;
					if (hoverChanged || cardHoverChanged || dragging) {
						host.dynamicDirty_ = true;
						host.RequestFrame();
					}
					return;
				}
				UIComponent* target = host.captured_ ? host.captured_ : resolvePointerTarget(point, true);
				UIComponent* const previousHover = host.hovered_;
				const bool cardHoverChanged = updateCardHoverState(point, target);
				host.UpdateHovered(target == host.leftCard_ || target == host.rightCard_ ? nullptr : target);
				const bool hoverChanged = host.hovered_ != previousHover;
				if (target) {
					// 悬停切换（MenuBar 的顶级项/下拉行）：每次移动都通知目标一次。
					target->OnPointerHover(point);
				}
				if (cardScrollTarget(point)) {
					host.currentCursor_ = CursorKind::Arrow;
				}
				else {
					// 光标形状只影响 SetCursor（WM_SETCURSOR），不参与"要不要重绘"。
					host.currentCursor_ = (target && target != host.leftCard_ && target != host.rightCard_) ? target->CursorAt(point) : CursorKind::Arrow;
				}
				bool capturedChanged = false;
				if (host.captured_) {
					const float previousScrollOffset = host.ScrollOffsetForCard(host.captured_);
					host.captured_->OnPointerMove(point);
					host.captured_->MarkDirty();
					host.RefreshCardLayoutIfScrollChanged(host.captured_, previousScrollOffset);
					capturedChanged = true;
				}
				if (hoverChanged || cardHoverChanged || capturedChanged) {
					if (hoverChanged) {
						// 新旧 hover 目标都要重画：进场与退场动画各在自己的控件里跑。
						if (previousHover) {
							previousHover->MarkDirty();
						}
						if (host.hovered_) {
							host.hovered_->MarkDirty();
						}
					}
					host.dynamicDirty_ = true;
					host.RequestFrame();
				}
				return;
			}
			case WM_LBUTTONDOWN: {
				if (!host.PointInViewport(point)) {
					host.UpdateFocused(nullptr);
					host.currentCursor_ = CursorKind::None;
					return;
				}
				if (auto* cardTarget = cardScrollTarget(point)) {
					host.UpdateFocused(nullptr);
					host.captured_ = cardTarget;
					updateCardHoverState(point, cardTarget);
					host.currentCursor_ = CursorKind::Arrow;
					const float previousScrollOffset = cardTarget->ScrollOffset();
					cardTarget->OnPointerDown(point);
					cardTarget->MarkDirty();
					host.RefreshCardLayoutIfScrollChanged(cardTarget, previousScrollOffset);
					host.dynamicDirty_ = true;
					return;
				}
				UIComponent* target = resolvePointerTarget(point, true);
				HostInputTrace("input: down target={} layer={} bounds=({:.1f},{:.1f},{:.1f},{:.1f})\n",
					target ? target->DebugId().c_str() : "null", target ? target->HostLayer() : -1,
					target ? target->Bounds().left : 0.0f, target ? target->Bounds().top : 0.0f,
					target ? target->Bounds().right : 0.0f, target ? target->Bounds().bottom : 0.0f);
				updateCardHoverState(point, target);
				host.currentCursor_ = (target && target != host.leftCard_ && target != host.rightCard_) ? target->CursorAt(point) : CursorKind::Arrow;
				host.UpdateFocused(target && target->IsFocusable() ? target : nullptr);
				if (auto* focusedTextInput = dynamic_cast<detail::TextInput*>(host.focused_)) {
					focusedTextInput->BindImeWindow(hwnd);
				}
				host.captured_ = target;
				if (target) {
					target->OnPointerDown(point);
					// 8a：按下即"预拖"（还没到阈值）；WantsDrag() 为 false 时槽位不激活。
					host.BeginPointerDrag(1, target, point, 0);
					HostInputTrace("input: after down target={} pressed={}\n",
						target->DebugId().c_str(), target->PressedForTest() ? 1 : 0);
					target->MarkDirty();
					host.dynamicDirty_ = true;
				}
				return;
			}
			case WM_LBUTTONUP: {
				HostInputTrace("input: up captured={} point=({:.1f},{:.1f}) pressed={}\n",
					host.captured_ ? host.captured_->DebugId().c_str() : "null", point.x, point.y,
					host.captured_ && host.captured_->PressedForTest() ? 1 : 0);
				// 8a：OnDragEnd 在 OnPointerUp 之前派发（拖拽生命周期先结束）。
				host.EndPointerDrag(1, point, 0, currentModifiers(), false, false);
				if (host.captured_) {
					const float previousScrollOffset = host.ScrollOffsetForCard(host.captured_);
					host.captured_->OnPointerUp(point);
					host.captured_->MarkDirty();
					host.RefreshCardLayoutIfScrollChanged(host.captured_, previousScrollOffset);
					host.captured_ = nullptr;
					UIComponent* target = host.PointInViewport(point) ? resolvePointerTarget(point, true) : nullptr;
					updateCardHoverState(point, target);
					host.UpdateHovered(target == host.leftCard_ || target == host.rightCard_ ? nullptr : target);
					if (host.PointInViewport(point) && cardScrollTarget(point)) {
						host.currentCursor_ = CursorKind::Arrow;
					}
					else {
						host.currentCursor_ = (target && target != host.leftCard_ && target != host.rightCard_) ? target->CursorAt(point) : (host.PointInViewport(point) ? CursorKind::Arrow : CursorKind::None);
						if (target) {
							target->MarkDirty();
						}
					}
					host.dynamicDirty_ = true;
				}
				return;
			}
			case WM_MOUSELEAVE: {
				updateCardHoverState(point, nullptr);
				host.ClearHover();
				host.currentCursor_ = CursorKind::None;
				host.dynamicDirty_ = true;
				return;
			}
			case WM_RBUTTONDOWN:
			case WM_MBUTTONDOWN: {
				// 8a：右键/中键是独立指针（docs/EVENTS.md：捕获按指针 id 独立）。
				// 这里只走拖拽路由，不改左键的 click/焦点语义。
				if (!host.PointInViewport(point)) {
					return;
				}
				const bool middle = msg == WM_MBUTTONDOWN;
				UIComponent* target = resolvePointerTarget(point, true);
				host.BeginPointerDrag(middle ? 3 : 2, target, point, middle ? 1 : 2);
				return;
			}
			case WM_RBUTTONUP:
			case WM_MBUTTONUP: {
				const bool middle = msg == WM_MBUTTONUP;
				host.EndPointerDrag(middle ? 3 : 2, point, middle ? 1 : 2, currentModifiers(), false, false);
				return;
			}
			case WM_MOUSEWHEEL: {
				const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
				if (auto* modal = ResolveModalComponent(host.components_, point, false)) {
					if (modal->OnMouseWheel(delta, point)) {
						modal->MarkDirty();
						host.dynamicDirty_ = true;
						return;
					}
				}

				std::vector<UIComponent*> candidates;
				host.hitIndex_.GatherCandidates(point, candidates);
				std::ranges::sort(candidates, [](const UIComponent* lhs, const UIComponent* rhs) {
					return lhs && rhs ? lhs->ZIndex() > rhs->ZIndex() : lhs != nullptr;
				});

				for (auto* target : candidates) {
					if (target && target->OnMouseWheel(delta, point)) {
						target->MarkDirty();
						host.dynamicDirty_ = true;
						return;
					}
				}

				if (auto* card = cardAtPoint(point)) {
					const float previousScrollOffset = card->ScrollOffset();
					if (card->OnMouseWheel(delta, point)) {
						card->MarkDirty();
						host.RefreshCardLayoutIfScrollChanged(card, previousScrollOffset);
						host.dynamicDirty_ = true;
					}
				}
				return;
			}
			case WM_CHAR:
				if (host.focused_) {
					host.focused_->OnChar(static_cast<wchar_t>(wParam));
					host.focused_->MarkDirty();
					host.dynamicDirty_ = true;
				}
				return;
			case WM_IME_STARTCOMPOSITION:
				if (host.focused_) {
					host.focused_->OnImeStart(hwnd);
					host.focused_->MarkDirty();
					host.dynamicDirty_ = true;
				}
				return;
			case WM_IME_COMPOSITION:
				if (host.focused_) {
					host.focused_->OnImeComposition(hwnd, lParam);
					host.focused_->MarkDirty();
					host.dynamicDirty_ = true;
				}
				return;
			case WM_IME_ENDCOMPOSITION:
				if (host.focused_) {
					host.focused_->OnImeEnd(hwnd);
					host.focused_->MarkDirty();
					host.dynamicDirty_ = true;
				}
				return;
			case WM_IME_NOTIFY: {
				return;
			}
			case kWmAppSyncTextStoreState: {
				if (auto* textInput = dynamic_cast<detail::TextInput*>(host.focused_)) {
					textInput->SyncFromSharedTextStore();
					textInput->MarkDirty();
					host.dynamicDirty_ = true;
				}
				return;
			}
			default:
				return;
			}
		}

		bool HandleKeyDown(THost& host, WPARAM key, const KeyModifiers& modifiers) const {
			// 8a：Esc 取消进行中的拖拽（OnDragEnd{cancelled=true}）。放在焦点/菜单
			// 路由之前：拖拽可能发生在不可聚焦的卡片上，那时 focused_ 是空的。
			if (key == VK_ESCAPE && host.HasActivePointerDrag()) {
				host.CancelAllPointerDrags(false);
				return true;
			}
			if (host.focusOrder_.empty()) {
				return false;
			}
			if (key == VK_TAB) {
				std::vector<UIComponent*> focusable;
				for (auto* component : host.focusOrder_) {
					if (component && component->CanFocus()) {
						focusable.push_back(component);
					}
				}
				if (focusable.empty()) {
					return false;
				}
				auto it = std::ranges::find(focusable, host.focused_);
				if (it == focusable.end()) {
					host.UpdateFocused(focusable.front());
				}
				else {
					++it;
					if (it == focusable.end()) {
						it = focusable.begin();
					}
					host.UpdateFocused(*it);
				}
				host.dynamicDirty_ = true;
				return true;
			}
			if (host.focused_) {
				host.focused_->OnKeyDown(key, modifiers);
				host.focused_->MarkDirty();
				host.dynamicDirty_ = true;
				return true;
			}
			return false;
		}
	};

template <typename THost>
	class RenderEngine {
	public:
		void Render(THost& host, ID2D1DeviceContext* context) {
			segmentClipDepth_ = 0;
			host.lastFrameCacheRebuildCount_ = 0;
			host.lastFrameRenderedComponentCount_ = 0;
			host.lastFrameSegmentRebuilds_ = 0;
			host.rebuiltThisFrame_.clear();
			// 终稿 §四 4.1：裁剪不再有映射表/每帧归属重建——布局期已经写进组件的
			// 内联裁剪链（UIComponent::clipChain_），这里只读。
			UpdateZOrderIfDirty(host);
			// 单独计时：切页/滚动时整段命令列表重录的开销不计入"重录数"，
			// 只有把它拆出来才知道 3ms 到底花在哪。
			const auto segmentStart = std::chrono::steady_clock::now();
			UpdateStaticSegments(host, context);
			host.lastFrameSegmentMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - segmentStart).count();
			auto tasks = GenerateDrawTasks(host, host.sortedComponents_, staticSegments_);
			for (const auto& task : tasks) {
				if (std::holds_alternative<DrawStaticSegment>(task)) {
					const auto& staticTask = std::get<DrawStaticSegment>(task);
					if (staticTask.commandList) {
						// 滚动平移：改变换矩阵 + 零偏移重放，**不要**给 DrawImage 传偏移量。
						//
						// 传偏移量（哪怕插值选 NEAREST）会让 D2D 把命令列表当成"图像"
						// 处理：走中间表面 + 采样合成，等于每帧把整段光栅化一遍。
						// 实测同一页同一次滚动：传偏移 1.42ms，改变换 0.86ms（Release），
						// 差值全在 EndDraw 里，而且从"重建数"上完全看不出来。
						// 命令本来就在页面坐标系里录的，套一个平移矩阵就是最直白的做法。
						if (staticTask.offset.x != 0.0f || staticTask.offset.y != 0.0f) {
							D2D1_MATRIX_3X2_F previous{};
							context->GetTransform(&previous);
							context->SetTransform(D2D1::Matrix3x2F::Translation(staticTask.offset.x, staticTask.offset.y) * previous);
							context->DrawImage(staticTask.commandList);
							context->SetTransform(previous);
						}
						else {
							context->DrawImage(staticTask.commandList);
						}
					}
					// 分母只数"真的可能出现在屏幕上的组件"：整段命令列表虽然整体提交了，
					// 但其中的视区外条目已被裁剪框挡掉，不该再冒充"本帧渲染过的控件"。
					host.lastFrameRenderedComponentCount_ += static_cast<int>(staticTask.visibleComponentCount);
					continue;
				}
				RenderDynamicTask(context, std::get<DrawDynamicControl>(task), host);
			}
			host.TraceDirtyFrame();
		}

		bool NeedsRenderOrderRefresh(const THost& host) const {
			if (host.zOrderDirty_) {
				return true;
			}
			size_t visibleCount = 0;
			for (const auto& component : host.components_) {
				if (component && component->Visible() && !component->IsPopupLayer() && component->HostLayer() == 0) {
					++visibleCount;
				}
			}
			if (visibleCount != host.sortedComponents_.size()) {
				return true;
			}
			for (size_t index = 0; index < host.sortedComponents_.size(); ++index) {
				auto* component = host.sortedComponents_[index];
				if (!component || !component->Visible()) {
					return true;
				}
				if (index > 0 && host.sortedComponents_[index - 1] && host.sortedComponents_[index - 1]->ZIndex() > component->ZIndex()) {
					return true;
				}
			}
			return false;
		}

		// R36：静态段数量（取证用）。
		[[nodiscard]] size_t StaticSegmentCount() const {
			return staticSegments_.size();
		}

		void InvalidateStaticCaches() {
			staticSegments_.clear();
			// R27：归档段里烘焙的是旧主题颜色 + 旧 clip，主题切换后必须一起作废，
			// 否则切页时 TakeArchivedSegment 会把旧段拿回来（颜色/clip 都是上一主题的）。
			archivedSegments_.clear();
			cacheGeneration_++;
		}

	private:

		struct RenderEntry {
			UIComponent* component = nullptr;
			// 该条目在**录制/本帧**的裁剪链（只存 rect，滚动量单独记）。
			std::array<D2D1_RECT_F, 4> clips{};
			std::uint8_t depth = 0;
			// 录制这一段时该控件的位置。用来判断"内容没变、只是被滚动挪了"。
			D2D1_RECT_F recordedBounds{};

			bool operator==(const RenderEntry& other) const {
				if (component != other.component || depth != other.depth) {
					return false;
				}
				for (std::uint8_t index = 0; index < depth; ++index) {
					if (std::fabs(clips[index].left - other.clips[index].left) > 0.01f
						|| std::fabs(clips[index].top - other.clips[index].top) > 0.01f
						|| std::fabs(clips[index].right - other.clips[index].right) > 0.01f
						|| std::fabs(clips[index].bottom - other.clips[index].bottom) > 0.01f) {
						return false;
					}
				}
				return true;
			}
		};

		struct DrawStaticSegment {
			ID2D1CommandList* commandList = nullptr;
			// 本帧真正落在裁剪框内、可能被看到的条目数。视区外的条目虽然还在
			// 命令列表里（整体重放时由 D2D 的裁剪丢弃），但不计入分母。
			size_t visibleComponentCount = 0;
			// 录制后滚动过时，整段平移这么多重放（不会重录）。
			D2D1_POINT_2F offset{};
		};

		struct DrawDynamicControl {
			RenderEntry entry{};
		};

		using DrawTask = std::variant<DrawStaticSegment, DrawDynamicControl>;

		struct StaticSegment {
			std::vector<RenderEntry> entries;
			ComPtr<ID2D1CommandList> commandList;
			// 段 key = 裁剪链（终稿 §四 4.1）。只存 rect；滚动量单独存，
			// 因为滚动只平移重放、不重录。
			std::array<D2D1_RECT_F, 4> recordedClips{};
			std::uint8_t recordedDepth = 0;
			// 录制时链上 scrollY 之和。滚动时整段按差值平移重放，不必重录。
			float recordedScroll = 0.0f;
			// 段内所有条目是否共用同一条链（共用才能整段只推一次裁剪）。
			bool uniformClip = true;
			// 录制时每个条目 renderCache_ 的代数。归档段被拿回来重放时，命令列表里
			// 引用的是**录制那一刻**的控件缓存；控件之后重建过缓存（文字变了），
			// cacheDirty_ 已在别处清掉，仅靠 NeedsCacheRefresh() 发现不了，
			// 会把旧字形画回来（ui_hello 时钟回跳 20 秒的根因）。
			std::vector<std::uint64_t> recordedCacheGenerations;
		};

		// 一个控件只有在"允许缓存"且"当前不是动态"时才能被扫进静态命令列表。
		static bool IsDrawTimeDynamic(const UIComponent& component) {
			// 9c：有视觉通道覆盖（opacity/transform）的控件也不能进静态段——
			// 段是整段命令列表重放，无法对单个条目施加变换/透明度。
			return component.IsDynamic() || !component.SupportsCachedRendering() || component.HasVisualOverride();
		}

		static RenderEntry MakeRenderEntry(UIComponent* component) {
			RenderEntry entry;
			entry.component = component;
			if (component != nullptr) {
				const auto chain = component->ClipChainView();
				entry.depth = static_cast<std::uint8_t>(chain.size());
				for (std::size_t index = 0; index < chain.size(); ++index) {
					entry.clips[index] = chain[index].clip;
				}
			}
			return entry;
		}

		// 链上滚动量之和（段重放的平移基准）。
		static float ChainScrollY(const UIComponent* component) {
			if (component == nullptr) {
				return 0.0f;
			}
			float sum = 0.0f;
			for (const auto& viewport : component->ClipChainView()) {
				sum += viewport.scrollY;
			}
			return sum;
		}

		static bool ChainsEqual(const RenderEntry& lhs, const RenderEntry& rhs) {
			if (lhs.depth != rhs.depth) {
				return false;
			}
			for (std::uint8_t index = 0; index < lhs.depth; ++index) {
				if (!ClipRectsEqual(lhs.clips[index], rhs.clips[index])) {
					return false;
				}
			}
			return true;
		}

		static Generator<DrawTask> GenerateDrawTasks(
			const THost& host,
			std::vector<UIComponent*> sortedSnapshot,
			std::vector<StaticSegment> staticSegmentsSnapshot) {
			size_t segmentIndex = 0;
			for (size_t index = 0; index < sortedSnapshot.size();) {
				auto* component = sortedSnapshot[index];
				if (!component) {
					++index;
					continue;
				}
				if (IsDrawTimeDynamic(*component)) {
					co_yield DrawDynamicControl{ MakeRenderEntry(component) };
					++index;
					continue;
				}

				const size_t segmentStart = index;
				while (index < sortedSnapshot.size() && sortedSnapshot[index] && !IsDrawTimeDynamic(*sortedSnapshot[index])) {
					++index;
				}
				const size_t segmentCount = index - segmentStart;
				if (segmentIndex < staticSegmentsSnapshot.size() && staticSegmentsSnapshot[segmentIndex].commandList) {
					const auto& segment = staticSegmentsSnapshot[segmentIndex];
					D2D1_POINT_2F offset = D2D1::Point2F();
					if (segment.uniformClip && !segment.entries.empty() && segment.entries[0].component) {
						// 取整像素再平移：分数偏移会让 D2D 重采样整段（实测更慢，还糊）。
						offset.y = std::round(segment.recordedScroll - ChainScrollY(segment.entries[0].component));
					}
					// 分母只数视区内的条目；整段重放本身不变，不能因此改变段结构。
					size_t visibleCount = 0;
					for (const auto& entry : segment.entries) {
						if (entry.component && host.ComponentPaintsInViewport(*entry.component)) {
							++visibleCount;
						}
					}
					co_yield DrawStaticSegment{ segment.commandList.Get(), visibleCount, offset };
				}
				else {
					for (size_t itemIndex = segmentStart; itemIndex < index; ++itemIndex) {
						auto* staticComponent = sortedSnapshot[itemIndex];
						if (staticComponent) {
							co_yield DrawDynamicControl{ MakeRenderEntry(staticComponent) };
						}
					}
				}
				(void)segmentCount;
				++segmentIndex;
			}
		}

		void UpdateZOrderIfDirty(THost& host) {
			if (!NeedsRenderOrderRefresh(host)) {
				return;
			}
			host.sortedComponents_.clear();
			host.sortedComponents_.reserve(host.components_.size());
			for (const auto& component : host.components_) {
				if (component && component->Visible() && !component->IsPopupLayer() && component->HostLayer() == 0) {
					host.sortedComponents_.push_back(component.get());
				}
			}
			std::stable_sort(host.sortedComponents_.begin(), host.sortedComponents_.end(), [](const UIComponent* lhs, const UIComponent* rhs) {
				// 打开了弹层的控件（ComboBox 下拉等）永远画在最后，也就是最上层；
				// 否则会被同一张卡片里排在它后面的兄弟控件盖住。
				const bool lhsPopup = lhs->HasOpenPopup();
				const bool rhsPopup = rhs->HasOpenPopup();
				if (lhsPopup != rhsPopup) {
					return !lhsPopup;
				}
				return lhs->ZIndex() < rhs->ZIndex();
			});
			host.zOrderDirty_ = false;
			// 命中索引在本帧已经因几何/结构重建过（Arrange 或 R15 epoch 路径）就不再重建：
			// 否则布局动画帧一帧重建两次（实测 rebuilds=2/帧）。
			if (!host.HasLayoutDirty() && !host.hitIndexRebuiltThisFrame_) {
				host.hitIndexDirty_ = true;
				host.RebuildHitIndex();
			}
		}

		// R27：高 DPI 下 clip 不能停在半像素（floor/ceil 统一到设备像素），否则
		// 200% 缩放会在视口边缘多出 1px 内容。DIP 坐标按当前 DC 的 DPI 取整。
		static D2D1_RECT_F SnapClipRect(ID2D1DeviceContext* context, D2D1_RECT_F clip) {
			if (!context || clip.right <= clip.left || clip.bottom <= clip.top) {
				return clip;
			}
			float dpiX = 96.0f;
			float dpiY = 96.0f;
			context->GetDpi(&dpiX, &dpiY);
			const float scaleX = (std::max)(1.0f, dpiX) / 96.0f;
			const float scaleY = (std::max)(1.0f, dpiY) / 96.0f;
			return D2D1::RectF(
				std::floor(clip.left * scaleX) / scaleX,
				std::floor(clip.top * scaleY) / scaleY,
				std::ceil(clip.right * scaleX) / scaleX,
				std::ceil(clip.bottom * scaleY) / scaleY);
		}

		static bool ClipRectsEqual(D2D1_RECT_F lhs, D2D1_RECT_F rhs) {
			return std::fabs(lhs.left - rhs.left) <= 0.01f
				&& std::fabs(lhs.top - rhs.top) <= 0.01f
				&& std::fabs(lhs.right - rhs.right) <= 0.01f
				&& std::fabs(lhs.bottom - rhs.bottom) <= 0.01f;
		}

		bool RenderEntryWithClip(ID2D1DeviceContext* context, const RenderEntry& entry, THost& host, bool clipAlreadyApplied = false) {
			if (!context || !entry.component || !entry.component->Visible()) {
				return false;
			}
			// 裁剪是"当前帧真值"：直接读组件的内联链，不读段里录的旧值。
			const auto chain = entry.component->ClipChainView();
			std::size_t pushed = 0;
			if (!clipAlreadyApplied) {
				for (const auto& viewport : chain) {
					context->PushAxisAlignedClip(
						SnapClipRect(context, viewport.clip),
						D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
					++pushed;
				}
			}
			const bool rebuilt = [&] {
				// R19：按控件自己的子树作用域切换"当前主题"，绘制期颜色解析据此取 tokens。
				const ::ui::ThemeTokens* scope = entry.component->ThemeScopeTokens();
				::ui::detail::ThemeDrawScope themeScope(scope != nullptr ? *scope : ::ui::detail::GlobalThemeTokens());
				return entry.component->RenderCached(context);
			}();
			for (std::size_t index = 0; index < pushed; ++index) {
				context->PopAxisAlignedClip();
			}
			// 只记"真的可能被看到"的组件：整段重录会连视区外的条目一起录，
			// 那些不该出现在诊断明细里，也不该算进分子（见 RenderDynamicTask 的注释）。
			if (rebuilt && host.ComponentPaintsInViewport(*entry.component)) {
				host.rebuiltThisFrame_.push_back(entry.component);
			}
			return rebuilt;
		}

		void RenderDynamicTask(ID2D1DeviceContext* context, const DrawDynamicControl& task, THost& host) {
			if (!task.entry.component || !host.ComponentPaintsInViewport(*task.entry.component)) {
				// 视区外（完全落在裁剪矩形之外）：不画、不重录、也不进分母。
				if (task.entry.component) {
					task.entry.component->AcknowledgeCulledDraw();
				}
				return;
			}
			if (RenderEntryWithClip(context, task.entry, host)) {
				++host.lastFrameCacheRebuildCount_;
			}
			++host.lastFrameRenderedComponentCount_;
		}

		bool SameSegmentEntries(const std::vector<RenderEntry>& lhs, const std::vector<RenderEntry>& rhs) const {
			if (lhs.size() != rhs.size()) {
				return false;
			}
			for (size_t index = 0; index < lhs.size(); ++index) {
				if (!(lhs[index] == rhs[index])) {
					return false;
				}
			}
			return true;
		}

		// 段 key 必须包含每个条目控件缓存的代数：段命令列表里引用的是
		// 录制时的 renderCache_；控件之后重建过缓存（例如文字每秒变化），
		// cacheDirty_ 已被清掉，只查 NeedsCacheRefresh() 会漏掉这种"内容换代"，
		// 归档段一旦被复用就会重放旧字形（时钟回跳）。
		bool SegmentCacheGenerationsMatch(const StaticSegment& segment) const {
			if (segment.recordedCacheGenerations.size() != segment.entries.size()) {
				return false;
			}
			for (size_t index = 0; index < segment.entries.size(); ++index) {
				const auto& entry = segment.entries[index];
				if (entry.component && entry.component->RenderCacheGeneration() != segment.recordedCacheGenerations[index]) {
					return false;
				}
			}
			return true;
		}

		// 段当前的真值链（取首条目组件的当前裁剪链）。
		static bool SegmentClipNow(const StaticSegment& segment, std::array<D2D1_RECT_F, 4>& clips, std::uint8_t& depth) {
			if (segment.entries.empty() || segment.entries[0].component == nullptr
				|| !segment.entries[0].component->Visible()) {
				return false;
			}
			const auto chain = segment.entries[0].component->ClipChainView();
			depth = static_cast<std::uint8_t>(chain.size());
			for (std::size_t index = 0; index < chain.size(); ++index) {
				clips[index] = chain[index].clip;
			}
			return depth > 0;
		}

		bool SegmentNeedsRebuild(const StaticSegment& segment) const {
			if (!segment.commandList) {
				return true;
			}
			if (segment.entries.empty()) {
				return false;
			}
			if (!SegmentCacheGenerationsMatch(segment)) {
				return true;
			}
			// 段内共用同一条链时，滚动是"整段一起平移"，用录制时的滚动和核对。
			bool uniformClip = true;
			for (const auto& entry : segment.entries) {
				if (!ChainsEqual(entry, segment.entries[0])) {
					uniformClip = false;
					break;
				}
			}
			const float scrollDelta = uniformClip
				? (ChainScrollY(segment.entries[0].component) - segment.recordedScroll)
				: 0.0f;
			// R27：clip 链变了必须重录（视口/滚动条槽位/主题几何 token 都会改它）。
			std::array<D2D1_RECT_F, 4> clipsNow{};
			std::uint8_t depthNow = 0;
			const bool hasClipNow = uniformClip && SegmentClipNow(segment, clipsNow, depthNow);
			if (hasClipNow != (segment.recordedDepth > 0)) {
				return true;
			}
			if (hasClipNow) {
				if (depthNow != segment.recordedDepth) {
					return true;
				}
				for (std::uint8_t index = 0; index < depthNow; ++index) {
					if (!ClipRectsEqual(clipsNow[index], segment.recordedClips[index])) {
						return true;
					}
				}
			}
			for (const auto& entry : segment.entries) {
				if (!entry.component || !entry.component->Visible()) {
					return true;
				}
				// 内容变了、尺寸变了、或者正在跑自己的动画（必须逐帧直接画）。
				// 注意这里**不**看 NeedsRedraw()：位置变化只会置 dirty_，
				// 而那正是我们希望"只平移、不重录"的情况。
				if (entry.component->NeedsCacheRefresh() || entry.component->WantsFrameTick()) {
					return true;
				}
				const D2D1_RECT_F now = entry.component->Bounds();
				if (std::fabs(now.left - entry.recordedBounds.left) > 0.01f
					|| std::fabs(now.right - entry.recordedBounds.right) > 0.01f
					|| std::fabs(now.bottom - entry.recordedBounds.bottom) > 0.01f) {
					return true;
				}
				// 纵向只允许"恰好按滚动量平移"。
				if (std::fabs(now.top - (entry.recordedBounds.top - scrollDelta)) > 0.01f) {
					return true;
				}
			}
			return false;
		}

		// 段录制期间的裁剪配对计数：D2D 没有 GetAxisAlignedClip，只能自己记账。
		// 录制一个段必须每层恰好推一次/弹一次；归零才说明没把裁剪泄漏给下一段。
		void PushSegmentClip(ID2D1DeviceContext* context, const D2D1_RECT_F& rect) {
			context->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
			++segmentClipDepth_;
		}

		void PopSegmentClip(ID2D1DeviceContext* context) {
			aver::verify(segmentClipDepth_ > 0, "静态段录制：PopAxisAlignedClip 没有对应的 Push，裁剪栈已失衡");
			context->PopAxisAlignedClip();
			--segmentClipDepth_;
		}

		void RebuildStaticSegment(ID2D1DeviceContext* context, StaticSegment& segment, THost& host) {
			if (!context) {
				return;
			}
			ComPtr<ID2D1Image> previousTarget;
			context->GetTarget(&previousTarget);
			segment.commandList.Reset();
			context->CreateCommandList(&segment.commandList);
			if (!segment.commandList) {
				return;
			}
			++host.lastFrameSegmentRebuilds_;
			context->SetTarget(segment.commandList.Get());
			// 一整段通常共用同一条裁剪链。以前每个条目各 push/pop 一次，
			// 滚动时整段重录就是 30 多次裁剪切换（实测 3.18ms/帧，超预算）。
			// 同一条链时只推一次（相邻同链只切换一次）。
			bool uniformClip = !segment.entries.empty();
			for (size_t index = 1; index < segment.entries.size(); ++index) {
				if (!ChainsEqual(segment.entries[index], segment.entries[0])) {
					uniformClip = false;
					break;
				}
			}
			const bool clipPushed = uniformClip && segment.entries[0].depth > 0;
			std::array<D2D1_RECT_F, 4> recordedClips{};
			std::uint8_t recordedDepth = 0;
			if (clipPushed) {
				recordedDepth = segment.entries[0].depth;
				for (std::uint8_t index = 0; index < recordedDepth; ++index) {
					recordedClips[index] = SnapClipRect(context, segment.entries[0].clips[index]);
					PushSegmentClip(context, recordedClips[index]);
				}
			}
			for (const auto& entry : segment.entries) {
				// 整段重录时视区外的条目也会被重新录制（命令列表没法只录一半），
				// 但那是"段重建"的成本，不该冒充"本帧可见控件重绘"。
				const bool visible = entry.component && host.ComponentPaintsInViewport(*entry.component);
				if (RenderEntryWithClip(context, entry, host, clipPushed) && visible) {
					++host.lastFrameCacheRebuildCount_;
				}
			}
			for (std::uint8_t index = 0; index < recordedDepth; ++index) {
				PopSegmentClip(context);
			}
			// 这一段已按当前内容录完，内容是新的；此时才允许清 cacheDirty_。
			for (const auto& entry : segment.entries) {
				if (entry.component) {
					entry.component->AcknowledgeStaticRecording();
				}
			}
			// 段 key 的记录时刻 = 刚录完的这一刻：此后任何控件缓存换代都必须重录。
			segment.recordedCacheGenerations.clear();
			segment.recordedCacheGenerations.reserve(segment.entries.size());
			for (const auto& entry : segment.entries) {
				segment.recordedCacheGenerations.push_back(
					entry.component ? entry.component->RenderCacheGeneration() : 0);
			}
			context->SetTarget(previousTarget.Get());
			segment.commandList->Close();
			// 记下这一段的"基准状态"：裁剪链、当时的滚动和、每个控件当时的位置。
			segment.recordedClips = recordedClips;
			segment.recordedDepth = recordedDepth;
			segment.uniformClip = uniformClip;
			segment.recordedScroll = (uniformClip && !segment.entries.empty())
				? ChainScrollY(segment.entries[0].component)
				: 0.0f;
			for (auto& entry : segment.entries) {
				entry.recordedBounds = entry.component ? entry.component->Bounds() : D2D1::RectF();
			}
		}

		// 换页时把之前录好的整段拿回来。
		// 命中靠"条目序列完全相同"（同一个页面的同一批控件），
		// 拿出来后仍要过 SegmentNeedsRebuild，内容变过的段会就地重录。
		bool TakeArchivedSegment(const std::vector<RenderEntry>& entries, StaticSegment& out) {
			for (size_t index = 0; index < archivedSegments_.size(); ++index) {
				StaticSegment& candidate = archivedSegments_[index];
				if (!SameSegmentEntries(candidate.entries, entries)) {
					continue;
				}
				// R27：段 key 必须包含 clip 链——视口变了（重排/主题几何 token）的旧段
				// 不许复用；记录链与当前真值不一致就跳过，等下面重录。
				std::array<D2D1_RECT_F, 4> clipsNow{};
				std::uint8_t depthNow = 0;
				const bool hasClipNow = SegmentClipNow(candidate, clipsNow, depthNow);
				if (hasClipNow != (candidate.recordedDepth > 0)) {
					continue;
				}
				if (hasClipNow) {
					if (depthNow != candidate.recordedDepth) {
						continue;
					}
					bool same = true;
					for (std::uint8_t clipIndex = 0; clipIndex < depthNow; ++clipIndex) {
						if (!ClipRectsEqual(clipsNow[clipIndex], candidate.recordedClips[clipIndex])) {
							same = false;
							break;
						}
					}
					if (!same) {
						continue;
					}
				}
				// 归档段的命令列表引用的是录制时的控件缓存；控件缓存换代后
				// 它不是"稍后重录"就能用，而是**内容已错**。直接跳过，
				// 让本帧新建/重录段，避免每秒都先取回旧段再重录。
				if (!SegmentCacheGenerationsMatch(candidate)) {
					continue;
				}
				out = std::move(candidate);
				archivedSegments_.erase(archivedSegments_.begin() + static_cast<std::ptrdiff_t>(index));
				return true;
			}
			return false;
		}

		void UpdateStaticSegments(THost& host, ID2D1DeviceContext* context) {
			std::vector<StaticSegment> previousSegments = std::move(staticSegments_);
			std::vector<bool> consumed(previousSegments.size(), false);
			std::vector<StaticSegment> updatedSegments;
			updatedSegments.reserve(previousSegments.size());

			for (size_t index = 0; index < host.sortedComponents_.size();) {
				auto* component = host.sortedComponents_[index];
				if (!component) {
					++index;
					continue;
				}
				if (IsDrawTimeDynamic(*component)) {
					++index;
					continue;
				}

				StaticSegment segment;
				while (index < host.sortedComponents_.size() && host.sortedComponents_[index] && !IsDrawTimeDynamic(*host.sortedComponents_[index])) {
					auto* staticComponent = host.sortedComponents_[index];
					segment.entries.push_back(MakeRenderEntry(staticComponent));
					++index;
				}

				// 先找上一帧的段（按条目内容匹配，不按位置：动静边界一变下标就错位了）。
				bool reused = false;
				for (size_t candidate = 0; candidate < previousSegments.size() && !reused; ++candidate) {
					if (consumed[candidate] || !SameSegmentEntries(previousSegments[candidate].entries, segment.entries)) {
						continue;
					}
					// 整段搬过来，不能只拿 commandList：
					// recordedBounds / recordedScroll 丢了的话，SegmentNeedsRebuild 会以为
					// 位置全变了，于是**每帧都重录一次整段**——而这条开销不计入
					// "重录数"，从 N/M 读数上完全看不出来，只有段计时能抓到。
					segment = std::move(previousSegments[candidate]);
					consumed[candidate] = true;
					reused = true;
				}
				if (!reused) {
					// 再找归档的段（别的页面录好的）。换页命中这里，就不用重录。
					TakeArchivedSegment(segment.entries, segment);
				}
				if (SegmentNeedsRebuild(segment)) {
					RebuildStaticSegment(context, segment, host);
				}
				else {
					// 没重录，但控件可能因为"被滚动挪了"而置了 dirty_。
					// 不认账的话宿主会以为还有人要重画，每帧都白跑一轮。
					for (auto& entry : segment.entries) {
						if (entry.component) {
							entry.component->AcknowledgeDraw();
						}
					}
				}
				updatedSegments.push_back(std::move(segment));
			}

			// 这一帧没用上的旧段转存起来，等切回来时直接重放。
			for (size_t index = 0; index < previousSegments.size(); ++index) {
				if (!consumed[index] && previousSegments[index].commandList) {
					archivedSegments_.push_back(std::move(previousSegments[index]));
				}
			}
			// 归档别无限长：段数大致等于页数，留些余量就够。
			constexpr size_t kMaxArchivedSegments = 64;
			if (archivedSegments_.size() > kMaxArchivedSegments) {
				archivedSegments_.erase(archivedSegments_.begin(),
					archivedSegments_.begin() + static_cast<std::ptrdiff_t>(archivedSegments_.size() - kMaxArchivedSegments));
			}
			staticSegments_ = std::move(updatedSegments);
			aver::verify(segmentClipDepth_ == 0,
				"静态段更新结束：仍有未弹出的 AxisAlignedClip，裁剪会泄漏到后续段/动态控件");
		}

		std::vector<StaticSegment> archivedSegments_;

		std::vector<StaticSegment> staticSegments_;
		// 段录制期间的 Push/Pop 配对计数（D2D 没有 GetAxisAlignedClip，只能自己记账）。
		int segmentClipDepth_ = 0;
		size_t cacheGeneration_ = 1;
	};

	namespace detail {

		// 右上角诊断浮层：默认只画一行摘要，右侧的小箭头按钮负责
		// 展开/收起逐组件明细（detail=…）。
		//
		// 为什么做成组件而不是像以前那样在 Render() 末尾直接画：
		//   * 命中测试必须接进宿主现有的 Pick/CursorAt 体系，不能凭空
		//     在窗口过程里再写一套坐标判断；
		//   * 展开/收起要复用 UIAnimation 的补间，并且补间期间走动态层
		//     直绘（原因码 #5），不能被扫进静态段导致逐帧 #2。
		// 因此它 IsDynamic()==true 且 SupportsCachedRendering()==false：
		// 永远是动态层的一笔，展开只改自己的高度，不碰任何静态段。
		class DiagnosticsOverlay final : public UIComponent {
		public:
			static constexpr float kPanelWidth = 470.0f;
			static constexpr float kPanelMargin = 8.0f;
			static constexpr float kPanelTop = 4.0f;
			// 折叠态必须和基线（v0.3-selftest-consolidated）口径一致：
			// top+4 .. top+20，只有 16px 高，一行摘要，不遮挡下面的内容。
			static constexpr float kCollapsedHeight = 16.0f;
			// 展开态才向下长高；展开不改变折叠态的位置与高度。
			static constexpr float kExpandedHeight = 100.0f;
			// 12×12 的箭头按钮：2 + 12 + 2 = 16，完全落在折叠高度内，
			// 不能因为按钮把折叠高度撑大。
			static constexpr float kToggleSize = 12.0f;
			static constexpr float kToggleRightPadding = 4.0f;
			static constexpr float kToggleTopPadding = 2.0f;
			// 摘要行按基线：top+1 起排，14px 高（与基线 panel.bottom - panel.top - 2 相同）。
			static constexpr float kSummaryTop = 1.0f;
			static constexpr float kSummaryHeight = 14.0f;
			// 明细区从折叠高度下方 4px 开始（16 + 4 = 20），展开只向下长。
			static constexpr float kDetailTop = kCollapsedHeight + 4.0f;
			// 明细区高度：展开后总高 100 - 明细顶 20 - 底部留白 4。
			static constexpr float kDetailHeight = kExpandedHeight - kDetailTop - 4.0f;
			static constexpr double kExpandDuration = 0.14;

			DiagnosticsOverlay() {
				zIndex = 1000;
			}

			bool IsDynamic() const override { return true; }
			bool SupportsCachedRendering() const override { return false; }
			bool IsFocusable() const override { return false; }

			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"expand", 0.0f);
			}

			// 视口变化时重算右上角位置。bounds 取"完全展开"后的最大矩形，
			// 这样命中索引不用跟着补间每帧改；实际可见/可点的范围由
			// PanelRect()/HitTest() 收紧。
			bool SyncViewport(const D2D1_RECT_F& viewport) {
				if (viewport.right <= viewport.left || viewport.bottom <= viewport.top) {
					return false;
				}
				const D2D1_RECT_F next = D2D1::RectF(
					viewport.right - kPanelWidth - kPanelMargin,
					viewport.top + kPanelTop,
					viewport.right - kPanelMargin,
					viewport.top + kPanelTop + kExpandedHeight);
				const bool changed = std::fabs(bounds_.left - next.left) > 0.01f
					|| std::fabs(bounds_.top - next.top) > 0.01f
					|| std::fabs(bounds_.right - next.right) > 0.01f
					|| std::fabs(bounds_.bottom - next.bottom) > 0.01f;
				if (changed) {
					bounds = next;
				}
				return changed;
			}

			bool Expanded() const { return expanded_; }

			float Expansion() const {
				return (std::clamp)(AnimationSlotValue(L"expand", expanded_ ? 1.0f : 0.0f), 0.0f, 1.0f);
			}

			D2D1_RECT_F PanelRect() const {
				const float height = kCollapsedHeight + (kExpandedHeight - kCollapsedHeight) * Expansion();
				return D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + height);
			}

			D2D1_RECT_F ToggleRect() const {
				const D2D1_RECT_F panel = PanelRect();
				return D2D1::RectF(
					panel.right - kToggleRightPadding - kToggleSize,
					panel.top + kToggleTopPadding,
					panel.right - kToggleRightPadding,
					panel.top + kToggleTopPadding + kToggleSize);
			}

			D2D1_RECT_F SummaryRect() const {
				const D2D1_RECT_F panel = PanelRect();
				const D2D1_RECT_F toggle = ToggleRect();
				return D2D1::RectF(panel.left + 10.0f, panel.top + kSummaryTop, toggle.left - 4.0f, panel.top + kSummaryTop + kSummaryHeight);
			}

			// 明细文本的完整排版区域（展开态）。渲染时再按当前高度裁剪。
			D2D1_RECT_F DetailRect() const {
				const D2D1_RECT_F panel = PanelRect();
				return D2D1::RectF(panel.left + 10.0f, panel.top + kDetailTop, panel.right - 10.0f, panel.top + kDetailTop + kDetailHeight);
			}

			D2D1_RECT_F VisibleDetailRect() const {
				const D2D1_RECT_F panel = PanelRect();
				D2D1_RECT_F detail = DetailRect();
				detail.bottom = (std::min)(detail.bottom, panel.bottom - 4.0f);
				return detail;
			}

			void ToggleExpanded() {
				SetExpanded(!expanded_);
			}

			void SetExpanded(bool expanded) {
				if (expanded_ == expanded) {
					return;
				}
				expanded_ = expanded;
				AnimateSlot(L"expand", expanded_ ? 1.0f : 0.0f, kExpandDuration, 0.3, 0.3);
				MarkCacheDirty();
			}

			bool HitTest(ID2D1Factory1*, D2D1_POINT_2F point) const override {
				if (!visible_ || !enabled_) {
					return false;
				}
				// 收起时只有小按钮吃掉点击，摘要行不拦页面控件的点击；
				// 展开时整块明细都算浮层，避免点到被它盖住的控件。
				if (PointInRect(ToggleRect(), point)) {
					return true;
				}
				return expanded_ && PointInRect(PanelRect(), point);
			}

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				return PointInRect(ToggleRect(), point) ? CursorKind::Hand : CursorKind::Arrow;
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				pressedToggle_ = PointInRect(ToggleRect(), point);
				if (pressedToggle_) {
					UIComponent::OnPointerDown(point);
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				const bool toggle = pressedToggle_ && PointInRect(ToggleRect(), point);
				pressedToggle_ = false;
				UIComponent::OnPointerUp(point);
				if (toggle) {
					ToggleExpanded();
				}
			}

			void Render(ID2D1DeviceContext* context) override {
				const D2D1_RECT_F panel = PanelRect();
				context->FillRoundedRectangle(D2D1::RoundedRect(panel, 8.0f, 8.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, MakeColor(1.0f, 1.0f, 1.0f, 0.82f)));
				context->DrawRoundedRectangle(D2D1::RoundedRect(panel, 8.0f, 8.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, MakeColor(0.89f, 0.89f, 0.91f, 1.0f)), 1.0f);

				const D2D1_RECT_F toggle = ToggleRect();
				const float feedback = 0.06f + 0.10f * HoverProgress() + 0.06f * PressProgress();
				if (feedback > 0.01f) {
					context->FillRoundedRectangle(D2D1::RoundedRect(toggle, 3.0f, 3.0f),
						PrepareSharedBrush(context, SharedBrushSlot::Secondary, MakeColor(0.106f, 0.165f, 0.325f, 1.0f), feedback));
				}

				// 小箭头：收起时指向右（▸），展开时平滑转 90° 指向下（▾）。
				// 12px 按钮里的图标按比例缩小（原 20px 按钮的 ±3/±4 等比到 ±2/±3），
				// 线宽同步变细，否则小按钮里两根粗线会糊成一团。
				constexpr float kPiOverTwo = 1.5707963f;
				const float angle = Expansion() * kPiOverTwo;
				const float cosA = std::cos(angle);
				const float sinA = std::sin(angle);
				const float cx = (toggle.left + toggle.right) * 0.5f;
				const float cy = (toggle.top + toggle.bottom) * 0.5f;
				auto rotate = [&](float x, float y) {
					return D2D1::Point2F(cx + x * cosA - y * sinA, cy + x * sinA + y * cosA);
				};
				const D2D1_POINT_2F p0 = rotate(-2.0f, -3.0f);
				const D2D1_POINT_2F p1 = rotate(2.0f, 0.0f);
				const D2D1_POINT_2F p2 = rotate(-2.0f, 3.0f);
				auto* chevronBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, MakeColor(0.30f, 0.30f, 0.34f, 1.0f), 0.9f);
				context->DrawLine(p0, p1, chevronBrush, 1.0f);
				context->DrawLine(p1, p2, chevronBrush, 1.0f);
			}

		private:

			bool expanded_ = false;
			bool pressedToggle_ = false;
		};

	} // namespace detail

	class UiHost : public FrameScheduler {
	public:
	protected:
		void ClearSceneComponents() {
			const auto keep = static_cast<UIComponent*>(diagnosticsOverlay_);
			std::erase_if(components_, [keep](const std::unique_ptr<UIComponent>& component) {
				return component.get() != keep;
			});
			// 调度表里可能还有指向已删组件的条目：整表清掉，防止悬垂指针。
			std::scoped_lock lk(scheduleMutex_);
			schedule_.clear();
			deadlineOf_.clear();
		}

	public:		UiHost(GraphicsContext graphics, HostCallbacks callbacks)
			: graphics_(std::move(graphics)), callbacks_(std::move(callbacks)) {
			animationSystem_.Initialize();
			// 动画后端绑定本宿主的 manager/时钟：一帧一次 Update、storyboard 只在帧首创建。
			animationEngine_ = &::ui::AnimationRuntime::Instance();
			animationEngine_->Bind(&animationSystem_);
			// P0-3：animate()/cancel() 入队后要能叫醒空闲窗口。
			// P0-A：唤醒令牌 + 无捕获函数。宿主销毁时 Unbind 先作废令牌并等 in-flight 归零，
			// 所以 Submit 绝不会在 UiHost 析构之后回调到 this。
			animationEngine_->SetFrameRequest(this, [](void* context) {
				auto* host = static_cast<UiHost*>(context);
				if (host != nullptr && host->frameRequest_) {
					host->frameRequest_();
				}
			});
			// R48：无限动画（Skeleton shimmer 等）只在 owner 可见且在视口内时才允许
			// 驱动宿主出帧；隐藏页/滚出视区的控件不能把窗口钉在 60fps。
			animationEngine_->SetOwnerVisibilityPredicate([](const void* owner, const void* context) {
				const auto* component = static_cast<const UIComponent*>(owner);
				const auto* host = static_cast<const UiHost*>(context);
				return component != nullptr && host != nullptr && component->VisibleInHierarchy()
					&& host->ComponentPaintsInViewport(*component);
			}, this);
			InitializeResources();
			// 诊断浮层是场景里的一个浮动组件：命中测试走 HitIndex/Pick，
			// 补间走 UIAnimation，展开只重画它自己（动态层），不碰静态段。
			auto overlay = std::make_unique<detail::DiagnosticsOverlay>();
			auto* rawOverlay = overlay.get();
			if (AddSceneComponent("ui.diagnostics", std::move(overlay), SceneGraph::Lane::Floating, false)) {
				diagnosticsOverlay_ = rawOverlay;
				diagnosticsOverlay_->visible = showCacheDiagnostics_;
			}
		}

		virtual ~UiHost() {
			if (animationEngine_) {
				// 兜底：正常路径由平台先调 Shutdown()（可能推迟析构，见 P0-2）。
				// 停表 + 句柄变 finished，不派发用户回调（析构期回调最易 UAF）。
				(void)animationEngine_->Unbind();
				animationEngine_->SetOwnerVisibilityPredicate(nullptr, nullptr);
				animationEngine_ = nullptr;
			}
		}

		// P0-2：显式收尾。返回 false = frame-request 回调仍在飞行（2ms 超时），
		// 平台必须把宿主移入 deferred 列表、等回调归零后再析构。
		[[nodiscard]] bool Shutdown() {
			if (animationEngine_ == nullptr) {
				return !::ui::AnimationRuntime::Instance().FrameRequestInFlight();
			}
			const bool safe = animationEngine_->Unbind();
			animationEngine_->SetOwnerVisibilityPredicate(nullptr, nullptr);
			animationEngine_ = nullptr;
			return safe;
		}

		// 动画帧首：必须在 CommitFrame 之前（Pump 写回属性，本帧提交才看到新值）。
		void PumpAnimations() {
			if (animationEngine_) {
				animationEngine_->Pump();
				animationPumped_ = true;
			}
		}

		// 动画帧尾：平台在 EndDraw 之后调用（不在 BeginDraw..EndDraw 内）。
		void DispatchAnimationFrameEnd() {
			if (animationEngine_) {
				animationEngine_->DispatchFrameEnd();
			}
		}

		void SetTextInputFocusChangedCallback(std::function<void(fusion::ui::detail::TextInput*)> cb) {
			textInputFocusChanged_ = std::move(cb);

		}

		// 平台层注入的"请下一帧"钩子：宿主在 UI 线程直接改场景（切页/布局）时
		// 调它叫醒渲染线程。渲染线程停帧后会睡在 HybridWait(INFINITE) 上，
		// 没有这个钩子，场景改了也没人画。
		void SetFrameRequestCallback(std::function<void()> cb) {
			frameRequest_ = std::move(cb);
		}

		void InitializeScene() {
			BuildScene();
			RebuildSceneGraph();
		}

		bool AddSceneComponent(std::string id, std::unique_ptr<UIComponent> component, SceneGraph::Lane lane, bool focusable) {
			if (!component || sceneGraph_.FindById(id)) {
				return false;
			}
			UIComponent* raw = component.get();
			if (lane == SceneGraph::Lane::Popup) {
				raw->SetPopupLayer(true);
			}
			raw->SetDebugId(id);
			raw->AttachAnimationSystem(&animationSystem_);
			raw->AttachFrameScheduler(this);
			components_.push_back(std::move(component));
			sceneGraph_.AddNode(std::move(id), raw, raw->Parent(), lane, focusable);
			SyncOrdersFromSceneGraph();
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			hitIndexDirty_ = true;
			zOrderDirty_ = true;
			dynamicDirty_ = true;
			return true;
		}

		// 按指针删除场景组件（动态 Remove 的帧边界落点）：与 AddSceneComponent 对称。
		// 顺序（R9）：调用方先把 visible 置 false → 这里摘调度/拖拽/悬停/焦点/捕获 →
		// 从命中增量队列摘除 → 释放组件（visual/缓存随组件析构）→ 场景图/布局/命中标脏。
		// 必须在帧首、输入派发与 Arrange 之前调用（App 的结构变更队列保证这一点）。
		bool RemoveSceneComponent(UIComponent* target) {
			if (target == nullptr) {
				return false;
			}
			auto it = std::remove_if(components_.begin(), components_.end(),
				[target](const std::unique_ptr<UIComponent>& component) {
					return component.get() == target;
				});
			if (it == components_.end()) {
				return false;
			}
			// 先摘调度表（只存裸指针），再释放组件。
			for (auto removed = it; removed != components_.end(); ++removed) {
				CancelFrameAt(removed->get());
			}
			// 8a：控件销毁时必须补一次 OnDragEnd{cancelled=true}（EVENTS.md §2.5）。
			CancelPointerDragsFor(target);
			if (hovered_ == target) {
				// 不回调 target->OnHover(false)：控件正在销毁，visible=false 已经把
				// hover/press/focus 动画归零；再走一次动画路径没有意义，且在
				// "先置 visible=false 再删" 的帧边界顺序下会重入 UIAnimation。
				hovered_ = nullptr;
			}
			if (focused_ == target) {
				if (textInputFocusChanged_) {
					textInputFocusChanged_(nullptr);
				}
				focused_ = nullptr;
			}
			if (captured_ == target) {
				captured_ = nullptr;
			}
			// 增量命中队列里可能还有这个指针：删掉，防止 Flush 写已释放内存。
			std::erase(pendingHitIndexUpdates_, target);
			// 本帧缓存诊断列表也可能持有它（上帧遗留）。
			std::erase(rebuiltThisFrame_, target);
			components_.erase(it, components_.end());
			sceneGraph_.RemoveByComponent(target);
			SyncOrdersFromSceneGraph();
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			hitIndexDirty_ = true;
			zOrderDirty_ = true;
			dynamicDirty_ = true;
			return true;
		}

		// 场景构建 API：给库外的宿主用。
		// 库内不再有任何默认场景；demo 的 sample 场景在 src/demo_scene.cpp（5e 起
		// 用 facade 组装，不再直接碰 components_/layout_）。外部宿主组装场景只走这几个入口。

		// 切页/切标签页时优先用显隐，而不是删掉重建：
		// 删掉重建会让所有控件丢缓存、每帧重新录一遍命令列表；
		// 显隐只改可见集合，回过头的页面缓存还在，切回去几乎零成本。
		bool SetSceneComponentVisible(const std::string& id, bool visible) {
			auto* component = sceneGraph_.FindById(id);
			if (!component || component->OwnerHidden() == !visible) {
				return false;
			}
			// 走 SetOwnerHidden 而不是 visible 属性：后者会被每一帧 Arrange()
			// 里的 UpdateComponentVisibility(..., true) 覆盖回去。
			component->SetOwnerHidden(!visible);
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			hitIndexDirty_ = true;
			zOrderDirty_ = true;
			dynamicDirty_ = true;
			// 场景可见集合是从 UI 线程直接改的（切页），不经过 PostCommand。
			// 停帧时渲染线程睡在 HybridWait 上，必须显式叫醒，否则新页要等
			// 下一次输入才布局/绘制（自检会看到命中索引还停在上一页）。
			RequestFrame();
			return true;
		}
		void SetRootLayout(std::unique_ptr<LayoutBase> layout) {
			layout_ = std::move(layout);
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			hitIndexDirty_ = true;
			zOrderDirty_ = true;
			dynamicDirty_ = true;
			RequestFrame();
		}

		LayoutBase* RootLayout() const {
			return layout_.get();
		}

		// 给库外宿主的时钟：ProgressBar 需要一个 UIAnimation 驱动。
		UIAnimation* ProgressAnimation() {
			return &progressAnimation_;
		}

		UIComponent* FocusedComponent() const { return focused_; }

		// 最近一次由 TextInput 发布的插入符矩形（本宿主私有的，不跨窗口共享）。
		const ImeCaretRect& ImeCaret() const { return imeCaret_; }
		const std::vector<UIComponent*>& FocusOrder() const { return focusOrder_; }

		// 控件契约自检：对每个可聚焦组件"点它的中心"，报告命中与可聚焦是否成立。
		// 宿主迁移（换窗口/换布局/新集成）后跑一次，就能发现"控件画出来了但点不到"
		// 这类集成缺陷，比只数组件个数可靠得多。
		struct FocusContract {
			UIComponent* component = nullptr;
			bool hit = false;
			bool focused = false;
		};

		std::vector<FocusContract> RunFocusContractCheck() {
			std::vector<FocusContract> results;
			results.reserve(focusOrder_.size());
			for (auto* component : focusOrder_) {
				if (!component || !component->Visible() || !component->IsFocusable()) {
					continue;
				}
				const D2D1_RECT_F area = component->Bounds();
				if (area.right - area.left <= 0.0f || area.bottom - area.top <= 0.0f) {
					results.push_back(FocusContract{ component, false, false });
					continue;
				}
				const D2D1_POINT_2F center = D2D1::Point2F((area.left + area.right) * 0.5f, (area.top + area.bottom) * 0.5f);
				// 只做只读判定，不真的切焦点：UpdateFocused 会触发 IME/TSF 绑定，
				// 自检这种没有真实键盘焦点的场景会踩空。
				results.push_back(FocusContract{ component, Pick(center) == component, component->IsFocusable() });
			}
			return results;
		}

		// 自检用：走真实聚焦链路把焦点切到指定组件。
		// 不让测试直接摸 UpdateFocused（私有实现），改实现时不牵动测试。
		void FocusComponentForTest(UIComponent* component) {
			UpdateFocused(component);
		}

		// 宿主级 Alt 路由：App 在装好场景后把当前 MenuBar 交给宿主；之后 WM_SYSKEYDOWN/
		// WM_KEYDOWN 都先过它，再由焦点控件消费。传 nullptr 注销。
		void SetMenuBar(MenuBarHost* menuBar) { menuBar_ = menuBar; }
		// R37.1：窗口 proc 在“band 内按下未移动”时投递这个点，由 MenuBar 打开对应项。
		void OpenMenuAt(D2D1_POINT_2F point) {
			if (menuBar_ != nullptr) {
				menuBar_->OpenMenuAt(point);
				dynamicDirty_ = true;
			}
		}
		void CloseMenu() {
			if (menuBar_ != nullptr) {
				menuBar_->CloseMenu();
				dynamicDirty_ = true;
			}
		}
		MenuBarHost* MenuBarInterface() const { return menuBar_; }

		// 固定左卡宽度、右卡铺满剩余空间（控件画廊用它把侧栏定宽、内容区铺满）。
		void SetCardLayout(float leftWidth) {
			fixedLeftWidth_ = leftWidth;
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			hitIndexDirty_ = true;
			zOrderDirty_ = true;
			dynamicDirty_ = true;
			RequestFrame();
		}

		// 单栏内容模式：隐藏左卡片，右卡片占满 (leftInset, 24)..(右-24, 底-24)。
		// 控件画廊用它把内容区放到自绘侧栏右侧。
		void SetContentLayout(bool singleColumn, float leftInset) {
			singleColumn_ = singleColumn;
			contentLeftInset_ = leftInset;
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			hitIndexDirty_ = true;
			zOrderDirty_ = true;
			dynamicDirty_ = true;
			RequestFrame();
		}

		// 左右两张卡片由宿主自己创建并 AdoptComponent，这里只登记指针。
		void SetCardSurfaces(detail::ScrollArea* left, detail::ScrollArea* right) {
			leftCard_ = left;
			rightCard_ = right;
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			hitIndexDirty_ = true;
			zOrderDirty_ = true;
			dynamicDirty_ = true;
		}

		// 给库外宿主的只读场景统计（自检/调试用）。
		size_t SceneComponentCount() const { return components_.size(); }

		// R15 自检探针（只读）：命中索引总重建次数。几何变化帧（动画/布局/变换）才 +1，
		// 静止帧不重建 → 自检用它证明"没有每帧乱重建"。
		[[nodiscard]] uint64_t HitIndexRebuilds() const {
			return hitIndexRebuilds_.load(std::memory_order_acquire);
		}

		// R19：主题切换只改颜色，几何/布局不变。静态段与控件缓存里录的是颜色值，
		// 必须作废一次让下一帧按新主题重录；命中索引/布局保持不动（HitIndexRebuilds 不增）。
		void InvalidateRenderCachesForTheme() {
			renderEngine_.InvalidateStaticCaches();
			for (auto& component : components_) {
				if (component) {
					component->ClearRenderCache();
				}
			}
			dynamicDirty_ = true;
		}

		// 读写并行快照诊断（R15/§9B 验收）：发布次数、arena 字节、整块 compaction、跳过/重试。
		[[nodiscard]] QuadtreeHitIndex::Stats HitIndexStats() const {
			return hitIndex_.HitIndexStats();
		}

		// R15 自检探针（只读）：与真实点击同一个 Pick 路径，用于比对"渲染几何=命中几何"。
		// 不改状态、不派发事件；探针坐标一律客户端逻辑坐标（R19）。
		UIComponent* PickForTest(D2D1_POINT_2F point) {
			return Pick(point);
		}
		size_t LeftLaneCount() const { return leftLayoutOrder_.size(); }
		size_t RightLaneCount() const { return rightLayoutOrder_.size(); }
		size_t FocusLaneCount() const { return focusOrder_.size(); }

		// Debug 构建下右上角那块 "Dirty redraws" 浮层，自绘整窗的宿主需要关掉它。
		void SetCacheDiagnostics(bool enabled) {
			showCacheDiagnostics_ = enabled;
			if (diagnosticsOverlay_) {
				// 构造期 diagnosticsOverlay_->visible 还不知道这个开关（UiHost 里默认 false）；
				// 而 SetSceneComponentVisible 只改 ownerHidden_，Visible() = visible_ && !ownerHidden_
				// 会恒为 false —— config.showDiagnostics=true 必须同时把 visible_ 置真。
				diagnosticsOverlay_->visible = enabled;
				// 走场景可见性而不是直接写 visible：位置/命中/绘制顺序都要跟着更新，
				// 否则关掉之后命中索引里还留着浮层。
				SetSceneComponentVisible("ui.diagnostics", enabled);
			}
		}

		// 浮层明细的展开状态/补间值：FUSION_DIAG_PROBE 逐帧取证用。
		bool DiagnosticsDetailExpanded() const {
			return diagnosticsOverlay_ && diagnosticsOverlay_->Expanded();
		}

		// 诊断浮层当前矩形（含展开补间）。测试要精确取"弹层压诊断"的边界像素，
		// 由宿主给真值，别在测试里抄 kPanelWidth/kPanelMargin 常量。
		[[nodiscard]] D2D1_RECT_F DiagnosticsPanelRect() const {
			return diagnosticsOverlay_ ? diagnosticsOverlay_->PanelRect() : D2D1::RectF();
		}

		float DiagnosticsDetailExpansion() const {
			return diagnosticsOverlay_ ? diagnosticsOverlay_->Expansion() : 0.0f;
		}

		void ToggleDiagnosticsDetail() {
			if (diagnosticsOverlay_) {
				diagnosticsOverlay_->ToggleExpanded();
			}
		}

		int LastFrameSegmentRebuilds() const {
			return lastFrameSegmentRebuilds_;
		}

		// 诊断浮层同款读数（R15 取证）：本帧重录控件数 / 本帧渲染控件数。
		int LastFrameRebuildCountForTest() const {
			return lastFrameCacheRebuildCount_;
		}

		int LastFrameRenderedCountForTest() const {
			return lastFrameRenderedComponentCount_;
		}

		int LastFrameSegmentRebuildCountForTest() const {
			return lastFrameSegmentRebuilds_;
		}

		// R36：本帧静态命令段数量。条动画只重绘 Lane，这个数必须不变。
		int StaticSegmentCountForTest() const {
			return renderEngine_.StaticSegmentCount();
		}

		bool MoveSceneComponent(UIComponent* component, SceneGraph::Lane lane) {
			if (!sceneGraph_.MoveNode(component, lane)) {
				return false;
			}
			SyncOrdersFromSceneGraph();
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			zOrderDirty_ = true;
			dynamicDirty_ = true;
			return true;
		}

		bool RemoveSceneComponentById(const std::string& id) {
			UIComponent* target = sceneGraph_.FindById(id);
			if (!target) {
				return false;
			}
			auto it = std::remove_if(components_.begin(), components_.end(), [target](const std::unique_ptr<UIComponent>& component) {
				return component.get() == target;
			});
			if (it == components_.end()) {
				return false;
			}
			// 先把要删的组件从调度表里摘掉，再释放：调度表只存裸指针。
			for (auto removed = it; removed != components_.end(); ++removed) {
				CancelFrameAt(removed->get());
			}
			// 8a：控件销毁时必须补一次 OnDragEnd{cancelled=true}（EVENTS.md §2.5）。
			CancelPointerDragsFor(target);
			components_.erase(it, components_.end());
			sceneGraph_.RemoveById(id);
			SyncOrdersFromSceneGraph();
			if (hovered_ == target) hovered_ = nullptr;
			if (focused_ == target) {
				if (textInputFocusChanged_) {
					textInputFocusChanged_(nullptr);
				}
				focused_ = nullptr;
			}
			if (captured_ == target) captured_ = nullptr;
			MarkLayoutDirty(kLayoutDirtyStructure | kLayoutDirtySize);
			hitIndexDirty_ = true;
			zOrderDirty_ = true;
			dynamicDirty_ = true;
			return true;
		}

		CursorKind CurrentCursor() const {
			return currentCursor_;
		}

		bool NeedsRedraw() const {
			return dirtyManager_.NeedsRedraw(HasLayoutDirty(), HasDirtyComponents(), renderEngine_.NeedsRenderOrderRefresh(*this));
		}

		bool NeedsContinuousRedraw() const {
			return NeedsRedraw() || animationSystem_.HasRunningAnimations()
				|| (animationEngine_ && animationEngine_->HasActive())
				|| HasPendingFrameTicks();
		}

		// ---- 帧调度表：O(log n) 登记、O(1) 取最早 ----
		// 不再是"每帧遍历所有组件问一遍"：组件在状态变化时主动把下一次到点的
		// 绝对时刻登记进来（caret 每次翻转后重登记），宿主只读 multimap 的第一项。
		// 为什么不直接用 std::map<time_point, UIComponent*>：同一时刻可能有多个
		// 组件（例如两个输入框同时聚焦是不可能的，但延时动作可以撞在一起），
		// multimap 天然允许重复 key，且 begin() 就是最小值。
		// deadlineOf_ 是反查表：撤销/重登记时用它 O(1) 找到旧 key，避免线性扫描。
		void ScheduleFrameAt(const UIComponent* component, std::chrono::steady_clock::time_point deadline) override {
			if (!component) {
				return;
			}
			std::scoped_lock lk(scheduleMutex_);
			if (const auto found = deadlineOf_.find(component); found != deadlineOf_.end()) {
				if (found->second == deadline) {
					return;   // 没变化：省掉一次 erase + insert
				}
				EraseScheduleEntryLocked(found->second, component);
			}
			schedule_.emplace(deadline, component);
			deadlineOf_[component] = deadline;
		}

		void CancelFrameAt(const UIComponent* component) override {
			if (!component) {
				return;
			}
			std::scoped_lock lk(scheduleMutex_);
			const auto found = deadlineOf_.find(component);
			if (found == deadlineOf_.end()) {
				return;
			}
			EraseScheduleEntryLocked(found->second, component);
			deadlineOf_.erase(found);
		}

		// 最早一个"到点事件"。陈旧条目（组件被删/隐藏/滚出视区）在这里顺手清掉。
		// 注意：过滤用的 Visible()/Bounds() 都是无锁的纯内存读，持锁调用安全。
		// 调用方必须已持有 scheduleMutex_。
		void EraseScheduleEntryLocked(std::chrono::steady_clock::time_point deadline, const UIComponent* component) const {
			const auto [first, last] = schedule_.equal_range(deadline);
			for (auto it = first; it != last; ++it) {
				if (it->second == component) {
					schedule_.erase(it);
					return;
				}
			}
		}

		std::optional<std::chrono::steady_clock::time_point> NextScheduledFrame() const {
			// 持锁遍历只做两件事：读第一项、按需删陈旧项。不在锁内回调组件逻辑
			// （只有 Visible()/Bounds() 这类无锁读取），避免与组件内部锁形成环。
			std::scoped_lock lk(scheduleMutex_);
			while (!schedule_.empty()) {
				const auto it = schedule_.begin();
				const UIComponent* component = it->second;
				if (component && component->Visible() && ComponentPaintsInViewport(*component)) {
					return it->first;
				}
				EraseScheduleEntryLocked(it->first, component);
				deadlineOf_.erase(component);
			}
			return std::nullopt;
		}

		// 有没有正在跑的补间（Windows UIAnimation 的统一时钟）。有就按帧间隔排队。
		bool HasRunningAnimations() const {
			return animationSystem_.HasRunningAnimations();
		}

		// 诊断：UIAnimation manager 状态（0=idle 1=busy 2=abandoned）。
		[[nodiscard]] int AnimationManagerStatusForTest() const {
			return animationSystem_.ManagerStatusForTest();
		}

		[[nodiscard]] int ActiveStoryboardsForTest() const {
			return animationSystem_.ActiveStoryboardsForTest();
		}

		[[nodiscard]] std::string StoryboardStatusForTest() const {
			return animationSystem_.StoryboardStatusForTest();
		}

		D2D1_RECT_F VisibleUiBounds() const {
			return visibleUiBounds_;
		}

		void UpdateViewport(const D2D1_RECT_F& viewport, float dpiScale) {
			// R46：弹层工作区 = 当前宿主可视区（窗口客户区 DIP）；resize 后下一帧弹层自动重算。
			detail::SetPopupHostWorkArea(viewport);
			if (viewport.left != viewport_.left || viewport.top != viewport_.top || viewport.right != viewport_.right || viewport.bottom != viewport_.bottom || dpiScale != dpiScale_) {
				const D2D1_RECT_F previousViewport = viewport_;
				viewport_ = viewport;
				overlayViewport_ = viewport;
				dpiScale_ = dpiScale;
				// 右上角浮层跟着视口走；bounds 变了才需要重建命中索引。
				if (diagnosticsOverlay_ && diagnosticsOverlay_->SyncViewport(overlayViewport_)) {
					hitIndexDirty_ = true;
				}
				MarkLayoutDirty(kLayoutDirtySize);
				if (!hitIndex_.ContainsBounds(previousViewport) || !hitIndex_.ContainsBounds(viewport_)) {
					hitIndexDirty_ = true;
				}
				zOrderDirty_ = true;
				dynamicDirty_ = true;
			}
		}

		// 诊断浮层单独锚点（默认跟布局视口；demo 的反扩视口不能带偏浮层）。
		void SetOverlayViewport(const D2D1_RECT_F& overlay) {
			if (overlay.left == overlayViewport_.left && overlay.top == overlayViewport_.top
				&& overlay.right == overlayViewport_.right && overlay.bottom == overlayViewport_.bottom) {
				return;
			}
			overlayViewport_ = overlay;
			if (diagnosticsOverlay_ && diagnosticsOverlay_->SyncViewport(overlayViewport_)) {
				hitIndexDirty_ = true;
				zOrderDirty_ = true;
				dynamicDirty_ = true;
			}
		}

		void HandleWin32Message(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
			eventDispatcher_.HandleWin32Message(*this, hwnd, msg, wParam, lParam);
		}

		// 宿主级菜单路由（R30 的"先菜单、后焦点控件"）：MenuBar 展开时消费方向键/
		// Enter/Esc；WM_SYSKEYDOWN 的 Alt+字母走 HandleKeyDown 的同一条路径。
		bool HandleKeyDown(WPARAM key, const KeyModifiers& modifiers) {
			if (menuBar_ != nullptr) {
				if (modifiers.alt && menuBar_->HandleMenuAccelerator(key, modifiers)) {
					dynamicDirty_ = true;
					return true;
				}
				if (menuBar_->HandleMenuKey(key, modifiers)) {
					dynamicDirty_ = true;
					return true;
				}
			}
			return eventDispatcher_.HandleKeyDown(*this, key, modifiers);
		}

		void UpdateAnimationProgress(float normalizedProgress) {
			progressAnimation_.ObserveValue((std::clamp)(normalizedProgress, 0.0f, 1.0f));
			// 进度条是 SupportsCachedRendering()=false 的动态组件，它每帧都在动态层
			// 重画，IsDynamic() 自己会保证动画期间要帧。这里再 MarkDirty() 会把
			// "静态段重建"也拉起来：动画 60Hz 每 tick 重建一次，鼠标移动又叠加
			// 一次悬停重建，重建窗口内静态层被清空重录，表现为进度条那块闪烁。
			dynamicDirty_ = true;
		}

		void Render(ID2D1DeviceContext* context = nullptr) {
			auto* targetContext = context ? context : graphics_.d2dContext.Get();
			if (!targetContext) {
				return;
			}
			// 兜底：外部宿主（hooks.buildHost 老路径）没有走 ShadowHost::CommitFrame，
			// 这里补一次帧首 Pump，否则既有补间（hover/进度条）会停在原地（R7）。
			// 同帧只泵一次：CommitFrame 里泵过就跳过。
			if (!animationPumped_ && animationEngine_) {
				animationEngine_->Pump();
			}
			animationPumped_ = false;
			hitIndexRebuiltThisFrame_ = false;
			const auto frameStartedAt = std::chrono::steady_clock::now();
			// 补间推进已统一到帧首 PumpAnimations()（同一帧只 Update 一次），
			// 这里不再调 animationSystem_.Update()。
			// 弹层开关会改变绘制顺序：状态一变就把 z 序标脏，让弹层浮到最上层。
			bool anyPopup = false;
			for (const auto& component : components_) {
				if (component && component->Visible() && component->HasOpenPopup()) {
					anyPopup = true;
					break;
				}
			}
			if (anyPopup != hasOpenPopup_) {
				hasOpenPopup_ = anyPopup;
				zOrderDirty_ = true;
			}
			// 进度条演示：ProgressAnimation() 没挂 UIAnimation 变量，这里用三角波让它来回跑。
			const float elapsed = static_cast<float>(GetTickCount64() % 2000000ULL) * 0.001f;
			progressAnimation_.ObserveValue(1.0f - std::fabs(std::fmod(elapsed * 0.35f, 2.0f) - 1.0f));
			const auto afterAnimate = std::chrono::steady_clock::now();
			if (HasLayoutDirty()) {
				Arrange();
			}
			// R15：几何版本变了（动画/布局改了 bounds/x/y/preferred*/transform）→ 本帧
			// Arrange 之后、绘制之前重建命中索引，保证"渲染用哪帧，命中也用哪帧"。
			// 若本帧 Arrange 已经因为结构/尺寸脏重建过（hitIndexRebuiltThisFrame_），
			// 这里只记账不重建 —— 否则布局动画帧会一帧重建两次（实测 rebuilds=2/帧）。
			const std::uint64_t geometryEpoch = detail::g_geometryEpoch.load(std::memory_order_acquire);
			if (geometryEpoch != lastGeometryEpoch_) {
				lastGeometryEpoch_ = geometryEpoch;
				if (!hitIndexRebuiltThisFrame_) {
					hitIndexDirty_ = true;
					RebuildHitIndex();
				}
			}
			const auto afterLayout = std::chrono::steady_clock::now();
			renderEngine_.Render(*this, targetContext);
			const auto afterEngine = std::chrono::steady_clock::now();
			if (showCacheDiagnostics_) {
				RenderCacheDiagnostics(targetContext);
			}
			// R37.2：Popup lane 在诊断 pass 之后单独绘制（顺序由 pass 保证）。
			// R55：同一 lane 内按**打开序号**置顶（后开的在最上）；此前按 components_
			// 插入顺序绘制，先建的弹层永远压住后开的（还压住主题菜单）。
			// 注意：Popup lane 里不只有"打开中的弹层"，还有常驻的触发器控件（Select /
			// Combobox / Tooltip / DatePicker / ColorPicker 的本体）。它们必须**每帧都画**，
			// 只有"打开中的弹层"才参与打开序号排序（序号 0 = 关闭/常驻，排在最后即最下层）。
			std::vector<UIComponent*> popupDrawOrder;
			for (const auto& component : components_) {
				if (!component || !component->Visible() || !component->IsPopupLayer()) {
					continue;
				}
				if (component->PopupOpenForOrder()) {
					// 组件打开时自报序号；Select/Combobox 这类内部弹层在这里按首次
					// 观察到"打开"补一个，保证它们后开时也在最上。
					if (component->PopupOrder() == 0) {
						component->BringPopupToFront();
					}
				}
				else if (component->PopupOrder() != 0) {
					component->ResetPopupOrder();
				}
				popupDrawOrder.push_back(component.get());
			}
			std::stable_sort(popupDrawOrder.begin(), popupDrawOrder.end(),
				[](const UIComponent* lhs, const UIComponent* rhs) {
					return lhs->PopupOrder() < rhs->PopupOrder();
				});
			for (UIComponent* component : popupDrawOrder) {
				const ::ui::ThemeTokens* scope = component->ThemeScopeTokens();
				::ui::detail::ThemeDrawScope themeScope(scope != nullptr ? *scope : ::ui::detail::GlobalThemeTokens());
				component->Render(targetContext);
				// R48：Popup lane 直接 Render 绕过渲染引擎的脏账本，必须在这里清；
				// 否则非缓存弹层（Popover/Dropdown/ThemeMenu…）cacheDirty_ 恒真，
				// 静止时宿主每帧空转（drawDelta>0）。
				component->AcknowledgeCulledDraw();
			}
			const auto afterDiagnostics = std::chrono::steady_clock::now();
			// 分阶段记账：超预算那一帧要能说清楚时间花在哪个阶段，
			// 否则只能对着一堆"重建数 0"猜。
			auto toMs = [](std::chrono::steady_clock::duration span) {
				return std::chrono::duration<double, std::milli>(span).count();
			};
			lastFramePhases_.animate = toMs(afterAnimate - frameStartedAt);
			lastFramePhases_.layout = toMs(afterLayout - afterAnimate);
			lastFramePhases_.engine = toMs(afterEngine - afterLayout);
			lastFramePhases_.diagnostics = toMs(afterDiagnostics - afterEngine);			dynamicDirty_ = false;
		}

		// 一帧里各阶段花的时间（毫秒）。诊断用，不参与预算判定。
		struct FramePhaseTimes {
			double animate = 0.0;      // 动画推进 + 弹层扫描
			double layout = 0.0;       // 布局 + 命中索引
			double engine = 0.0;       // 渲染引擎（段重放/缓存重录/动态控件）
			double diagnostics = 0.0;  // 右上角诊断浮层
			double endDraw = 0.0;      // D2D 真正执行批次的时间（在 EndDraw 里）
		};

		const FramePhaseTimes& LastFramePhases() const {
			return lastFramePhases_;
		}

		// 本帧"逐组件重绘明细"：短名 + 原因码（如 table#5,spinner#5）。
		// 右上角诊断浮层和 FUSION_ANIM_PROBE 共用这一个来源，避免两份格式
		// 各写一遍、日后慢慢分叉；探针要的是"这一帧"的码，所以按需现算，
		// 不做浮层那套 150ms 折叠。
		std::wstring FrameRebuildDetail() const {
			constexpr size_t kMaxDetailItems = 8;
			std::wstring detail;
			size_t listed = 0;
			for (auto* component : rebuiltThisFrame_) {
				if (!component || listed >= kMaxDetailItems) {
					continue;
				}
				if (!detail.empty()) {
					detail += L',';
				}
				const std::string& rawId = component->DebugId();
				const size_t dot = rawId.find_last_of('.');
				const std::string_view name = dot == std::string::npos
					? std::string_view(rawId)
					: std::string_view(rawId).substr(dot + 1);
				for (char character : name) {
					detail += static_cast<wchar_t>(static_cast<unsigned char>(character));
				}
				detail += L'#';
				detail += static_cast<wchar_t>(L'0' + (component->LastRebuildReason() % 10));
				++listed;
			}
			const size_t omitted = rebuiltThisFrame_.size() > listed ? rebuiltThisFrame_.size() - listed : 0;
			if (!detail.empty() && omitted > 0) {
				detail += L",+" + std::to_wstring(omitted);
			}
			return detail;
		}

		// 每帧绘制预算：从 BeginDraw 到 EndDraw 的**线程 CPU 时间**
		// （不含 Present 等垂直同步，也不含被系统抢占的时间）。
		//
		// 为什么用 CPU 而不是墙钟：墙钟里混进了线程被调度出去的时间。
		// 实测过一帧"重建数 0、段重录 0、内容完全相同"却报 3.15ms —— 那就是抢占，
		// 不是我们的绘制成本。墙钟照样记录并一并报出来，不遮掩。
		static constexpr double kFrameDrawBudgetMs = 3.0;

		// 窗口层每帧调一次：wallMs 是墙钟，cpuMs 是本线程 CPU 时间。
		//
		// 第一帧不计入预算：那是进程里第一次真正执行 D2D 绘制（建管线、编译着色器），
		// 属于启动开销而不是循环开销；把它单列出来看 FirstFrameDrawMs()，不做隐瞒。
		void ReportFrameDrawTime(double wallMs, double cpuMs, double endDrawCpuMs = 0.0) {
			lastFrameDrawMs_ = wallMs;
			lastFrameCpuMs_ = cpuMs;
			lastFrameEndDrawMs_ = endDrawCpuMs;
			lastFramePhases_.endDraw = endDrawCpuMs;
			if (reportedFrameCount_ == 0) {
				firstFrameDrawMs_ = wallMs;
				firstFrameCpuMs_ = cpuMs;
				++reportedFrameCount_;
				return;
			}
			++reportedFrameCount_;
			frameDrawSamples_[frameDrawSampleCursor_] = cpuMs;
			frameDrawSampleCursor_ = (frameDrawSampleCursor_ + 1) % frameDrawSamples_.size();
			if (frameDrawSampleCount_ < frameDrawSamples_.size()) {
				++frameDrawSampleCount_;
			}
			if (cpuMs > kFrameDrawBudgetMs) {
				++overBudgetFrameCount_;
				lastOverBudgetMs_ = cpuMs;
				lastOverBudgetWallMs_ = wallMs;
				lastOverBudgetFrameIndex_ = static_cast<int>(reportedFrameCount_);
				lastOverBudgetRebuilds_ = lastFrameCacheRebuildCount_;
				lastOverBudgetRendered_ = lastFrameRenderedComponentCount_;
				// 超预算的帧必须能自己说清楚"当时在画什么"，
				// 否则只能靠事后瞎猜——猜出来的结论不算证据。
				if (drawBudgetViolation_) {
					// 只在超预算这一帧才拼字符串，正常路径零开销。
					std::string rebuiltIds;
					for (auto* component : rebuiltThisFrame_) {
						if (!rebuiltIds.empty()) {
							rebuiltIds += ' ';
						}
						rebuiltIds += (component && !component->DebugId().empty()) ? component->DebugId() : "?";
						if (component) {
							// 重录原因：1=不可缓存控件内容变了 2=缓存脏(悬停/按下/动画)
							// 3=没有缓存 4=尺寸变了 5=动画 frame-tick 直绘（每帧重画）。
							// 数字用来分辨"为什么又画了一遍"。
							rebuiltIds += '#';
							rebuiltIds += static_cast<char>('0' + (component->LastRebuildReason() % 10));
						}
					}
					drawBudgetViolation_(cpuMs, lastOverBudgetRebuilds_, lastOverBudgetRendered_,
						lastFrameSegmentRebuilds_, lastFrameSegmentMs_, rebuiltIds);
				}
			}
			maxFrameDrawMs_ = (std::max)(maxFrameDrawMs_, cpuMs);
			maxFrameWallMs_ = (std::max)(maxFrameWallMs_, wallMs);
		}

		// 首帧耗时（一次性启动开销，不属于每帧预算）。
		double FirstFrameDrawMs() const {
			return firstFrameDrawMs_;
		}

		double FirstFrameCpuMs() const {
			return firstFrameCpuMs_;
		}

		double LastFrameDrawMs() const {
			return lastFrameDrawMs_;
		}

		double LastFrameCpuMs() const {
			return lastFrameCpuMs_;
		}

		// 自检用：累计渲染帧数。"聚焦后什么都不做，还在出帧吗"只能靠它观测。
		size_t RenderedFrameCount() const {
			return reportedFrameCount_;
		}

		// 调度表里当前登记了几条"到点事件"。自检用它证明：聚焦时 1 条，
		// 失焦/切页之后必须回到 0（不残留 = 不会拿悬垂指针唤醒，也不会白醒）。
		size_t ScheduledFrameCountForTest() const {
			std::scoped_lock lk(scheduleMutex_);
			return schedule_.size();
		}

		// 场景里（含诊断浮层、含隐藏页）的组件总数。自检报"扫描代价"时要用它当分母。
		size_t ComponentCountForTest() const {
			return components_.size();
		}

		// 启动以来的 CPU 峰值：自检用它判断"有没有超过预算"。
		double MaxFrameDrawMs() const {
			return maxFrameDrawMs_;
		}

		// 墙钟峰值（含线程被抢占的时间），只作参考，不参与预算判定。
		double MaxFrameWallMs() const {
			return maxFrameWallMs_;
		}

		// 最近若干帧的峰值（滚动窗口，避免一次启动尖峰永远挂在脸上）。
		double RecentMaxFrameDrawMs() const {
			double peak = 0.0;
			for (size_t index = 0; index < frameDrawSampleCount_; ++index) {
				peak = (std::max)(peak, frameDrawSamples_[index]);
			}
			return peak;
		}

		size_t OverBudgetFrameCount() const {
			return overBudgetFrameCount_;
		}

		// 自检：丢弃启动/warmup 阶段的峰值与超预算计数（首帧本来就不计预算）。
		// 只在真实窗口稳定后调用一次，之后所有交互帧照常记账。
		void ResetFrameDrawStats() {
			overBudgetFrameCount_ = 0;
			lastOverBudgetMs_ = 0.0;
			lastOverBudgetWallMs_ = 0.0;
			lastOverBudgetFrameIndex_ = -1;
			lastOverBudgetRebuilds_ = 0;
			lastOverBudgetRendered_ = 0;
			maxFrameDrawMs_ = 0.0;
			maxFrameWallMs_ = 0.0;
			frameDrawSampleCount_ = 0;
			frameDrawSampleCursor_ = 0;
		}

		// 超预算回调：参数是 (本帧耗时, 本帧重录数, 本帧渲染数)。
		// 宿主把它接到自己的日志上，出问题时能直接看到"哪一帧、在画什么"。
		void SetDrawBudgetViolationCallback(std::function<void(double, int, int, int, double, const std::string&)> callback) {
			drawBudgetViolation_ = std::move(callback);
		}

		int LastOverBudgetFrameIndex() const {
			return lastOverBudgetFrameIndex_;
		}
		double LastOverBudgetMs() const {
			return lastOverBudgetMs_;
		}
		int LastOverBudgetRebuilds() const {
			return lastOverBudgetRebuilds_;
		}
		int LastOverBudgetRendered() const {
			return lastOverBudgetRendered_;
		}

		// 自检用：右侧卡片（主内容区）当前的滚动位置。
		// 有了它才能证明"滚动验证确实滚动过"——滚轮消息没被接住时，
		// 自检会拿一堆静止帧假装通过了预算检查。
		float RightCardScrollOffset() const {
			return rightCard_ ? rightCard_->ScrollOffset() : 0.0f;
		}

		// 切页时必须把主内容区的滚动位置归零：上一页停在半中间时，新页的内容
		// 往往比视区矮，偏移量却还停在高处，于是整页被滚出可见区，看起来"空了"。
		void ResetRightCardScroll() {
			if (rightCard_ != nullptr) {
				rightCard_->ApplyScrollOffset(0.0f);
			}
		}

		// 预热：第一帧呈现之前，把"还没画过、因而还没有命令列表缓存"的界面提前画一遍。
		// 窗口层循环调用：PrepareWarmupPass() 切到下一个单元并标脏，
		// 由调用方用 BeginDraw/EndDraw 包住 Render()；返回 false 表示结束。
		virtual bool WarmupPending() const {
			return false;
		}

		virtual bool PrepareWarmupPass() {
			return false;
		}

		virtual void FinishWarmup() {
		}

		// 布局树的输入在帧外变了（ScrollView 滚动、PreferredHeight 等）时，
		// 由宿主或 ShadowHost 调用：下一帧重排一次。热路径不做结构比较。
		void RequestLayout() {
			MarkLayoutDirty(kLayoutDirtyAll);
		}

	private:

		using TextBlock = detail::TextBlock;
		using ExpandableNote = detail::ExpandableNote;
		using ScrollArea = detail::ScrollArea;
		using CardSurface = detail::ScrollArea;
		using Button = detail::Button;
		using ImageFrame = detail::ImageFrame;
		using ImageButton = detail::ImageButton;
		using Checkbox = detail::Checkbox;
		using RadioButton = detail::RadioButton;
		using Slider = detail::Slider;
		using ProgressBar = detail::ProgressBar;
		using TextInput = detail::TextInput;
		using ListBox = detail::ListBox;
		using ChipStrip = detail::ChipStrip;
		using ComboBox = detail::ComboBox;
		using ScrollBar = detail::ScrollBar;
		using Knob = detail::Knob;
		using ScrollOrientation = detail::ScrollOrientation;

		void RebuildSceneGraph() {
			auto contains = [](const std::vector<UIComponent*>& items, UIComponent* target) {
				return std::find(items.begin(), items.end(), target) != items.end();
			};

			sceneGraph_.Clear();
			size_t index = 0;
			for (const auto& component : components_) {
				if (!component) {
					continue;
				}
				UIComponent* raw = component.get();
				SceneGraph::Lane lane = SceneGraph::Lane::Floating;
				if (contains(leftLayoutOrder_, raw)) {
					lane = SceneGraph::Lane::LeftCard;
				}
				else if (contains(rightLayoutOrder_, raw)) {
					lane = SceneGraph::Lane::RightCard;
				}
				const bool focusable = contains(focusOrder_, raw);
				sceneGraph_.AddNode(MakeSceneNodeId(index++), raw, raw->Parent(), lane, focusable);
			}
			SyncOrdersFromSceneGraph();
		}

		void SyncOrdersFromSceneGraph() {
			leftLayoutOrder_ = sceneGraph_.LaneOrder(SceneGraph::Lane::LeftCard);
			rightLayoutOrder_ = sceneGraph_.LaneOrder(SceneGraph::Lane::RightCard);
			focusOrder_ = sceneGraph_.FocusOrder();
			dirtyManager_.SyncLayoutOrders(components_);

			std::vector<UIComponent*> filteredFocus;
			filteredFocus.reserve(focusOrder_.size());
			for (auto* component : focusOrder_) {
				if (component && ExistsInComponents(component)) {
					filteredFocus.push_back(component);
				}
			}
			focusOrder_.swap(filteredFocus);
		}

		bool ExistsInComponents(UIComponent* candidate) const {
			for (const auto& component : components_) {
				if (component.get() == candidate) {
					return true;
				}
			}
			return false;
		}

		static std::string MakeSceneNodeId(size_t index) {
			return std::string("component_") + std::to_string(index);
		}

		void RenderCacheDiagnostics(ID2D1DeviceContext* context) {
			if (!context || !captionFormat_ || !diagnosticsOverlay_) {
				return;
			}
			const D2D1_RECT_F summaryRect = diagnosticsOverlay_->SummaryRect();
			const D2D1_RECT_F detailRect = diagnosticsOverlay_->DetailRect();
			const float expansion = diagnosticsOverlay_->Expansion();

			// 摘要行每帧都画，但没必要每帧重排：计数一变（用户要看的真相）
			// 或超预算（要立刻标红）就立刻刷新，否则最多 150ms 刷一次。
			// 字符串拼接与 DWrite 布局只在刷新时做——诊断不能吃 3ms 预算。
			// 逐组件明细单独一条布局，收起时不画（默认状态）。
			static std::wstring cachedSummary;
			static std::wstring cachedDetail;
			static int cachedRebuilds = -1;
			static int cachedRendered = -1;
			static std::chrono::steady_clock::time_point lastRefresh{};
			const auto now = std::chrono::steady_clock::now();
			const bool overBudget = lastFrameCpuMs_ > kFrameDrawBudgetMs;
			const bool countersChanged = lastFrameCacheRebuildCount_ != cachedRebuilds
				|| lastFrameRenderedComponentCount_ != cachedRendered;
			if (overBudget || countersChanged || cachedSummary.empty()
				|| now - lastRefresh > std::chrono::milliseconds(150)) {
				std::wstringstream ss;
				ss << L"Dirty redraws " << lastFrameCacheRebuildCount_ << L" / " << lastFrameRenderedComponentCount_;
				ss.setf(std::ios::fixed);
				ss.precision(2);
				// 墙钟与 CPU 时间并排：两者差得多就是被系统抢占了，别拿它当绘制成本。
				ss << L"   draw " << lastFrameDrawMs_ << L"ms cpu " << lastFrameCpuMs_ << L"ms  max " << maxFrameDrawMs_ << L"ms";
				cachedSummary = ss.str();
				const std::wstring detail = FrameRebuildDetail();
				cachedDetail = detail.empty() ? L"detail=(none)" : (L"detail=" + detail);
				cachedRebuilds = lastFrameCacheRebuildCount_;
				cachedRendered = lastFrameRenderedComponentCount_;
				lastRefresh = now;
				diagnosticsLayout_.Reset();
				diagnosticsDetailLayout_.Reset();
			}
			if (!diagnosticsLayout_) {
				diagnosticsLayout_ = detail::CreateStyledTextLayout(graphics_.dwriteFactory.Get(), captionFormat_.Get(),
					cachedSummary, summaryRect.right - summaryRect.left, summaryRect.bottom - summaryRect.top, nullptr);
			}
			if (!diagnosticsDetailLayout_ && detailRect.bottom > detailRect.top) {
				diagnosticsDetailLayout_ = detail::CreateStyledTextLayout(graphics_.dwriteFactory.Get(), captionFormat_.Get(),
					cachedDetail, detailRect.right - detailRect.left, detailRect.bottom - detailRect.top, nullptr);
			}
			const D2D1_COLOR_F textColor = overBudget
				? detail::MakeColor(0.78f, 0.16f, 0.16f, 1.0f)
				: detail::MakeColor(0.09f, 0.09f, 0.11f, 1.0f);
			ID2D1Brush* summaryBrush = detail::PrepareSharedBrush(context, detail::SharedBrushSlot::Tertiary, textColor);
			if (diagnosticsLayout_) {
				context->DrawTextLayout(D2D1::Point2F(summaryRect.left, summaryRect.top), diagnosticsLayout_.Get(), summaryBrush);
			}
			if (expansion > 0.01f && diagnosticsDetailLayout_) {
				const D2D1_RECT_F visible = diagnosticsOverlay_->VisibleDetailRect();
				if (visible.bottom > visible.top && visible.right > visible.left) {
					context->PushAxisAlignedClip(visible, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
					ID2D1Brush* detailBrush = detail::PrepareSharedBrush(context, detail::SharedBrushSlot::Primary, textColor, expansion);
					context->DrawTextLayout(D2D1::Point2F(detailRect.left, detailRect.top), diagnosticsDetailLayout_.Get(), detailBrush);
					context->PopAxisAlignedClip();
				}
			}
		}

		// 诊断：设 FUSION_DIRTY_TRACE=<文件路径> 时，每当 (重建数/渲染数) 变化就写一行，
		// 行尾跟本帧重建了缓存的控件 id。用来回答"这一页到底是谁在白白重建"。
		// 只在数字变化时落盘，避免每帧刷屏。
		void TraceDirtyFrame() {
#ifndef NDEBUG
			static int lastRebuilds = -1;
			static int lastRendered = -1;
			// FUSION_DIRTY_TRACE_ALL 时不折叠相同帧，用来确认"某控件是不是每帧都在重绘"。
			static const bool traceEveryFrame = std::getenv("FUSION_DIRTY_TRACE_ALL") != nullptr;
			if (!traceEveryFrame
				&& lastFrameCacheRebuildCount_ == lastRebuilds
				&& lastFrameRenderedComponentCount_ == lastRendered) {
				return;
			}
			lastRebuilds = lastFrameCacheRebuildCount_;
			lastRendered = lastFrameRenderedComponentCount_;
			std::string line = std::to_string(lastRebuilds) + "/" + std::to_string(lastRendered);
			for (auto* component : rebuiltThisFrame_) {
				line += ' ';
				line += (component && !component->DebugId().empty()) ? component->DebugId() : "?";
				if (component) {
					line += '~';
					line += static_cast<char>('0' + (component->LastRebuildReason() % 10));
				}
			}
			line += '\n';
			TraceWrite(line);
#endif
			// 注意：这里**不能**清 rebuiltThisFrame_。
			// ReportFrameDrawTime 在 EndDraw 之后才跑，超预算那帧要靠它回答
			// "是谁重录的"。清空统一放在这一帧开头（Render() 里）。
		}

		// FUSION_DIRTY_TRACE 指定的日志文件；没设就是空实现。
		//
		// 走 utils::console 的异步队列：这个函数在渲染线程里每帧都会被调用，
		// 同步 fopen/fwrite 会直接把绘制耗时顶爆 3ms 预算。
		static void TraceWrite(const std::string& line) {
#ifndef NDEBUG
			std::ostream* stream = TraceStream();
			if (!stream) {
				return;
			}
			utils::console(*stream, "{}", line);
#else
			(void)line;
#endif
		}

		static std::ostream* TraceStream() {
			// 函数内静态对象：不 new、不依赖已从新版 console.hpp 移除的 async_log_file。
			static std::ofstream stream = [] {
				const wchar_t* path = _wgetenv(L"FUSION_DIRTY_TRACE");
				if (!path || !*path) {
					return std::ofstream{};
				}
				return std::ofstream(path, std::ios::binary | std::ios::out | std::ios::trunc);
			}();
			return stream.is_open() ? &stream : nullptr;
		}

		static std::string RectToString(const D2D1_RECT_F& rect) {
			return std::format("{:.1f},{:.1f},{:.1f},{:.1f}", rect.left, rect.top, rect.right, rect.bottom);
		}

		bool RectEquals(const D2D1_RECT_F& lhs, const D2D1_RECT_F& rhs) const {			return detail::NearlyEqual(lhs.left, rhs.left, 0.01f)
				&& detail::NearlyEqual(lhs.top, rhs.top, 0.01f)
				&& detail::NearlyEqual(lhs.right, rhs.right, 0.01f)
				&& detail::NearlyEqual(lhs.bottom, rhs.bottom, 0.01f);
		}

		bool ApplyArrangedBounds(UIComponent* component, const D2D1_RECT_F& bounds) {
			if (!component) {
				return false;
			}
			auto remembered = lastLayoutBounds_.find(component);
			if (remembered != lastLayoutBounds_.end() && RectEquals(remembered->second, bounds)) {
				return false;
			}
			lastLayoutBounds_[component] = bounds;
			component->bounds = bounds;
			QueueHitIndexUpdate(component);
			return true;
		}

		bool UpdateComponentVisibility(UIComponent* component, bool visible) {
			if (!component || component->Visible() == visible) {
				return false;
			}
			component->visible = visible;
			QueueHitIndexUpdate(component);
			zOrderDirty_ = true;
			return true;
		}

		std::span<UIComponent*> LayoutItemsForCard(CardSurface* card) {
			if (card == leftCard_) {
				return std::span<UIComponent*>(leftLayoutOrder_.data(), leftLayoutOrder_.size());
			}
			if (card == rightCard_) {
				return std::span<UIComponent*>(rightLayoutOrder_.data(), rightLayoutOrder_.size());
			}
			return {};
		}

		float ScrollOffsetForCard(UIComponent* component) const {
			auto* card = dynamic_cast<CardSurface*>(component);
			return card ? card->ScrollOffset() : -1.0f;
		}

		void QueueHitIndexUpdate(UIComponent* component) {
			if (component) {
				pendingHitIndexUpdates_.push_back(component);
			}
		}

		void QueueHitIndexUpdates(std::span<UIComponent*> items) {
			for (auto* item : items) {
				if (item) {
					pendingHitIndexUpdates_.push_back(item);
				}
			}
		}

		void FlushHitIndexUpdates() {
			for (size_t index = 0; index < pendingHitIndexUpdates_.size(); ++index) {
				auto* component = pendingHitIndexUpdates_[index];
				if (!component) {
					continue;
				}
				bool seenEarlier = false;
				for (size_t previous = 0; previous < index; ++previous) {
					if (pendingHitIndexUpdates_[previous] == component) {
						seenEarlier = true;
						break;
					}
				}
				if (!seenEarlier) {
					hitIndex_.Upsert(component);
				}
			}
			// 增量改完 staging 后立刻发一次新快照：读端从这一刻起并行读新几何（R15）。
			// 拿不到 arena token（只可能在并发读者长期占用时）则保持旧快照，改动留在 staging，
			// 下一次 Flush/Publish 会一起带上。
			hitIndex_.Publish();
			pendingHitIndexUpdates_.clear();
			hitIndexDirty_ = false;
		}

		void RefreshCardLayout(CardSurface* card) {
			if (!card) {
				return;
			}
			ArrangeCard(card, LayoutItemsForCard(card));
			QueueHitIndexUpdate(card);
			QueueHitIndexUpdates(LayoutItemsForCard(card));
			FlushHitIndexUpdates();
		}

		void RefreshCardLayoutIfScrollChanged(UIComponent* component, float previousScrollOffset) {
			auto* card = dynamic_cast<CardSurface*>(component);
			if (!card || previousScrollOffset < 0.0f) {
				return;
			}
			if (!detail::NearlyEqual(previousScrollOffset, card->ScrollOffset(), 0.05f)) {
				RefreshCardLayout(card);
			}
		}

		void ArrangeCard(CardSurface* card, std::span<UIComponent*> items) {
			if (!card) {
				return;
			}
			// R54：只排**可见**子项，并把隐藏子项排除在 contentHeight 之外。
			// gallery 的切页是"整页显隐"：隐藏页的控件仍留在卡片 lane 的子项列表里，
			// 如果把它们的 bounds/高度也累加，contentHeight 会变成所有页之和，
			// 于是每个短页都出现"假滚动条"（thumb 只占一小段）。
			// 隐藏项保留旧 bounds（不画、不命中），重新显示时下一次 Arrange 会重排。
			cardVisibleItems_.clear();
			cardVisibleItems_.reserve(items.size());
			for (auto* item : items) {
				if (!item) {
					continue;
				}
				item->parent = card;
				item->SetLayoutManaged(true);
				// 过渡桥（M3/M4 删卡片时一并删除）：卡片路径也写内联裁剪链，
				// 这样渲染引擎不再需要 componentClipOwners_ 映射表。
				{
					fusion::ui::ClipViewport viewport;
					viewport.clip = card->ContentClipBounds();
					viewport.scrollY = card->ScrollOffset();
					item->SetClipChain(std::span<const fusion::ui::ClipViewport>(&viewport, 1));
				}
				if (item->Visible()) {
					cardVisibleItems_.push_back(item);
				}
			}
			const std::span<UIComponent*> visibleItems(cardVisibleItems_.data(), cardVisibleItems_.size());
			// 先按"上一帧有没有留滚动条"来排，不要每次都先按不留给一遍。
			// 那一遍会把所有子控件按另一个宽度挪一次、再挪回来：净结果没变，
			// 但每个控件都经历了一次 bounds 变化，缓存整片作废——
			// 切页时"整页重录"就是这么来的（每次布局正好两次多余的重排）。
			bool reserveScrollBar = card->ShouldReserveVerticalScrollBar();
			float contentHeight = layout_->Arrange(visibleItems, card->LayoutBounds(reserveScrollBar), dpiScale_, card->ScrollOffset());
			card->RefreshContentMetrics(contentHeight);
			const bool reserveAfterArrange = card->ShouldReserveVerticalScrollBar();
			if (reserveAfterArrange != reserveScrollBar) {
				const float arrangedOffset = card->ScrollOffset();
				contentHeight = layout_->Arrange(visibleItems, card->LayoutBounds(reserveAfterArrange), dpiScale_, arrangedOffset);
				card->RefreshContentMetrics(contentHeight);
				if (card->ScrollOffset() != arrangedOffset) {
					layout_->Arrange(visibleItems, card->LayoutBounds(card->ShouldReserveVerticalScrollBar()), dpiScale_, card->ScrollOffset());
				}
			}
			lastCardContentHeight_[card] = contentHeight;
			// 命中索引仍按"全部子项"记账：隐藏页控件的旧 bounds 也要写回索引，
			// IsHittable() 会把不可见项排除在查询之外，避免"隐藏页抢命中"。
			QueueHitIndexUpdates(items);
#ifndef NDEBUG
			// 诊断：谁的位置在每次布局里偷偷变了（布局不幂等会让缓存整片作废）。
			// 只在设了 FUSION_DIRTY_TRACE 时才跑，平时不付这份开销。
			static const bool layoutTraceEnabled = std::getenv("FUSION_DIRTY_TRACE") != nullptr;
			if (layoutTraceEnabled) for (auto* item : items) {
				if (!item) {
					continue;
				}
				const D2D1_RECT_F now = item->Bounds();
				auto remembered = lastCardItemBounds_.find(item);
				if (remembered == lastCardItemBounds_.end()) {
					lastCardItemBounds_[item] = now;
					continue;
				}
				if (!RectEquals(remembered->second, now)) {
					TraceWrite("arrange " + item->DebugId() + " " + RectToString(remembered->second) + " -> " + RectToString(now) + "\n");
					remembered->second = now;
				}
			}
#endif
		}

		bool CanApplyFastSizeOnlyLayout(CardSurface* card, const D2D1_RECT_F& bounds, bool visible) const {
			if (!card || card->Visible() != visible) {
				return false;
			}
			if (!visible) {
				return true;
			}
			auto it = lastCardContentHeight_.find(card);
			if (it == lastCardContentHeight_.end()) {
				return false;
			}
			const auto& current = card->Bounds();
			return detail::NearlyEqual(current.left, bounds.left, 0.01f)
				&& detail::NearlyEqual(current.top, bounds.top, 0.01f)
				&& detail::NearlyEqual(current.right, bounds.right, 0.01f);
		}

		bool TryApplyFastSizeLayout(bool twoColumn, const D2D1_RECT_F& leftCardBounds, const D2D1_RECT_F& rightCardBounds) {
			if (!HasLayoutDirty(kLayoutDirtySize)) {
				return false;
			}
			// 组件增删是结构变化：不能只挪卡片，必须重排内容，否则新加的控件没有 bounds、
			// 卡片内容高度停在 0，整页会渲染成空白。
			if (HasLayoutDirty(kLayoutDirtyStructure)) {
				return false;
			}
			const bool leftVisible = twoColumn;
			const bool rightVisible = true;
			if (!CanApplyFastSizeOnlyLayout(leftCard_, leftCardBounds, leftVisible)
				|| !CanApplyFastSizeOnlyLayout(rightCard_, rightCardBounds, rightVisible)) {
				return false;
			}

			if (leftVisible) {
				ApplyArrangedBounds(leftCard_, leftCardBounds);
				leftCard_->RefreshContentMetrics(lastCardContentHeight_[leftCard_]);
			}
			ApplyArrangedBounds(rightCard_, rightCardBounds);
			rightCard_->RefreshContentMetrics(lastCardContentHeight_[rightCard_]);

			visibleUiBounds_ = D2D1::RectF();
			if (leftVisible) {
				visibleUiBounds_ = leftCard_->Bounds();
			}
			if (rightVisible) {
				visibleUiBounds_ = visibleUiBounds_.right > visibleUiBounds_.left ? detail::UnionRect(visibleUiBounds_, rightCard_->Bounds()) : rightCard_->Bounds();
			}

			if (hitIndexDirty_) {
				RebuildHitIndex();
			}
			else {
				FlushHitIndexUpdates();
			}
			layoutDirtyFlags_ = kLayoutDirtyNone;
			zOrderDirty_ = true;
			return true;
		}

		void InitializeResources() {
			if (!graphics_.d2dContext || !graphics_.dwriteFactory) {
				return;
			}
			detail::EnsureSharedBrushPool(graphics_.d2dContext.Get());

			// R16：host 的 5 个固定格式不再写死 family；全部由 DefaultFont 派生
			// （title/body/button/field/caption 只改 size/weight/排版属性）。
			if (graphics_.fonts == nullptr) {
				ownedFonts_ = std::make_unique<FontRegistry>(graphics_.dwriteFactory, FontRegistry::BuiltinDefault());
				graphics_.fonts = ownedFonts_.get();
			}
			FontRegistry* fonts = graphics_.fonts;
			const FontSpec base = fonts->DefaultFont.Get();
			auto resolve = [&](float size, DWRITE_FONT_WEIGHT weight,
				DWRITE_TEXT_ALIGNMENT textAlign, DWRITE_PARAGRAPH_ALIGNMENT paragraphAlign) {
				FontSpec spec = base;
				spec.size = size;
				spec.weight = weight;
				FontFormatOptions options;
				options.textAlignment = textAlign;
				options.paragraphAlignment = paragraphAlign;
				options.wrapping = DWRITE_WORD_WRAPPING_NO_WRAP;
				FontHandle handle = fonts->ResolveFormat(spec, options);
				if (!handle) {
					return Microsoft::WRL::ComPtr<IDWriteTextFormat>{};
				}
				IDWriteTextFormat* raw = handle.Get();
				raw->AddRef();
				Microsoft::WRL::ComPtr<IDWriteTextFormat> format;
				format.Attach(raw);
				return format;
			};
			titleFormat_ = resolve(20.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
			buttonFormat_ = resolve(13.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
			bodyFormat_ = resolve(13.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
			fieldFormat_ = resolve(13.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
			captionFormat_ = resolve(12.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
		}

	protected:
		virtual void BuildScene() {
		}

	private:

		void Arrange() {
			if (!leftCard_ || !rightCard_) {
				return;
			}
			SyncOrdersFromSceneGraph();
			const float gap = 24.0f;
			const float inset = singleColumn_ ? (std::max)(contentLeftInset_, 24.0f) : 24.0f;
			const float availableWidth = viewport_.right - viewport_.left - inset - 24.0f;
			const bool fixedLeft = !singleColumn_ && fixedLeftWidth_ > 0.0f;
			const bool twoColumn = !singleColumn_ && (fixedLeft || availableWidth >= 420.0f);
			const float top = viewport_.top + 24.0f;
			const float bottom = viewport_.bottom - 24.0f;
			const float cardWidth = fixedLeft
				? fixedLeftWidth_
				: (std::min)(detail::kCardWidth, twoColumn ? (availableWidth - gap) * 0.5f : (std::max)(300.0f, availableWidth));
			const D2D1_RECT_F leftCardBounds = D2D1::RectF(viewport_.left + 24.0f, top, viewport_.left + 24.0f + cardWidth, bottom);
			const D2D1_RECT_F rightCardBounds = twoColumn
				? D2D1::RectF(leftCardBounds.right + gap, top, fixedLeft ? viewport_.right - 24.0f : leftCardBounds.right + gap + cardWidth, bottom)
				: D2D1::RectF(viewport_.left + inset, top, viewport_.right - 24.0f, bottom);
			if (TryApplyFastSizeLayout(twoColumn, leftCardBounds, rightCardBounds)) {
				return;
			}
			if (twoColumn) {
				UpdateComponentVisibility(leftCard_, true);
				UpdateComponentVisibility(rightCard_, true);
				for (auto* item : leftLayoutOrder_) {
					UpdateComponentVisibility(item, true);
				}
				for (auto* item : rightLayoutOrder_) {
					UpdateComponentVisibility(item, true);
				}
				ApplyArrangedBounds(leftCard_, leftCardBounds);
				ApplyArrangedBounds(rightCard_, rightCardBounds);
				ArrangeCard(leftCard_, leftLayoutOrder_);
				ArrangeCard(rightCard_, rightLayoutOrder_);
			}
			else {
				UpdateComponentVisibility(leftCard_, false);
				UpdateComponentVisibility(rightCard_, true);
				for (auto* item : leftLayoutOrder_) {
					UpdateComponentVisibility(item, false);
				}
				for (auto* item : rightLayoutOrder_) {
					UpdateComponentVisibility(item, true);
				}
				ApplyArrangedBounds(rightCard_, rightCardBounds);
				ArrangeCard(rightCard_, rightLayoutOrder_);
			}

			visibleUiBounds_ = D2D1::RectF();
			if (leftCard_->Visible()) {
				visibleUiBounds_ = leftCard_->Bounds();
			}
			if (rightCard_->Visible()) {
				visibleUiBounds_ = visibleUiBounds_.right > visibleUiBounds_.left ? detail::UnionRect(visibleUiBounds_, rightCard_->Bounds()) : rightCard_->Bounds();
			}

			if (hitIndexDirty_) {
				RebuildHitIndex();
			}
			else {
				FlushHitIndexUpdates();
			}
			layoutDirtyFlags_ = kLayoutDirtyNone;
			zOrderDirty_ = true;
		}

		void RebuildHitIndex() {
			hitIndexRebuilds_.fetch_add(1, std::memory_order_acq_rel);
			hitIndexRebuiltThisFrame_ = true;
			std::vector<UIComponent*> hittable;
			for (const auto& component : components_) {
				if (component) {
					hittable.push_back(component.get());
				}
			}
			hitIndex_.Rebuild(hittable, viewport_);
			// 全量构建完成 → 深拷贝进 arena 并原子换根（读写并行 MVP）。
			hitIndex_.Publish();
			pendingHitIndexUpdates_.clear();
			hitIndexDirty_ = false;
		}

		void ClearHover() {
			if (hovered_) {
				hovered_->OnHover(false);
				hovered_ = nullptr;
			}
		}

		void UpdateHovered(UIComponent* component) {
			if (hovered_ == component) {
				return;
			}
			if (hovered_) {
				hovered_->OnHover(false);
			}
			hovered_ = component;
			if (hovered_) {
				hovered_->OnHover(true);
			}
		}

		void UpdateFocused(UIComponent* component) {
			if (focused_ == component) {
				return;
			}
			auto isTextInput = [](UIComponent* target) {
				return dynamic_cast<TextInput*>(target) != nullptr;
			};
			const bool hadTextInputFocus = isTextInput(focused_);
			const bool nextTextInputFocus = isTextInput(component);
			if (focused_) {
				focused_->OnFocus(false);
			}
			focused_ = component;
			if (focused_) {
				focused_->OnFocus(true);
			}
			// 聚焦路径不止"鼠标点击"一条（Tab、程序设置焦点也一样），
			// 所以 IME 窗口在这里统一绑定，别只挂在 WM_LBUTTONDOWN 上。
			if (auto* textInput = dynamic_cast<TextInput*>(focused_); textInput) {
				// 顺序很重要：先注入 sink，再绑窗口触发插入符发布。
				// 反过来的话第一次发布没有接收方（全局已经删了），宿主拿到的位置就是空的。
				textInput->SetImeCaretSink([this](const ImeCaretRect& rect) { imeCaret_ = rect; });
				if (hwnd_) {
					textInput->BindImeWindow(hwnd_);
				}
			}
			if (textInputFocusChanged_) {
				textInputFocusChanged_(dynamic_cast<TextInput*>(focused_));
			}
			if (hadTextInputFocus != nextTextInputFocus && callbacks_.onTextInputFocusChanged) {
				callbacks_.onTextInputFocusChanged(nextTextInputFocus);
			}
		}

		// ---- 8a：按指针 id 的拖拽路由（捕获者优先）----
		// 槽位下标 = 指针 id - 1：0=左键、1=右键、2=中键。每槽独立维护起点/上次位置，
		// 所以左键拖拽中右键按下不会打断（docs/EVENTS.md §2.5）。
		struct PointerDragSlot {
			UIComponent* target = nullptr;
			bool active = false;
			bool dragging = false;
			bool startDispatched = false;
			bool captured = false;
			D2D1_POINT_2F start{};
			D2D1_POINT_2F last{};
			int button = 0;
		};

		static ::ui::DragEvent MakeDragEvent(int pointerId, const PointerDragSlot& slot, D2D1_POINT_2F point,
			const KeyModifiers& modifiers, bool cancelled, bool captureLost) {
			::ui::DragEvent event;
			event.pointerId = pointerId;
			event.position = point;
			event.startPosition = slot.start;
			event.clientX = point.x;
			event.clientY = point.y;
			event.startX = slot.start.x;
			event.startY = slot.start.y;
			event.deltaX = point.x - slot.last.x;
			event.deltaY = point.y - slot.last.y;
			event.delta = D2D1::Point2F(event.deltaX, event.deltaY);
			event.totalX = point.x - slot.start.x;
			event.totalY = point.y - slot.start.y;
			event.button = slot.button;
			event.buttons = slot.button == 0 ? 1 : (slot.button == 1 ? 4 : 2);
			event.ctrlKey = modifiers.ctrl;
			event.shiftKey = modifiers.shift;
			event.altKey = modifiers.alt;
			event.cancelled = cancelled;
			event.captureLost = captureLost;
			if (slot.target != nullptr) {
				const D2D1_RECT_F bounds = slot.target->Bounds();
				// R15：offset 必须相对**当前帧可视几何**。控件带 translate/scale/rotate
				// 动画时，先把指针逆变换回本地坐标，再减 bounds 左上角；否则拖动中
				// 动画一改几何，offset 就会跳变（看着在动、抓取点却跑了）。
				const D2D1_POINT_2F local = slot.target->LocalPoint(point);
				event.offsetX = local.x - bounds.left;
				event.offsetY = local.y - bounds.top;
			}
			return event;
		}

		void ApplyPointerCaptureRequest(PointerDragSlot& slot, int pointerId) {
			if (slot.target == nullptr) {
				return;
			}
			const int request = slot.target->ConsumePointerCaptureRequest();
			const int requestPointer = slot.target->PendingCapturePointerId();
			if (request > 0 && (requestPointer == 0 || requestPointer == pointerId)) {
				slot.captured = true;
				slot.target->SetPointerCapturedForPointer(true, pointerId);
			}
			else if (request < 0 && (requestPointer == 0 || requestPointer == pointerId)) {
				if (slot.captured) {
					slot.captured = false;
					slot.target->SetPointerCapturedForPointer(false, 0);
				}
				if (slot.dragging) {
					// ReleasePointer() 在拖拽中途被调用：按"取消"结束本次拖拽。
					EndPointerDrag(pointerId, slot.last, slot.button, KeyModifiers{}, true, false);
				}
			}
		}

		void BeginPointerDrag(int pointerId, UIComponent* target, D2D1_POINT_2F point, int button) {
			if (pointerId < 1 || pointerId > static_cast<int>(pointerDrags_.size())) {
				return;
			}
			PointerDragSlot& slot = pointerDrags_[static_cast<std::size_t>(pointerId - 1)];
			if (slot.active) {
				EndPointerDrag(pointerId, point, button, KeyModifiers{}, true, false);
			}
			slot = PointerDragSlot{};
			if (target == nullptr || !target->Visible() || !target->WantsDrag()) {
				return;
			}
			slot.target = target;
			slot.active = true;
			slot.start = point;
			slot.last = point;
			slot.button = button;
		}

		void MovePointerDrag(int pointerId, D2D1_POINT_2F point, const KeyModifiers& modifiers) {
			if (pointerId < 1 || pointerId > static_cast<int>(pointerDrags_.size())) {
				return;
			}
			PointerDragSlot& slot = pointerDrags_[static_cast<std::size_t>(pointerId - 1)];
			if (!slot.active || slot.target == nullptr) {
				return;
			}
			if (!slot.target->Visible()) {
				EndPointerDrag(pointerId, point, slot.button, modifiers, true, true);
				return;
			}
			slot.target->SetActivePointerId(pointerId);
			if (!slot.dragging) {
				const float dx = point.x - slot.start.x;
				const float dy = point.y - slot.start.y;
				const float threshold = (std::max)(0.0f, slot.target->DragThreshold());
				if (!slot.startDispatched && std::sqrt(dx * dx + dy * dy) >= threshold) {
					slot.startDispatched = true;
					const ::ui::DragEvent event = MakeDragEvent(pointerId, slot, point, modifiers, false, false);
					const bool accepted = slot.target->OnDragStart(event);
					if (!accepted) {
						// 返回 false 取消本次拖拽：不派发 OnDrag/OnDragEnd。
						slot = PointerDragSlot{};
						return;
					}
					slot.dragging = true;
					slot.last = point;
					// 8a：越过阈值即与点击互斥——本次按下在松开时不得再触发 OnClick。
					slot.target->SuppressClickForDrag();
					slot.target->MarkDirty();
					dynamicDirty_ = true;
					ApplyPointerCaptureRequest(slot, pointerId);
					if (!slot.dragging) {
						return;
					}
				}
				return;
			}
			const ::ui::DragEvent event = MakeDragEvent(pointerId, slot, point, modifiers, false, false);
			slot.last = point;
			slot.target->OnDrag(event);
			slot.target->MarkDirty();
			dynamicDirty_ = true;
			ApplyPointerCaptureRequest(slot, pointerId);
		}

		void EndPointerDrag(int pointerId, D2D1_POINT_2F point, int button,
			const KeyModifiers& modifiers, bool cancelled, bool captureLost) {
			if (pointerId < 1 || pointerId > static_cast<int>(pointerDrags_.size())) {
				return;
			}
			PointerDragSlot& slot = pointerDrags_[static_cast<std::size_t>(pointerId - 1)];
			UIComponent* target = slot.target;
			if (target == nullptr) {
				slot = PointerDragSlot{};
				return;
			}
			// 用户没有按下过这个指针（右键盘事件等）：只清理，不派发。
			if (slot.active) {
				target->SetActivePointerId(pointerId);
				if (slot.dragging) {
					const ::ui::DragEvent event = MakeDragEvent(pointerId, slot, point, modifiers, cancelled, captureLost);
					slot.last = point;
					slot.dragging = false;
					target->OnDragEnd(event);
					target->MarkDirty();
					dynamicDirty_ = true;
				}
				ApplyPointerCaptureRequest(slot, pointerId);
			}
			if (slot.captured) {
				target->SetPointerCaptured(false);
			}
			slot = PointerDragSlot{};
			(void)button;
		}

		[[nodiscard]] bool HasActivePointerDrag() const {
			for (const PointerDragSlot& slot : pointerDrags_) {
				if (slot.active) {
					return true;
				}
			}
			return false;
		}

		void CancelAllPointerDrags(bool captureLost) {
			for (std::size_t index = 0; index < pointerDrags_.size(); ++index) {
				PointerDragSlot& slot = pointerDrags_[index];
				if (!slot.active) {
					continue;
				}
				EndPointerDrag(static_cast<int>(index) + 1, slot.last, slot.button, KeyModifiers{}, true, captureLost);
			}
		}

		// 控件销毁：先给一次 OnDragEnd{cancelled=true, captureLost=true} 再摘槽。
		void CancelPointerDragsFor(UIComponent* component) {
			if (component == nullptr) {
				return;
			}
			for (std::size_t index = 0; index < pointerDrags_.size(); ++index) {
				PointerDragSlot& slot = pointerDrags_[index];
				if (slot.target != component) {
					continue;
				}
				const int pointerId = static_cast<int>(index) + 1;
				if (slot.dragging) {
					EndPointerDrag(pointerId, slot.last, slot.button, KeyModifiers{}, true, true);
				}
				else {
					slot = PointerDragSlot{};
				}
				component->SetPointerCaptured(false);
			}
		}

		UIComponent* Pick(D2D1_POINT_2F point) {
			if (auto* modal = eventDispatcher_.ResolveModalComponent(components_, point, false)) {
				return modal;
			}
			return hitIndex_.QueryTopHit(point, graphics_.d2dFactory.Get());
		}

		bool PointInViewport(D2D1_POINT_2F point) const {
			return UIComponent::PointInRect(viewport_, point);
		}

		// 组件在"本帧真正会被看到"的矩形里有没有像素：视口 ∩ 所属卡片 bounds。
		// 只用卡片的 bounds、不再抠它内部 2px 的内容裁剪框——宁可多画一点，
		// 也不能因为边界取整把压边的控件裁掉。坐标一律客户端逻辑坐标（R19），
		// 滚动已经体现在组件的 bounds 上（布局按 scrollOffset 平移过）。
		//
		// 有弹层的控件永远不裁：ComboBox 下拉这类内容会画到 bounds 之外。
		bool ComponentPaintsInViewport(const UIComponent& component) const {
			if (component.HasOpenPopup()) {
				return true;
			}
			const D2D1_RECT_F bounds = component.Bounds();
			if (bounds.right <= viewport_.left || bounds.left >= viewport_.right
				|| bounds.bottom <= viewport_.top || bounds.top >= viewport_.bottom) {
				return false;
			}
			// 落在视口内，再按所属卡片收紧（左卡/右卡是唯二有裁剪的容器）。
			const CardSurface* card = nullptr;
			UIComponent* parent = component.Parent();
			if (parent == leftCard_) {
				card = leftCard_;
			}
			else if (parent == rightCard_) {
				card = rightCard_;
			}
			else if (parent) {
				card = dynamic_cast<const CardSurface*>(parent);
			}
			if (!card) {
				return true;
			}
			const D2D1_RECT_F cardBounds = card->Bounds();
			return bounds.right > cardBounds.left && bounds.left < cardBounds.right
				&& bounds.bottom > cardBounds.top && bounds.top < cardBounds.bottom;
		}

		bool HasPendingFrameTicks() const {
			for (const auto& component : components_) {
				// 先做便宜且能一票否决的可见性判断：视区外的动画控件不再要帧，
				// 否则一个滚出屏幕的 Spinner/进度条就能让整个窗口永远 60fps 空转。
				// 它用的都是时间驱动的值（GetTickCount64 / UIAnimation 时钟），
				// 重新滚进视区时下一帧就能算到当前值，不会"停住"。
				if (component && component->VisibleInHierarchy()
					&& ComponentPaintsInViewport(*component)
					&& component->WantsFrameTick()) {
					return true;
				}
			}
			return false;
		}

		bool HasDirtyComponents() const {
			for (const auto& component : components_) {
				// 看不见的组件不参与"要重画吗"：它脏着也要等滚回来再画。
				if (component && component->VisibleInHierarchy()
					&& ComponentPaintsInViewport(*component)
					&& component->NeedsRedraw()) {
					return true;
				}
			}
			return false;
		}

		void MarkLayoutDirty(unsigned flags) {
			layoutDirtyFlags_ |= flags;
		}

		void RequestFrame() {
			if (frameRequest_) {
				frameRequest_();
			}
		}

		bool HasLayoutDirty(unsigned flags = kLayoutDirtyAll) const {
			return (layoutDirtyFlags_ & flags) != 0;
		}

		void UpdateStatus(std::wstring text) {
			if (statusText_) {
				statusText_->body = std::move(text);
			}
		}

		// 5e：默认演示场景已搬出库本体（src/demo_scene.cpp，用 facade 组装）；
		// 这里只给库内渲染引擎/事件派发开放访问。
		template <typename> friend class EventDispatcher;
		template <typename> friend class RenderEngine;

		GraphicsContext graphics_;
		HostCallbacks callbacks_;
		std::function<void()> frameRequest_;
		std::function<void(fusion::ui::detail::TextInput*)> textInputFocusChanged_;
		D2D1_RECT_F viewport_{ D2D1::RectF() };
		// 诊断浮层锚点：默认 = 布局视口。demo 的布局视口为了卡片对齐做了反扩，
		// 浮层必须贴 caption，所以允许单独指定（见 SetOverlayViewport）。
		D2D1_RECT_F overlayViewport_{ D2D1::RectF() };
		float dpiScale_ = 1.0f;
		static constexpr unsigned kLayoutDirtyNone = 0u;
		static constexpr unsigned kLayoutDirtyStructure = 1u << 0;
		static constexpr unsigned kLayoutDirtySize = 1u << 1;
		static constexpr unsigned kLayoutDirtyAll = kLayoutDirtyStructure | kLayoutDirtySize;
		unsigned layoutDirtyFlags_ = kLayoutDirtyAll;
		DirtyManager dirtyManager_{};
		bool& zOrderDirty_ = dirtyManager_.ZOrderDirtyRef();
		bool& dynamicDirty_ = dirtyManager_.DynamicDirtyRef();

		ComPtr<IDWriteTextFormat> titleFormat_;
		ComPtr<IDWriteTextFormat> buttonFormat_;
		ComPtr<IDWriteTextFormat> bodyFormat_;
		ComPtr<IDWriteTextFormat> fieldFormat_;
		ComPtr<IDWriteTextFormat> captionFormat_;
		// graphics_.fonts 为空时自建的注册表（迁移期/无 App 场景）。
		std::unique_ptr<FontRegistry> ownedFonts_;

		std::vector<std::unique_ptr<UIComponent>> components_;
		// 帧调度表：组件登记"下一次到点"，宿主只取 multimap::begin()（最小 key）。
		// scheduleMutex_ 保护 schedule_ 与 deadlineOf_：登记来自渲染线程（渲染、
		// 事件分发）与 UI 线程（自检钩子）都可能，查询在渲染线程的循环里。
		mutable std::mutex scheduleMutex_;
		mutable std::multimap<std::chrono::steady_clock::time_point, const UIComponent*> schedule_;
		mutable std::unordered_map<const UIComponent*, std::chrono::steady_clock::time_point> deadlineOf_;		std::vector<UIComponent*>& sortedComponents_ = dirtyManager_.SortedComponentsRef();
		SceneGraph sceneGraph_{};
		std::vector<UIComponent*>& leftLayoutOrder_ = dirtyManager_.LeftLayoutOrderRef();
		std::vector<UIComponent*>& rightLayoutOrder_ = dirtyManager_.RightLayoutOrderRef();
		std::vector<UIComponent*> focusOrder_;
		std::unique_ptr<LayoutBase> layout_;
		std::unordered_map<UIComponent*, D2D1_RECT_F> lastLayoutBounds_;
		std::unordered_map<CardSurface*, float> lastCardContentHeight_;
		// R54：ArrangeCard 的可见子项缓冲（成员复用，避免每帧分配）。
		std::vector<UIComponent*> cardVisibleItems_;
		std::vector<UIComponent*>& pendingHitIndexUpdates_ = dirtyManager_.PendingHitIndexUpdatesRef();
		QuadtreeHitIndex hitIndex_{};
		std::atomic<uint64_t> hitIndexRebuilds_{ 0 };
		bool hitIndexRebuiltThisFrame_ = false;
		EventDispatcher<UiHost> eventDispatcher_{};
		RenderEngine<UiHost> renderEngine_{};
		bool hitIndexDirty_ = true;
		bool showCacheDiagnostics_ = true;
		bool hasOpenPopup_ = false;
		HWND hwnd_ = nullptr;
		ImeCaretRect imeCaret_;
		bool singleColumn_ = false;
		float contentLeftInset_ = 24.0f;
		float fixedLeftWidth_ = 0.0f;
		UIComponent* hovered_ = nullptr;
		// R48：指针当前所在的卡片（leftCard_/rightCard_），只在进入/离开时标脏；
		// 指针在卡片里移动不算 hover 变化。
		UIComponent* hoveredCard_ = nullptr;
		UIComponent* focused_ = nullptr;
		UIComponent* captured_ = nullptr;
		// 8a：每指针拖拽路由状态（下标 = 指针 id - 1）。
		std::array<PointerDragSlot, 3> pointerDrags_{};
		MenuBarHost* menuBar_ = nullptr;
		UIAnimation progressAnimation_;
		UIAnimationSystem animationSystem_;
		::ui::AnimationRuntime* animationEngine_ = nullptr;
		bool animationPumped_ = false;
		std::uint64_t lastGeometryEpoch_ = 0;
		CursorKind currentCursor_ = CursorKind::None;
		D2D1_RECT_F visibleUiBounds_{ D2D1::RectF() };

		CardSurface* leftCard_ = nullptr;
		CardSurface* rightCard_ = nullptr;
		detail::DiagnosticsOverlay* diagnosticsOverlay_ = nullptr;
		ImageFrame* preview_ = nullptr;
		ExpandableNote* statusText_ = nullptr;
		ProgressBar* progressBar_ = nullptr;
		TextInput* singleInput_ = nullptr;
		TextInput* multiInput_ = nullptr;
		ListBox* listBox_ = nullptr;
		ComboBox* comboBox_ = nullptr;
		Knob* knob_ = nullptr;
		TextBlock* xyParentBadge_ = nullptr;
		int lastFrameCacheRebuildCount_ = 0;
		int lastFrameRenderedComponentCount_ = 0;
		// 每帧绘制耗时（BeginDraw..EndDraw）的滚动样本，用于峰值与预算判断。
		double lastFrameDrawMs_ = 0.0;
		double lastFrameCpuMs_ = 0.0;
		double lastFrameEndDrawMs_ = 0.0;
		double firstFrameDrawMs_ = 0.0;
		double firstFrameCpuMs_ = 0.0;
		double maxFrameDrawMs_ = 0.0;
		double maxFrameWallMs_ = 0.0;
		double lastOverBudgetWallMs_ = 0.0;
		FramePhaseTimes lastFramePhases_;
		size_t reportedFrameCount_ = 0;
		std::array<double, 120> frameDrawSamples_{};
		size_t frameDrawSampleCursor_ = 0;
		size_t frameDrawSampleCount_ = 0;
		size_t overBudgetFrameCount_ = 0;
		// 最近一次超预算帧的现场，用来回答"哪一帧超的、当时在画什么"。
		double lastOverBudgetMs_ = 0.0;
		int lastOverBudgetFrameIndex_ = -1;
		int lastOverBudgetRebuilds_ = 0;
		int lastOverBudgetRendered_ = 0;
		std::function<void(double, int, int, int, double, const std::string&)> drawBudgetViolation_;
		// 诊断浮层的文本布局缓存：文字没变就不重建（见 RenderCacheDiagnostics）。
		ComPtr<IDWriteTextLayout> diagnosticsLayout_;
		ComPtr<IDWriteTextLayout> diagnosticsDetailLayout_;
		// 本帧整段命令列表重录的次数与耗时：这部分开销不体现在"重录数"里，
		// 但切页时它才是大头。
		int lastFrameSegmentRebuilds_ = 0;
		double lastFrameSegmentMs_ = 0.0;
#ifndef NDEBUG
		// 诊断用：上一次布局给每个卡片子控件算出来的 bounds，用来发现"布局不幂等"。
		std::unordered_map<UIComponent*, D2D1_RECT_F> lastCardItemBounds_;
#endif
		// 本帧重建过缓存的控件，供 TraceDirtyFrame 输出 id。
		std::vector<UIComponent*> rebuiltThisFrame_;
	};



} // namespace fusion::ui
