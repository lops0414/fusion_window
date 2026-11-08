// 第 5d 步验收：App(config, hooks) 组合模式 —— App 拥有场景，hooks 只做平台胶水。
//
// 与 ui_hello 的区别：
//   · ui_hello 用 App(AppOptions) 的简化入口；
//   · 这里用 App(UiWindowConfig, UiWindowHooks) 的完整入口，且**不设** hooks.buildHost：
//     场景由 App 的 ShadowHost 拥有（Root() 可用）。hooks 只传：
//       - d2dFactory（窗口设备上下文与控件共用同一个工厂实例）；
//       - onCreated / onFrame（真实应用接 TSF/子面板/自定义帧逻辑的挂点）；
//       - config.manageTextService = true：TSF/IME 由平台托管。
// 场景里放一个 TextInput，聚焦后用 WM_CHAR 写入中文，验证文本/caret/关窗。

#include "ui/app.hpp"
#include "ui/widgets.hpp"

#include <d2d1_1.h>
#include <wrl.h>

#include <format>

int main() {
	Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory;
	const HRESULT factoryHr = D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,
		__uuidof(ID2D1Factory1), reinterpret_cast<void**>(d2dFactory.GetAddressOf()));
	aver::verify(SUCCEEDED(factoryHr) && d2dFactory,
		"app_scene: 用户侧 ID2D1Factory1 创建失败，无法演示 hooks.d2dFactory 注入");

	fusion::platform::UiWindowConfig config;
	config.title = L"app scene (5d)";
	config.logicalWidth = 760;
	config.logicalHeight = 520;
	config.manageTextService = true;   // TSF/IME 交给平台：App 只负责场景

	fusion::platform::UiWindowHooks hooks;
	hooks.d2dFactory = d2dFactory;     // 窗口设备上下文必须与控件同源
	ui::TextBlock* focusLine = nullptr;
	hooks.onCreated = [](HWND) {
		// 真实应用的平台胶水挂点（挂子窗口/额外 Layer 也在这里）。
	};
	hooks.onFrame = [&focusLine](fusion::ui::UiHost& host) {
		// 每帧、布局之前：应用自己的动画/进度推进点。
		// 这里顺带把宿主焦点状态打到界面上，验收脚本据此确认 TextInput 真的拿到了焦点。
		if (focusLine) {
			focusLine->text = host.FocusedComponent() ? L"宿主焦点：TextInput" : L"宿主焦点：无";
		}
	};

	ui::App app(config, hooks);

	auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 });
	form.Add<ui::TextBlock>({ .text = L"App(config, hooks) 内置场景", .bold = true });
	form.Add<ui::TextBlock>({ .text = L"下面这个输入框用平台托管的 TSF/IME 输入：" });
	auto& input = form.Add<ui::TextInput>({ .label = L"中文", .placeholder = L"点这里输入中文…" });
	input.preferredHeight = 64.0f;
	ui::TextBlock& status = form.Add<ui::TextBlock>({ .text = L"事件：无", .fontSize = 12 });
	ui::TextBlock& focusStatus = form.Add<ui::TextBlock>({ .text = L"宿主焦点：无", .fontSize = 12 });
	focusLine = &focusStatus;
	// 订阅变更：回调在 textMutex_ 之外执行（5d 顺手修掉的已知缺陷）。
	// 状态行同时打印码点，便于验收脚本核对"到底哪几个字符进了文本"。
	input.OnTextChanged([&status](std::wstring_view value) {
		std::wstring codepoints;
		for (wchar_t ch : value) {
			codepoints += std::format(L"{:04X} ", static_cast<unsigned>(ch));
		}
		status.text = std::format(L"事件：OnTextChanged {} 字符 [{}]", value.size(), codepoints);
	});
	auto& clear = form.Add<ui::Button>({ .text = L"清空" });
	clear.OnClick([&input] { input.text = L""; });

	app.Run();
	return 0;
}