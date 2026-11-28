#ifndef FUSION_UI_COMPONENTS_OVERLAYS_DIALOG_HPP
#define FUSION_UI_COMPONENTS_OVERLAYS_DIALOG_HPP

// Dialog：居中模态对话框（R7 Popup lane / R32 焦点作用域）。
//
//   · 圆角 12、遮罩 rgba(0,0,0,.8)、160ms 淡入 + scale 0.98→1；
//   · Esc / 点遮罩关闭；打开即捕获；关闭把焦点还给打开者；
//   · Tab 只在对话框内部循环（actions 至少 3 个时可验证），Shift+Tab 反向；
//   · 内部 action 支持 hover（100ms）与焦点环；Enter 触发当前焦点项。

#include "fusion/ui/components/overlays/popover.hpp"


namespace fusion::ui::detail::overlay {

	struct DialogOptions {
		std::wstring title = L"对话框";
		std::wstring description;
		std::vector<std::wstring> actions{ L"取消", L"确认" };
		// destructiveLast=true：最后一个 action 用 destructive 填充（AlertDialog）。
		bool destructiveLast = false;
		// alert=true：AlertDialog 变体（仅语义/测试可读）。
		bool alert = false;
		float width = 420.0f;
	};

	class Dialog : public OverlayBase {
	public:
		// ---- 三件套（R62 / 阶段 4）----
		//  Dialog 的 Options 就是外壳的字段集（title/description/actions/width/viewport
		//  按值；只有事件走 Events）。浮层不钉 width/height，因此 width 是 R62 的 Size。
		struct Options {
			std::wstring title = L"对话框";
			std::wstring description;
			std::vector<std::wstring> actions{ L"取消", L"确认" };
			bool destructiveLast = false;   // AlertDialog 用
			bool alert = false;             // AlertDialog 语义标记
			Size width = 420.0f;            // R62：面板宽度 = value
			D2D1_SIZE_F viewport{ 960.0f, 680.0f };
		};

		struct Slots {};
		struct Events { ::ui::Signal<int> action; };

		static constexpr bool kAcceptsChildren = true;

		template <class Context>
		Dialog(Options& options, Slots&, Events& events, const Context&)
			: OverlayBase(OverlayStyle{}),
			  options_(options),
			  events_(events) {
			onAction_ = [this](int index) { events_.action.Emit(index); };
		}

		// 派生类型（AlertDialog）把"翻译后的 Options"按值交进来：它没有自己的
		// Options 基类可引用，所以这里多一个右值入口，由 Dialog 自己持有。
		template <class Context>
		Dialog(Options&& options, Slots&, Events& events, const Context&)
			: OverlayBase(OverlayStyle{}),
			  storage_(std::in_place),
			  options_(storage_->options),
			  events_(events) {
			options_ = std::move(options);
			onAction_ = [this](int index) { events_.action.Emit(index); };
		}

		// 迁移期兼容构造（旧签名）。
		Dialog(OverlayStyle style, DialogOptions options, std::function<void(int)> onAction)
			: OverlayBase(std::move(style)),
			  storage_(std::in_place),
			  options_(storage_->options),
			  events_(storage_->events),
			  onAction_(std::move(onAction)) {
			storage_->options.title = std::move(options.title);
			storage_->options.description = std::move(options.description);
			storage_->options.actions = std::move(options.actions);
			storage_->options.destructiveLast = options.destructiveLast;
			storage_->options.alert = options.alert;
			storage_->options.width = Size{ options.width };
		}

	public:
		void InitializeLook(OverlayStyle style) { SetStyle(std::move(style)); }

	private:
		struct OwnedStorage {
			Options options;
			Slots slots;
			Events events;
		};
		std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
		Options& options_;
		Events& events_;
		std::function<void(int)> onAction_;

	public:

		float SurfaceRadius() const override { return 12.0f; }

		// Dialog 的淡入用 scale 0.98 -> 1（R18）。
		float SurfaceScale() const override { return 0.98f + 0.02f * OpenAlpha(); }

		[[nodiscard]] D2D1_RECT_F SurfaceRect() const override {
			const float width = (std::min)(options_.width.value, (bounds_.right - bounds_.left) - 32.0f);
			const float height = DesiredHeight();
			const float centerX = (bounds_.left + bounds_.right) * 0.5f;
			const float centerY = (bounds_.top + bounds_.bottom) * 0.5f;
			const float left = centerX - width * 0.5f;
			const float top = centerY - height * 0.5f;
			return D2D1::RectF(left, top, left + width, top + height);
		}

		[[nodiscard]] float DesiredHeight() const {
			float height = 24.0f + 28.0f + 16.0f + 36.0f + 24.0f;
			if (!options_.description.empty()) {
				height += 8.0f + 22.0f;
			}
			return height;
		}

		[[nodiscard]] int ActionCount() const {
			return static_cast<int>(options_.actions.size());
		}

		[[nodiscard]] D2D1_RECT_F ActionRect(int index) const {
			const D2D1_RECT_F surface = SurfaceRect();
			const int count = ActionCount();
			if (index < 0 || index >= count) {
				return D2D1::RectF();
			}
			const float buttonWidth = 96.0f;
			const float gap = 8.0f;
			const float total = static_cast<float>(count) * buttonWidth + static_cast<float>(count - 1) * gap;
			const float right = surface.right - 24.0f;
			const float left = right - total + static_cast<float>(index) * (buttonWidth + gap);
			const float top = surface.bottom - 24.0f - 36.0f;
			return D2D1::RectF(left, top, left + buttonWidth, top + 36.0f);
		}

		// 动作（测试/自动化用）：焦点循环。
		void focusNext() { CycleFocus(1); }
		void focusPrevious() { CycleFocus(-1); }

		// 直接触发某个 action（等价点击；0=取消，1=确认）。
		void ActivateAction(int index) { Activate(index); }

		[[nodiscard]] int FocusedIndex() const { return FocusIndex(); }

	protected:
		int InitialFocusIndex() const override {
			return ActionCount() > 0 ? ActionCount() - 1 : 0;
		}

		int FocusItemCount() const override { return ActionCount(); }

		void OnOpened() override {
			hoverAction_ = -1;
			pressedAction_ = -1;
			focusIndex_ = InitialFocusIndex();
		}

		void DrawBackdrop(ID2D1DeviceContext* context, float alpha) override {
			const auto brush = MakeBrush(context, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.8f * alpha));
			if (brush) {
				context->FillRectangle(bounds_, brush.Get());
			}
		}

		void DrawContent(ID2D1DeviceContext* context, const D2D1_RECT_F& surface, float alpha) override {
			const float padding = 24.0f;
			const D2D1_RECT_F titleRect = D2D1::RectF(surface.left + padding, surface.top + padding,
				surface.right - padding, surface.top + padding + 28.0f);
			DrawTextLine(context, style_.title.Get(), options_.title, titleRect,
				style_.tokens.foreground, alpha);
			if (!options_.description.empty()) {
				const D2D1_RECT_F descriptionRect = D2D1::RectF(surface.left + padding,
					titleRect.bottom + 6.0f, surface.right - padding, titleRect.bottom + 28.0f);
				DrawTextLine(context, style_.body.Get(), options_.description, descriptionRect,
					style_.tokens.mutedForeground, alpha);
			}
			for (int index = 0; index < ActionCount(); ++index) {
				DrawAction(context, index, alpha);
			}
		}

		void OnSurfaceDown(D2D1_POINT_2F point) override {
			pressedAction_ = ActionAt(point);
		}

		void OnSurfaceUp(D2D1_POINT_2F point) override {
			const int action = ActionAt(point);
			const int pressed = pressedAction_;
			pressedAction_ = -1;
			if (pressed >= 0 && pressed == action) {
				Activate(action);
			}
		}

		void OnSurfaceHover(D2D1_POINT_2F point) override {
			const int action = ActionAt(point);
			if (action != hoverAction_) {
				hoverAction_ = action;
				RequestHoverState(action >= 0);
			}
		}

		void OnOverlayKey(WPARAM key, const KeyModifiers&) override {
			if (key == VK_LEFT) {
				CycleFocus(-1);
			}
			else if (key == VK_RIGHT) {
				CycleFocus(1);
			}
			else if (key == VK_RETURN) {
				Activate(FocusIndex());
			}
		}

		void OnEscape() override { Close(); }

		void Activate(int index) {
			if (index < 0 || index >= ActionCount()) {
				return;
			}
			if (onAction_) {
				onAction_(index);
			}
			Close();
		}

		[[nodiscard]] int ActionAt(D2D1_POINT_2F point) const {
			for (int index = 0; index < ActionCount(); ++index) {
				if (PointInRect(ActionRect(index), point)) {
					return index;
				}
			}
			return -1;
		}

		void DrawAction(ID2D1DeviceContext* context, int index, float alpha) {
			const D2D1_RECT_F rect = ActionRect(index);
			const bool primary = index == ActionCount() - 1;
			const bool destructive = primary && options_.destructiveLast;
			const float hover = index == hoverAction_ ? HoverAlpha() * 0.85f : 0.0f;
			D2D1_COLOR_F background = primary ? style_.tokens.primary : style_.tokens.secondary;
			if (destructive) {
				background = style_.tokens.destructive;
			}
			FillRounded(context, rect, 6.0f, WithAlpha(background, alpha));
			if (!primary) {
				StrokeRounded(context, rect, 6.0f, WithAlpha(style_.tokens.border, alpha));
			}
			if (hover > 0.001f) {
				FillRounded(context, rect, 6.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.06f * hover * alpha));
			}
			const D2D1_COLOR_F textColor = destructive
				? style_.tokens.destructiveForeground
				: (primary ? style_.tokens.primaryForeground : style_.tokens.foreground);
			DrawTextLine(context, style_.button.Get(), options_.actions[static_cast<std::size_t>(index)],
				D2D1::RectF(rect.left + 8.0f, rect.top, rect.right - 8.0f, rect.bottom),
				textColor, alpha);
			if (index == FocusIndex()) {
				StrokeRounded(context, InsetBy(rect, 1.5f, 1.5f), 6.0f,
					WithAlpha(style_.tokens.ring, alpha), 2.0f);
			}
		}


		int hoverAction_ = -1;
		int pressedAction_ = -1;
	};

} // namespace fusion::ui::detail::overlay

#endif  // FUSION_UI_COMPONENTS_OVERLAYS_DIALOG_HPP
