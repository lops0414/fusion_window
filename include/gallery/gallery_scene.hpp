#ifndef FUSION_GALLERY_GALLERY_SCENE_HPP
#define FUSION_GALLERY_GALLERY_SCENE_HPP

// 控件画廊：左右两栏都用本库的控件搭出来（证明定制性），
// 17 个页面把全部控件都摆一遍（Home 页是总览，其余页按分类展开）。
//
//   gallery/main.cpp          入口 + 自检驱动
//   gallery/gallery_scene.hpp 场景（本文件）
//   platform/ui_window.hpp    可复用的窗口层
//   ui/api/native_ui.hpp          组件库聚合头
//
// M2-a：场景不再自己当宿主。窗口由 ui::App 创建、UiHost 由 App 拥有，
// 本类只是"往宿主里摆场景"的普通对象：GalleryScene(UiHost&)。
// 宿主虚函数（WarmupPending 等）不再被重写，预热改由
// platform::UiWindowHooks 的 warmup* 钩子驱动（接线见 src/gallery.cpp）。

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "gallery/catalog.hpp"
#include "fusion/ui/components/inputs/input_field.hpp"
#include "fusion/ui/components/overlays/popover.hpp"
#include "fusion/ui/components/primitives/label.hpp"
#include "fusion/ui/components/inputs/select.hpp"
#include "fusion/ui/theme/theme_color_map.hpp"
#include "fusion/ui/api/facades_overlay.hpp"
#include "fusion/ui/api/native_ui.hpp"

namespace gallery {

	namespace gd = fusion::ui::detail;
	namespace prims = fusion::ui::detail::prims;
	using Microsoft::WRL::ComPtr;
	using fusion::ui::UIComponent;
	using fusion::ui::SceneGraph;
	using fusion::ui::UiHost;
	using fusion::ui::HorizontalAlign;
	using fusion::ui::VerticalAlign;
	using fusion::ui::TextStyle;
	using fusion::ui::CursorKind;
	using fusion::ui::KeyModifiers;

	// R45：左栏分类树的持久化状态（HKCU\Software\FusionWindow\Gallery）。
	// expandedCategories = 分类 id 列表；selectedPage = 叶子 id（== 页面 id）。
	struct NavPersistState {
		std::vector<std::wstring> expandedCategories;
		std::wstring selectedPage;
		bool fromRegistry = false;
	};

	// R45 v3：右页标题行右上角的 ghost 主题按钮（32×32 / 圆角 8 / 无边框 / hover accent）。
	// 为什么不用左栏底部：左栏纵向堆叠到底部后会被窗口高度截断（本次 bug）。
	// 位置由 GalleryScene 每帧按"当前页标题行"锚定，不参与左栏布局。
	class ThemeIconButton final : public UIComponent {
	public:
		static constexpr float kSize = 32.0f;
		static constexpr float kRadius = 8.0f;
		static constexpr double kTooltipDelayMs = 400.0;

		ThemeIconButton(ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> iconFormat,
			std::function<void()> onActivate)
			: dwriteFactory_(std::move(dwriteFactory)),
			  iconFormat_(std::move(iconFormat)),
			  onActivate_(std::move(onActivate)) {
			zIndex = 50;   // 浮在右卡内容之上（Floating lane），但不进 Popup。
			bounds = D2D1::RectF(0.0f, 0.0f, kSize, kSize);
		}

		bool IsDynamic() const override { return true; }
		bool SupportsCachedRendering() const override { return false; }
		bool IsFocusable() const override { return true; }
		CursorKind Cursor() const override { return CursorKind::Hand; }

		void OnAttachAnimations() override {
			RegisterAnimationSlot(L"hover", 0.0f);
			RegisterAnimationSlot(L"focus", 0.0f);
			RegisterAnimationSlot(L"press", 0.0f);
			RegisterAnimationSlot(L"tooltip", 0.0f);
		}

		// R23：hover 100ms（motionHover），按压 70ms，聚焦 90ms。
		void OnHover(bool hovered) override {
			if (hovered_ == hovered) {
				return;
			}
			hovered_ = hovered;
			AnimateSlot(L"hover", hovered ? 1.0f : 0.0f, 0.10);
			hoverStartedAt_ = std::chrono::steady_clock::now();
			tooltipPending_ = hovered;
			if (!hovered) {
				tooltipPending_ = false;
				AnimateSlot(L"tooltip", 0.0f, 0.16);
			}
		}

		void OnFocus(bool focused) override {
			focused_ = focused;
			AnimateSlot(L"focus", focused ? 1.0f : 0.0f, 0.09);
		}

		void OnPointerDown(D2D1_POINT_2F point) override {
			UIComponent::OnPointerDown(point);
			AnimateSlot(L"press", 1.0f, 0.07);
		}

		void OnPointerUp(D2D1_POINT_2F point) override {
			const bool clicked = pressed_ && !ConsumeClickSuppression() && ContainsPoint(point);
			UIComponent::OnPointerUp(point);
			AnimateSlot(L"press", 0.0f, 0.07);
			if (clicked && onActivate_) {
				onActivate_();
			}
		}

		void OnKeyDown(WPARAM key, const KeyModifiers&) override {
			if ((key == VK_SPACE || key == VK_RETURN) && onActivate_) {
				onActivate_();
			}
		}

		bool WantsFrameTick() const override {
			// 400ms tooltip 延迟期间必须继续要帧，否则 pending 会被冻住。
			return tooltipPending_ || UIComponent::WantsFrameTick();
		}

		void Render(ID2D1DeviceContext* context) override {
			if (!context) {
				return;
			}
			const ::ui::ThemeTokens tokens = ::ui::detail::ActiveThemeTokens();
			const auto slot = [this](std::wstring_view key) {
				return (std::clamp)(AnimationSlotValue(key, 0.0f), 0.0f, 1.0f);
			};
			const float hover = slot(L"hover");
			const float press = slot(L"press");
			const float focus = slot(L"focus");
			// ghost：常态透明，hover 才出现 accent 底；无边框（shadcn ghost 语义）。
			if (hover > 0.001f || press > 0.001f) {
				prims::FillRounded(context, bounds_, kRadius, tokens.accent, 0.55f * hover + 0.35f * press);
			}
			if (focus > 0.001f && focused_) {
				prims::StrokeRounded(context, prims::Inset(bounds_, 1.0f, 1.0f), kRadius - 1.0f,
					tokens.ring, 0.85f * focus, 2.0f);
			}
			// 浅色显示月亮（点击切暗色）；暗色显示太阳。
			const wchar_t* glyph = dark_ ? L"\uE706" : L"\uE708";
			TextStyle style = gd::CaptureTextStyle(iconFormat_.Get(), tokens.foreground);
			style.horizontalAlign = HorizontalAlign::Center;
			style.verticalAlign = VerticalAlign::Center;
			prims::DrawText(context, dwriteFactory_.Get(), iconFormat_.Get(), bounds_, glyph, style);
			// hover 400ms 后 160ms 淡入 tooltip（气泡由 Popup lane 的 ThemeTooltip 画）。
			if (tooltipPending_) {
				const double elapsed = std::chrono::duration<double, std::milli>(
					std::chrono::steady_clock::now() - hoverStartedAt_).count();
				if (elapsed >= kTooltipDelayMs) {
					tooltipPending_ = false;
					AnimateSlot(L"tooltip", 1.0f, 0.16);
				}
			}
		}

		void SetDark(bool dark) { dark_ = dark; }
		[[nodiscard]] bool Dark() const { return dark_; }
		[[nodiscard]] float TooltipAlpha() const {
			return (std::clamp)(AnimationSlotValue(L"tooltip", 0.0f), 0.0f, 1.0f);
		}
		[[nodiscard]] const std::wstring& TooltipText() const { return tooltipText_; }
		[[nodiscard]] bool Ghost() const { return true; }   // 无边框 + 透明底 + hover accent

	private:
		ComPtr<IDWriteFactory> dwriteFactory_;
		ComPtr<IDWriteTextFormat> iconFormat_;
		std::function<void()> onActivate_;
		std::wstring tooltipText_ = L"切换主题";
		std::chrono::steady_clock::time_point hoverStartedAt_{};
		bool hovered_ = false;
		bool focused_ = false;
		bool dark_ = false;
		bool tooltipPending_ = false;
	};

	// 主题按钮的 Tooltip 气泡：独立组件放 Popup lane（R7：弹层最后画、不被卡片裁剪）。
	// 只画气泡，不参与命中（HitTest=false），显示进度由按钮的 tooltip 动画驱动。
	class ThemeTooltip final : public UIComponent {
	public:
		ThemeTooltip(ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> format)
			: dwriteFactory_(std::move(dwriteFactory)), format_(std::move(format)) {
			zIndex = 2001;
			bounds = D2D1::RectF(0.0f, 0.0f, 1.0f, 1.0f);
		}

		bool IsDynamic() const override { return true; }
		bool IsFocusable() const override { return false; }
		bool HitTest(ID2D1Factory1*, D2D1_POINT_2F) const override { return false; }
		CursorKind CursorAt(D2D1_POINT_2F) const override { return CursorKind::None; }

		void Attach(ThemeIconButton* button) { button_ = button; }

		void Render(ID2D1DeviceContext* context) override {
			if (!context || button_ == nullptr) {
				return;
			}
			const float alpha = button_->TooltipAlpha();
			if (alpha <= 0.001f) {
				return;
			}
			const ::ui::ThemeTokens tokens = ::ui::detail::ActiveThemeTokens();
			const std::wstring& text = button_->TooltipText();
			TextStyle style = gd::CaptureTextStyle(format_.Get(), tokens.primaryForeground);
			style.horizontalAlign = HorizontalAlign::Center;
			style.verticalAlign = VerticalAlign::Center;
			const float width = (std::max)(80.0f,
				prims::TextWidth(dwriteFactory_.Get(), format_.Get(), text) + 24.0f);
			const float height = 28.0f;
			const D2D1_RECT_F button = button_->Bounds();
			float top = button.top - height - 6.0f;
			if (top < 2.0f) {
				top = button.bottom + 6.0f;
			}
			const float left = (button.left + button.right) * 0.5f - width * 0.5f;
			const D2D1_RECT_F bubble = D2D1::RectF(left, top, left + width, top + height);
			prims::FillRounded(context, bubble, 6.0f, tokens.primary, alpha);
			TextStyle textStyle = style;
			textStyle.color = prims::WithAlpha(tokens.primaryForeground, alpha);
			prims::DrawText(context, dwriteFactory_.Get(), format_.Get(), bubble, text, textStyle);
		}

	private:
		ComPtr<IDWriteFactory> dwriteFactory_;
		ComPtr<IDWriteTextFormat> format_;
		ThemeIconButton* button_ = nullptr;
	};

	// R45 v3：主题 DropdownMenu。复用 OverlayBase 的 Popup lane / 焦点回弹 /
	// 点外部关闭 / Esc / 160ms 进出动画，只把内容换成 shadcn 菜单（h32 行、accent hover、
	// 当前项右侧 \uE73E check、R46 上下翻转）。
	class ThemeMenu final : public fusion::ui::detail::overlay::OverlayBase {
	public:
		static constexpr float kWidth = 240.0f;
		static constexpr float kRowHeight = 32.0f;
		static constexpr float kPadding = 4.0f;

		ThemeMenu(fusion::ui::detail::overlay::OverlayStyle style, ComPtr<IDWriteFactory> dwriteFactory,
			ComPtr<IDWriteTextFormat> iconFormat, std::vector<std::wstring> labels, int selected,
			std::function<void(int)> onPick)
			: OverlayBase(style),
			  dwriteFactory_(std::move(dwriteFactory)),
			  iconFormat_(std::move(iconFormat)),
			  labels_(std::move(labels)),
			  selected_(selected),
			  highlight_(selected),
			  onPick_(std::move(onPick)) {
			zIndex = 2000;
			bounds = D2D1::RectF(0.0f, 0.0f, 960.0f, 680.0f);
		}

		void SetAnchorRect(const D2D1_RECT_F& anchor) { anchor_ = anchor; }
		void SetSelected(int index) {
			selected_ = index;
			highlight_ = index;
		}
		[[nodiscard]] int Selected() const { return selected_; }
		[[nodiscard]] int ItemCount() const { return static_cast<int>(labels_.size()); }
		[[nodiscard]] int CheckCount() const {
			return selected_ >= 0 && selected_ < ItemCount() ? 1 : 0;
		}
		[[nodiscard]] bool MenuOpen() const { return IsOpen(); }
		[[nodiscard]] D2D1_RECT_F AnchorRect() const { return anchor_; }

		[[nodiscard]] D2D1_RECT_F ItemRect(int index) const {
			const D2D1_RECT_F surface = SurfaceRect();
			const float top = surface.top + kPadding + static_cast<float>(index) * kRowHeight;
			return D2D1::RectF(surface.left + 4.0f, top, surface.right - 4.0f, top + kRowHeight);
		}

		[[nodiscard]] D2D1_RECT_F SurfaceRect() const override {
			const float height = kPadding * 2.0f + kRowHeight * static_cast<float>(labels_.size());
			const float margin = 8.0f;
			const D2D1_RECT_F viewport = bounds_;
			// 右对齐锚点（按钮在标题行最右侧）；右缘越界再翻到锚点左侧 / 夹紧。
			float left = anchor_.right - kWidth;
			if (left < viewport.left + margin) {
				left = anchor_.left;
			}
			float top = anchor_.bottom + 4.0f;
			if (top + height > viewport.bottom - margin) {
				top = anchor_.top - 4.0f - height;   // R46：下方不够就往上弹
			}
			const float maxLeft = (std::max)(viewport.left + margin, viewport.right - margin - kWidth);
			const float maxTop = (std::max)(viewport.top + margin, viewport.bottom - margin - height);
			left = (std::clamp)(left, viewport.left + margin, maxLeft);
			top = (std::clamp)(top, viewport.top + margin, maxTop);
			return D2D1::RectF(left, top, left + kWidth, top + height);
		}

		// 自动模式内部合成点击（R44）：不动物理指针，直接走组件的指针路径。
		bool PickItem(int index) {
			if (index < 0 || index >= ItemCount()) {
				return false;
			}
			if (!IsOpen()) {
				Open();
			}
			const D2D1_POINT_2F point = Center(ItemRect(index));
			OnPointerDown(point);
			OnPointerUp(point);
			return Selected() == index && !IsOpen();
		}

	protected:
		void OnOpened() override {
			highlight_ = selected_;
			hovered_ = -1;
			pressed_ = -1;
			keyboardHighlight_ = false;
		}

		int FocusItemCount() const override { return ItemCount(); }
		int InitialFocusIndex() const override { return selected_; }
		void OnFocusIndexChanged() override { highlight_ = FocusIndex(); }

		void OnSurfaceDown(D2D1_POINT_2F point) override { pressed_ = ItemAt(point); }

		void OnSurfaceUp(D2D1_POINT_2F point) override {
			const int item = ItemAt(point);
			const int pressed = pressed_;
			pressed_ = -1;
			if (item >= 0 && item == pressed) {
				Activate(item);
			}
		}

		void OnSurfaceHover(D2D1_POINT_2F point) override {
			const int item = ItemAt(point);
			if (item == hovered_) {
				return;
			}
			hovered_ = item;
			RequestHoverState(item >= 0);
		}

		void OnOverlayKey(WPARAM key, const KeyModifiers&) override {
			if (key == VK_DOWN) {
				highlight_ = (highlight_ + 1) % ItemCount();
				keyboardHighlight_ = true;
			}
			else if (key == VK_UP) {
				highlight_ = (highlight_ + ItemCount() - 1) % ItemCount();
				keyboardHighlight_ = true;
			}
			else if (key == VK_RETURN && highlight_ >= 0 && highlight_ < ItemCount()) {
				Activate(highlight_);
			}
		}

		void DrawContent(ID2D1DeviceContext* context, const D2D1_RECT_F& surface, float alpha) override {
			const ::ui::ThemeTokens tokens = ::ui::detail::ActiveThemeTokens();
			// OverlayBase 的表面按构造期 tokens 画；主题切换后这里按当前 tokens 再覆盖一遍，
			// 保证暗色下菜单不会残留浅色面板（R19 运行期主题）。
			prims::FillRounded(context, surface, 8.0f, tokens.popover, alpha);
			prims::StrokeRounded(context, surface, 8.0f, tokens.border, alpha);
			const float hover = (std::clamp)(HoverAlpha(), 0.0f, 1.0f);
			TextStyle labelStyle = gd::CaptureTextStyle(style_.body.Get(), tokens.foreground);
			labelStyle.verticalAlign = VerticalAlign::Center;
			// 与 ui::Select 的候选行同源：h32、px8、圆角4、hover accent、选中右侧 check（primary）。
			TextStyle checkStyle = gd::CaptureTextStyle(iconFormat_.Get(), tokens.primary);
			checkStyle.horizontalAlign = HorizontalAlign::Center;
			checkStyle.verticalAlign = VerticalAlign::Center;
			for (int index = 0; index < ItemCount(); ++index) {
				const D2D1_RECT_F row = ItemRect(index);
				// Select 的选中行不铺底：只有指针 hover 的行才填 accent（0.9 × alpha）。
				if ((index == hovered_ && hover > 0.001f)
					|| (keyboardHighlight_ && Focused() && index == highlight_)) {
					const float fillAlpha = alpha * 0.9f * (index == hovered_ ? hover : 1.0f);
					const D2D1_RECT_F fill = D2D1::RectF(row.left + 1.0f, row.top + 1.0f,
						row.right - 1.0f, row.bottom - 1.0f);
					prims::FillRounded(context, fill, 4.0f, tokens.accent, fillAlpha);
				}
				const D2D1_RECT_F textRect = D2D1::RectF(row.left + 8.0f, row.top, row.right - 28.0f, row.bottom);
				prims::DrawText(context, dwriteFactory_.Get(), style_.body.Get(), textRect, labels_[static_cast<size_t>(index)], labelStyle);
				if (index == selected_) {
					const D2D1_RECT_F checkRect = D2D1::RectF(row.right - 28.0f, row.top, row.right - 8.0f, row.bottom);
					prims::DrawText(context, dwriteFactory_.Get(), iconFormat_.Get(), checkRect, L"\uE73E", checkStyle);
				}
			}
		}

	private:
		static D2D1_POINT_2F Center(const D2D1_RECT_F& rect) {
			return D2D1::Point2F((rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f);
		}

		int ItemAt(D2D1_POINT_2F point) const {
			for (int index = 0; index < ItemCount(); ++index) {
				if (prims::HitRect(ItemRect(index), point)) {
					return index;
				}
			}
			return -1;
		}

		void Activate(int index) {
			if (index < 0 || index >= ItemCount()) {
				return;
			}
			selected_ = index;
			highlight_ = index;
			if (onPick_) {
				onPick_(index);
			}
			Close();
		}

		ComPtr<IDWriteFactory> dwriteFactory_;
		ComPtr<IDWriteTextFormat> iconFormat_;
		std::vector<std::wstring> labels_;
		std::function<void(int)> onPick_;
		D2D1_RECT_F anchor_{};
		int selected_ = 0;
		int highlight_ = 0;
		int hovered_ = -1;
		int pressed_ = -1;
		bool keyboardHighlight_ = false;
	};

	// R45 #8：左右两栏之间唯一的 1px 竖分隔线。
	// 它必须是场景图里真实存在的元素（不是画在卡片/别的控件里的装饰线），
	// 并且 `zIndex = 0`：命中索引只收 zIndex > 0 的控件，所以这条线
	// 不参与命中、也不会随 hover 变粗（R45：两栏都不许再出现卡片边框）。
	class SplitDivider final : public UIComponent {
	public:
		SplitDivider(const D2D1_COLOR_F& color, HWND) : color_(color) {
			// zIndex = 0 同时满足"只是分隔线，不是可交互控件"。
			zIndex = 0;
		}

		bool IsDynamic() const override {
			// 分隔线画在两张卡片之后（动态层），静态层不会把线盖住。
			return true;
		}

		void Render(ID2D1DeviceContext* context) override {
			if (!Visible() || context == nullptr) {
				return;
			}
			// R45 #8：宽 1 **物理**像素——200% DPI 下把左右边界对到设备像素网格，
			// 避免一条 1DIP 的线横跨两列设备像素、发虚成 2px。
			float dpiX = 96.0f;
			float dpiY = 96.0f;
			context->GetDpi(&dpiX, &dpiY);
			const float scale = (dpiX > 0.0f ? dpiX : 96.0f) / 96.0f;
			const float leftPx = std::round(bounds_.left * scale);
			const D2D1_RECT_F line = D2D1::RectF(leftPx / scale, bounds_.top,
				(leftPx + 1.0f) / scale, bounds_.bottom);
			ID2D1SolidColorBrush* brush = gd::PrepareSharedBrush(context, gd::SharedBrushSlot::Primary, color_);
			if (brush != nullptr) {
				context->FillRectangle(line, brush);
			}
		}

		[[nodiscard]] float PhysicalWidth() const {
			// 绘制时始终只覆盖 1 个设备像素（R45 #8）。
			return 1.0f;
		}

	private:
		D2D1_COLOR_F color_;
	};

	class GalleryScene {
	public:
		// 宿主由 App 拥有；工厂从宿主同一份 GraphicsContext 来（D2D 对象必须
		// 与设备上下文同源，否则 EndDraw 会返回 D2DERR_WRONG_FACTORY）。
		// requestRedraw：facade 的属性写之后叫醒渲染线程（任意线程可调）；为空时
		// 只在场景自身请求帧的路径上生效。
		GalleryScene(fusion::ui::UiHost& host, ComPtr<ID2D1Factory1> d2dFactory, ComPtr<IDWriteFactory> dwriteFactory,
			std::function<void()> requestRedraw = {}, NavPersistState navState = {},
			std::function<void(const NavPersistState&)> persistNav = {}, HWND hwnd = nullptr)
			: host_(host),
			  dwriteFactory_(std::move(dwriteFactory)),
			  d2dFactory_(std::move(d2dFactory)),
			  requestRedraw_(std::move(requestRedraw)),
			  navState_(std::move(navState)),
			  persistNav_(std::move(persistNav)),
			  hwnd_(hwnd) {
			CreateFormats();
			BuildWidgetContext();
			BuildGallery();
		}

		// 先把页内控件还回场景再析构：ProgressBar/Spinner 这类组件持有指向
		// 宿主对象（动画系统）的指针。facade 先 OnHostDestroyed 切断裸指针，
		// 再让宿主删组件。调用点保证 host 还活着（onShutdown）。
		~GalleryScene() {
			// 导航树的行工厂捕获了 this（Badge 自绘），必须先摘掉再析构。
			host_.RemoveSceneComponentById("gallery.nav.tree");
			// 主题按钮/Tooltip/菜单的回调都捕获了 this，销毁场景前先摘掉。
			host_.RemoveSceneComponentById("gallery.page.theme.menu");
			host_.RemoveSceneComponentById("gallery.page.theme.tooltip");
			host_.RemoveSceneComponentById("gallery.page.theme.button");
			host_.RemoveSceneComponentById("gallery.split.divider");
			for (auto& widget : pageWidgets_) {
				widget->OnHostDestroyed();
			}
			ClearPage();
		}

		GalleryScene(const GalleryScene&) = delete;
		GalleryScene& operator=(const GalleryScene&) = delete;

		// 宿主读数（自检用）：FocusOrder / LastFramePhases …
		UiHost& Host() {
			return host_;
		}

		// facade 的帧首提交：WidgetCell → 底层 Property。必须在布局/绘制之前调用，
		// 由 src/gallery.cpp 的帧首钩子驱动（与 App 的 ShadowHost::CommitFrame 同义）。
		void CommitFrame() {
			// R45 v3：主题按钮/菜单的焦点回弹走 OverlayBase 的 FocusBridge。
			// 每帧帧首安装一次，保证 Open() 记下的"打开者"就是真实焦点控件。
			::fusion::ui::detail::overlay::SetFocusBridge(host_.FocusedComponent(),
				[this](UIComponent* component) { host_.FocusComponentForTest(component); });
			// 主题按钮锚在当前页标题行右端（每帧按标题真实几何重算，窗口任意高度都不截断）。
			UpdateSplitLayout();
			UpdateThemeButtonLayout();
			UpdatePagePopupBounds();
			UpdatePageStageBounds();
			UpdatePageHooks();
			UpdateSyntheticClick();
			// R45 v2：搜索框焦点/按键在帧首落一次（窗口线程只写原子，不碰控件）。
			if (navSearchComponent_ != nullptr) {
				searchFocused_.store(host_.FocusedComponent() == navSearchComponent_, std::memory_order_relaxed);
			}
			const int searchKey = pendingSearchKey_.exchange(0, std::memory_order_acq_rel);
			if (searchKey == VK_ESCAPE) {
				SetNavSearchTextImmediate(L"");
			}
			// Tab 被宿主拦截后不需要做任何事：焦点留在输入框里（R32 语义）。
			if (searchDirty_.exchange(false, std::memory_order_acq_rel) && navSearch_ != nullptr) {
				ApplyNavSearchText(navSearch_->Text());
			}
			RestoreNavSelectionIfPending();
			for (auto& widget : pageWidgets_) {
				widget->CommitFrame();
			}
			// R45：展开状态/选中项变化后才写注册表（不是每帧写）。
			PersistNavIfChanged();
			// R48：Popup lane 的控件由宿主直接 Render（不走渲染引擎的脏标记清账），
			// 一旦被 MarkDirty（构造/改 bounds/主题切换）就永远 NeedsRedraw，导致静止时
			// 每帧都被判定"脏"而重绘。完全关闭（含淡出结束）后在这里清一次账；
			// 打开/淡出中 HasOpenPopup() 为真，不动它，动画照常。
			AcknowledgeClosedPopups();
		}

		// R44：自动模式自己驱动（内部合成点击/按键，不碰物理鼠标键盘）。
		// 置位后叶子点击直接切页（不等 PostMessage），保证自驱动时序可复现。
		void SetAutoDriving(bool on) {
			autoDriving_ = on;
		}

		// ---- R45 导航观测/驱动（只能在渲染线程的帧回调里调用）----
		int NavCategoryCount() const { return static_cast<int>(catalog::kCategoryCount); }
		int NavLeafCount() const { return static_cast<int>(catalog::kLeafCount); }
		std::wstring NavCategoryId(int index) const {
			const auto* category = catalog::CategoryAt(index);
			return category != nullptr ? std::wstring(category->id) : std::wstring{};
		}
		std::wstring NavCategoryName(int index) const {
			const auto* category = catalog::CategoryAt(index);
			return category != nullptr ? std::wstring(category->name) : std::wstring{};
		}
		std::wstring NavLeafId(int index) const {
			const auto* leaf = catalog::LeafAt(index);
			return leaf != nullptr ? std::wstring(leaf->id) : std::wstring{};
		}
		std::wstring NavLeafName(int index) const {
			const auto* leaf = catalog::LeafAt(index);
			return leaf != nullptr ? std::wstring(leaf->name) : std::wstring{};
		}
		std::wstring NavLeafBadge(int index) const {
			const auto* leaf = catalog::LeafAt(index);
			return leaf != nullptr ? std::wstring(leaf->badge) : std::wstring{};
		}
		int NavLeafCategory(int index) const { return catalog::LeafCategoryIndex(index); }
		int NavCurrentPageIndex() const { return currentPage_; }
		std::wstring NavCurrentPageId() const {
			if (currentPage_ < 0 || static_cast<size_t>(currentPage_) >= catalog::kLeafCount) {
				return std::wstring{};
			}
			return std::wstring(catalog::kLeaves[static_cast<size_t>(currentPage_)].id);
		}
		std::wstring NavSelectedRowId() const {
			const auto* tree = NavTree();
			return tree != nullptr ? tree->selectedId.Get() : std::wstring{};
		}
		std::wstring NavSelectedLeafId() const { return selectedLeafId_; }
		bool NavCategoryExpanded(int index) const {
			const auto* tree = NavTree();
			const auto* category = catalog::CategoryAt(index);
			return tree != nullptr && category != nullptr && tree->IsExpanded(category->id);
		}
		float NavCategoryExpandProgress(int index) const {
			const auto* tree = NavTree();
			const auto* category = catalog::CategoryAt(index);
			return tree != nullptr && category != nullptr ? tree->ExpandProgress(category->id) : 0.0f;
		}
		int NavRowIndexForId(std::wstring_view id) const {
			const auto* tree = NavTree();
			return tree != nullptr ? static_cast<int>(tree->RowIndexOf(id)) : -1;
		}
		// 保证某行完整可见；需要滚动时启动 150–250ms 动画并返回 false，下一帧再来。
		bool NavPrepareRow(std::wstring_view id) {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return false;
			}
			const size_t row = tree->RowIndexOf(id);
			if (row == fusion::ui::detail::kNoVirtualRow || row >= tree->FlatRowCount()) {
				return false;
			}
			if (tree->RowFullyVisible(row)) {
				navScrollRow_ = fusion::ui::detail::kNoVirtualRow;
				return true;
			}
			if (navScrollRow_ != row || tree->ScrollAnimationProgress() <= 0.0f) {
				navScrollRow_ = row;
				tree->scrollToRowAnimated(row, true);
			}
			return tree->RowFullyVisible(row);
		}
		// 内部合成点击（R44：不移动/捕获真实指针）。行内点避开箭头，走"行体点击"。
		bool NavClickRow(std::wstring_view id) {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return false;
			}
			const size_t row = tree->RowIndexOf(id);
			if (row == fusion::ui::detail::kNoVirtualRow || row >= tree->FlatRowCount()) {
				return false;
			}
			const auto probe = tree->ProbeRowLayout(row);
			if (probe.rowHeight <= 0.0f) {
				return false;
			}
			const D2D1_POINT_2F point = D2D1::Point2F(
				probe.rowRect.left + 80.0f, (probe.rowRect.top + probe.rowRect.bottom) * 0.5f);
			syntheticNavClick_ = true;
			syntheticNavPoint_ = point;
			tree->OnPointerDown(point);
			tree->OnPointerUp(point);
			syntheticNavClick_ = false;
			navScrollRow_ = fusion::ui::detail::kNoVirtualRow;
			return true;
		}
		bool NavKey(int vk) {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return false;
			}
			tree->OnKeyDown(static_cast<WPARAM>(vk), fusion::ui::KeyModifiers{});
			return true;
		}
		bool NavFocusTree() {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return false;
			}
			host_.FocusComponentForTest(tree);
			return true;
		}
		bool NavCollapseAll() {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return false;
			}
			tree->collapseAll();
			return true;
		}
		bool NavExpandCategory(int index) {
			auto* tree = NavTree();
			const auto* category = catalog::CategoryAt(index);
			if (tree == nullptr || category == nullptr) {
				return false;
			}
			tree->expand(category->id);
			return true;
		}
		// 分类行是否真的画了 chevron（R45：9 个分类各一个）。
		int NavChevronRowCount() {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return 0;
			}
			int count = 0;
			for (size_t index = 0; index < catalog::kCategoryCount; ++index) {
				const size_t row = tree->RowIndexOf(catalog::kCategories[index].id);
				if (row != fusion::ui::detail::kNoVirtualRow && tree->ProbeRowLayout(row).hasArrow) {
					++count;
				}
			}
			return count;
		}
		// 行高（40DIP，R45）。
		float NavRowHeightPx() {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return 0.0f;
			}
			const size_t row = tree->RowIndexOf(catalog::kCategories[0].id);
			return row != fusion::ui::detail::kNoVirtualRow ? tree->ProbeRowLayout(row).rowHeight : 0.0f;
		}
		// 叶子 Badge 槽的取值种类数（New / Updated / Planned = 3）。
		int NavBadgeKindCount() const {
			std::vector<std::wstring> kinds;
			for (const auto& leaf : catalog::kLeaves) {
				const std::wstring badge = leaf.badge;
				if (badge.empty()) {
					continue;
				}
				if (std::ranges::find(kinds, badge) == kinds.end()) {
					kinds.push_back(badge);
				}
			}
			return static_cast<int>(kinds.size());
		}
		// 选中行高亮几何：整行（树内部按 rowRect 左右各内缩 2 绘制 accent）。
		bool NavSelectedRowIsFullWidth() {
			auto* tree = NavTree();
			if (tree == nullptr || selectedLeafId_.empty()) {
				return false;
			}
			const size_t row = tree->RowIndexOf(selectedLeafId_);
			if (row == fusion::ui::detail::kNoVirtualRow) {
				return false;
			}
			const auto probe = tree->ProbeRowLayout(row);
			const D2D1_RECT_F bounds = tree->Bounds();
			return probe.rowRect.right - probe.rowRect.left >= (bounds.right - bounds.left) - 4.0f;
		}
		// 统一 ScrollBar（R24/R43）：宽 8、内容溢出时滚动范围 > 0。
		bool NavScrollbarReady() {
			auto* facade = navTreeFacade_;
			auto* tree = NavTree();
			if (facade == nullptr || tree == nullptr) {
				return false;
			}
			return facade->scrollbarWidthPx() == 8.0f && facade->maxScrollOffset() > 0.0f
				&& facade->scrollbarTrackPx() > 0.0f;
		}
		float NavScrollbarWidthPx() {
			return navTreeFacade_ != nullptr ? navTreeFacade_->scrollbarWidthPx() : 0.0f;
		}
		float NavMaxScroll() {
			return navTreeFacade_ != nullptr ? navTreeFacade_->maxScrollOffset() : 0.0f;
		}

		// ---- R45 v2：搜索框（ui::Input，h36 / 放大镜 / placeholder）----
		// 以下方法只能在渲染线程（帧回调/onFrame）调用；窗口线程的按键走 NavSearchKey。
		bool NavSearchFocused() const {
			return searchFocused_.load(std::memory_order_relaxed);
		}
		// 窗口线程可调：只写原子，帧首（CommitFrame）消费。Esc 清空；Tab 什么也不做（焦点不逃出）。
		void NavSearchKey(int vk) {
			pendingSearchKey_.store(vk, std::memory_order_release);
			if (requestRedraw_) {
				requestRedraw_();
			}
		}
		void NavSearchSetText(std::wstring text) {
			SetNavSearchTextImmediate(std::move(text));
		}
		void NavFocusSearch() {
			if (navSearchComponent_ != nullptr) {
				host_.FocusComponentForTest(navSearchComponent_);
			}
		}
		std::wstring NavSearchText() const {
			return currentQuery_;
		}
		// 当前 query 命中的叶子数（空 query = 53）。
		int NavSearchMatchCount() const {
			return lastMatchCount_;
		}
		// Empty 态：树里只剩 kNavEmptyRowId 一行。
		bool NavSearchEmptyVisible() {
			auto* tree = NavTree();
			return tree != nullptr && lastMatchCount_ == 0 && tree->NodeCount() == 1;
		}
		// 搜索框外形：h36 + placeholder + prefix 放大镜（ui::Input）。
		bool NavSearchBoxReady() const {
			auto* field = navSearch_;
			if (field == nullptr || navSearchComponent_ == nullptr) {
				return false;
			}
			const D2D1_RECT_F area = field->FieldRect();
			const float height = area.bottom - area.top;
			const auto& options = field->OptionsRef();
			return height >= 35.5f && height <= 36.5f
				&& options.placeholder.find(L"Type here...") != std::wstring::npos
				&& !options.prefixIcon.empty();
		}
		// 叶子/分类行里 Icon 部件的数量（v2 要求 0：叶子只留缩进 + 文本 + Badge）。
		int NavLeafRowIconCount() {
			int icons = 0;
			const auto countIcons = [&icons](const fusion::ui::RowSpec& spec) {
				for (const auto& part : spec.parts) {
					if (part.kind == fusion::ui::RowPart::Kind::Icon) {
						++icons;
					}
				}
			};
			for (const auto& leaf : catalog::kLeaves) {
				countIcons(MakeNavRow(fusion::ui::TreeNode{ .id = leaf.id, .text = leaf.name, .hasChildren = false }));
			}
			for (const auto& category : catalog::kCategories) {
				countIcons(MakeNavRow(fusion::ui::TreeNode{ .id = category.id, .text = category.name, .hasChildren = true }));
			}
			return icons;
		}
		// ---- R45 v3：右页标题行 ghost 主题按钮 + DropdownMenu ----
		bool NavThemeButtonReady() const {
			if (themeButton_ == nullptr || themeMenu_ == nullptr) {
				return false;
			}
			const D2D1_RECT_F area = themeButton_->Bounds();
			const bool size = std::fabs((area.right - area.left) - ThemeIconButton::kSize) <= 0.5f
				&& std::fabs((area.bottom - area.top) - ThemeIconButton::kSize) <= 0.5f;
			return size && themeButton_->Ghost() && themeButton_->TooltipText() == L"切换主题"
				&& themeMenu_->ItemCount() == static_cast<int>(catalog::kThemeOptionCount);
		}
		[[nodiscard]] float NavThemeButtonRadius() const { return ThemeIconButton::kRadius; }
		int NavThemeMenuOpen() const { return themeMenu_ != nullptr && themeMenu_->MenuOpen() ? 1 : 0; }
		int NavThemeMenuItemCount() const { return themeMenu_ != nullptr ? themeMenu_->ItemCount() : 0; }
		int NavThemeCheckCount() const { return themeMenu_ != nullptr ? themeMenu_->CheckCount() : 0; }
		int NavThemeSelected() const { return themeMenu_ != nullptr ? themeMenu_->Selected() : -1; }
		int NavThemeCommandLast() const { return themeCommandLast_; }
		// 按钮是否真的锚在当前页标题行：垂直中心与标题同一 y，右缘比标题右缘内缩 16。
		bool NavThemeAnchorOnHeader() const {
			if (!themeButton_ || currentPage_ < 0 || static_cast<size_t>(currentPage_) >= pageTitleByPage_.size()) {
				return false;
			}
			auto* title = pageTitleByPage_[static_cast<size_t>(currentPage_)];
			if (title == nullptr) {
				return false;
			}
			const D2D1_RECT_F button = themeButton_->Bounds();
			const D2D1_RECT_F header = title->Bounds();
			const float buttonCenterY = (button.top + button.bottom) * 0.5f;
			const float titleCenterY = (header.top + header.bottom) * 0.5f;
			return std::fabs(buttonCenterY - titleCenterY) <= 0.75f
				&& std::fabs((header.right - 16.0f) - button.right) <= 0.75f;
		}
		// 任意窗口高度都不得被截断：按钮必须完整落在右卡视口内。
		bool NavThemeClipped() const {
			if (!themeButton_ || pageScroll_ == nullptr || !themeButton_->Visible()) {
				return true;
			}
			const D2D1_RECT_F button = themeButton_->Bounds();
			const D2D1_RECT_F card = pageScroll_->Bounds();
			return button.top < card.top + 1.0f || button.bottom > card.bottom - 1.0f
				|| button.left < card.left + 1.0f || button.right > card.right - 1.0f;
		}
		bool NavThemeGhost() const { return themeButton_ != nullptr && themeButton_->Ghost(); }
		bool NavThemeDarkIcon() const { return themeButton_ != nullptr && themeButton_->Dark(); }
		// 外部主题入口（F5–F8）同步图标/菜单 check 的当前项。
		void SetThemeIndex(int index) {
			themeIndex_ = index;
			if (themeButton_ != nullptr) {
				themeButton_->SetDark(index == 1 || index == 3);
			}
			if (themeMenu_ != nullptr) {
				themeMenu_->SetSelected(index);
			}
		}
		// R45：聚焦左栏时是否还会画出控件外圈焦点环（必须 false；焦点只用选中行 accent）。
		bool NavFocusRingDrawn() const {
			return navTree_ != nullptr && navTree_->focusRing && navTree_->Focused();
		}
		// R48 定位用：列出当前仍要求下一帧（WantsFrameTick）的控件 id。
		// 探测代码只在 FUSION_GALLERY_IDLE_PROBE / --auto 的静置阶段调用。
		std::wstring IdleFrameCulprits() const {
			std::wstring out;
			auto add = [&out](const char* name, const UIComponent* component) {
				if (component == nullptr || !component->Visible() || !component->WantsFrameTick()) {
					return;
				}
				if (!out.empty()) {
					out += L",";
				}
				std::wstring label;
				for (const char* p = name; p != nullptr && *p != '\0'; ++p) {
					label.push_back(static_cast<wchar_t>(*p));
				}
				out += label;
			};
			// 卡片额外带出滚动条状态：静止时 card 还在 tick，到底是 reveal 未结束、
			// 指针钉住、还是拖动。没有它只能看到 "page.card" 一个名字。
			auto addCard = [&out](const char* name, const gd::ScrollSurface* card) {
				if (card == nullptr || !card->Visible() || !card->WantsFrameTick()) {
					return;
				}
				if (!out.empty()) {
					out += L",";
				}
				std::wstring label;
				for (const char* p = name; p != nullptr && *p != '\0'; ++p) {
					label.push_back(static_cast<wchar_t>(*p));
				}
				auto& bar = const_cast<gd::ScrollSurface*>(card)->scrollbarForTest();
				label += L"[anim=" + std::to_wstring(card->IsAnimating() ? 1 : 0)
					+ L" opacity=" + std::to_wstring(bar.OpacityForTest())
					+ L" hold=" + std::to_wstring(bar.RevealHoldActiveForTest() ? 1 : 0)
					+ L" host=" + std::to_wstring(bar.HostHoveredForTest() ? 1 : 0)
					+ L" drag=" + std::to_wstring(bar.DraggingForTest() ? 1 : 0) + L"]";
				out += label;
			};
			add("nav.tree", navTree_);
			add("nav.search", navSearchComponent_);
			add("theme.button", themeButton_);
			add("theme.menu", themeMenu_);
			addCard("nav.card", navScroll_);
			addCard("page.card", pageScroll_);
			for (const auto& [id, component] : pageComponentById_) {
				add(id.c_str(), component);
			}
			return out.empty() ? std::wstring(L"none") : out;
		}

		// R48 验收夹具（内部注入，不碰物理指针/R44）：
		// 让右卡进入 overflow、模拟指针停在卡片上/离开，以及滚动到指定比例。
		void SetPageContentHeightForTest(float contentHeight) {
			if (pageScroll_ == nullptr) {
				return;
			}
			pageScroll_->RefreshContentMetrics(contentHeight);
			if (requestRedraw_) {
				requestRedraw_();
			}
		}
		[[nodiscard]] float PageContentHeightForTest() const {
			return pageScroll_ != nullptr ? pageScroll_->ContentHeight() : 0.0f;
		}
		// 诊断：把 AnimationRuntime 的 owner 指针映射回场景 id（"?" = 不认识的宿主）。
		[[nodiscard]] std::string DescribeAnimationOwner(const void* owner) const {
			if (owner == nullptr) {
				return "global";
			}
			if (owner == navScroll_) {
				return "nav.card";
			}
			if (owner == pageScroll_) {
				return "page.card";
			}
			if (owner == navTree_) {
				return "nav.tree";
			}
			if (owner == navSearchComponent_) {
				return "nav.search";
			}
			if (owner == themeButton_) {
				return "theme.button";
			}
			for (const auto& [id, component] : pageComponentById_) {
				if (component == owner) {
					const auto* c = static_cast<const UIComponent*>(owner);
					return id + " hidden=" + std::to_string(c->OwnerHidden() ? 1 : 0)
						+ " vis=" + std::to_string(c->Visible() ? 1 : 0)
						+ " hier=" + std::to_string(c->VisibleInHierarchy() ? 1 : 0);
				}
			}
			return "?";
		}
		void HoverPageForTest(bool hovered) {
			if (pageScroll_ == nullptr) {
				return;
			}
			// 与宿主指针路径一致：进入时 CursorAt 会置 hostHovered，离开时 OnHover(false)。
			if (hovered) {
				const D2D1_RECT_F area = pageScroll_->Bounds();
				pageScroll_->CursorAt(D2D1::Point2F((area.left + area.right) * 0.5f, (area.top + area.bottom) * 0.5f));
				pageScroll_->OnHover(true);
			}
			else {
				pageScroll_->OnHover(false);
			}
			pageScroll_->MarkDirtyFrom("GalleryScene.HoverPageForTest");
			if (requestRedraw_) {
				requestRedraw_();
			}
		}
		void ScrollPageForTest(float ratio) {
			if (pageScroll_ == nullptr) {
				return;
			}
			pageScroll_->ApplyScrollOffset((std::clamp)(ratio, 0.0f, 1.0f) * pageScroll_->MaxScrollOffset());
			if (requestRedraw_) {
				requestRedraw_();
			}
		}
		// R48 定位：列出"脏了"（NeedsRedraw）的控件 id。
		std::wstring IdleDirtyCulprits() const {
			std::wstring out;
			auto add = [&out](const char* name, const UIComponent* component) {
				if (component == nullptr || !component->Visible() || !component->NeedsRedraw()) {
					return;
				}
				if (!out.empty()) {
					out += L",";
				}
				std::wstring label;
				for (const char* p = name; p != nullptr && *p != '\0'; ++p) {
					label.push_back(static_cast<wchar_t>(*p));
				}
				out += label;
			};
			add("nav.card", navScroll_);
			add("page.card", pageScroll_);
			add("nav.tree", navTree_);
			add("nav.search", navSearchComponent_);
			add("theme.button", themeButton_);
			add("theme.menu", themeMenu_);
			for (const auto& [id, component] : pageComponentById_) {
				add(id.c_str(), component);
			}
			return out.empty() ? std::wstring(L"none") : out;
		}
		// 内部合成点击（R44：不碰物理指针）：点按钮开菜单，再点第 index 项。
		bool NavThemeOpenMenu() {
			OpenThemeMenu();
			return themeMenu_ != nullptr && themeMenu_->MenuOpen();
		}
		bool NavThemePick(int index) {
			if (themeMenu_ == nullptr) {
				return false;
			}
			if (!themeMenu_->MenuOpen()) {
				OpenThemeMenu();
			}
			return themeMenu_->PickItem(index);
		}
		// R45 v2：左栏不再是圆角描边卡片（无边框 / 无圆角 / 无阴影）。
		// 返回画出来的边框边数（0..4），验收行 navBorder 就是这个数。
		int NavDrawnBorderCount() const {
			if (navScroll_ == nullptr) {
				return -1;
			}
			int drawn = 0;
			for (const auto& edge : navScroll_->GetSurfaceStyle().edges) {
				if (edge.Draws()) {
					++drawn;
				}
			}
			return drawn;
		}
		bool NavBorderless() const {
			if (navScroll_ == nullptr) {
				return false;
			}
			const auto& style = navScroll_->GetSurfaceStyle();
			for (const auto& edge : style.edges) {
				if (edge.Draws()) {
					return false;
				}
			}
			return style.radius.topLeft <= 0.01f && style.radius.topRight <= 0.01f
				&& style.radius.bottomRight <= 0.01f && style.radius.bottomLeft <= 0.01f;
		}
		// 诊断：树/左卡几何（截图前确认行可见）。
		std::wstring NavDebugGeometry() {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return L"nav=<null>";
			}
			const D2D1_RECT_F treeBounds = tree->Bounds();
			const int viewportRows = static_cast<int>((treeBounds.bottom - treeBounds.top) / 40.0f);
			std::wstring text = L"nav.bounds=" + ToWide(treeBounds.left) + L"," + ToWide(treeBounds.top) + L","
				+ ToWide(treeBounds.right) + L"," + ToWide(treeBounds.bottom)
				+ L" rows=" + std::to_wstring(viewportRows);
			if (navScroll_ != nullptr) {
				const D2D1_RECT_F card = navScroll_->Bounds();
				const D2D1_RECT_F viewport = navScroll_->ContentClipBounds();
				text += L" card=" + ToWide(card.top) + L".." + ToWide(card.bottom)
					+ L" viewport=" + ToWide(viewport.top) + L".." + ToWide(viewport.bottom);
			}
			return text;
		}
		NavPersistState NavPersistSnapshot() const {
			NavPersistState state;
			const auto* tree = NavTree();
			for (const auto& category : catalog::kCategories) {
				if (tree != nullptr && tree->IsExpanded(category.id)) {
					state.expandedCategories.emplace_back(category.id);
				}
			}
			state.selectedPage = selectedLeafId_;
			state.fromRegistry = true;
			return state;
		}

		int PageCount() const {
			return static_cast<int>(catalog::PageCount());
		}

		int CurrentPage() const {
			return currentPage_;
		}

		const wchar_t* CurrentPageName() const {
			if (currentPage_ < 0 || currentPage_ >= PageCount()) {
				return L"";
			}
			return catalog::Pages()[static_cast<size_t>(currentPage_)].label;
		}

		size_t PageComponentCount() const {
			return pageIds_.size();
		}

		// 按"页号 + 页内短 id"找控件。
		// 只服务于 FUSION_ANIM_PROBE 逐帧取证：探针要在渲染线程上直接
		// 调 OnPointerDown/OnHover 触发动画，拿到控件指针才有办法读补间值。
		// 没设该环境变量时没有任何调用点。
		UIComponent* FindPageComponent(int page, const wchar_t* localId) const {
			const auto key = std::to_string(page) + "." + ToAscii(localId);
			auto found = pageComponentById_.find(key);
			return found == pageComponentById_.end() ? nullptr : found->second;
		}

		int NavItemCount() const {
			return PageCount();
		}

		// 点击导航时的切页要延迟到消息循环里执行：直接在事件派发栈里增删场景组件，
		// 会让派发器手里的指针失效，页面变成空白。
		void SetPageRequestHandler(std::function<void(int)> handler) {
			pageRequest_ = std::move(handler);
		}

		// R19：工具栏主题按钮的命令回调（0=Light 1=Dark 2=System 3=brand）。
		void SetThemeCommand(std::function<void(int)> handler) {
			themeCommand_ = std::move(handler);
		}

		// R53/R54：右页滚动条自检（每页断言"不溢出就不该有条"）。
		struct PageScrollProbe {
			float contentHeight = 0.0f;
			float viewportHeight = 0.0f;
			float maxScroll = 0.0f;
			bool barVisible = false;
			bool overflow = false;
		};
		[[nodiscard]] PageScrollProbe PageScrollProbeNow() {
			PageScrollProbe probe;
			if (pageScroll_ == nullptr) {
				return probe;
			}
			probe.contentHeight = pageScroll_->ContentHeight();
			probe.viewportHeight = pageScroll_->ViewportHeight();
			probe.maxScroll = pageScroll_->MaxScrollOffset();
			auto& bar = pageScroll_->scrollbarForTest();
			probe.barVisible = bar.VisibleForTest();
			probe.overflow = bar.Overflow();
			return probe;
		}

		// R27 回归探针：右卡（内容卡）的卡片矩形/内容视口/滚动范围。
		struct PageClipProbe {
			D2D1_RECT_F card{};
			D2D1_RECT_F viewport{};
			float maxScroll = 0.0f;
		};
		[[nodiscard]] PageClipProbe PageClip() const {
			PageClipProbe probe;
			if (pageScroll_ != nullptr) {
				probe.card = pageScroll_->Bounds();
				probe.viewport = pageScroll_->ContentClipBounds();
				probe.maxScroll = pageScroll_->MaxScrollOffset();
			}
			return probe;
		}
		// 宿主自检读数：右页（内容栏）当前滚动位置（宿主不再认识卡片）。
		[[nodiscard]] float PageScrollOffset() const {
			return pageScroll_ != nullptr ? pageScroll_->ScrollOffset() : 0.0f;
		}

		// ratio ∈ [0,1]：滚到内容的 25% / 50% / 100%。
		void ScrollRightTo(float ratio) {
			if (pageScroll_ == nullptr) {
				return;
			}
			pageScroll_->scrollOffset = (std::clamp)(ratio, 0.0f, 1.0f) * pageScroll_->MaxScrollOffset();
			if (requestRedraw_) {
				requestRedraw_();
			}
		}

		void ShowPage(int index) {
			if (index < 0 || index >= PageCount()) {
				return;
			}
			const size_t page = static_cast<size_t>(index);
			// 页面内容只构建一次；之后切页 = 显隐切换。
			// 以前是 ClearPage() + 重新 AddPage()，等于每次切页都把整页控件删了重建，
			// 缓存全部作废、所有控件各录一遍命令列表（读数 34/37），切回来还得重录。
			if (!pageBuilt_[page]) {
				BuildPageContents(index);
				pageBuilt_[page] = true;
			}
			if (currentPage_ == index) {
				pageIds_ = pageIdsByPage_[page];
				pendingShowPage_ = index;
				return;
			}
			if (currentPage_ >= 0) {
				// 离开本页：隐藏控件；"离开本页"钩子（关闭默认展开的弹层）留到帧首执行。
				pendingHidePage_ = currentPage_;
				for (const auto& id : pageIdsByPage_[static_cast<size_t>(currentPage_)]) {
					host_.SetSceneComponentVisible(id, false);
				}
				// 切页时把上一页仍打开的弹层全部收掉（否则会压在新页上）。
				for (auto* popup : pagePopups_[static_cast<size_t>(currentPage_)]) {
					if (popup != nullptr) {
						popup->Close();
					}
				}
			}
			currentPage_ = index;
			for (const auto& id : pageIdsByPage_[page]) {
				host_.SetSceneComponentVisible(id, true);
			}
			pageIds_ = pageIdsByPage_[page];
			// 切页要重置滚动进度：每页内容高度不同，沿用上一页的偏移会让新页
			// 整块滚出视区（用户视角就是"切过去什么都没有"）。
			if (pageScroll_ != nullptr) {
				pageScroll_->ApplyScrollOffset(0.0f);
			}
			// "进入本页"钩子（例如 ColorPicker 默认展开面板）在帧首执行：
			// Open() 会走焦点桥/动画，必须在渲染线程、布局之后。
			pendingShowPage_ = index;
		}

		// 预热：第一帧呈现之前，把每一页都真画一遍，让各页控件都留下命令列表缓存。
		// 之后切页才是真的"只切显隐"——否则首次访问某页时那些控件还没画过，
		// 只能各录一次（读数 8/15 就是这么来的）。
		// 这些预热帧只录制、不呈现，用户看不到闪烁。
		// 由 platform::UiWindowHooks::warmupPending/Pass/Finish 调用（公有）。
		bool WarmupPending() const {
			return !warmupFinished_;
		}

		bool PrepareWarmupPass() {
			if (warmupPage_ >= PageCount()) {
				return false;
			}
			ShowPage(warmupPage_);
			++warmupPage_;
			return true;
		}

		void FinishWarmup() {
			// 预热把所有页都画了一遍，最后恢复注册表里的选中页。
			// 先置 warmupFinished_ 再 ShowPage：这样"进入本页"钩子（如 ColorPicker
			// 默认展开面板）会在预热结束后真的执行一次，而不是被预热帧吞掉。
			warmupPage_ = PageCount();
			warmupFinished_ = true;
			ShowPage(navInitialPage_);
		}

	private:
		// 页面构建需要的外部依赖：catalog 只拿引用 / 回调，不持有宿主。
		catalog::CatalogDeps MakeCatalogDeps() {
			catalog::CatalogDeps deps{
				[this](std::wstring_view text) { Note(text); },
				host_.ProgressAnimation(),
				[this](int index) {
					if (autoDriving_) {
						// R44 自动驱动：同一帧内直接切页（帧回调里跑，仍在布局/绘制之前）。
						ShowPage(index);
						return;
					}
					if (pageRequest_) {
						pageRequest_(index);
					}
					else {
						ShowPage(index);
					}
				},
			};
			// M2-b：页面里的 facade 控件用它建（字体/工厂/主题/唤醒）。
			deps.widgetContext = widgetContext_;
			// R53：弹层页面把真实弹层组件放进 Popup lane（gallery 没有 App 容器，
			// facade 的 popupLane 在这里没有落点）。
			deps.addPopup = [this](const wchar_t* id, catalog::ComponentPtr component) {
				AddPagePopup(id, std::move(component));
			};
			deps.addStage = [this](const wchar_t* id, catalog::ComponentPtr component, float y, float height) {
				AddPageStage(id, std::move(component), y, height);
			};
			deps.addPageHooks = [this](std::function<void()> show, std::function<void()> hide) {
				AddPageHooks(std::move(show), std::move(hide));
			};
			return deps;
		}

		// 弹层页面的面板：真实 Lane::Popup 组件，bounds 每帧对齐整个客户区。
		// 页面隐藏时随 pageIdsByPage_ 一起 SetSceneComponentVisible(false)。
		void AddPagePopup(const wchar_t* id, catalog::ComponentPtr component) {
			if (!component || buildingPage_ < 0 || static_cast<size_t>(buildingPage_) >= pageIdsByPage_.size()) {
				return;
			}
			const size_t page = static_cast<size_t>(buildingPage_);
			component->SetOwnerHidden(true);
			component->bounds = OverlayViewport();
			UIComponent* raw = component.get();
			std::string key = "gallery.page.popup." + std::to_string(pageSeq_++) + "." + ToAscii(id);
			host_.AddSceneComponent(key, std::move(component), SceneGraph::Lane::Popup, false);
			pageIdsByPage_[page].push_back(key);
			pageComponentById_[std::to_string(buildingPage_) + "." + ToAscii(id)] = raw;
			if (auto* overlay = dynamic_cast<fusion::ui::detail::overlay::OverlayBase*>(raw)) {
				pagePopups_[page].push_back(overlay);
			}
		}

		// 固定舞台：选择器类控件（本体 40DIP + 弹层）放 Popup lane，bounds 每帧锚到
		// 右页内容原点 + (y, height)。弹层因此不被卡片裁剪、命中走 modal 路径。
		void AddPageStage(const wchar_t* id, catalog::ComponentPtr component, float y, float height) {
			if (!component || buildingPage_ < 0 || static_cast<size_t>(buildingPage_) >= pageIdsByPage_.size()) {
				return;
			}
			const size_t page = static_cast<size_t>(buildingPage_);
			component->bounds = StageBounds(y, height);
			// 舞台控件在 Popup lane，但 z 必须高于页内行（行 z=1）：否则命中索引
			// 先命中覆盖在上面的代码提示 TextBlock，选择器/取色器就"点不开"。
			component->zIndex = 2100;
			UIComponent* raw = component.get();
			std::string key = "gallery.page.stage." + std::to_string(pageSeq_++) + "." + ToAscii(id);
			host_.AddSceneComponent(key, std::move(component), SceneGraph::Lane::Popup, false);
			pageIdsByPage_[page].push_back(key);
			pageComponentById_[std::to_string(buildingPage_) + "." + ToAscii(id)] = raw;
			pageStages_[page].push_back(PageStage{ raw, y, height });
		}

		// 页面显隐钩子：切到本页后执行 show，离开本页前执行 hide。
		// 用于"弹层默认展开"的演示页（ColorPicker 面板直接可见）；回调捕获的是
		// facade 对象（随 pageWidgets_ 一起活到场景销毁），不是临时栈对象。
		void AddPageHooks(std::function<void()> show, std::function<void()> hide) {
			if (buildingPage_ < 0 || static_cast<size_t>(buildingPage_) >= pageShowHooks_.size()) {
				return;
			}
			const size_t page = static_cast<size_t>(buildingPage_);
			if (show) {
				pageShowHooks_[page].push_back(std::move(show));
			}
			if (hide) {
				pageHideHooks_[page].push_back(std::move(hide));
			}
		}

		void RunPageHooks(std::vector<std::function<void()>>& hooks) {
			for (auto& hook : hooks) {
				if (hook) {
					hook();
				}
			}
		}

		[[nodiscard]] D2D1_RECT_F StageBounds(float y, float height) const {
			if (pageScroll_ == nullptr) {
				return D2D1::RectF(0.0f, y, 960.0f, y + height);
			}
			const D2D1_RECT_F card = pageScroll_->Bounds();
			const float left = card.left + 24.0f;
			const float right = (std::max)(left + 1.0f, card.right - 24.0f);
			const float top = card.top + 22.0f + y;
			return D2D1::RectF(left, top, right, top + height);
		}

		void UpdatePageHooks() {
			if (WarmupPending()) {
				pendingHidePage_ = -1;
				pendingShowPage_ = -1;
				return;
			}
			if (pendingHidePage_ >= 0 && static_cast<size_t>(pendingHidePage_) < pageHideHooks_.size()) {
				RunPageHooks(pageHideHooks_[static_cast<size_t>(pendingHidePage_)]);
			}
			pendingHidePage_ = -1;
			if (pendingShowPage_ >= 0 && static_cast<size_t>(pendingShowPage_) < pageShowHooks_.size()) {
				RunPageHooks(pageShowHooks_[static_cast<size_t>(pendingShowPage_)]);
			}
			// 截图夹具：本页展示后再等两帧（布局/命中稳定）做一次内部合成点击。
			if (pendingShowPage_ >= 0 && std::getenv("FUSION_GALLERY_CLICK_TRIGGER") != nullptr) {
				pendingClickPage_ = currentPage_;
				pendingClickFrames_ = 2;
			}
			pendingShowPage_ = -1;
		}

		void UpdateSyntheticClick() {
			if (pendingClickPage_ < 0) {
				return;
			}
			if (pendingClickPage_ != currentPage_ || pendingClickFrames_ > 0) {
				--pendingClickFrames_;
				return;
			}
			pendingClickPage_ = -1;
			SyntheticClickForCapture();
		}

		// R54：截图/验收用的"内部合成点击"（R44：不碰物理鼠标）。
		// FUSION_GALLERY_CLICK_TRIGGER=1      → 点当前页第一个可聚焦行（弹层页的触发按钮）；
		// FUSION_GALLERY_CLICK_TRIGGER=theme  → 点右上角主题按钮。
		// 走组件真实 OnPointerDown/OnPointerUp 路径，等价于用户点击的命中链路。
		void SyntheticClickForCapture() {
			static const std::string mode = [] {
				const char* value = std::getenv("FUSION_GALLERY_CLICK_TRIGGER");
				return value != nullptr ? std::string(value) : std::string{};
			}();
			if (mode.empty()) {
				return;
			}
			UIComponent* target = nullptr;
			if (mode == "theme") {
				target = themeButton_;
			}
			else if (currentPage_ >= 0 && static_cast<size_t>(currentPage_) < pageStages_.size()
				&& !pageStages_[static_cast<size_t>(currentPage_)].empty()) {
				// 选择器类页面：点舞台上的控件本体（Select/DatePicker/Combobox）。
				target = pageStages_[static_cast<size_t>(currentPage_)].front().component;
			}
			else if (currentPage_ >= 0) {
				for (const auto& id : pageIdsByPage_[static_cast<size_t>(currentPage_)]) {
					auto found = pageRowById_.find(id);
					if (found == pageRowById_.end() || found->second == nullptr) {
						continue;
					}
					UIComponent* candidate = found->second;
					if (candidate->Visible() && candidate->IsFocusable()) {
						target = candidate;
						break;
					}
				}
			}
			if (target == nullptr || !target->Visible()) {
				return;
			}
			const D2D1_RECT_F bounds = target->Bounds();
			const D2D1_POINT_2F point = D2D1::Point2F(
				(bounds.left + bounds.right) * 0.5f, (bounds.top + bounds.bottom) * 0.5f);
			target->OnPointerDown(point);
			target->OnPointerUp(point);
			if (requestRedraw_) {
				requestRedraw_();
			}
		}

		void UpdatePageStageBounds() {
			if (currentPage_ < 0 || static_cast<size_t>(currentPage_) >= pageStages_.size()) {
				return;
			}
			for (const PageStage& stage : pageStages_[static_cast<size_t>(currentPage_)]) {
				if (stage.component == nullptr) {
					continue;
				}
				const D2D1_RECT_F desired = StageBounds(stage.y, stage.height);
				if (!SameRect(stage.component->Bounds(), desired)) {
					stage.component->bounds = desired;
				}
			}
		}

		// 客户区（= 右卡视口外扩 24，与主题菜单一致）：弹层不被卡片裁剪。
		[[nodiscard]] D2D1_RECT_F OverlayViewport() const {
			if (pageScroll_ == nullptr) {
				return D2D1::RectF(0.0f, 0.0f, 960.0f, 680.0f);
			}
			const D2D1_RECT_F card = pageScroll_->Bounds();
			return D2D1::RectF(card.left - 24.0f, card.top - 24.0f,
				card.right + 24.0f, card.bottom + 24.0f);
		}

		// 一个页面的控件：标题 / 摘要 / 分类内容 / 代码提示。
		// 页面数据与控件工厂都在 gallery/catalog.hpp；这里只按序落场景，几何假设不变。
		void BuildPageContents(int index) {
			buildingPage_ = index;
			pageIds_.clear();
			const catalog::PageSpec& spec = catalog::Pages()[static_cast<size_t>(index)];
			auto titleComponent = std::make_unique<gd::TextBlock>(spec.label, dwriteFactory_, titleFormat_, textColor_);
			if (buildingPage_ >= 0 && static_cast<size_t>(buildingPage_) < pageTitleByPage_.size()) {
				// 主题按钮锚在这块标题行的右端（每帧读取它的真实 bounds）。
				pageTitleByPage_[static_cast<size_t>(buildingPage_)] = titleComponent.get();
			}
			AddPage(L"title", std::move(titleComponent), 40.0f, false);
			AddPage(L"summary", std::make_unique<gd::TextBlock>(spec.description, dwriteFactory_, captionFormat_, mutedTextColor_), 30.0f, false);
			catalog::CatalogDeps deps = MakeCatalogDeps();
			if (spec.make != nullptr) {
				auto first = spec.make(deps);
				aver::verify(first && deps.firstRowId, "catalog: 页面工厂必须建出首行并登记首行 id");
				AddPage(deps.firstRowId, std::move(first), spec.height, spec.focusable);
				for (auto& row : deps.rows) {
					AddPage(row.id, std::move(row.component), row.height, row.focusable);
				}
				deps.rows.clear();
			}
			else {
				// R45：未实现的控件页 = 统一占位（控件名 + planned Badge），条目仍可达、不报错。
				auto& badge = deps.Add<ui::Badge>({ .text = L"planned" });
				AddPage(L"planned-badge", badge.ReleaseComponent(), 26.0f, false);
				auto& note = deps.Add<ui::TextBlock>({ .text = std::wstring(L"「") + spec.label
					+ L"」尚未实现，先显示 planned 占位页；左栏条目仍然可达。",
					.fontSize = 13.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
				deps.AddRow(L"planned-note", 34.0f, false, note);
				auto noteSink = deps.note;
				auto& action = deps.Add<ui::Button>({ .text = L"planned · 占位操作" });
				action.OnClick([noteSink]() { if (noteSink) { noteSink(L"planned page"); } });
				deps.AddRow(L"planned-action", 44.0f, true, action);
				for (auto& row : deps.rows) {
					AddPage(row.id, std::move(row.component), row.height, row.focusable);
				}
				deps.rows.clear();
			}
			// facade 控件本体由场景持有：组件已经通过 ReleaseComponent 交给宿主，
			// facade 只留裸指针转发属性 + 帧首 CommitFrame。
			for (auto& widget : deps.facades) {
				pageWidgets_.push_back(std::move(widget));
			}
			deps.facades.clear();
			for (auto& owner : deps.owners) {
				pageOwners_.push_back(std::move(owner));
			}
			deps.owners.clear();
			AddPage(L"code", std::make_unique<gd::TextBlock>(catalog::Code(static_cast<size_t>(index)), dwriteFactory_, captionFormat_, mutedTextColor_), 54.0f, false);
			buildingPage_ = -1;
		}

		// 把滚动容器的表面组件交给宿主（唯一 ScrollBar 实现；容器只负责布局/内容高）。
		void CreateColumnScrollSurface(ui::Container& column, const char* id,
			gd::ScrollSurface*& out, const fusion::ui::SurfaceStyle& style) {
			column.CreateScrollComponent(widgetContext_);
			auto component = column.ReleaseComponent();
			aver::verify(component != nullptr, "gallery: 滚动容器必须带表面组件（overlayY != Visible）");
			out = static_cast<gd::ScrollSurface*>(component.get());
			out->zIndex = 1;   // 表面在内容（z=2）之下；命中索引要求 z>0
			out->SetSurfaceStyle(style);
			host_.AddSceneComponent(id, std::move(component), SceneGraph::Lane::Default, false);
		}

		void BuildGallery() {
			// 左 Column 定宽（滚动）+ 右 Column stretch（滚动）。
			// 几何对齐迁移前：左栏 24..315、右栏 348..(右-24)、中间分隔线 331。
			// 左栏宽度 291 + 栏间 gap 33 复现迁移前"定宽 300 + 右缘收进 9DIP"的几何
			// 把左卡右缘收进 9DIP 的组合（kSplitMargin*2 + kSplitLineWidth = 33）。
			rootContainer_ = std::make_unique<ui::Container>(nullptr, ui::ContainerKind::Row, ui::Column{});
			// 与 98670b6 一致：左栏定宽 300、栏间 gap 24；"分隔线两侧各 16DIP"由
			// UpdateSplitLayout 只收窄**表面** bounds 实现（迁移前也是只改卡片 bounds，
			// 内容早已按 300 宽排好），这样像素与自检 gap 读数同时成立。
			rootContainer_->SetRowOptions(ui::Row{ .gap = 24.0f, .padding = 24.0f });
			rootContainer_->SetRedrawCallback([this]() {
				if (requestRedraw_) {
					requestRedraw_();
				}
			});
			navColumn_ = &rootContainer_->Add<ui::Column>({ .gap = 8.0f, .padding = 22.0f,
				.overflowY = ui::Overflow::Auto });
			navColumn_->preferredWidth = 300.0f;
			pageColumn_ = &rootContainer_->Add<ui::Column>({ .gap = 8.0f, .padding = 22.0f,
				.overflowY = ui::Overflow::Auto });
			pageColumn_->stretch = 1.0f;
			CreateColumnScrollSurface(*navColumn_, "gallery.nav.card", navScroll_,
				fusion::ui::SurfaceStyle::Uniform(0.0f, outlineColor_, 0.0f,
					fusion::ui::EdgeInsets{ 2.0f, 2.0f, 2.0f, 2.0f }));
			CreateColumnScrollSurface(*pageColumn_, "gallery.page.card", pageScroll_,
				fusion::ui::SurfaceStyle::Uniform(0.0f, outlineColor_, 0.0f,
					fusion::ui::EdgeInsets{ 24.0f, 24.0f, 24.0f, 24.0f }));
			// 帧首唯一布局入口：宿主只认这棵树。
			host_.SetRootContent(rootContainer_.get(), 0.0f);

			// R45 #8：两栏之间唯一的 1px 竖线。真实场景元素（Floating lane），
			// zIndex = 0 → 不进命中索引；位置/纵向留白由 UpdateSplitLayout() 每帧按两栏几何重算。
			auto divider = std::make_unique<SplitDivider>(outlineColor_, hwnd_);
			splitDivider_ = divider.get();
			host_.AddSceneComponent("gallery.split.divider", std::move(divider),
				SceneGraph::Lane::Floating, false);

			host_.SetCacheDiagnostics(true);

			// ---- 左栏：R45 分类树（ui::TreeView；R25 可组合 Row）+ 搜索框 + 主题 Select ----
			AddNav(L"brand", std::make_unique<gd::TextBlock>(L"控件画廊", dwriteFactory_, titleFormat_, textColor_), 36.0f, false);
			AddNav(L"hint", std::make_unique<gd::TextBlock>(L"点分类只折叠，点控件才切页。", dwriteFactory_, captionFormat_, mutedTextColor_), 24.0f, false);

			catalog::CatalogDeps navDeps = MakeCatalogDeps();
			// R45 v2：搜索框（标题下方、分类树上方；h36、放大镜、placeholder、Esc 清空）。
			// 用 inputs track 的 detail::InputField（ui::Input 的组件本体），不新造输入控件。
			{
				fusion::ui::detail::InputOptions searchOptions;
				searchOptions.placeholder = catalog::kNavSearchPlaceholder;
				searchOptions.prefixIcon = catalog::kNavSearchIcon;
				searchOptions.clearable = true;
				auto field = std::make_unique<fusion::ui::detail::InputField>(std::move(searchOptions),
					dwriteFactory_, bodyFormat_, iconFormat_, [this]() {
						// 触发线程可能是 TSF/窗口线程：只置脏位，帧首在渲染线程读文本并过滤。
						searchDirty_.store(true, std::memory_order_release);
						if (requestRedraw_) {
							requestRedraw_();
						}
					});
				navSearch_ = field.get();
				navSearchComponent_ = field.get();
				field->bounds = D2D1::RectF(0.0f, 0.0f, gd::kGalleryColumnWidth - 48.0f, 36.0f);
				// 命中/绘制同序（R15）：导航卡表面 z=1，栏内控件必须 z=2 才能压过表面。
				// 之前这里是 1：命中索引同 z 时先命中的是卡片（后加入的控件被 `<= bestZ`
				// 跳过），左栏的搜索框/树全部收不到 WM_LBUTTONDOWN（点击像"没反应"）。
				field->zIndex = 2;
				navColumn_->AddRaw(field.get(), 36.0f);
				host_.AddSceneComponent("gallery.nav.search", std::move(field), SceneGraph::Lane::Default, true);
			}
			auto& tree = navDeps.Add<ui::TreeView>(ui::TreeView::Options{
				.tree = { .rowHeight = kNavRowHeight, .indent = 24.0f, .checkable = false, .multiSelect = false },
				.preferredHeight = kNavTreeHeight });
			navTreeFacade_ = &tree;
			tree.RowFactory([this](const fusion::ui::TreeNode& node) { return MakeNavRow(node); });
			tree.OnSelectionChanged([this](std::wstring_view id) { OnNavSelection(id); });
			for (const auto& category : catalog::kCategories) {
				tree.AddNode(L"", fusion::ui::TreeNode{ .id = category.id, .text = category.name, .hasChildren = true });
				for (int i = 0; i < category.leafCount; ++i) {
					const catalog::LeafSpec& leaf = catalog::kLeaves[static_cast<size_t>(category.firstLeaf + i)];
					tree.AddNode(category.id, fusion::ui::TreeNode{ .id = leaf.id, .text = leaf.name, .hasChildren = false });
				}
			}
			// 初始展开：有注册表记录就按记录（空列表 = 全部收起）；没有记录才默认展开"基础 / 反馈"。
			std::vector<std::wstring> expanded = navState_.expandedCategories;
			if (!navState_.fromRegistry && expanded.empty()) {
				expanded.emplace_back(catalog::kCategories[0].id);
			}
			for (const auto& id : expanded) {
				// 第一次 expand() 会先同步插入队列里的全部节点（构造期语义）。
				if (catalog::CategoryIndex(id) >= 0) {
					tree.expand(id);
				}
			}
			int initialPage = catalog::LeafIndex(navState_.selectedPage);
			if (initialPage < 0) {
				initialPage = catalog::LeafIndex(L"button");
			}
			if (initialPage < 0) {
				initialPage = 0;
			}
			navInitialPage_ = initialPage;
			selectedLeafId_ = catalog::kLeaves[static_cast<size_t>(initialPage)].id;
			tree.selectedId = selectedLeafId_;
			auto treeComponent = tree.ReleaseComponent();
			treeComponent->bounds = D2D1::RectF(0.0f, 0.0f, gd::kGalleryColumnWidth - 48.0f, kNavTreeHeight);
			treeComponent->zIndex = 2;   // 与搜索框/页内容同规则：内容必须在滚动表面（z=1）之上
			navTree_ = dynamic_cast<fusion::ui::detail::TreeView*>(treeComponent.get());
			aver::verify(navTree_ != nullptr, "gallery nav: TreeView facade 的组件必须是 detail::TreeView");
			// R45：左栏任何状态（idle/hover/focus）都不得有外圈边框/焦点环；
			// 键盘焦点只靠选中行的 accent 背景体现。
			navTree_->focusRing = false;
			navColumn_->AddRaw(treeComponent.get(), kNavTreeHeight);
			host_.AddSceneComponent("gallery.nav.tree", std::move(treeComponent), SceneGraph::Lane::Default, true);

			// R45 v3：主题切换从底栏挪到右页标题行右上角——ghost icon 按钮 + Popup 菜单。
			// 按钮/气泡/菜单都不参与左栏纵向堆叠，窗口再矮也不会被截断。
			{
				auto button = std::make_unique<ThemeIconButton>(dwriteFactory_, iconFormat_, [this]() {
					OpenThemeMenu();
				});
				themeButton_ = button.get();
				button->bounds = D2D1::RectF(0.0f, 0.0f, ThemeIconButton::kSize, ThemeIconButton::kSize);
				host_.AddSceneComponent("gallery.page.theme.button", std::move(button),
					SceneGraph::Lane::Floating, true);

				auto tooltip = std::make_unique<ThemeTooltip>(dwriteFactory_, captionFormat_);
				tooltip->Attach(themeButton_);
				themeTooltip_ = tooltip.get();
				host_.AddSceneComponent("gallery.page.theme.tooltip", std::move(tooltip),
					SceneGraph::Lane::Popup, false);

				std::vector<std::wstring> labels(std::begin(catalog::kThemeLabels), std::end(catalog::kThemeLabels));
				auto menu = std::make_unique<ThemeMenu>(
					::ui::detail::MakeOverlayStyle(widgetContext_), dwriteFactory_, iconFormat_,
					std::move(labels), 0, [this](int index) { ApplyThemePick(index); });
				themeMenu_ = menu.get();
				host_.AddSceneComponent("gallery.page.theme.menu", std::move(menu),
					SceneGraph::Lane::Popup, false);
			}
			// facade 本体由场景持有（组件所有权已经交给宿主）。
			for (auto& widget : navDeps.facades) {
				pageWidgets_.push_back(std::move(widget));
			}
			navDeps.facades.clear();
			navDeps.rows.clear();

			pageIdsByPage_.resize(static_cast<size_t>(PageCount()));
			pagePopups_.resize(static_cast<size_t>(PageCount()));
			pageStages_.resize(static_cast<size_t>(PageCount()));
			pageShowHooks_.resize(static_cast<size_t>(PageCount()));
			pageHideHooks_.resize(static_cast<size_t>(PageCount()));
			pageTitleByPage_.assign(static_cast<size_t>(PageCount()), nullptr);
			pageBuilt_.assign(static_cast<size_t>(PageCount()), false);
			ShowPage(navInitialPage_);
		}
		void ClearPage() {
			// 所有已构建页面的控件都要还回场景再析构（退出时一次性清空）。
			for (auto& ids : pageIdsByPage_) {
				for (const auto& id : ids) {
					host_.RemoveSceneComponentById(id);
				}
				ids.clear();
			}
			pageIds_.clear();
			pageComponentById_.clear();
			pageRowById_.clear();
			for (auto& popups : pagePopups_) {
				popups.clear();
			}
			for (auto& stages : pageStages_) {
				stages.clear();
			}
			for (auto& hooks : pageShowHooks_) {
				hooks.clear();
			}
			for (auto& hooks : pageHideHooks_) {
				hooks.clear();
			}
			pageTitleByPage_.assign(pageTitleByPage_.size(), nullptr);
			pageBuilt_.assign(pageBuilt_.size(), false);
			currentPage_ = -1;
		}

		void AddNav(const wchar_t* id, std::unique_ptr<UIComponent> component, float height, bool focusable) {
			component->bounds = D2D1::RectF(0.0f, 0.0f, gd::kGalleryColumnWidth - 48.0f, height);
			component->zIndex = 2;   // 内容在滚动表面（z=1）之上；命中索引要求 z>0
			std::string key = "gallery.nav." + ToAscii(id);
			UIComponent* raw = component.get();
			if (navColumn_ != nullptr) {
				navColumn_->AddRaw(raw, height);
			}
			host_.AddSceneComponent(key, std::move(component), SceneGraph::Lane::Default, focusable);
		}

		// ---- R45 分类树 ----
		fusion::ui::detail::TreeView* NavTree() {
			return navTree_;
		}
		const fusion::ui::detail::TreeView* NavTree() const {
			return navTree_;
		}

		static std::wstring ToWide(float value) {
			return std::to_wstring(static_cast<long long>(value));
		}

		// R25 可组合 Row：分类 = 文本（chevron 由树画）；叶子 = 缩进 + 文本 + Badge + 8DIP 预留。
		// R45 v2：叶子行不再画文件图标，分类行也不画分类图标（只留 chevron + 名称）。
		fusion::ui::RowSpec MakeNavRow(const fusion::ui::TreeNode& node) {
			fusion::ui::RowSpec spec;
			spec.gap = 8.0f;
			if (node.id == catalog::kNavEmptyRowId) {
				// 无匹配：整棵树只有这一行（Empty 态），用 muted-foreground 文本。
				spec.parts.push_back(fusion::ui::RowPart{ .kind = fusion::ui::RowPart::Kind::Text,
					.text = node.text, .hasColor = true, .color = widgetContext_.tokens.mutedForeground });
				return spec;
			}
			if (catalog::CategoryIndex(node.id) >= 0) {
				spec.parts.push_back(fusion::ui::RowPart{ .kind = fusion::ui::RowPart::Kind::Text, .text = node.text });
				return spec;
			}
			const int leafIndex = catalog::LeafIndex(node.id);
			spec.parts.push_back(fusion::ui::RowPart{ .kind = fusion::ui::RowPart::Kind::Text, .text = node.text });
			const wchar_t* badge = leafIndex >= 0 ? catalog::kLeaves[static_cast<size_t>(leafIndex)].badge : L"";
			if (badge != nullptr && badge[0] != L'\0') {
				const std::wstring label = badge;
				const float badgeWidth = (std::max)(34.0f, static_cast<float>(label.size()) * 7.0f + 16.0f);
				const ::ui::ThemeTokens tokens = widgetContext_.tokens;
				IDWriteTextFormat* format = badgeFormat_.Get();
				fusion::ui::RowPart part{ .kind = fusion::ui::RowPart::Kind::Custom, .width = badgeWidth, .id = L"badge" };
				part.drawCustom = [label, format, tokens, badgeWidth](ID2D1DeviceContext* context, const D2D1_RECT_F& rect, bool) {
					if (context == nullptr || format == nullptr) {
						return;
					}
					const float height = 20.0f;
					const float centerY = (rect.top + rect.bottom) * 0.5f;
					const D2D1_RECT_F box = D2D1::RectF(rect.left, centerY - height * 0.5f,
						rect.left + badgeWidth, centerY + height * 0.5f);
					const D2D1_ROUNDED_RECT rounded = D2D1::RoundedRect(box, 4.0f, 4.0f);
					ComPtr<ID2D1SolidColorBrush> fill;
					if (SUCCEEDED(context->CreateSolidColorBrush(tokens.secondary, &fill)) && fill) {
						context->FillRoundedRectangle(rounded, fill.Get());
					}
					ComPtr<ID2D1SolidColorBrush> stroke;
					if (SUCCEEDED(context->CreateSolidColorBrush(tokens.ring, &stroke)) && stroke) {
						context->DrawRoundedRectangle(rounded, stroke.Get(), 1.0f);
					}
					ComPtr<ID2D1SolidColorBrush> text;
					if (SUCCEEDED(context->CreateSolidColorBrush(tokens.mutedForeground, &text)) && text) {
						context->DrawTextW(label.c_str(), static_cast<UINT32>(label.size()), format, box, text.Get(),
							D2D1_DRAW_TEXT_OPTIONS_CLIP);
					}
				};
				spec.parts.push_back(std::move(part));
			}
			// R35/R45：滚动条 8DIP 预留带，条不压行文本。
			spec.parts.push_back(fusion::ui::RowPart{ .kind = fusion::ui::RowPart::Kind::Custom, .width = 8.0f, .id = L"reserve" });
			return spec;
		}

		void OnNavSelection(std::wstring_view id) {
			if (suppressNavCallback_) {
				return;
			}
			pendingSelectionRestore_ = false;
			if (id == catalog::kNavEmptyRowId) {
				return;   // Empty 行不是条目
			}
			const int categoryIndex = catalog::CategoryIndex(id);
			if (categoryIndex >= 0) {
				// 分类行点击 = 只展开/折叠，右页保持不变。
				if (!NavSelectionFromMouse()) {
					return;   // 键盘移动/Enter：TreeView 已经处理展开
				}
				if (!NavPointerOnArrow()) {
					if (auto* tree = NavTree()) {
						tree->toggleExpand(id);
					}
				}
				// 不把选中项拨回叶子：ApplySelectedIdFromProperty 会自动展开父分类，
				// 会把刚折叠的分类又弹开；右页本来就保持不动，这里只展开/折叠。
				return;
			}
			const int leafIndex = catalog::LeafIndex(id);
			if (leafIndex < 0) {
				return;
			}
			// 过滤后恢复选中：同一叶子重复选中不重复请求切页。
			if (selectedLeafId_ == id && currentPage_ == leafIndex) {
				return;
			}
			// 叶子行点击才切页（同一时刻只有一页）。
			selectedLeafId_ = catalog::kLeaves[static_cast<size_t>(leafIndex)].id;
			if (autoDriving_) {
				ShowPage(leafIndex);
			}
			else if (pageRequest_) {
				pageRequest_(leafIndex);
			}
			else {
				ShowPage(leafIndex);
			}
		}

		// 这次选中变化是否由指针点击触发（物理左键按下 / 自动模式内部合成点击）。
		bool NavSelectionFromMouse() const {
			if (syntheticNavClick_) {
				return true;
			}
			return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
		}

		// 指针是否点在 chevron 槽里（TreeView 已 toggle 过，避免二次反转）。
		bool NavPointerOnArrow() {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return false;
			}
			D2D1_POINT_2F point{};
			if (syntheticNavClick_) {
				point = syntheticNavPoint_;
			}
			else {
				POINT cursor{};
				if (hwnd_ == nullptr || !GetCursorPos(&cursor)) {
					return false;
				}
				ScreenToClient(hwnd_, &cursor);
				const float scale = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
				point = D2D1::Point2F(static_cast<float>(cursor.x) / scale, static_cast<float>(cursor.y) / scale);
			}
			const size_t row = tree->RowFromClientPoint(point);
			if (row == fusion::ui::detail::kNoVirtualRow) {
				return false;
			}
			const auto probe = tree->ProbeRowLayout(row);
			return probe.hasArrow && point.x >= probe.arrow.left - 2.0f && point.x <= probe.arrow.right + 2.0f;
		}

		// ---- R45 v2：左栏搜索（实时过滤 53 叶子 / 自动展开命中分类 / Empty 态）----
		// 只在渲染线程调用（CommitFrame / 自动驱动的帧回调 / 预热收尾）。
		void SetNavSearchTextImmediate(std::wstring text) {
			if (navSearch_ != nullptr && navSearch_->Text() != text) {
				navSearch_->SetText(text);
			}
			ApplyNavSearchText(std::move(text));
		}

		void ApplyNavSearchText(std::wstring text) {
			if (text == currentQuery_) {
				return;
			}
			const bool wasFiltering = !currentQuery_.empty();
			if (!wasFiltering && !text.empty()) {
				// 第一次进入过滤：记住用户原来的展开集合，清空查询时恢复。
				expandedBeforeFilter_.clear();
				if (auto* tree = NavTree()) {
					for (const auto& category : catalog::kCategories) {
						if (tree->IsExpanded(category.id)) {
							expandedBeforeFilter_.emplace_back(category.id);
						}
					}
				}
			}
			currentQuery_ = std::move(text);
			RebuildNavTree();
		}

		void RebuildNavTree() {
			auto* tree = NavTree();
			if (tree == nullptr) {
				return;
			}
			const bool filtering = !currentQuery_.empty();
			lastMatchCount_ = catalog::MatchedLeafCount(currentQuery_);
			pendingSelectionRestore_ = false;
			tree->Clear();
			if (lastMatchCount_ == 0) {
				// Empty 态：整棵树只有一行提示（不可选、不切页）。
				tree->AddNode(L"", fusion::ui::TreeNode{
					.id = catalog::kNavEmptyRowId, .text = catalog::kNavEmptyText, .hasChildren = false });
				return;
			}
			std::vector<std::wstring> expandIds;
			for (const auto& category : catalog::kCategories) {
				int matchedInCategory = 0;
				for (int i = 0; i < category.leafCount; ++i) {
					if (catalog::LeafNameMatches(catalog::kLeaves[static_cast<size_t>(category.firstLeaf + i)], currentQuery_)) {
						++matchedInCategory;
					}
				}
				if (filtering && matchedInCategory == 0) {
					continue;   // 过滤时隐藏没有命中的分类
				}
				tree->AddNode(L"", fusion::ui::TreeNode{ .id = category.id, .text = category.name, .hasChildren = true });
				for (int i = 0; i < category.leafCount; ++i) {
					const catalog::LeafSpec& leaf = catalog::kLeaves[static_cast<size_t>(category.firstLeaf + i)];
					if (!catalog::LeafNameMatches(leaf, currentQuery_)) {
						continue;
					}
					tree->AddNode(category.id, fusion::ui::TreeNode{ .id = leaf.id, .text = leaf.name, .hasChildren = false });
				}
				if (filtering) {
					expandIds.emplace_back(category.id);   // 命中即自动展开所属分类
				}
			}
			if (!filtering) {
				// 清空查询：恢复过滤前的展开集合（用户视角 = 回到原来的树）。
				expandIds = expandedBeforeFilter_;
			}
			for (const auto& id : expandIds) {
				tree->expand(id);
			}
			// 选中行在下一帧（树已重排）恢复，避免用旧的 flat 行号。
			if (catalog::LeafIndex(selectedLeafId_) >= 0) {
				const int category = catalog::LeafCategoryIndex(catalog::LeafIndex(selectedLeafId_));
				const bool visible = category >= 0
					&& (!filtering || catalog::LeafNameMatches(
						catalog::kLeaves[static_cast<size_t>(catalog::LeafIndex(selectedLeafId_))], currentQuery_));
				if (visible) {
					pendingSelectionRestore_ = true;
				}
			}
		}

		// 帧首：树在上一帧已经按新结构重排，这里按 id 找回行并恢复选中高亮。
		void RestoreNavSelectionIfPending() {
			if (!pendingSelectionRestore_) {
				return;
			}
			pendingSelectionRestore_ = false;
			auto* tree = NavTree();
			if (tree == nullptr || selectedLeafId_.empty()) {
				return;
			}
			const size_t row = tree->RowIndexOf(selectedLeafId_);
			if (row == fusion::ui::detail::kNoVirtualRow) {
				return;
			}
			suppressNavCallback_ = true;
			tree->selectRow(row, fusion::ui::KeyModifiers{});
			suppressNavCallback_ = false;
		}

		// ---- R45 v3：主题按钮锚定 / 菜单开合 ----
		static bool SameRect(const D2D1_RECT_F& lhs, const D2D1_RECT_F& rhs) {
			return std::fabs(lhs.left - rhs.left) <= 0.01f && std::fabs(lhs.top - rhs.top) <= 0.01f
				&& std::fabs(lhs.right - rhs.right) <= 0.01f && std::fabs(lhs.bottom - rhs.bottom) <= 0.01f;
		}

		public:
		// ---- R45 #8：两栏之间 1px 竖分隔线 ----
		// 宿主的两栏 gap 固定 24DIP；验收要求"左栏—线—右栏"各 16DIP，
		// 所以把左栏卡片的右缘收进 9DIP（左栏内容按原宽度排版，右缘只会多出留白，
		// 不会压缩文字），得到 16 + 1 + 16 = 33DIP 的栏间空档。
		// 分隔线画在右栏左缘左侧 17DIP 处：与左栏边缘 16DIP、与右栏 16DIP。
		void UpdateSplitLayout() {
			if (navScroll_ == nullptr || pageScroll_ == nullptr || splitDivider_ == nullptr) {
				return;
			}
			// 两栏几何由 root Row + 两个 Column 决定（宿主只跑 root_->Arrange）；
			// 这里只把 1px 分隔线放到两栏正中：与左栏 16DIP、与右栏 16DIP。
			const D2D1_RECT_F left = navScroll_->Bounds();
			const D2D1_RECT_F right = pageScroll_->Bounds();
			if (right.right - right.left <= 1.0f || left.bottom - left.top <= 1.0f) {
				return;
			}
			// 与 98670b6 逐像素一致：内容按 300 宽布局（不受影响），只把左栏**表面**
			// 右缘收进 33DIP → 表面右缘与分隔线 16DIP、分隔线与右栏 16DIP。
			const float leftRight = right.left - (kSplitMargin * 2.0f + kSplitLineWidth);
			if (std::fabs(left.right - leftRight) > 0.01f) {
				navScroll_->bounds = D2D1::RectF(left.left, left.top, leftRight, left.bottom);
			}
			const float dividerLeft = right.left - kSplitMargin - kSplitLineWidth;
			splitDivider_->bounds = D2D1::RectF(dividerLeft, left.top + kSplitMargin,
				dividerLeft + kSplitLineWidth, left.bottom - kSplitMargin);
		}

		// 验收读数：0 表示右页没有画出任何边框。
		int RightDrawnBorderCount() const {
			if (pageScroll_ == nullptr) {
				return -1;
			}
			int drawn = 0;
			for (const auto& edge : pageScroll_->GetSurfaceStyle().edges) {
				if (edge.Draws()) {
					++drawn;
				}
			}
			return drawn;
		}
		bool RightBorderless() const {
			if (pageScroll_ == nullptr) {
				return false;
			}
			const auto& style = pageScroll_->GetSurfaceStyle();
			for (const auto& edge : style.edges) {
				if (edge.Draws()) {
					return false;
				}
			}
			return style.radius.topLeft <= 0.01f && style.radius.topRight <= 0.01f
				&& style.radius.bottomRight <= 0.01f && style.radius.bottomLeft <= 0.01f;
		}
		D2D1_RECT_F SplitDividerBounds() const {
			return splitDivider_ != nullptr ? splitDivider_->Bounds() : D2D1::RectF();
		}
		float SplitDividerPhysicalPx() const {
			return splitDivider_ != nullptr ? splitDivider_->PhysicalWidth() : 0.0f;
		}
		// 分隔线颜色必须解析成当前主题的 tokens.border（R19 主题切换跟随）。
		bool SplitDividerColorIsBorder() const {
			if (splitDivider_ == nullptr) {
				return false;
			}
			const D2D1_COLOR_F resolved = ::ui::detail::ResolveThemeColor(outlineColor_);
			const D2D1_COLOR_F border = ::ui::detail::ActiveThemeTokens().border;
			return std::fabs(resolved.r - border.r) <= 0.002f
				&& std::fabs(resolved.g - border.g) <= 0.002f
				&& std::fabs(resolved.b - border.b) <= 0.002f;
		}
		float SplitDividerTopInset() const {
			if (splitDivider_ == nullptr || navScroll_ == nullptr) {
				return -1.0f;
			}
			return splitDivider_->Bounds().top - navScroll_->Bounds().top;
		}
		float SplitDividerBottomInset() const {
			if (splitDivider_ == nullptr || navScroll_ == nullptr) {
				return -1.0f;
			}
			return navScroll_->Bounds().bottom - splitDivider_->Bounds().bottom;
		}
		float SplitDividerLeftGap() const {
			if (splitDivider_ == nullptr || navScroll_ == nullptr) {
				return -1.0f;
			}
			return splitDivider_->Bounds().left - navScroll_->Bounds().right;
		}
		float SplitDividerRightGap() const {
			if (splitDivider_ == nullptr || pageScroll_ == nullptr) {
				return -1.0f;
			}
			return pageScroll_->Bounds().left - splitDivider_->Bounds().right;
		}

	private:
		// R48：Popup lane 的控件由宿主直接 Render，脏标记不会经由渲染引擎清账。
		// 完全关闭（含淡出结束）后清一次；打开/淡出中 HasOpenPopup() 为真，保持原样。
		void AcknowledgeClosedPopups() {
			const auto clear = [](UIComponent* component) {
				if (component != nullptr && component->IsPopupLayer() && !component->HasOpenPopup()) {
					component->AcknowledgeStaticRecording();
				}
			};
			clear(themeMenu_);
			clear(themeTooltip_);
			for (const auto& [id, component] : pageComponentById_) {
				(void)id;
				clear(component);
			}
		}

		// 每帧按"当前页标题行的真实 bounds"重算按钮位置（标题 40 高，按钮 32 高，垂直居中），
		// 右缘内缩 16；再按右卡视口决定显隐（标题滚出视口时按钮一起消失，不画到卡片外）。
		void UpdatePagePopupBounds() {
			if (currentPage_ < 0 || static_cast<size_t>(currentPage_) >= pagePopups_.size()) {
				return;
			}
			const D2D1_RECT_F viewport = OverlayViewport();
			for (auto* popup : pagePopups_[static_cast<size_t>(currentPage_)]) {
				if (popup != nullptr && !SameRect(popup->Bounds(), viewport)) {
					popup->bounds = viewport;
				}
			}
		}

		void UpdateThemeButtonLayout() {
			if (!themeButton_ || !themeMenu_ || pageScroll_ == nullptr) {
				return;
			}
			const D2D1_RECT_F card = pageScroll_->Bounds();
			// 卡片 = 客户端视口内缩 24；菜单视口必须覆盖整窗（Popup lane 不裁剪）。
			const D2D1_RECT_F viewport = D2D1::RectF(card.left - 24.0f, card.top - 24.0f,
				card.right + 24.0f, card.bottom + 24.0f);
			themeMenu_->bounds = viewport;
			if (currentPage_ < 0 || static_cast<size_t>(currentPage_) >= pageTitleByPage_.size()) {
				themeButton_->visible = false;
				return;
			}
			UIComponent* title = pageTitleByPage_[static_cast<size_t>(currentPage_)];
			if (title == nullptr || !title->Visible()) {
				themeButton_->visible = false;
				return;
			}
			const D2D1_RECT_F header = title->Bounds();
			const float left = header.right - 16.0f - ThemeIconButton::kSize;
			const float top = (header.top + header.bottom) * 0.5f - ThemeIconButton::kSize * 0.5f;
			const D2D1_RECT_F desired = D2D1::RectF(left, top, left + ThemeIconButton::kSize,
				top + ThemeIconButton::kSize);
			if (!SameRect(themeButton_->Bounds(), desired)) {
				themeButton_->bounds = desired;
			}
			const bool visible = desired.top >= card.top + 1.0f && desired.bottom <= card.bottom - 1.0f
				&& desired.left >= card.left + 1.0f && desired.right <= card.right - 1.0f;
			themeButton_->visible = visible;
			themeMenu_->SetAnchorRect(desired);
		}

		void OpenThemeMenu() {
			if (!themeButton_ || !themeMenu_) {
				return;
			}
			// 先让按钮拿到焦点，再 Open()：OverlayBase 关闭时会把焦点还给它。
			host_.FocusComponentForTest(themeButton_);
			::fusion::ui::detail::overlay::SetFocusBridge(host_.FocusedComponent(),
				[this](UIComponent* component) { host_.FocusComponentForTest(component); });
			themeMenu_->SetSelected(themeIndex_);
			themeMenu_->SetAnchorRect(themeButton_->Bounds());
			if (!themeMenu_->MenuOpen()) {
				themeMenu_->Open();
			}
			if (requestRedraw_) {
				requestRedraw_();
			}
		}

		void ApplyThemePick(int index) {
			themeIndex_ = index;
			const bool dark = index == 1 || index == 3;   // Dark / Brand 都是暗色
			if (themeButton_ != nullptr) {
				themeButton_->SetDark(dark);
			}
			themeCommandLast_ = index;
			if (themeCommand_) {
				themeCommand_(index);
			}
			if (requestRedraw_) {
				requestRedraw_();
			}
		}

		// 展开状态/选中项一变就写 HKCU\Software\FusionWindow\Gallery（不是每帧写）。
		void PersistNavIfChanged() {
			auto* tree = NavTree();
			if (tree == nullptr || !persistNav_) {
				return;
			}
			// R45 v2：过滤期间的展开状态是搜索的临时产物，不写注册表。
			if (!currentQuery_.empty()) {
				return;
			}
			NavPersistState state;
			for (const auto& category : catalog::kCategories) {
				if (tree->IsExpanded(category.id)) {
					state.expandedCategories.emplace_back(category.id);
				}
			}
			state.selectedPage = selectedLeafId_;
			state.fromRegistry = true;
			if (state.selectedPage == lastPersisted_.selectedPage
				&& state.expandedCategories == lastPersisted_.expandedCategories) {
				return;
			}
			lastPersisted_ = state;
			persistNav_(state);
		}

		void AddPage(const wchar_t* id, std::unique_ptr<UIComponent> component, float height, bool focusable) {
			component->bounds = D2D1::RectF(0.0f, 0.0f, gd::kGalleryColumnWidth - 48.0f, height);
			component->zIndex = 2;   // 内容在滚动表面（z=1）之上
			// 先隐藏，由 ShowPage 决定谁可见：构建中途不会闪出半页控件。
			// 用 SetOwnerHidden 而不是 visible 属性——布局每帧都会把卡片里的控件
			// 强行设为可见，属性层面藏不住。
			component->SetOwnerHidden(true);
			UIComponent* raw = component.get();
			std::string key = "gallery.page." + std::to_string(pageSeq_++) + "." + ToAscii(id);
			if (pageColumn_ != nullptr) {
				pageColumn_->AddRaw(raw, height);
			}
			host_.AddSceneComponent(key, std::move(component), SceneGraph::Lane::Default, focusable);
			if (buildingPage_ >= 0) {
				const size_t page = static_cast<size_t>(buildingPage_);
				pageIdsByPage_[page].push_back(key);
				// 探针查找表：页内短 id 唯一（同一页不会出现重复 id）。
				pageComponentById_[std::to_string(buildingPage_) + "." + ToAscii(id)] = raw;
				pageRowById_[key] = raw;
			}
			pageIds_.push_back(std::move(key));
		}

		// 场景 id 只用于查找，中文一律映射成 'x' 保证 id 稳定。
		static std::string ToAscii(const wchar_t* text) {
			std::string out;
			for (const wchar_t* p = text; p && *p; ++p) {
				out.push_back(*p < 128 ? static_cast<char>(*p) : 'x');
			}
			return out;
		}

		void CreateFormats() {
			auto make = [this](float size, DWRITE_FONT_WEIGHT weight, ComPtr<IDWriteTextFormat>& out) {
				if (FAILED(dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
					DWRITE_FONT_STRETCH_NORMAL, size, L"zh-cn", &out)) || !out) {
					return;
				}
				out->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
				out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
				out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
			};
			make(24.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, titleFormat_);
			make(13.0f, DWRITE_FONT_WEIGHT_NORMAL, bodyFormat_);
			make(11.5f, DWRITE_FONT_WEIGHT_NORMAL, captionFormat_);
			// R45：叶子 Badge 文本 12px。
			make(12.0f, DWRITE_FONT_WEIGHT_NORMAL, badgeFormat_);
			if (badgeFormat_) {
				badgeFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
				badgeFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
			}
			// R45 v2：图标字体（搜索框放大镜 / Select 的 chevron 与 check）。
			// 优先 Segoe Fluent Icons，Win10 回退 Segoe MDL2 Assets。
			for (const wchar_t* family : { L"Segoe Fluent Icons", L"Segoe MDL2 Assets" }) {
				if (SUCCEEDED(dwriteFactory_->CreateTextFormat(family, nullptr, DWRITE_FONT_WEIGHT_NORMAL,
					DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.0f, L"zh-cn", &iconFormat_))) {
					break;
				}
				iconFormat_.Reset();
			}
			if (iconFormat_) {
				iconFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
				iconFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
				iconFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
			}
			// 输入框单独一份：段落必须顶部对齐。make() 里统一设的是 CENTER，
			// 这里覆盖掉，等价于 demo 的 fieldFormat_->SetParagraphAlignment(NEAR)。
			make(13.0f, DWRITE_FONT_WEIGHT_NORMAL, fieldFormat_);
			if (fieldFormat_) {
				fieldFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
			}
		}

		void Note(std::wstring_view text) {
			lastInteraction_.assign(text);
		}

		// M2-b：facade 的构造上下文。主题取画廊自己的调色板（与旧实现逐项对齐）：
		// 主按钮的 primaryColor 在基线里就是 accent（不是主题默认的近黑），
		// caption 是 11.5pt（主题默认 12），字体是 Microsoft YaHei UI。
		void BuildWidgetContext() {
			// R19：facade 控件颜色统一从 tokens 取（light 默认）；字体/字号保留画廊基线。
			ui::Theme theme = ui::Theme::Light();
			theme.bodyFontSize = 13.0f;
			theme.captionFontSize = 11.5f;
			theme.fontFamily = L"Microsoft YaHei UI";
			// 画廊遗留组件（gd::*）仍用自有调色板：登记"颜色 → token 角色"，
			// 这样运行期切 Light/Dark/brand 时它们也跟着换色。
			using ::ui::detail::ThemeColorRole;
			::ui::detail::RegisterThemeColorSource(surfaceColor_, ThemeColorRole::Background);
			::ui::detail::RegisterThemeColorSource(surfaceAltColor_, ThemeColorRole::Muted);
			::ui::detail::RegisterThemeColorSource(outlineColor_, ThemeColorRole::Border);
			::ui::detail::RegisterThemeColorSource(accentColor_, ThemeColorRole::Primary);
			::ui::detail::RegisterThemeColorSource(accentSoftColor_, ThemeColorRole::Primary);
			::ui::detail::RegisterThemeColorSource(textColor_, ThemeColorRole::Foreground);
			::ui::detail::RegisterThemeColorSource(mutedTextColor_, ThemeColorRole::MutedForeground);
			// R16：gallery 也走 FontRegistry；默认链与主题字体一致。
			fusion::ui::FontSpec defaultFont;
			defaultFont.families = { theme.fontFamily, L"Microsoft YaHei", L"Segoe UI Emoji" };
			defaultFont.size = theme.bodyFontSize;
			fonts_.Initialize(dwriteFactory_, std::move(defaultFont));
			widgetContext_.fonts = &fonts_;
			widgetContext_.dwriteFactory = dwriteFactory_;
			widgetContext_.d2dFactory = d2dFactory_;
			widgetContext_.theme = std::move(theme);
			widgetContext_.tokens = widgetContext_.theme.tokens;
			widgetContext_.requestRedraw = requestRedraw_;
		}

		UiHost& host_;
		std::function<void()> requestRedraw_;
		// M2-b：页面里 facade 控件（组件所有权在宿主，facade 由本场景持有）。
		std::vector<std::unique_ptr<ui::WidgetFacade>> pageWidgets_;
		// 页面工厂持有的非 facade 宿主（SplitView 分隔条宿主）；组件活着时它必须活着。
		std::vector<std::unique_ptr<catalog::PageOwnerBase>> pageOwners_;
		// 每页的弹层组件（Popup lane）；切页/销毁时逐个 Close。
		std::vector<std::vector<fusion::ui::detail::overlay::OverlayBase*>> pagePopups_;
		// 每页的固定舞台控件（选择器类：本体小、弹层大）。
		struct PageStage {
			UIComponent* component = nullptr;
			float y = 0.0f;
			float height = 40.0f;
		};
		std::vector<std::vector<PageStage>> pageStages_;
		// 每页的显隐钩子（进入本页 / 离开本页）。
		std::vector<std::vector<std::function<void()>>> pageShowHooks_;
		std::vector<std::vector<std::function<void()>>> pageHideHooks_;
		int pendingShowPage_ = -1;
		int pendingHidePage_ = -1;
		int pendingClickPage_ = -1;
		int pendingClickFrames_ = 0;
		// 页面行 id → 组件（只含 AddPage 加进来的真实行，不含弹层/舞台）。
		std::unordered_map<std::string, UIComponent*> pageRowById_;
		ui::detail::WidgetContext widgetContext_;
		fusion::ui::FontRegistry fonts_;
		std::vector<std::string> pageIds_;
		// 每页的控件 id（构建一次，之后只切显隐）。pageIds_ 只放当前页的，供自检统计。
		std::vector<std::vector<std::string>> pageIdsByPage_;
		// "页号.短id" -> 控件，供 FUSION_ANIM_PROBE 查找。
		std::unordered_map<std::string, UIComponent*> pageComponentById_;
		std::vector<bool> pageBuilt_;
		int buildingPage_ = -1;
		ComPtr<IDWriteFactory> dwriteFactory_;
		ComPtr<ID2D1Factory1> d2dFactory_;
		ComPtr<IDWriteTextFormat> titleFormat_;
		ComPtr<IDWriteTextFormat> bodyFormat_;
		// 输入框专用格式：段落顶部对齐（NEAR），与 demo 的 fieldFormat_ 一致
		// （ui/core/host.hpp:1214）。caret 与选区按行顶定位，若沿用 bodyFormat_ 的
		// PARAGRAPH_ALIGNMENT_CENTER，glyph 会被下推而 caret 留在行顶，看上去就是
		// "光标和选区没对齐文字"。
		ComPtr<IDWriteTextFormat> fieldFormat_;
		ComPtr<IDWriteTextFormat> captionFormat_;
		ComPtr<IDWriteTextFormat> badgeFormat_;
		// R45 v2：图标字体（Segoe Fluent Icons / MDL2 Assets）。
		ComPtr<IDWriteTextFormat> iconFormat_;
		// R45 分类树（左栏导航）
		static constexpr float kNavRowHeight = 40.0f;
		// R45 #8：两栏与 1px 竖线的留白（线到左栏/右栏各 16DIP）。
		static constexpr float kSplitMargin = 16.0f;
		static constexpr float kSplitLineWidth = 1.0f;
		// R45 v3：482 = 2px 内缩 + 12 行整行（40DIP）。主题按钮移出左栏后，
		// 树把之前给底部 Select 预留的高度收回来（482，不再有 442 的占位）。
		static constexpr float kNavTreeHeight = 482.0f;
		ui::TreeView* navTreeFacade_ = nullptr;
		fusion::ui::detail::TreeView* navTree_ = nullptr;
		// R45 v2：搜索框（ui::Input 的组件本体）与主题 Select（ui::Select 的组件本体）。
		// 组件所有权在宿主；这里只留探针裸指针。
		fusion::ui::detail::InputField* navSearch_ = nullptr;
		UIComponent* navSearchComponent_ = nullptr;
		// R45 v3：右页标题行 ghost 主题按钮 + Tooltip（Popup lane）+ DropdownMenu（Popup lane）。
		ThemeIconButton* themeButton_ = nullptr;
		ThemeTooltip* themeTooltip_ = nullptr;
		ThemeMenu* themeMenu_ = nullptr;
		int themeIndex_ = 0;
		std::vector<UIComponent*> pageTitleByPage_;
		std::wstring currentQuery_;
		std::vector<std::wstring> expandedBeforeFilter_;
		// 跨线程：窗口线程只写这三个原子，渲染线程在 CommitFrame 消费。
		std::atomic<bool> searchDirty_{ false };
		std::atomic<bool> searchFocused_{ false };
		std::atomic<int> pendingSearchKey_{ 0 };
		int lastMatchCount_ = static_cast<int>(catalog::kLeafCount);
		int themeCommandLast_ = -1;
		bool pendingSelectionRestore_ = false;
		bool suppressNavCallback_ = false;
		NavPersistState navState_;
		std::function<void(const NavPersistState&)> persistNav_;
		NavPersistState lastPersisted_;
		std::wstring selectedLeafId_;
		int navInitialPage_ = 0;
		bool autoDriving_ = false;
		bool syntheticNavClick_ = false;
		D2D1_POINT_2F syntheticNavPoint_{};
		size_t navScrollRow_ = fusion::ui::detail::kNoVirtualRow;
		HWND hwnd_ = nullptr;
		int currentPage_ = -1;
		// 预热进度：把所有页面提前画一遍，切页才不会第一次就重录。
		int warmupPage_ = 0;
		bool warmupFinished_ = false;
		int pageSeq_ = 0;
		std::wstring lastInteraction_;
		std::function<void(int)> pageRequest_;
		std::function<void(int)> themeCommand_;
		// 场景自建的容器树（宿主只认这棵 root；见 BuildGallery）。
		std::unique_ptr<ui::Container> rootContainer_;
		ui::Container* navColumn_ = nullptr;
		ui::Container* pageColumn_ = nullptr;
		// 两个滚动容器各自的表面组件（唯一 ScrollBar 实现；所有权在宿主）。
		gd::ScrollSurface* navScroll_ = nullptr;
		gd::ScrollSurface* pageScroll_ = nullptr;
		SplitDivider* splitDivider_ = nullptr;

		const D2D1_COLOR_F surfaceColor_ = gd::MakeColor(1.0f, 1.0f, 1.0f, 1.0f);
		const D2D1_COLOR_F surfaceAltColor_ = gd::MakeColor(0.964f, 0.965f, 0.973f, 1.0f);
		const D2D1_COLOR_F outlineColor_ = gd::MakeColor(0.89f, 0.89f, 0.91f, 1.0f);
		const D2D1_COLOR_F accentColor_ = gd::MakeColor(0.106f, 0.165f, 0.325f, 1.0f);
		const D2D1_COLOR_F accentSoftColor_ = gd::MakeColor(0.106f, 0.165f, 0.325f, 0.14f);
		const D2D1_COLOR_F textColor_ = gd::MakeColor(0.09f, 0.09f, 0.11f, 1.0f);
		const D2D1_COLOR_F mutedTextColor_ = gd::MakeColor(0.45f, 0.45f, 0.50f, 1.0f);
	};

}

#endif  // FUSION_GALLERY_GALLERY_SCENE_HPP
