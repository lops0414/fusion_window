#ifndef FUSION_UI_COMPONENTS_DATA_SCROLL_BAR_HPP
#define FUSION_UI_COMPONENTS_DATA_SCROLL_BAR_HPP

// R39/R40：全库**唯一**滚动条实现 `ui::ScrollBar`。
//
// 所有可滚动控件（TreeView / ListBox / Table / VirtualScrollView / ComboBox / ScrollArea /
// ChipStrip / ImageFrame）都实现 `ScrollableContent`（ContentHeight/ViewportHeight/ScrollY/SetScrollY），
// 调 `ScrollBar::Bind(content)`；控件**不再自绘/自算 thumb**。
//
// 外观（R43）：完全照抄 `text_layout_cache.hpp` 的 `ScrollbarState`——
//       宽 8 DIP（hover 仍 8，只改透明度）、inset=10、edgePadding=2、thumb 最小 24、
//       圆角 full；thumb=primary、track=background，透明度由 DrawRadixScrollbar 给
//       （track 0.14/0.18/0.22、thumb 0.62/0.74/0.84，均 ×visibility）。
// 显示（R38）：**自动隐藏**——内容溢出时默认 opacity=0；指针进入宿主（含预留带）、滚轮、
//       拖动 thumb、焦点进入、键盘 PageUp/Down/Home/End 才淡入 150ms；最后一次活动后
//       保持可见 800ms，再 200ms 淡出到 0。`alwaysVisible=true`（显式）才常驻。
//       opacity 同时作用于 track/thumb/hover 加粗（R7 同 alpha）；不可见时零命中。
// 交互：thumb 拖动 1:1 跟手（R34：指针绝对位置 − 抓取偏移）、点 track 翻一页（=viewport 高）、
//       Shift+点跳转、命中外扩 2px（R15）。
// overlay：`overlay=true`（默认）时条浮在内容上、内容宽度不扣；此时**轨道区点击穿透到内容**
//       （只有 thumb 可拖），控件据此把行点击交给内容；`overlay=false` 时控件把内容宽度扣
//       10 DIP，轨道区由滚动条独占（点轨道翻页）。路由由控件完成（见 ListBox/Table/VirtualListView）。
//
// 线程契约：只在渲染/输入线程使用（与所有控件一致）；无锁、无跨线程投递。

#include "fusion/ui/components/data/common.hpp"
#include "fusion/ui/components/data/text_layout_cache.hpp"
#include "fusion/ui/core/ui_component.hpp"
#include "fusion/ui/theme/theme.hpp"


#include <d2d1_1.h>

namespace fusion::ui {

	class ScrollBarLane;   // R36：独立层（include/ui/components/data/scroll_lane.hpp）

	// R43：滚动条几何唯一来源是 `ScrollbarState` 的默认值（禁止 10/12 DIP、禁止 hover 加宽）。
	inline constexpr float kScrollbarThickness = 8.0f;        // baseThickness == hoverThickness
	inline constexpr float kScrollbarHoverThickness = 8.0f;    // hover 不改宽（R41/R43）
	inline constexpr float kScrollbarInset = 10.0f;            // ScrollbarState::inset
	inline constexpr float kScrollbarEdgePadding = 2.0f;       // ScrollbarState::edgePadding
	inline constexpr float kScrollbarMinThumb = 24.0f;         // ScrollbarState::minThumbExtent
	// 预留带：R35/R43 固定 8 DIP；TrackBounds 另外有 2 DIP edgePadding。
	inline constexpr float kScrollbarReserveExtent = kScrollbarThickness;

	// 可滚动内容契约（R24）：控件实现它，滚动条只负责"显示 + 改 ScrollY"。
	class ScrollableContent {
	public:
		virtual ~ScrollableContent() = default;
		[[nodiscard]] virtual float ContentHeight() const = 0;
		[[nodiscard]] virtual float ViewportHeight() const = 0;
		[[nodiscard]] virtual float ScrollY() const = 0;
		virtual void SetScrollY(float value) = 0;
		// 点轨道翻页：direction = +1（向下/向右）/ -1（向上/向左）。翻页步长 = 一整个视口。
		virtual void OnScrollbarPage(int direction) {
			SetScrollY(ScrollY() + static_cast<float>(direction) * (std::max)(1.0f, ViewportHeight()));
		}
		// 内容自己滚了（滚轮/键盘）：滚动条据此延长"保持可见 800ms"。
		virtual void OnScrollbarReveal() {}
	};

	namespace detail {

		class ScrollBar final : public UIComponent {
		public:
			// 前三个字段的顺序**不能动**：其它组件用 `Options{ .vertical=…, .overlay=… }`
			// 指定初始化，越序会触发 C5337。新增字段一律往后追加（坑 10）。
			struct Options {
				// 外壳字段（gallery 用法：`.orientation → .value → .pageSize`）
				ScrollOrientation orientation = ScrollOrientation::Vertical;
				Property<float> value{ 0.0f };
				float pageSize = 0.25f;
				Size width{};
				Size height{};
				// 内部字段（其它组件用 `{ .vertical = …, .overlay = … }` 构造，
				// 二者按此顺序出现，不会触发 C5337）。
				bool vertical = true;
				bool overlay = true;
				// R38：默认自动隐藏；只有显式 true 才常驻可见。
				bool alwaysVisible = false;
			};

			struct Slots {};
			struct Events { ::ui::Signal<float> input; };

			static constexpr bool kAcceptsChildren = false;

			template <class Context>
			ScrollBar(Options& options, Slots&, Events&, const Context&)
				: options_(options) {
				alwaysVisible_ = options_.alwaysVisible;
				RegisterAnimationSlot(L"scrollbarReveal", 0.0f);
				RegisterAnimationSlot(L"scrollbarHover", 0.0f);
			}

			// 迁移期兼容构造（其它组件用 `UnifiedScrollBar x{ Options{...} }` 构造）。
			explicit ScrollBar(Options options = {})
				: storage_(std::in_place, std::move(options)),
				  options_(storage_->options) {
				alwaysVisible_ = options_.alwaysVisible;
				RegisterAnimationSlot(L"scrollbarReveal", 0.0f);
				RegisterAnimationSlot(L"scrollbarHover", 0.0f);
			}

			// ---- 绑定 ----
			void Bind(ScrollableContent* content) {
				content_ = content;
				// R38：绑定不等于"用户活动"——默认 opacity=0，等 hover/滚轮/拖动/焦点再淡入。
				UpdateRevealAnimation(VisibleTarget());
			}
			[[nodiscard]] ScrollableContent* Content() const { return content_; }
			[[nodiscard]] bool Vertical() const { return options_.vertical; }

			// ---- R36：ScrollBar Lane 绑定 ----
			// 只由 ScrollBarLane::Attach/Detach 调用（条本身不持有 Lane 的所有权）。
			// 绑定后内容层 Render 直接返回（laneSuppressedDraws 计数），条只在 Lane 里画。
			void BindLane(ScrollBarLane* lane) {
				lane_ = lane;
				MarkContentChanged();
			}
			void UnbindLane() {
				if (lane_ == nullptr) {
					return;
				}
				lane_ = nullptr;
				MarkContentChanged();
			}
			[[nodiscard]] bool LaneBound() const { return lane_ != nullptr; }
			// R36：宿主是否要为条的动画出帧。绑定 Lane 后条由 Lane 自己重绘，
			// 宿主的 IsAnimating/WantsFrameTick 不再包含条（否则内容层每帧重录 #5）。
			[[nodiscard]] bool WantsHostFrameTick() const { return lane_ == nullptr && WantsFrameTick(); }
			// 取证：Lane 里画了几次 / 内容层被抑制了几次（应当 >0 且条像素只在 Lane）。
			[[nodiscard]] int LaneDrawsForTest() const { return laneDraws_; }
			[[nodiscard]] int LaneSuppressedDrawsForTest() const { return laneSuppressedDraws_; }

			// ---- 状态（对外可观测）----
			[[nodiscard]] bool Overflow() const {
				if (content_ == nullptr) {
					return false;
				}
				return content_->ContentHeight() > content_->ViewportHeight() + 0.5f;
			}
			[[nodiscard]] float Normalized() const {
				if (content_ == nullptr) {
					return 0.0f;
				}
				const float maxScroll = MaxScroll();
				return maxScroll > 0.01f ? (std::clamp)(content_->ScrollY() / maxScroll, 0.0f, 1.0f) : 0.0f;
			}
			[[nodiscard]] float RevealOpacity() const {
				return AnimationSlotValue(L"scrollbarReveal", 0.0f);
			}
			[[nodiscard]] float HoverProgress() const {
				return AnimationSlotValue(L"scrollbarHover", 0.0f);
			}
			[[nodiscard]] float EffectiveWidth() const {
				// R43：hover/drag 都不改宽（ScrollbarState::hoverThickness == baseThickness == 8）。
				return kScrollbarThickness;
			}
			// R35/R43：内容必须预留的条宽，固定 8 DIP（不是 10/12）。
			[[nodiscard]] float ReserveExtent() const { return kScrollbarReserveExtent; }
			// 与 `ScrollbarState::TrackBounds()` 逐字一致（edgePadding=2、inset=10、thickness=8）。
			[[nodiscard]] D2D1_RECT_F TrackRect() const {
				const float thickness = EffectiveWidth();
				if (options_.vertical) {
					const float right = bounds_.right - kScrollbarEdgePadding;
					return D2D1::RectF(right - thickness, bounds_.top + kScrollbarInset,
						right, bounds_.bottom - kScrollbarInset);
				}
				const float bottom = bounds_.bottom - kScrollbarEdgePadding;
				return D2D1::RectF(bounds_.left + kScrollbarInset, bottom - thickness,
					bounds_.right - kScrollbarInset, bottom);
			}
			[[nodiscard]] float TrackLength() const {
				const D2D1_RECT_F track = TrackRect();
				return (std::max)(1.0f, options_.vertical ? (track.bottom - track.top) : (track.right - track.left));
			}
			[[nodiscard]] float ThumbLength() const {
				// `ScrollbarState::ThumbBounds()`：max(24, track * viewport / effectiveContent)。
				const float track = TrackLength();
				const float viewport = content_ != nullptr ? (std::max)(1.0f, content_->ViewportHeight()) : 1.0f;
				const float content = content_ != nullptr ? (std::max)(1.0f, content_->ContentHeight()) : 1.0f;
				const float effectiveContent = (std::max)(content, viewport);
				return (std::max)(kScrollbarMinThumb, track * (viewport / effectiveContent));
			}
			[[nodiscard]] D2D1_RECT_F ThumbRect() const {
				const D2D1_RECT_F track = TrackRect();
				const float length = ThumbLength();
				const float extent = options_.vertical ? (track.bottom - track.top) : (track.right - track.left);
				const float travel = (std::max)(0.0f, extent - length);
				const float start = (options_.vertical ? track.top : track.left) + Normalized() * travel;
				if (options_.vertical) {
					return D2D1::RectF(track.left, start, track.right, start + length);
				}
				return D2D1::RectF(start, track.top, start + length, track.bottom);
			}
			[[nodiscard]] float ThumbTravel() const {
				return (std::max)(0.0f, TrackLength() - ThumbLength());
			}
			// 命中：thumb / track / 外扩 2 DIP（R15：用 LocalPoint 后的本地坐标）。
			[[nodiscard]] bool HitBar(D2D1_POINT_2F local) const {
				if (content_ == nullptr || !Overflow() || RevealOpacity() <= 0.02f) {
					return false;
				}
				const D2D1_RECT_F track = TrackRect();
				if (options_.vertical) {
					return local.x >= track.left - 2.0f && local.x <= track.right + 2.0f
						&& local.y >= track.top && local.y <= track.bottom;
				}
				return local.y >= track.top - 2.0f && local.y <= track.bottom + 2.0f
					&& local.x >= track.left && local.x <= track.right;
			}
			[[nodiscard]] bool HitThumb(D2D1_POINT_2F local) const {
				if (!HitBar(local)) {
					return false;
				}
				const D2D1_RECT_F thumb = ThumbRect();
				if (options_.vertical) {
					return local.y >= thumb.top - 2.0f && local.y <= thumb.bottom + 2.0f;
				}
				return local.x >= thumb.left - 2.0f && local.x <= thumb.right + 2.0f;
			}

			// ---- 动作 ----
			void ScrollTo(float normalized) {
				if (content_ == nullptr) {
					return;
				}
				content_->SetScrollY((std::clamp)(normalized, 0.0f, 1.0f) * MaxScroll());
				TouchReveal();
				MarkContentChanged();
			}
			void ScrollByPixels(float dy) {
				if (content_ == nullptr) {
					return;
				}
				content_->SetScrollY(content_->ScrollY() + dy);
				TouchReveal();
				MarkContentChanged();
			}
			void TouchReveal() {
				revealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(800);
				UpdateRevealAnimation(VisibleTarget());
				MarkContentChangedFrom("ScrollBar.TouchReveal");
			}
			// R38：指针进入/离开宿主（整个控件，不只是条带）。进入即淡入；离开后
			// 保留 TouchReveal 的 800ms，再由 Render 里的 200ms 淡出。
			void SetHostHovered(bool hovered) {
				if (hostHoverIgnored_) {
					return;   // 自检：忽略真实指针位置，避免外部鼠标让闲置/淡出用例抖动
				}
				if (hostHovered_ == hovered) {
					return;
				}
				hostHovered_ = hovered;
				if (hovered) {
					TouchReveal();
				}
				UpdateRevealAnimation(VisibleTarget());
				MarkContentChangedFrom("ScrollBar.SetHostHovered");
			}
			[[nodiscard]] bool HostHovered() const { return hostHovered_; }
			// R38：焦点进入宿主也淡入（键盘 PageUp/Down 前先拿到焦点）。
			void SetFocused(bool focused) {
				if (focused_ == focused) {
					return;
				}
				focused_ = focused;
				if (focused) {
					TouchReveal();
				}
				UpdateRevealAnimation(VisibleTarget());
				MarkContentChanged();
			}
			// R38 例外：显式常驻。默认 false（自动隐藏）。
			void SetAlwaysVisible(bool visible) {
				if (alwaysVisible_ == visible) {
					return;
				}
				alwaysVisible_ = visible;
				if (visible) {
					TouchReveal();
				}
				UpdateRevealAnimation(VisibleTarget());
				MarkContentChanged();
			}
			[[nodiscard]] bool AlwaysVisible() const { return alwaysVisible_; }
			// 当前是否应当可见（R38：溢出 && 有活动）。Render/命中都以它为准。
			[[nodiscard]] bool VisibleTarget() const {
				if (!Overflow()) {
					return false;
				}
				return alwaysVisible_ || hostHovered_ || focused_ || dragging_ || RevealActive();
			}
			[[nodiscard]] ::ui::Connection OnScroll(std::function<void(float)> callback) {
				return onScroll_.Connect(std::move(callback));
			}

			// ---- 组件接口 ----
			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return false; }
			bool SupportsCachedRendering() const override { return false; }
			bool WantsFrameTick() const override {
				// R48：只有"还在动的动画 / 拖动"才允许每帧出帧。
				// 旧实现把 RevealActive() 与 RevealOpacity()>0.01f 无条件算进来：
				// 指针停在宿主上（hostHovered_ 常真）或条只是"可见但静止"时，
				// 每帧都会命中这里 → 内容层整张卡片按 #5 重录，静止窗口 60fps 空转。
				if (IsAnimating() || dragging_) {
					return true;
				}
				// 还会自己淡出的条（滚轮/键盘 reveal、结束后 800ms 保持）要继续跑到
				// 淡出完成；被 hover/焦点/alwaysVisible 钉住的条不淡出，静止后停帧。
				return RevealOpacity() > 0.01f && !RevealPinned();
			}
			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				// R33/R36：预留带内命中滚动条 → 尺寸光标；band 外恢复箭头。
				if (!HitBar(LocalPoint(point))) {
					return CursorKind::Arrow;
				}
				return options_.vertical ? CursorKind::SizeWE : CursorKind::SizeNS;
			}

			void Render(ID2D1DeviceContext* context) override {
				// R36：绑定 ScrollBar Lane 后，内容层**不再画条**——条只在 Lane 的
				// swapchain 里画（RenderInLane），内容层的 rebuilds/静态段不受条动画影响。
				if (lane_ != nullptr) {
					++laneSuppressedDraws_;
					return;
				}
				RenderInLane(context);
			}

			// R36：ScrollBar Lane 专用绘制入口。内容和 Render 完全一样，只是不经内容层。
			void RenderInLane(ID2D1DeviceContext* context) {
				++laneDraws_;
				if (context == nullptr || content_ == nullptr) {
					return;
				}
				// R38：自动隐藏——溢出但闲置时 opacity=0；只有活动（hover/滚轮/拖动/焦点）才淡入。
				const bool revealWanted = VisibleTarget();
				UpdateRevealAnimation(revealWanted);
				const float opacity = RevealOpacity();
				if (opacity <= 0.01f) {
					return;
				}
				// R41/R42/R43：绘制只走原始实现 RenderStandardScrollbar/DrawRadixScrollbar；
				// 几何与 ScrollbarState 一致（宽 8、inset 10、edgePadding 2、minThumb 24）；
				// 颜色 thumb=primary、track=background（light/dark 同一映射）。
				ScrollbarState state{ options_.vertical ? ScrollOrientation::Vertical : ScrollOrientation::Horizontal };
				state.viewport = bounds_;
				state.contentExtent = content_->ContentHeight();
				state.offset = content_->ScrollY();
				state.inset = kScrollbarInset;
				state.edgePadding = kScrollbarEdgePadding;
				state.baseThickness = kScrollbarThickness;
				state.hoverThickness = kScrollbarHoverThickness;
				state.minThumbExtent = kScrollbarMinThumb;
				state.hovered = hovered_ || hostHovered_;
				state.dragging = dragging_;
				const auto& active = ::fusion::ui::detail::ActiveThemeTokens();
				const D2D1_COLOR_F thumb = ::fusion::ui::detail::ThemeRoleColor(active, ::fusion::ui::detail::ThemeColorRole::Primary);
				const D2D1_COLOR_F track = ::fusion::ui::detail::ThemeRoleColor(active, ::fusion::ui::detail::ThemeColorRole::Background);
				RenderStandardScrollbar(context, state, thumb, track, opacity);
			}

			void OnHover(bool hovered) override {
				// 自检钩子：ComboBox 的 CursorAt 每帧按真实指针重算 hover；钉住后忽略
				// 外部 false，避免无鼠标注入时 hover 动画被下一帧覆盖。
				if (hoverPinned_ && !hovered) {
					return;
				}
				UIComponent::OnHover(hovered);
				hovered_ = hovered;
				if (hovered) {
					TouchReveal();
				}
				UpdateHoverAnimation(hovered ? 1.0f : 0.0f);
				UpdateRevealAnimation(VisibleTarget());
				MarkContentChangedFrom("ScrollBar.OnHover");
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				if (content_ == nullptr || !Overflow()) {
					return;
				}
				const D2D1_POINT_2F local = LocalPoint(point);
				if (!HitBar(local)) {
					return;
				}
				UIComponent::OnPointerDown(point);
				TouchReveal();
				const D2D1_RECT_F thumb = ThumbRect();
				const float axis = Axis(local);
				const float thumbStart = options_.vertical ? thumb.top : thumb.left;
				if (axis >= thumbStart - 2.0f && axis <= (options_.vertical ? thumb.bottom : thumb.right) + 2.0f) {
					// R34：记抓取偏移，拖动时用"指针绝对位置 − 抓取偏移"定位 thumb。
					dragging_ = true;
					dragOffset_ = axis - thumbStart;
					hovered_ = true;
					return;
				}
				// 点轨道：Shift+点跳转，否则翻一页（步长 = viewport 高度/宽度）。
				const D2D1_RECT_F track = TrackRect();
				if (shiftHeld_) {
					const float start = options_.vertical ? track.top : track.left;
					const float ratio = (axis - start) / TrackLength();
					ScrollTo(ratio);
				}
				else {
					content_->OnScrollbarPage(axis < thumbStart ? -1 : 1);
					TouchReveal();
					onScroll_.Emit(Normalized());
					MarkContentChanged();
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				const D2D1_POINT_2F local = LocalPoint(point);
				if (dragging_ && content_ != nullptr) {
					TouchReveal();
					const float travel = ThumbTravel();
					if (travel > 1.0f) {
						const D2D1_RECT_F track = TrackRect();
						const float start = options_.vertical ? track.top : track.left;
						const float desired = Axis(local) - dragOffset_;
						const float ratio = (std::clamp)((desired - start) / travel, 0.0f, 1.0f);
						content_->SetScrollY(ratio * MaxScroll());
						onScroll_.Emit(Normalized());
					}
					MarkContentChanged();
					return;
				}
				const bool inside = HitBar(local);
				if (inside != hovered_) {
					hovered_ = inside;
					UpdateHoverAnimation(inside ? 1.0f : 0.0f);
					MarkContentChanged();
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				dragging_ = false;
				UIComponent::OnPointerUp(point);
			}

			// 内容滚轮/键盘滚了以后，滚动条延长显示并同步（R24 双向同步）。
			void ContentScrolled() {
				TouchReveal();
				MarkContentChanged();
			}

			void SetShiftHeld(bool held) { shiftHeld_ = held; }

			void OnAttachAnimations() override {
				// 槽在构造期已注册；这里只需要保证被宿主收养后仍然可用。
			}

			// ---- 观测（scrollbar_<control>.txt）----
			[[nodiscard]] bool VisibleForTest() const { return Overflow() && RevealOpacity() > 0.02f; }
			[[nodiscard]] float ThumbLengthForTest() const { return ThumbLength(); }
			[[nodiscard]] float TrackLengthForTest() const { return TrackLength(); }
			[[nodiscard]] float OpacityForTest() const { return RevealOpacity(); }
			[[nodiscard]] bool DraggingForTest() const { return dragging_; }
			[[nodiscard]] bool HoveredForTest() const { return hovered_; }
			[[nodiscard]] float WidthForTest() const { return EffectiveWidth(); }
			[[nodiscard]] float MaxScrollForTest() const { return MaxScroll(); }
			[[nodiscard]] float NormalizedForTest() const { return Normalized(); }
			[[nodiscard]] float ThumbOpacityForTest() const {
				// R41：0.62 / hover 0.74 / drag 0.84（与 DrawRadixScrollbar 对齐）。
				if (dragging_) {
					return 0.84f;
				}
				return 0.62f + 0.12f * HoverProgress();
			}
			// R38 取证：保持窗口是否仍打开（800ms）、当前是否应可见。
			[[nodiscard]] bool RevealHoldActiveForTest() const { return RevealActive(); }
			[[nodiscard]] bool HostHoveredForTest() const { return hostHovered_; }
			[[nodiscard]] float ThicknessForTest() const { return EffectiveWidth(); }
			// 验收夹具：把条强制拉回闲置（真实鼠标停在控件上时的外部干扰），只用于自检。
			void ForceIdleForTest() {
				hostHovered_ = false;
				focused_ = false;
				dragging_ = false;
				hovered_ = false;
				revealUntil_ = {};
				AnimateSlot(L"scrollbarReveal", 0.0f, 0.001);
				MarkContentChanged();
			}
			// 验收夹具：忽略宿主 hover（不移动真实鼠标也能测"闲置/淡出"）。
			void SetHostHoverIgnoredForTest(bool ignored) { hostHoverIgnored_ = ignored; }
			// 验收夹具：钉住 hover 状态（ComboBox 的 CursorAt 会按真实指针覆盖）。
			void SetHoverPinnedForTest(bool pinned, bool hovered) {
				hoverPinned_ = pinned;
				if (pinned) {
					OnHover(hovered);
				}
			}

		private:
			[[nodiscard]] float Axis(D2D1_POINT_2F local) const {
				return options_.vertical ? local.y : local.x;
			}
			[[nodiscard]] float MaxScroll() const {
				if (content_ == nullptr) {
					return 0.0f;
				}
				return (std::max)(0.0f, content_->ContentHeight() - content_->ViewportHeight());
			}
			[[nodiscard]] bool RevealActive() const {
				return revealUntil_ > std::chrono::steady_clock::now();
			}
			// 条处于"本来就该一直可见"的钉住状态：指针在宿主上、焦点在宿主里、
			// 或显式常驻。这些状态下 reveal 完成后不会再淡出，不需要每帧 tick。
			[[nodiscard]] bool RevealPinned() const {
				return alwaysVisible_ || hostHovered_ || focused_;
			}
			void UpdateRevealAnimation(bool visible) {
				const float target = visible ? 1.0f : 0.0f;
				if (std::fabs(AnimationSlotValue(L"scrollbarReveal", 0.0f) - target) < 0.001f) {
					return;
				}
				// R23：淡入 150ms / 淡出 200ms。
				AnimateSlot(L"scrollbarReveal", target, visible ? 0.15 : 0.20);
			}
			void UpdateHoverAnimation(float target) {
				if (std::fabs(HoverProgress() - target) < 0.001f) {
					return;
				}
				AnimateSlot(L"scrollbarHover", target, 0.09);
			}

			struct OwnedStorage {
				OwnedStorage() = default;
				explicit OwnedStorage(Options initial) : options(std::move(initial)) {}
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			ScrollableContent* content_ = nullptr;
			// R36：所属 ScrollBar Lane（非拥有；Lane 先于条销毁）。
			ScrollBarLane* lane_ = nullptr;
			int laneDraws_ = 0;
			int laneSuppressedDraws_ = 0;
			bool hovered_ = false;
			bool dragging_ = false;
			bool shiftHeld_ = false;
			// R38：宿主指针/焦点/显式常驻（默认全部 false = 自动隐藏）。
			bool hostHovered_ = false;
			bool focused_ = false;
			bool alwaysVisible_ = false;
			bool hostHoverIgnored_ = false;
			bool hoverPinned_ = false;
			float dragOffset_ = 0.0f;
			std::chrono::steady_clock::time_point revealUntil_{};
			::ui::Signal<float> onScroll_;
		};

		// 旧名兼容（R39 迁移期）：实现只有 ScrollBar 这一个类。
		using UnifiedScrollBar = ScrollBar;

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_SCROLL_BAR_HPP
