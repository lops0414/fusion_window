#include "prelude/legacy_prelude.hpp"
#include <windows.h>
#include <windowsx.h>
#include <stdio.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wrl.h>
import fusion;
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



#include <d2d1_1.h>
#include <wrl.h>


namespace {

	// 输入延迟取证（只在本 target 用）：回调落地瞬间记一条 QPC 时间戳，
	// 脚本用同一 QPC 域算"PostMessage(WM_CHAR) -> 文本落地"的端到端延迟。
	void InputLatencyTrace(long long sequence, long long qpc) {
		static std::ofstream stream = [] {
			const wchar_t* path = _wgetenv(L"FUSION_INPUT_TRACE");
			if (!path || !*path) {
				return std::ofstream{};
			}
			return std::ofstream(path, std::ios::binary | std::ios::out | std::ios::trunc);
		}();
		if (stream.is_open()) {
			utils::console(stream, "change {} {}\n", sequence, qpc);
		}
	}

} // namespace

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
	// 参数是有界的 TextChange（start / removed / inserted 长度 + ≤64 字符回显），
	// 不携带全文；需要全文就自己读 `input.text`（LockRead，一次性读取）。
	std::atomic<int> changeSequence{ 0 };
	input.OnTextChanged([&status, &changeSequence](const ui::TextChange& change) {
		const int sequence = ++changeSequence;
		std::wstring echo;
		for (wchar_t ch : change.inserted) {
			echo += std::format(L"{:04X} ", static_cast<unsigned>(ch));
		}
		status.text = std::format(L"事件：change#{} start={} -{} +{} [{}]",
			sequence, change.start, change.removedLength, change.insertedLength, echo);
		if (std::getenv("FUSION_INPUT_TRACE")) {
			LARGE_INTEGER counter{};
			QueryPerformanceCounter(&counter);
			InputLatencyTrace(sequence, counter.QuadPart);
		}
	});
	auto& clear = form.Add<ui::Button>({ .text = L"清空" });
	clear.OnClick([&input] { input.text = L""; });

	app.Run();
	return 0;
}