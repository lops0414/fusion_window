#ifndef FUSION_UI_COMPONENTS_DATA_SCROLL_SURFACE_HPP
#define FUSION_UI_COMPONENTS_DATA_SCROLL_SURFACE_HPP

// ScrollSurface：裁剪 + 滚动 + 滚轮。
//
// R24：滚动条唯一实现是 `detail::UnifiedScrollBar`（滑块/轨道/拖动/翻页/淡入淡出/取色
// 全部由它负责），本控件只提供 `ScrollableContent` 量并转发指针。
// R35：默认给滚动条预留 10 DIP（内容不画到条底下）；`overlay=true` 才允许浮层覆盖内容。

#include "fusion/ui/components/data/scroll_bar.hpp"
// 兼容既有传递包含：image_frame.hpp 等旧控件历史上依赖本头带来旧 ScrollBar 声明。
// （ScrollSurface 自己已不用旧 ScrollBar，见下。）
#include "fusion/ui/components/data/scroll_bar.hpp"
#include "fusion/ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class ScrollSurface final : public UIComponent, public ScrollableContent {
		public:
			// ---- 三件套（R62 / 阶段 4）----
			struct Options {
				Property<float> contentHeight{ 0.0f };
				Property<float> scrollOffset{ 0.0f };
				Property<D2D1_COLOR_F> fillColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> outlineColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Size width{};
				Size height{};
			};

			struct Slots {};
			struct Events {};

			static constexpr bool kAcceptsChildren = true;

			template <class Context>
			ScrollSurface(Options& options, Slots&, Events&, const Context&)
				: options_(options),
				  fillColor_(options.fillColor),
				  outlineColor_(options.outlineColor),
				  contentHeight_(options.contentHeight),
				  scrollOffset_(options.scrollOffset),
				  contentHeight(options.contentHeight),
				  scrollOffset(options.scrollOffset) {
				WireProperties();
				SyncSurface();
				scrollbar_.Bind(this);
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			ScrollSurface(const D2D1_COLOR_F& fillColor, const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& accentColor, const D2D1_COLOR_F& mutedAccentColor)
				: storage_(std::in_place),
				  options_(storage_->options),
				  fillColor_(options_.fillColor),
				  outlineColor_(options_.outlineColor),
				  contentHeight_(options_.contentHeight),
				  scrollOffset_(options_.scrollOffset),
				  contentHeight(options_.contentHeight),
				  scrollOffset(options_.scrollOffset) {
				(void)accentColor;
				(void)mutedAccentColor;
				options_.fillColor.StoreSilently(fillColor);
				options_.outlineColor.StoreSilently(outlineColor);
				WireProperties();
				SyncSurface();
				scrollbar_.Bind(this);
			}

		public:
			void InitializeLook(const D2D1_COLOR_F& fillDefault, const D2D1_COLOR_F& outlineDefault) {
				if (options_.fillColor.Get().a <= 0.0f) {
					options_.fillColor.StoreSilently(fillDefault);
				}
				if (options_.outlineColor.Get().a <= 0.0f) {
					options_.outlineColor.StoreSilently(outlineDefault);
				}
				SyncSurface();
			}

		private:
			void SyncSurface() {
				surface_ = SurfaceStyle::Uniform(1.0f, options_.outlineColor.Get(), kCardRadius,
					EdgeInsets{ 2.0f, 2.0f, 2.0f, 2.0f });
			}

			void WireProperties() {
				fillColor_.AddOnDirty([this]() { MarkContentChangedFrom("ScrollSurface.fillColor"); });
				outlineColor_.AddOnDirty([this]() { MarkContentChangedFrom("ScrollSurface.outlineColor"); });
				contentHeight_.AddOnDirty([this]() { MarkCacheDirtyFrom("ScrollSurface.contentHeight"); });
				scrollOffset_.AddOnDirty([this]() { MarkCacheDirtyFrom("ScrollSurface.scrollOffset"); });
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;

		public:

			bool IsDynamic() const override { return true; }

			bool IsAnimating() const override {
				return UIComponent::IsAnimating() || scrollbar_.WantsHostFrameTick()
					|| horizontalBar_.WantsHostFrameTick();
			}

			bool WantsFrameTick() const override { return IsAnimating(); }

			void OnAttachAnimations() override {
				scrollbar_.AttachAnimationSystem(animator_);
				horizontalBar_.AttachAnimationSystem(animator_);
			}

			// 横条绑定（适配器把 ScrollY 映射到容器的 scrollOffsetX；纵向契约不变）。
			void BindHorizontal(ScrollableContent* content) {
				horizontalContent_ = content;
				horizontalBar_.Bind(content);
			}

			[[nodiscard]] detail::ScrollBar& VerticalBar() { return scrollbar_; }
			[[nodiscard]] detail::ScrollBar& HorizontalBar() { return horizontalBar_; }
			[[nodiscard]] bool HorizontalOverflow() const { return horizontalBar_.Overflow(); }
			[[nodiscard]] D2D1_RECT_F HorizontalScrollbarBounds() const {
				// R43：横条贴宿主下边缘（track 下缩 edgePadding=2、宽 8）。
				return D2D1::RectF(bounds_.left, bounds_.bottom - 13.0f, bounds_.right, bounds_.bottom);
			}

			void RefreshContentMetrics(float contentHeight) {
				const float clamped = (std::max)(contentHeight, 0.0f);
				// R48：内容高度没变（含布局测量的亚像素抖动）就不要走 ContentScrolled/MarkCacheDirty——
				// 那会每次布局都重置滚动条 reveal（800ms 保持）并标脏，卡片于是每帧都是脏的。
				// 1px 容差：布局在"留/不留滚动条"边界附近会来回测出差 0.x px 的高度，
				// 用 0.05 容差时它会每帧翻转一次，把 60fps 空转伪装成"有动画"。
				if (NearlyEqual(contentHeight_, clamped, 1.0f)) {
					return;
				}
				contentHeight_ = clamped;
				// 内容高度变了：保持滚动位置合法，并让条在 800ms 内保持可见（R24）。
				ApplyScrollOffset(scrollOffset_);
				MarkCacheDirtyFrom("ScrollSurface.RefreshContentMetrics");
			}

			float ScrollOffset() const {
				return scrollOffset_;
			}

			void ApplyScrollOffset(float offset) {
				const float clamped = (std::clamp)(offset, 0.0f, MaxScrollOffset());
				// R48：偏移没变就是一次空滚（布局/属性回写很常见）。这里必须早返回：
				// 无条件 ContentScrolled() 会每帧 TouchReveal → 滚动条永远在淡入 →
				// ScrollSurface::WantsFrameTick 恒真 → 静止时每帧重录卡片（detail=card#5）。
				if (NearlyEqual(scrollOffset_, clamped, 0.05f)) {
					return;
				}
				scrollOffset_ = clamped;
				scrollbar_.ContentScrolled();
				MarkCacheDirtyFrom("ScrollSurface.ApplyScrollOffset");
			}

			float MaxScrollOffset() const {
				return (std::max)(0.0f, contentHeight_ - ViewportHeight());
			}

			bool NeedsVerticalScrollBar() const {
				return contentHeight_ > ViewportHeight() + 0.5f;
			}

			// R35：默认预留条宽 10；overlay=true 时浮层不挤压。
			D2D1_RECT_F ContentClipBounds() const {
				return LayoutBounds(ShouldReserveVerticalScrollBar());
			}

			bool ShouldReserveVerticalScrollBar() const {
				return !overlay_ && NeedsVerticalScrollBar();
			}

			D2D1_RECT_F LayoutBounds(bool reserveScrollbar) const {
				auto clip = BaseContentClipBounds();
				if (reserveScrollbar) {
					clip.right = (std::max)(clip.left + 1.0f, clip.right - scrollbar_.ReserveExtent());
				}
				return clip;
			}

			bool ContainsContent(D2D1_POINT_2F point) const {
				return PointInRect(ContentClipBounds(), point);
			}

			// 兼容 host 的卡片滚动分流入口（R35：预留带内优先给 ScrollBar）。
			bool HitScrollBar(D2D1_POINT_2F point) const {
				auto* self = const_cast<ScrollSurface*>(this);
				self->scrollbar_.bounds = ScrollbarBounds();
				return self->scrollbar_.VisibleForTest() && self->scrollbar_.HitBar(point);
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!visible_) {
					return;
				}
				// 表面：填充 + 边框由 SurfaceStyle 驱动。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, bounds_, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, fillColor_));
				DrawSurfaceBorder(context, bounds_, frame,
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));
				// R24：唯一滚动条实现（竖+横各一个实例，同一 ScrollBar 类）。
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.Render(context);
				if (horizontalContent_ != nullptr) {
					horizontalBar_.bounds = HorizontalScrollbarBounds();
					horizontalBar_.Render(context);
				}
			}

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				auto* self = const_cast<ScrollSurface*>(this);
				const D2D1_POINT_2F local = LocalPoint(point);
				self->scrollbar_.bounds = self->ScrollbarBounds();
				self->scrollbar_.SetHostHovered(ContainsPoint(point));
				self->scrollbar_.OnHover(self->scrollbar_.VisibleForTest() && self->scrollbar_.HitBar(local));
				if (self->scrollbar_.VisibleForTest() && self->scrollbar_.HitBar(local)) {
					return CursorKind::SizeWE;
				}
				if (self->horizontalContent_ != nullptr) {
					self->horizontalBar_.bounds = self->HorizontalScrollbarBounds();
					self->horizontalBar_.SetHostHovered(ContainsPoint(point));
					self->horizontalBar_.OnHover(self->horizontalBar_.VisibleForTest() && self->horizontalBar_.HitBar(local));
					if (self->horizontalBar_.VisibleForTest() && self->horizontalBar_.HitBar(local)) {
						return CursorKind::SizeNS;
					}
				}
				return CursorKind::Arrow;
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				// R38：指针进入/离开宿主 ⇒ 滚动条淡入 / 800ms 后淡出。
				scrollbar_.SetHostHovered(hovered);
				horizontalBar_.SetHostHovered(hovered);
				if (!hovered && !scrollbar_.DraggingForTest()) {
					scrollbar_.OnHover(false);
				}
				if (!hovered && !horizontalBar_.DraggingForTest()) {
					horizontalBar_.OnHover(false);
				}
			}

			// 宿主鼠标移动只把 hover 派给最上层命中控件；内容控件不是滚动视口本身，
			// 宿主会沿 Parent()（= 最近滚动视口）补发一次，这里据此驱动滚动条淡入（R38）。
			void OnPointerHover(D2D1_POINT_2F point) override {
				(void)CursorAt(point);
			}

			void OnFocus(bool focused) override {
				UIComponent::OnFocus(focused);
				scrollbar_.SetFocused(focused);
				horizontalBar_.SetFocused(focused);
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.SetHostHovered(true);
				const D2D1_POINT_2F local = LocalPoint(point);
				// R24：overlay=true 时轨道区穿透到内容（只有 滑块 可拖）；默认（预留条宽）轨道可翻页。
				const bool overBar = scrollbar_.VisibleForTest() && scrollbar_.HitBar(local);
				if (overBar && (scrollbar_.HitThumb(local) || !overlay_)) {
					UIComponent::OnPointerDown(point);
					scrollbar_.OnPointerDown(point);
					CapturePointer(ActivePointerId());
					return;
				}
				if (horizontalContent_ != nullptr) {
					horizontalBar_.bounds = HorizontalScrollbarBounds();
					horizontalBar_.SetHostHovered(true);
					const bool overHBar = horizontalBar_.VisibleForTest() && horizontalBar_.HitBar(local);
					if (overHBar && (horizontalBar_.HitThumb(local) || !overlay_)) {
						UIComponent::OnPointerDown(point);
						horizontalBar_.OnPointerDown(point);
						CapturePointer(ActivePointerId());
					}
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.SetHostHovered(ContainsPoint(point));
				if (scrollbar_.DraggingForTest()) {
					scrollbar_.OnPointerMove(point);
					MarkCacheDirty();
					return;
				}
				if (horizontalContent_ != nullptr) {
					horizontalBar_.bounds = HorizontalScrollbarBounds();
					horizontalBar_.SetHostHovered(ContainsPoint(point));
					if (horizontalBar_.DraggingForTest()) {
						horizontalBar_.OnPointerMove(point);
						MarkCacheDirty();
						return;
					}
					const D2D1_POINT_2F local = LocalPoint(point);
					horizontalBar_.OnHover(horizontalBar_.VisibleForTest() && horizontalBar_.HitBar(local));
				}
				const D2D1_POINT_2F local = LocalPoint(point);
				scrollbar_.OnHover(scrollbar_.VisibleForTest() && scrollbar_.HitBar(local));
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.OnPointerUp(point);
				if (horizontalContent_ != nullptr) {
					horizontalBar_.bounds = HorizontalScrollbarBounds();
					horizontalBar_.OnPointerUp(point);
				}
				ReleasePointer(ActivePointerId());
				UIComponent::OnPointerUp(point);
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!NeedsVerticalScrollBar() || !ContainsContent(point)) {
					return false;
				}
				const float previousOffset = scrollOffset_;
				ApplyScrollOffset(scrollOffset_ + (delta > 0 ? -36.0f : 36.0f));
				return !NearlyEqual(previousOffset, scrollOffset_, 0.05f);
			}

		public:
			Property<float>& contentHeight;   // = options_.contentHeight
			Property<float>& scrollOffset;    // = options_.scrollOffset

			// ---- R24 ScrollableContent ----
			[[nodiscard]] float ContentHeight() const override { return contentHeight_; }
			[[nodiscard]] float ViewportHeight() const override {
				const D2D1_RECT_F clip = BaseContentClipBounds();
				return (std::max)(1.0f, clip.bottom - clip.top);
			}
			[[nodiscard]] float ScrollY() const override { return scrollOffset_; }
			void SetScrollY(float value) override { ApplyScrollOffset(value); }
			void OnScrollbarPage(int direction) override {
				ApplyScrollOffset(scrollOffset_ + static_cast<float>(direction) * ViewportHeight());
			}
			void OnScrollbarReveal() override { scrollbar_.ContentScrolled(); }

			// ---- R24 探针 ----
			[[nodiscard]] bool ScrollbarOverlay() const { return overlay_; }
			void SetScrollbarOverlay(bool overlay) {
				if (overlay_ == overlay) {
					return;
				}
				overlay_ = overlay;
				MarkContentChanged();
			}
			[[nodiscard]] D2D1_RECT_F ScrollbarBounds() const {
				// R43：条带放在宿主右边缘（track 右缩进 edgePadding=2、宽 8）。
				return D2D1::RectF(bounds_.right - 13.0f, bounds_.top, bounds_.right, bounds_.bottom);
			}
			[[nodiscard]] float ContentWidthForTest() const {
				const D2D1_RECT_F clip = ContentClipBounds();
				return clip.right - clip.left;
			}
			[[nodiscard]] UnifiedScrollBar& scrollbarForTest() { return scrollbar_; }

		protected:
			HRESULT CreateHitGeometry(ID2D1Factory1* factory, ID2D1Geometry** geometry) const override {
				if (!factory || !geometry) {
					return E_INVALIDARG;
				}
				// 命中几何跟随表面圆角（默认 kCardRadius，与旧硬编码一致）；
				// 四角不一致时 FillSurface 会退化成矩形，这里同样用 0 半径保持一致。
				const float radius = surface_.radius.Uniform() ? surface_.radius.topLeft : 0.0f;
				return factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(bounds_, radius, radius), reinterpret_cast<ID2D1RoundedRectangleGeometry**>(geometry));
			}

		private:
			// 内容裁剪仍是固定 2px 内缩：画廊等外部按 ContentClipBounds 摆放内容，
			// 滚动条视口与命中测试也共用它，所以不随 SurfaceStyle 变化（只迁移了绘制）。
			D2D1_RECT_F BaseContentClipBounds() const {
				return D2D1::RectF(bounds_.left + contentClipInset_, bounds_.top + contentClipInset_,
					bounds_.right - contentClipInset_, bounds_.bottom - contentClipInset_);
			}

			Property<D2D1_COLOR_F>& fillColor_;    // = options_.fillColor
			Property<D2D1_COLOR_F>& outlineColor_; // = options_.outlineColor
			// 表面样式（外框/圆角/内边距）。内容裁剪是固定 2px 布局契约，见 BaseContentClipBounds。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), kCardRadius,
				EdgeInsets{ 2.0f, 2.0f, 2.0f, 2.0f });
			Property<float>& contentHeight_;   // = options_.contentHeight
			Property<float>& scrollOffset_;    // = options_.scrollOffset
			bool overlay_ = false;   // R35：默认预留条宽
			UnifiedScrollBar scrollbar_{};
			// 横条：同一个 ScrollBar 实现的第二实例（vertical=false），绑定横向适配器。
			UnifiedScrollBar horizontalBar_{ detail::ScrollBar::Options{ .vertical = false, .overlay = false } };
			ScrollableContent* horizontalContent_ = nullptr;
			static constexpr float kScrollbarThickness = 10.0f;
			// 卡片壳（App 的 ShadowHost）把内容直接画在自己的卡片表面上时，
			// 不再需要 2px 的“壳内缩”，否则卡边会被裁掉。
			float contentClipInset_ = 2.0f;

		public:
			void SetContentClipInset(float inset) {
				contentClipInset_ = (std::max)(0.0f, inset);
				MarkContentChanged();
			}
			// 逐边/逐角定制入口：只影响外框绘制与命中几何；内容裁剪仍按固定 2px 契约。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};


	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_SCROLL_SURFACE_HPP
