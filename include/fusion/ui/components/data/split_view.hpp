#ifndef FUSION_UI_COMPONENTS_DATA_SPLIT_VIEW_HPP
#define FUSION_UI_COMPONENTS_DATA_SPLIT_VIEW_HPP

// R22：SplitView（可拖拽分栏）——公开类型 + 分隔条/边界探针组件。
//
// 设计（docs/SPLIT_VIEW.md / R22）：
//   * 分栏尺寸**不手写像素**：SplitView 在父容器里建一个 Row（Horizontal）或
//     Column（Vertical）作为分栏宿主，Pane 本身就是该宿主的子 Container；
//     比例 → 每个 Pane 的 preferred/min/stretch，交给既有 Container 布局求值
//     （R28「尺寸计算用布局」）。分隔条是宿主里的固定 8 DIP 子控件。
//   * 分隔条视觉 1px `border`（tokens），hover 100ms 过渡到 2px `ring`（R23/R19）；
//     命中区就是 8 DIP 单元（R15：命中用当前几何）。
//   * 边界探针（SplitBoundsProbe）是 0 宽（Row）/1px 高（Column）的不可命中控件，
//     只用来把宿主内容矩形的左右/上下边界读回来，不参与绘制。
//   * 控制器（ui::SplitView，见 split_view_facade.hpp）实现 SplitViewTarget；
//     组件只负责输入/绘制，不持有业务状态，避免 facade 与组件互相悬垂。
//
// 线程契约（R4）：
//   | 操作                    | 允许线程        | 同步机制            | 最坏阻塞 |
//   | ratio / Pane 布局属性写 | 任意（Property）| 既有 Property 写路径 | 一次赋值 |
//   | 拖拽/键盘/命中/Render    | 渲染线程        | 普通成员            | O(panes) |
//   | AddPane                 | Run() 之前      | 无（结构未提交）     | O(panes) |

#include "fusion/ui/components/data/text_layout_cache.hpp"
#include "fusion/ui/core/ui_component.hpp"
#include "fusion/ui/api/layout.hpp"
#include "fusion/ui/api/widgets.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ui {

	// Horizontal = 左右分栏（分隔条竖直）；Vertical = 上下分栏（分隔条水平）。
	enum class SplitOrientation {
		Horizontal,
		Vertical,
	};

	struct PaneSpec {
		std::wstring id;
		float size = 0.0f;          // >0 固定 DIP（固定栏）
		float minSize = 120.0f;     // 拖拽硬下限
		float maxSize = 0.0f;       // 0 = 不限制
		float weight = 1.0f;        // >0 参与剩余空间分配
		bool collapsible = false;   // 预留：双击可折叠（P1）
	};

	// 只读几何读数（验收/诊断用；全部 DIP、当前帧真值）。
	struct SplitViewMetrics {
		float ratio = 0.0f;
		float available = 0.0f;          // 所有 Pane 的合计（不含分隔条）
		D2D1_RECT_F content{};           // 宿主内容矩形（Pane 合计 + 分隔条）
		std::vector<D2D1_RECT_F> panes;  // 每个 Pane 的实际矩形
		std::vector<D2D1_RECT_F> separators;
		std::vector<float> minSizes;     // 求值后的下限（含内容尺寸）
	};

} // namespace ui

namespace fusion::ui::detail {

	inline constexpr float kSplitSeparatorExtent = 8.0f;   // 命中区 8 DIP
	inline constexpr float kSplitLineExtent = 1.0f;        // 视觉 1px
	inline constexpr float kSplitHoverExtent = 2.0f;       // hover 2px
	inline constexpr double kSplitHoverMs = 0.10;          // R23：100ms
	inline constexpr double kSplitRatioAnimSeconds = 0.20; // 双击复位 150–250ms

	// 组件的宿主接口：由 ui::SplitView（facade/控制器）实现。
	class SplitViewTarget {
	public:
		virtual ~SplitViewTarget() = default;
		virtual void SplitHandleBeginDrag(int index, D2D1_POINT_2F point) = 0;
		virtual void SplitHandleDragTo(int index, D2D1_POINT_2F point) = 0;
		virtual void SplitHandleEndDrag(int index) = 0;
		virtual void SplitHandleDoubleClick(int index) = 0;
		virtual void SplitHandleKey(int index, WPARAM key, const KeyModifiers& modifiers) = 0;
		virtual void SplitRefreshGeometry() = 0;
		virtual void SplitApplyAnimatedRatio(int index, float ratio) = 0;
		virtual float SplitCurrentRatio() const = 0;
	};

	// 分隔条：1px 线 + 8 DIP 命中区；拖拽/双击/键盘/光标。
	class SplitViewHandle final : public UIComponent {
	public:
		SplitViewHandle(::ui::SplitOrientation orientation, int index, SplitViewTarget* owner,
			const ::ui::ThemeTokens& tokens)
			: orientation_(orientation),
			  index_(index),
			  owner_(owner),
			  tokens_(tokens) {
		}

		[[nodiscard]] bool IsFocusable() const override {
			return true;
		}
		// 分隔条每帧都画（hover/拖动/复位动画都改了视觉），不进静态段。
		[[nodiscard]] bool SupportsCachedRendering() const override {
			return false;
		}
		[[nodiscard]] bool IsDynamic() const override {
			return true;
		}
		[[nodiscard]] bool WantsFrameTick() const override {
			return ratioAnimating_ || UIComponent::WantsFrameTick();
		}
		[[nodiscard]] CursorKind Cursor() const override {
			// R33：分隔条是尺寸调整区，默认光标就是对应的系统尺寸光标。
			return AxisCursor();
		}
		[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F point) const override {
			// R33：命中 8DIP（含外扩 2px）即返回 SizeWE/SizeNS；拖动全程保持
			// （宿主捕获期间仍用 captured_->CursorAt 更新 currentCursor_）。
			if (dragging_) {
				return AxisCursor();
			}
			return ContainsPoint(point) ? AxisCursor() : CursorKind::Arrow;
		}
		[[nodiscard]] CursorKind AxisCursor() const {
			return orientation_ == ::ui::SplitOrientation::Horizontal ? CursorKind::SizeWE : CursorKind::SizeNS;
		}
		[[nodiscard]] bool DraggingForTest() const {
			return dragging_;
		}

		void OnHover(bool hovered) override {
			hovered_ = hovered;
			Animate(hoverAnimation_, hovered ? 1.0f : 0.0f, kSplitHoverMs);
			MarkContentChanged();
		}

		void OnFocus(bool focused) override {
			focused_ = focused;
			Animate(focusAnimation_, focused ? 1.0f : 0.0f, 0.09);
			MarkContentChanged();
		}

		void OnPointerHover(D2D1_POINT_2F) override {
			if (owner_ != nullptr) {
				owner_->SplitRefreshGeometry();
			}
			// R33：系统光标由宿主按 CursorAt() 的 CursorKind 统一设置
			// （platform::ApplyCursor → IDC_SIZEWE/IDC_SIZENS），这里不再手工 SetCursor。
			cursorApplied_ = true;
		}

		void OnPointerDown(D2D1_POINT_2F point) override {
			UIComponent::OnPointerDown(point);
			owner_->SplitRefreshGeometry();
			const ULONGLONG now = GetTickCount64();
			const bool isDoubleClick = lastDownTick_ != 0
				&& now - lastDownTick_ <= static_cast<ULONGLONG>(GetDoubleClickTime())
				&& std::fabs(point.x - lastDownPoint_.x) <= 6.0f
				&& std::fabs(point.y - lastDownPoint_.y) <= 6.0f;
			lastDownTick_ = now;
			lastDownPoint_ = point;
			CapturePointer(ActivePointerId());
			if (isDoubleClick) {
				lastDownTick_ = 0;
				suppressDragUntilUp_ = true;
				dragging_ = false;
				owner_->SplitHandleDoubleClick(index_);
				return;
			}
			suppressDragUntilUp_ = false;
			dragging_ = true;
			owner_->SplitHandleBeginDrag(index_, point);
		}

		void OnPointerMove(D2D1_POINT_2F point) override {
			if (dragging_ && owner_ != nullptr) {
				owner_->SplitHandleDragTo(index_, point);
			}
		}

		void OnPointerUp(D2D1_POINT_2F point) override {
			UIComponent::OnPointerUp(point);
			if (dragging_ && owner_ != nullptr) {
				owner_->SplitHandleEndDrag(index_);
			}
			dragging_ = false;
			suppressDragUntilUp_ = false;
			ReleasePointer(ActivePointerId());
			(void)point;
		}

		void OnKeyDown(WPARAM key, const KeyModifiers& modifiers) override {
			if (owner_ != nullptr) {
				owner_->SplitHandleKey(index_, key, modifiers);
			}
		}

		void Render(ID2D1DeviceContext* context) override {
			if (context == nullptr) {
				return;
			}
			if (owner_ != nullptr) {
				owner_->SplitRefreshGeometry();
			}
			// 双击复位：动画值 → ratio（一帧一次布局；渲染帧内只写属性）。
			if (ratioAnimating_) {
				const float value = AnimationSlotValue(kRatioSlot, ratioTarget_);
				if (owner_ != nullptr) {
					owner_->SplitApplyAnimatedRatio(index_, value);
				}
				if (!IsAnimating() || std::fabs(value - ratioTarget_) < 0.0005f) {
					if (owner_ != nullptr) {
						owner_->SplitApplyAnimatedRatio(index_, ratioTarget_);
					}
					ratioAnimating_ = false;
					MarkContentChanged();
				}
			}
			const bool horizontal = orientation_ == ::ui::SplitOrientation::Horizontal;
			const float center = horizontal
				? (bounds_.left + bounds_.right) * 0.5f
				: (bounds_.top + bounds_.bottom) * 0.5f;
			const float from = horizontal ? bounds_.top : bounds_.left;
			const float to = horizontal ? bounds_.bottom : bounds_.right;
			const float hover = (std::clamp)(hoverAnimation_.Value(), 0.0f, 1.0f);
			if (hover < 0.999f) {
				auto* borderBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary,
					tokens_.border, 1.0f - hover);
				if (borderBrush != nullptr) {
					const D2D1_POINT_2F a = horizontal ? D2D1::Point2F(center, from) : D2D1::Point2F(from, center);
					const D2D1_POINT_2F b = horizontal ? D2D1::Point2F(center, to) : D2D1::Point2F(to, center);
					context->DrawLine(a, b, borderBrush, kSplitLineExtent);
				}
			}
			if (hover > 0.001f) {
				auto* ringBrush = PrepareSharedBrush(context, SharedBrushSlot::Primary,
					tokens_.ring, hover);
				if (ringBrush != nullptr) {
					const D2D1_POINT_2F a = horizontal ? D2D1::Point2F(center, from) : D2D1::Point2F(from, center);
					const D2D1_POINT_2F b = horizontal ? D2D1::Point2F(center, to) : D2D1::Point2F(to, center);
					context->DrawLine(a, b, ringBrush, kSplitHoverExtent);
				}
			}
			// 焦点环（R17 通用要求）：只画在 8 DIP 条内，不影响栏内容。
			const float focus = (std::clamp)(focusAnimation_.Value(), 0.0f, 1.0f);
			if (focus > 0.01f) {
				auto* focusBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
					tokens_.ring, 0.85f * focus);
				if (focusBrush != nullptr) {
					const float inset = 1.0f;
					context->DrawRectangle(D2D1::RectF(bounds_.left + inset, bounds_.top + inset,
						bounds_.right - inset, bounds_.bottom - inset), focusBrush, 1.5f);
				}
			}
		}

		// 双击复位动画（由控制器启动；槽值在 Render 里写回 ratio）。
		void StartRatioAnimation(float current, float target) {
			if (!ratioSlotRegistered_) {
				RegisterAnimationSlot(std::wstring(kRatioSlot), current);
				ratioSlotRegistered_ = true;
			}
			ratioTarget_ = target;
			ratioAnimating_ = true;
			AnimateSlot(kRatioSlot, target, kSplitRatioAnimSeconds);
			MarkContentChanged();
		}

		[[nodiscard]] float HoverProgressForTest() const {
			return hoverAnimation_.Value();
		}
		[[nodiscard]] float FocusProgressForTest() const {
			return focusAnimation_.Value();
		}
		[[nodiscard]] bool RatioAnimationActiveForTest() const {
			return ratioAnimating_;
		}
		[[nodiscard]] bool CursorAppliedForTest() const {
			return cursorApplied_;
		}
		[[nodiscard]] ::ui::SplitOrientation OrientationForTest() const {
			return orientation_;
		}
		[[nodiscard]] int IndexForTest() const {
			return index_;
		}

	private:
		static constexpr std::wstring_view kRatioSlot = L"split.ratio";

		::ui::SplitOrientation orientation_ = ::ui::SplitOrientation::Horizontal;
		int index_ = 0;
		SplitViewTarget* owner_ = nullptr;
		::ui::ThemeTokens tokens_{};
		bool dragging_ = false;
		bool suppressDragUntilUp_ = false;
		bool cursorApplied_ = false;
		bool ratioAnimating_ = false;
		bool ratioSlotRegistered_ = false;
		float ratioTarget_ = 0.5f;
		ULONGLONG lastDownTick_ = 0;
		D2D1_POINT_2F lastDownPoint_{};
	};

	// 0 宽/1px 高的边界探针：仅参与宿主布局，用来读回内容矩形；不可命中、不绘制。
	class SplitBoundsProbe final : public UIComponent {
	public:
		[[nodiscard]] bool IsFocusable() const override {
			return false;
		}
		[[nodiscard]] bool SupportsCachedRendering() const override {
			return false;
		}
		bool HitTest(ID2D1Factory1*, D2D1_POINT_2F) const override {
			return false;
		}
		[[nodiscard]] bool PopupHitTest(D2D1_POINT_2F) const override {
			return false;
		}
		[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F) const override {
			return CursorKind::Arrow;
		}
		void Render(ID2D1DeviceContext*) override {
		}
	};

	// WidgetFacade 包装：容器 Add<T> 需要 facade（宿主持有组件，facade 只转发）。
	class SplitViewHandleFacade final : public ::ui::WidgetFacade {
	public:
		struct Options {
			::ui::SplitOrientation orientation = ::ui::SplitOrientation::Horizontal;
			int index = 0;
			SplitViewTarget* owner = nullptr;
		};

		SplitViewHandleFacade(const ::ui::detail::WidgetContext& context, Options options)
			: options_(options),
			  widget_(std::make_unique<SplitViewHandle>(options_.orientation, options_.index,
				  options_.owner, context.tokens)) {
			component_ = widget_.get();
			// 分隔条压在 Pane 内容之上（绘制顺序 + 命中顺序都优先）。
			widget_->zIndex = 3;
			InitPreferredHeight(context,
				options_.orientation == ::ui::SplitOrientation::Vertical ? kSplitSeparatorExtent : 0.0f);
			if (options_.orientation == ::ui::SplitOrientation::Horizontal) {
				preferredWidth = kSplitSeparatorExtent;
			}
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		[[nodiscard]] SplitViewHandle* raw() const {
			return widget_.get();
		}

	private:
		Options options_{};
		std::unique_ptr<SplitViewHandle> widget_;
	};

	class SplitBoundsProbeFacade final : public ::ui::WidgetFacade {
	public:
		struct Options {
			float width = 0.0f;
			float height = 0.0f;
		};

		SplitBoundsProbeFacade(const ::ui::detail::WidgetContext& context, Options options)
			: options_(options),
			  widget_(std::make_unique<SplitBoundsProbe>()) {
			component_ = widget_.get();
			InitPreferredHeight(context, options_.height);
			preferredWidth = options_.width;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		[[nodiscard]] SplitBoundsProbe* raw() const {
			return widget_.get();
		}

	private:
		Options options_{};
		std::unique_ptr<SplitBoundsProbe> widget_;
	};

} // namespace fusion::ui::detail

#endif  // FUSION_UI_COMPONENTS_DATA_SPLIT_VIEW_HPP
