#ifndef FUSION_UI_COMPONENTS_OVERLAYS_ALERT_DIALOG_HPP
#define FUSION_UI_COMPONENTS_OVERLAYS_ALERT_DIALOG_HPP

// AlertDialog：Dialog + 确认/取消 + 危险变体（destructive）。
//
// 几何/动画/焦点作用域全部复用 detail::overlay::Dialog（R18 圆角 12、遮罩
// rgba(0,0,0,.8)、160ms 淡入 + scale 0.98→1）。这里只固定两个 action 与危险色：
//   · destructive=false：确认按钮 primary；
//   · destructive=true ：确认按钮 destructive（#EF4444 / dark #7F1D1D）。
// 对外的 OnConfirm/OnCancel 由 facade 用 action 下标映射。

#include "fusion/ui/components/overlays/dialog.hpp"


namespace fusion::ui::detail::overlay {

	struct AlertDialogOptions {
		std::wstring title = L"确认操作";
		std::wstring description;
		std::wstring confirmText = L"确认";
		std::wstring cancelText = L"取消";
		bool destructive = false;
		float width = 420.0f;
	};

	class AlertDialog final : public Dialog {
	public:
		// ---- 三件套（R62 / 阶段 4）----
		//  外壳字段与 Dialog 不同（confirmText/cancelText/destructive），所以自己一份
		//  Options，构造时翻译成 Dialog::Options 交给基类（右值入口）。
		struct Options {
			std::wstring title = L"确认操作";
			std::wstring description;
			std::wstring confirmText = L"确认";
			std::wstring cancelText = L"取消";
			bool destructive = false;
			Size width = 420.0f;
			D2D1_SIZE_F viewport{ 960.0f, 680.0f };
		};

		using Slots = Dialog::Slots;
		using Events = Dialog::Events;   // Signal<int>：0 = 取消，1 = 确认

		static constexpr bool kAcceptsChildren = true;

		template <class Context>
		AlertDialog(Options& options, Slots& slots, Events& events, const Context& context)
			: Dialog(Translate(options), slots, events, context) {
			// alertOptions_ 是 Destructive()/测试探针的来源，必须一起填（坑 7 同类）。
			alertOptions_.title = options.title;
			alertOptions_.description = options.description;
			alertOptions_.confirmText = options.confirmText;
			alertOptions_.cancelText = options.cancelText;
			alertOptions_.destructive = options.destructive;
			alertOptions_.width = options.width.value;
		}

		AlertDialog(OverlayStyle style, AlertDialogOptions options, std::function<void(bool)> onResult)
			: Dialog(std::move(style),
				  MakeDialogOptions(options),
				  [onResult = std::move(onResult)](int index) {
					  if (onResult) {
						  onResult(index == 1);
					  }
				  }),
			  alertOptions_(std::move(options)) {
		}

		[[nodiscard]] bool Destructive() const { return alertOptions_.destructive; }

		// 方便测试：确认按钮下标固定 1。
		[[nodiscard]] D2D1_RECT_F ConfirmRect() const { return ActionRect(1); }
		[[nodiscard]] D2D1_RECT_F CancelRect() const { return ActionRect(0); }

	private:
		static Dialog::Options Translate(const Options& options) {
			Dialog::Options dialog;
			dialog.title = options.title;
			dialog.description = options.description;
			dialog.actions = { options.cancelText, options.confirmText };
			dialog.destructiveLast = options.destructive;
			dialog.alert = true;
			dialog.width = options.width;
			dialog.viewport = options.viewport;
			return dialog;
		}

		static DialogOptions MakeDialogOptions(const AlertDialogOptions& options) {
			DialogOptions dialog;
			dialog.title = options.title;
			dialog.description = options.description;
			dialog.actions = { options.cancelText, options.confirmText };
			dialog.destructiveLast = options.destructive;
			dialog.alert = true;
			dialog.width = options.width;
			return dialog;
		}

		AlertDialogOptions alertOptions_;
	};

} // namespace fusion::ui::detail::overlay

#endif  // FUSION_UI_COMPONENTS_OVERLAYS_ALERT_DIALOG_HPP
