#ifndef FUSION_UI_COMPONENTS_PRIMITIVES_CHIP_STRIP_HPP
#define FUSION_UI_COMPONENTS_PRIMITIVES_CHIP_STRIP_HPP

// ChipStrip：横向胶囊标签串。
//
// R24/R38：横向滚动条唯一实现在 `ui::ScrollBar`（自动隐藏：hover/滚轮/拖动/焦点才淡入）；
// 内容给条预留 10 DIP（R35），不再自绘/自算 thumb。

#include "fusion/ui/components/data/list_box.hpp"
#include "fusion/ui/components/data/scroll_bar.hpp"
#include "fusion/ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class ChipStrip final : public UIComponent, public ScrollableContent {
		public:
			// ---- 三件套（R62 / 阶段 3）----
			//  芯片内容与配色是**构造期**定下的（改造前也没有运行期属性），
			//  所以 Options 只为"声明 + Add"服务，组件按值取用。
			struct Options {
				std::wstring label;
				std::vector<std::wstring> items;
				D2D1_COLOR_F surfaceColor{};
				D2D1_COLOR_F accentColor{};
				D2D1_COLOR_F outlineColor{};
				D2D1_COLOR_F textColor{};
				Size width{};    // R62 一等尺寸（Add 时消费）
				Size height{};
			};

			struct Slots {};
			struct Events {};

			static constexpr bool kAcceptsChildren = false;

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			ChipStrip(std::wstring label, ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format, ComPtr<IDWriteTextFormat> captionFormat,
				const D2D1_COLOR_F& surfaceColor, const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& textColor,
				std::vector<std::wstring> items)
				: storage_(std::in_place),
				  options_(storage_->options),
				  dwriteFactory_(std::move(dwriteFactory)) {
				options_.label = std::move(label);
				options_.items = std::move(items);
				label_ = options_.label;
				items_ = options_.items;
				InitializeLook(std::move(format), std::move(captionFormat),
					surfaceColor, accentColor, outlineColor, textColor);
			}

			template <class Context>
			ChipStrip(Options& options, Slots&, Events&, const Context& context)
				: options_(options), dwriteFactory_(context.dwriteFactory) {
				label_ = options.label;
				items_ = options.items;
			}

		public:
			// 框架引导：两个 format 与主题色由 facade 注入（a == 0 → 用主题色）。
			void InitializeLook(ComPtr<IDWriteTextFormat> format, ComPtr<IDWriteTextFormat> captionFormat,
				const D2D1_COLOR_F& surfaceColor, const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& textColor) {
				format_ = std::move(format);
				captionFormat_ = std::move(captionFormat);
				const D2D1_COLOR_F surface = Pick(options_.surfaceColor, surfaceColor);
				const D2D1_COLOR_F accent = Pick(options_.accentColor, accentColor);
				const D2D1_COLOR_F outline = Pick(options_.outlineColor, outlineColor);
				const D2D1_COLOR_F text = Pick(options_.textColor, textColor);
				surfaceColor_ = surface;
				accentColor_ = accent;
				outlineColor_ = outline;
				textColor_ = text;
				labelStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(captionFormat_.Get(), text);
				});
				itemStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), text);
				});
				surface_ = SurfaceStyle::Uniform(1.0f, outline, 12.0f,
					EdgeInsets{ 8.0f, 8.0f, 8.0f, 8.0f });
				scrollbar_.Bind(this);
			}

		private:
			static D2D1_COLOR_F Pick(const D2D1_COLOR_F& override_, const D2D1_COLOR_F& fallback) {
				return override_.a > 0.0f ? override_ : fallback;
			}

		public:
			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }
			bool IsAnimating() const override { return UIComponent::IsAnimating() || scrollbar_.WantsHostFrameTick(); }
			bool WantsFrameTick() const override { return IsAnimating(); }

			void OnAttachAnimations() override {
				// 每个胶囊一个 0..1 的选中权重：切换时旧的淡出、新的淡入，
				// 只改底色 alpha，不动布局/尺寸，因此不会触发静态段重录。
				for (size_t index = 0; index < items_.size(); ++index) {
					RegisterAnimationSlot(SelectionKey(index), index == selectedIndex_ ? 1.0f : 0.0f);
				}
				scrollbar_.AttachAnimationSystem(animator_);
			}

			static std::wstring SelectionKey(size_t index) {
				return L"chipSelection" + std::to_wstring(index);
			}

			void Render(ID2D1DeviceContext* context) override {
				DrawStyledText(context, dwriteFactory_.Get(), captionFormat_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, labelStyleOverride_ ? labelStyle_->color : textColor_), label_, D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + 18.0f), labelStyleOverride_ ? &labelStyle_.Get() : nullptr);
				const D2D1_RECT_F surfaceBounds = D2D1::RectF(bounds_.left, bounds_.top + 22.0f, bounds_.right, bounds_.bottom);
				// 表面：填充 + 边框由 SurfaceStyle 驱动；焦点时描边 1→2、alpha 0.45→0.9。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, surfaceBounds, frame,
					PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				DrawSurfaceBorder(context, surfaceBounds,
					frame.Scaled(1.0f + FocusProgress(), 0.45f + 0.45f * FocusProgress()),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));
				// 胶囊轨道是 HitChip 的命中契约；内容裁剪视区由 SurfaceViewport 推导，
				// R35：出现横条时底部只扣 ReserveExtent（10 DIP）。
				D2D1_RECT_F contentViewport = SurfaceViewport(surfaceBounds, frame);
				if (NeedsScrollBar()) {
					contentViewport.bottom -= scrollbar_.ReserveExtent();
				}
				context->PushAxisAlignedClip(contentViewport, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				float x = surfaceBounds.left + 12.0f - scrollOffset_;
				const float laneHeight = (std::max)(1.0f, contentViewport.bottom - contentViewport.top);
				for (size_t index = 0; index < items_.size(); ++index) {
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), items_[index], itemStyleOverride_ ? &itemStyle_.Get() : nullptr);
					const float pillWidth = PillWidthFor(metrics.widthIncludingTrailingWhitespace);
					const float pillHeight = PillHeightFor(laneHeight, metrics.height);
					const float pillTop = contentViewport.top + (std::max)(0.0f, std::floor((laneHeight - pillHeight) * 0.5f));
					const D2D1_RECT_F pill = D2D1::RectF(x, pillTop, x + pillWidth, pillTop + pillHeight);
					const float textHeight = (std::max)(metrics.height, detail::kLineHeight);
					const float textTop = pill.top + (std::clamp)(std::floor(((pill.bottom - pill.top) - textHeight) * 0.5f), 0.0f, (std::max)(0.0f, (pill.bottom - pill.top) - textHeight));
					const D2D1_RECT_F textRect = D2D1::RectF(pill.left + 14.0f, textTop, pill.right - 14.0f, textTop + textHeight + 1.0f);
					const float selection = (std::clamp)(AnimationSlotValue(SelectionKey(index), index == selectedIndex_ ? 1.0f : 0.0f), 0.0f, 1.0f);
					context->FillRoundedRectangle(D2D1::RoundedRect(pill, 999.0f, 999.0f), PrepareSharedBrush(context, SharedBrushSlot::Secondary, accentColor_, 0.08f + 0.10f * selection));
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, itemStyleOverride_ ? itemStyle_->color : textColor_), items_[index], textRect, itemStyleOverride_ ? &itemStyle_.Get() : nullptr);
					x += pillWidth + 12.0f;
				}
				context->PopAxisAlignedClip();
				// R24：唯一滚动条实现（自动隐藏 + 横版 10DIP）。
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.Render(context);
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.SetHostHovered(true);
				const D2D1_POINT_2F local = LocalPoint(point);
				if (scrollbar_.VisibleForTest() && scrollbar_.HitBar(local)) {
					scrollbar_.OnPointerDown(point);
					CapturePointer(ActivePointerId());
					MarkCacheDirty();
					return;
				}
				const auto hit = HitChip(point);
				if (hit && selectedIndex_ != *hit) {
					selectedIndex_ = *hit;
					for (size_t index = 0; index < items_.size(); ++index) {
						AnimateSlot(SelectionKey(index), index == selectedIndex_ ? 1.0f : 0.0f, 0.16, 0.3, 0.3);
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
				const D2D1_POINT_2F local = LocalPoint(point);
				scrollbar_.OnHover(scrollbar_.VisibleForTest() && scrollbar_.HitBar(local));
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				scrollbar_.bounds = ScrollbarBounds();
				scrollbar_.OnPointerUp(point);
				ReleasePointer(ActivePointerId());
				UIComponent::OnPointerUp(point);
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				// R38：指针进入/离开宿主 ⇒ 滚动条淡入 / 800ms 后淡出。
				scrollbar_.SetHostHovered(hovered);
				if (!hovered && !scrollbar_.DraggingForTest()) {
					scrollbar_.OnHover(false);
				}
			}

			void OnFocus(bool focused) override {
				UIComponent::OnFocus(focused);
				scrollbar_.SetFocused(focused);
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				if (!ContainsPoint(point) || !NeedsScrollBar()) {
					return false;
				}
				const float previous = scrollOffset_;
				scrollOffset_ = (std::clamp)(scrollOffset_ + (delta > 0 ? -26.0f : 26.0f), 0.0f, MaxScrollOffset());
				const bool changed = !NearlyEqual(previous, scrollOffset_, 0.05f);
				if (changed) {
					MarkCacheDirty();
					scrollbar_.ContentScrolled();
				}
				return changed;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers&) override {
				const float previous = scrollOffset_;
				if (key == VK_LEFT) scrollOffset_ = (std::max)(0.0f, scrollOffset_ - 24.0f);
				if (key == VK_RIGHT) scrollOffset_ = (std::min)(MaxScrollOffset(), scrollOffset_ + 24.0f);
				if (!NearlyEqual(previous, scrollOffset_, 0.05f)) {
					MarkCacheDirty();
					scrollbar_.ContentScrolled();
				}
			}

			// ---- R24 ScrollableContent（横向：ContentHeight 表达"内容宽"）----
			[[nodiscard]] float ContentHeight() const override { return (std::max)(1.0f, ContentWidth()); }
			[[nodiscard]] float ViewportHeight() const override { return (std::max)(1.0f, bounds_.right - bounds_.left - 16.0f); }
			[[nodiscard]] float ScrollY() const override { return scrollOffset_; }
			void SetScrollY(float value) override {
				const float clamped = (std::clamp)(value, 0.0f, MaxScrollOffset());
				if (!NearlyEqual(clamped, scrollOffset_, 0.01f)) {
					scrollOffset_ = clamped;
					MarkCacheDirty();
				}
				scrollbar_.ContentScrolled();
			}
			void OnScrollbarPage(int direction) override {
				SetScrollY(scrollOffset_ + static_cast<float>(direction) * ViewportHeight());
			}
			void OnScrollbarReveal() override { scrollbar_.ContentScrolled(); }

			// ---- R24/R35 探针 ----
			[[nodiscard]] D2D1_RECT_F ScrollbarBounds() const {
				return D2D1::RectF(bounds_.left + 2.0f, bounds_.bottom - 12.0f, bounds_.right - 2.0f, bounds_.bottom);
			}
			[[nodiscard]] float ContentViewportWidthForTest() const { return bounds_.right - bounds_.left - 16.0f; }
			[[nodiscard]] UnifiedScrollBar& scrollbarForTest() { return scrollbar_; }

		private:
			bool NeedsScrollBar() const {
				return MaxScrollOffset() > 1.0f;
			}

			// 胶囊尺寸的唯一来源。Render / ContentWidth / HitChip 必须都走这里。
			static float PillWidthFor(float textWidth) {
				return (std::max)(68.0f, textWidth + 30.0f);
			}

			static float PillHeightFor(float laneHeight, float textHeight) {
				const float textLine = (std::max)(textHeight, detail::kLineHeight);
				const float ideal = (std::max)(24.0f, textLine + 10.0f);
				const float limit = (std::max)(1.0f, laneHeight - 16.0f);
				const float minimum = (std::min)(textLine + 2.0f, limit);
				return (std::max)(minimum, (std::min)(ideal, limit));
			}

			float ContentWidth() const {
				float total = 12.0f;
				for (const auto& item : items_) {
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), item, itemStyleOverride_ ? &itemStyle_.Get() : nullptr);
					total += PillWidthFor(metrics.widthIncludingTrailingWhitespace) + 12.0f;
				}
				return total;
			}

			float MaxScrollOffset() const {
				const float viewportWidth = (std::max)(1.0f, bounds_.right - bounds_.left - 16.0f);
				return (std::max)(0.0f, ContentWidth() - viewportWidth);
			}

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				auto* self = const_cast<ChipStrip*>(this);
				self->scrollbar_.bounds = self->ScrollbarBounds();
				self->scrollbar_.SetHostHovered(ContainsPoint(point));
				const D2D1_POINT_2F local = LocalPoint(point);
				const bool overBar = self->scrollbar_.VisibleForTest() && self->scrollbar_.HitBar(local);
				self->scrollbar_.OnHover(overBar);
				return overBar ? CursorKind::Arrow : CursorKind::Hand;
			}

			std::optional<size_t> HitChip(D2D1_POINT_2F point) const {
				const D2D1_RECT_F surfaceBounds = D2D1::RectF(bounds_.left, bounds_.top + 22.0f, bounds_.right, bounds_.bottom);
				D2D1_RECT_F viewport = SurfaceViewport(surfaceBounds, surface_);
				if (NeedsScrollBar()) {
					viewport.bottom -= scrollbar_.ReserveExtent();
				}
				const float laneHeight = (std::max)(1.0f, viewport.bottom - viewport.top);
				float x = surfaceBounds.left + 12.0f - scrollOffset_;
				for (size_t index = 0; index < items_.size(); ++index) {
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), items_[index], itemStyleOverride_ ? &itemStyle_.Get() : nullptr);
					const float pillWidth = PillWidthFor(metrics.widthIncludingTrailingWhitespace);
					const float pillHeight = PillHeightFor(laneHeight, metrics.height);
					const float pillTop = viewport.top + (std::max)(0.0f, std::floor((laneHeight - pillHeight) * 0.5f));
					const D2D1_RECT_F pill = D2D1::RectF(x, pillTop, x + pillWidth, pillTop + pillHeight);
					if (PointInRect(pill, point)) {
						return index;
					}
					x += pillWidth + 12.0f;
				}
				return std::nullopt;
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			std::wstring label_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ComPtr<IDWriteTextFormat> captionFormat_;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F accentColor_{};
			D2D1_COLOR_F outlineColor_{};
			D2D1_COLOR_F textColor_{};
			// 表面样式（外框/圆角/内边距）。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 12.0f,
				EdgeInsets{ 8.0f, 8.0f, 8.0f, 8.0f });
			TextStyleProperty labelStyle_;
			TextStyleProperty itemStyle_;
			bool labelStyleOverride_ = false;
			bool itemStyleOverride_ = false;
			std::vector<std::wstring> items_;
			float scrollOffset_ = 0.0f;
			size_t selectedIndex_ = 0;
			// R24/R38：横版统一滚动条（预留 10 DIP，不浮层覆盖）。
			UnifiedScrollBar scrollbar_{ UnifiedScrollBar::Options{ .vertical = false, .overlay = false } };

		public:
			// 逐边/逐角定制入口：外框边框不再硬编码（胶囊轨道布局不受影响）。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
		};


	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_PRIMITIVES_CHIP_STRIP_HPP
