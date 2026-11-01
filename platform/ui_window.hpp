#pragma once

// 可复用的 UI 窗口宿主。
//
// 这一层只做「窗口」该做的事：注册窗口类、建 D3D11/D2D/DWrite 设备、建交换链、
// 转发消息给 fusion::ui::UiHost、按帧驱动重绘、处理光标与 DPI。
// 它不关心场景里摆了什么——场景由调用方通过 UiWindowHooks::buildHost 注入。
//
// 与 main.cpp 里那套宿主相比，这里刻意不做这些事（它们是应用特性，不属于窗口层）：
//   - 独立渲染线程（画廊是单线程同步渲染，够用且简单）
//   - DirectComposition 多视觉合成（标题栏 / UI / 画布各一层）
//   - 自绘标题栏与菜单条
//   - TSF 文本服务（ITextStoreACP）
// 需要这些的宿主可以自己再包一层，或者后续把 main.cpp 迁到这一层上。

#include "text_service.hpp"

#include <chrono>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "imm32.lib")
#pragma comment(lib, "dwmapi.lib")

#include <windows.h>
#include <windowsx.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <dxgi1_3.h>
#include <wrl.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>

#include "ui/native_ui.hpp"

namespace fusion::platform {

	struct UiWindowConfig {
		const wchar_t* title = L"Fusion UI";
		const wchar_t* className = L"FusionUiWindowClass";
		int logicalWidth = 960;
		int logicalHeight = 600;
		bool resizable = true;
		// 启动即最大化：内容区一上来就铺满，不留空边。
		bool startMaximized = false;
		// 自绘标题栏：去掉系统标题栏与边框，客户区覆盖整窗。
		// 顶部 captionHeight（逻辑像素）内是拖动区，右侧 captionButtonsWidth 留给自绘按钮
		// 接收鼠标点击；四条边仍保留系统缩放边框。
		// 清屏色：窗口背景（默认 WinUI 的浅灰，不要留黑边）。
		D2D1_COLOR_F clearColor = D2D1::ColorF(0.953f, 0.953f, 0.957f, 1.0f);
		bool customCaption = false;
		float captionHeight = 36.0f;
		float captionButtonsWidth = 138.0f;
	};

	struct UiWindowHooks {
		// 设备就绪后构建场景宿主。返回空表示这一帧没有 UI。
		std::function<std::unique_ptr<ui::UiHost>(ui::GraphicsContext, ui::HostCallbacks)> buildHost;
		// 窗口创建完成后的钩子（可以在这里做额外初始化）。
		std::function<void(HWND)> onCreated;
		// 先于 UI 宿主处理消息；返回 true 表示已经吃掉。
		std::function<bool(HWND, UINT, WPARAM, LPARAM)> onMessage;
	};

	// 阻塞式跑消息循环，退出码原样返回。
	int RunUiWindow(const UiWindowConfig& config, UiWindowHooks hooks);

	namespace detail {

		using Microsoft::WRL::ComPtr;

		struct WindowState {
			HWND hwnd = nullptr;
			ComPtr<ID3D11Device> d3dDevice;
			ComPtr<ID3D11DeviceContext> d3dContext;
			ComPtr<IDXGISwapChain1> swapChain;
			ComPtr<ID2D1Factory1> d2dFactory;
			ComPtr<ID2D1Device> d2dDevice;
			ComPtr<ID2D1DeviceContext> d2dContext;
			ComPtr<IDWriteFactory> dwriteFactory;
			ComPtr<ID2D1Bitmap1> targetBitmap;
			std::unique_ptr<ui::UiHost> host;
			float dpiScale = 1.0f;
			// 清屏色：窗口背景（默认 WinUI 的浅灰，不要留黑边）。
		D2D1_COLOR_F clearColor = D2D1::ColorF(0.953f, 0.953f, 0.957f, 1.0f);
		bool customCaption = false;
			float captionHeight = 36.0f;
			float captionButtonsWidth = 138.0f;
			UINT frameTimer = 0;
			bool startMaximized = false;
			UiWindowHooks hooks;
			bool initialized = false;
		};

		inline WindowState& State() {
			// 故意不析构：进程退出时才轮到它，这时候再按成员顺序释放
			// 设备/交换链容易踩到静态析构顺序问题（实际踩到过 AV）。
			// 场景宿主在 RunUiWindow 末尾显式 reset，设备交给操作系统回收。
			static WindowState* state = new WindowState();
			return *state;
		}

		inline float QueryDpiScale(HWND hwnd) {
			const UINT dpi = hwnd ? GetDpiForWindow(hwnd) : USER_DEFAULT_SCREEN_DPI;
			return dpi == 0 ? 1.0f : static_cast<float>(dpi) / static_cast<float>(USER_DEFAULT_SCREEN_DPI);
		}

		inline void DiscardTarget(WindowState& state) {
			state.targetBitmap.Reset();
			if (state.d2dContext) {
				state.d2dContext->SetTarget(nullptr);
			}
		}

		inline bool CreateDeviceResources(WindowState& state) {
			if (state.d3dDevice) {
				return true;
			}
			D3D_FEATURE_LEVEL levels[]{ D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
			if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
				levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION, &state.d3dDevice, nullptr, &state.d3dContext))) {
				return false;
			}
			ComPtr<IDXGIDevice> dxgiDevice;
			if (FAILED(state.d3dDevice.As(&dxgiDevice))) {
				return false;
			}
			if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), reinterpret_cast<void**>(state.d2dFactory.GetAddressOf())))) {
				return false;
			}
			if (FAILED(state.d2dFactory->CreateDevice(dxgiDevice.Get(), &state.d2dDevice))) {
				return false;
			}
			if (FAILED(state.d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &state.d2dContext))) {
				return false;
			}
			if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(state.dwriteFactory.GetAddressOf())))) {
				return false;
			}
			return true;
		}

		inline bool CreateSwapChain(WindowState& state) {
			if (state.swapChain) {
				return true;
			}
			ComPtr<IDXGIDevice> dxgiDevice;
			if (FAILED(state.d3dDevice.As(&dxgiDevice))) {
				return false;
			}
			ComPtr<IDXGIAdapter> adapter;
			if (FAILED(dxgiDevice->GetAdapter(&adapter))) {
				return false;
			}
			ComPtr<IDXGIFactory2> factory;
			if (FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
				return false;
			}
			RECT client{};
			GetClientRect(state.hwnd, &client);
			DXGI_SWAP_CHAIN_DESC1 desc{};
			desc.Width = static_cast<UINT>(std::max<LONG>(client.right - client.left, 1));
			desc.Height = static_cast<UINT>(std::max<LONG>(client.bottom - client.top, 1));
			desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
			desc.SampleDesc.Count = 1;
			desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
			desc.BufferCount = 2;
			desc.Scaling = DXGI_SCALING_STRETCH;
			desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
			desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
			return SUCCEEDED(factory->CreateSwapChainForHwnd(state.d3dDevice.Get(), state.hwnd, &desc, nullptr, nullptr, &state.swapChain));
		}

		inline bool EnsureTargetBitmap(WindowState& state) {
			if (state.targetBitmap) {
				return true;
			}
			if (!state.swapChain || !state.d2dContext) {
				return false;
			}
			ComPtr<IDXGISurface> surface;
			if (FAILED(state.swapChain->GetBuffer(0, IID_PPV_ARGS(&surface)))) {
				return false;
			}
			const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
				D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
				D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
			if (FAILED(state.d2dContext->CreateBitmapFromDxgiSurface(surface.Get(), &props, &state.targetBitmap))) {
				return false;
			}
			state.d2dContext->SetTarget(state.targetBitmap.Get());
			return true;
		}

		inline void ResizeBuffers(WindowState& state) {
			if (!state.swapChain) {
				return;
			}
			RECT client{};
			GetClientRect(state.hwnd, &client);
			const UINT width = static_cast<UINT>(std::max<LONG>(client.right - client.left, 1));
			const UINT height = static_cast<UINT>(std::max<LONG>(client.bottom - client.top, 1));
			DiscardTarget(state);
			if (SUCCEEDED(state.swapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0))) {
				state.dpiScale = QueryDpiScale(state.hwnd);
			}
		}

		inline void ForwardToUi(WPARAM wParam, LPARAM lParam, UINT msg) {
			WindowState& state = State();
			if (state.host) {
				state.host->HandleWin32Message(state.hwnd, msg, wParam, lParam);
			}
		}

		// 当前线程累计 CPU 时间（毫秒）。用 QueryThreadCycleTime：分辨率高，
		// 而且只累计"线程真正在跑"的周期，天然把被系统抢占的时间排除在外。
		// 不用 GetThreadTimes：它的精度只有一个时钟刻度（实测 ~15.6ms），
		// 测 1ms 级的帧只会得到 0 或者 15.62 这种数。
		inline double ThreadCpuMs() {
			static const double cyclesPerMs = []() -> double {
				LARGE_INTEGER frequency{};
				QueryPerformanceFrequency(&frequency);
				unsigned long long startCycles = 0;
				unsigned long long endCycles = 0;
				QueryThreadCycleTime(GetCurrentThread(), &startCycles);
				LARGE_INTEGER start{}, now{};
				QueryPerformanceCounter(&start);
				// 忙等约 4ms 标定一次，整个进程只做这一次。
				do {
					QueryPerformanceCounter(&now);
				} while (static_cast<double>(now.QuadPart - start.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart) < 4.0);
				QueryThreadCycleTime(GetCurrentThread(), &endCycles);
				const double elapsedMs = static_cast<double>(now.QuadPart - start.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart);
				return (endCycles > startCycles && elapsedMs > 0.0) ? static_cast<double>(endCycles - startCycles) / elapsedMs : 0.0;
			}();
			unsigned long long cycles = 0;
			if (cyclesPerMs <= 0.0 || !QueryThreadCycleTime(GetCurrentThread(), &cycles)) {
				return 0.0;
			}
			return static_cast<double>(cycles) / cyclesPerMs;
		}

		inline void RenderFrame(WindowState& state) {
			if (!state.host || !state.d2dContext || !state.swapChain) {
				return;
			}
			if (!EnsureTargetBitmap(state)) {
				return;
			}
			RECT client{};
			GetClientRect(state.hwnd, &client);
			const float logicalWidth = static_cast<float>(std::max<LONG>(client.right - client.left, 1)) / state.dpiScale;
			const float logicalHeight = static_cast<float>(std::max<LONG>(client.bottom - client.top, 1)) / state.dpiScale;

			state.d2dContext->SetDpi(96.0f * state.dpiScale, 96.0f * state.dpiScale);
			state.host->UpdateViewport(D2D1::RectF(0.0f, 0.0f, logicalWidth, logicalHeight), state.dpiScale);
			// 每帧把插入符位置交给系统：建立系统插入符并设置 IMM32 候选窗锚点。
			// 自绘光标不会自动产生系统插入符，缺这一步 IME 候选框就没有位置可依附。
			fusion::platform::SyncImeCaretToSystem(state.hwnd, state.host->ImeCaret());

			// 预热：把"还没画过、因而还没有命令列表缓存"的界面提前画一遍。
			// 只录制缓存、不 Present，所以用户看不到中间页闪过。
			// 代价是一次性启动时间（画廊 17 页约 0.2–0.4s），换来之后切页恒为 0 次重录。
			if (state.host->WarmupPending()) {
				for (int pass = 0; pass < 128; ++pass) {
					if (!state.host->PrepareWarmupPass()) {
						break;
					}
					state.d2dContext->BeginDraw();
					state.d2dContext->Clear(state.clearColor);
					state.host->Render(state.d2dContext.Get());
					if (state.d2dContext->EndDraw() == D2DERR_RECREATE_TARGET) {
						DiscardTarget(state);
						return;
					}
				}
				state.host->FinishWarmup();
			}

			// 只统计"画"的时间（BeginDraw..EndDraw），不含 Present 的垂直同步等待。
			// 两个数都测：墙钟会混进线程被抢占的时间，CPU 时间才是真正的绘制工作量。
			// 预算看 CPU，墙钟一并报出来，谁也别遮掩。
			const auto drawStartedAt = std::chrono::steady_clock::now();
			const double cpuStartedMs = ThreadCpuMs();
			state.d2dContext->BeginDraw();
			state.d2dContext->Clear(state.clearColor);
			state.host->Render(state.d2dContext.Get());
			// D2D 是延迟执行的：Render 里只是把命令排进批次，真正的光栅化
			// 大多发生在 EndDraw。所以它必须单独计时，否则"阶段耗时"看起来
			// 只有 0.4ms，总数却是 3.4ms，还以为是系统抢占。
			const double cpuBeforeEndDraw = ThreadCpuMs();
			const HRESULT hr = state.d2dContext->EndDraw();
			const double endDrawCpuMs = ThreadCpuMs() - cpuBeforeEndDraw;
			const auto drawFinishedAt = std::chrono::steady_clock::now();
			const double wallMs = std::chrono::duration<double, std::milli>(drawFinishedAt - drawStartedAt).count();
			const double cpuMs = ThreadCpuMs() - cpuStartedMs;
			state.host->ReportFrameDrawTime(wallMs, cpuMs, endDrawCpuMs);
			if (hr == D2DERR_RECREATE_TARGET) {
				DiscardTarget(state);
				return;
			}
			DXGI_PRESENT_PARAMETERS present{};
			(void)state.swapChain->Present1(1, 0, &present);
		}

		inline void ApplyCursor(WindowState& state) {
			if (!state.host) {
				return;
			}
			LPCWSTR id = IDC_ARROW;
			switch (state.host->CurrentCursor()) {
			case ui::CursorKind::Hand:
				id = IDC_HAND;
				break;
			case ui::CursorKind::IBeam:
				id = IDC_IBEAM;
				break;
			default:
				break;
			}
			SetCursor(LoadCursor(nullptr, id));
		}

		inline LRESULT CALLBACK UiWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
			WindowState& state = State();
			if (msg == WM_NCCREATE) {
				state.hwnd = hwnd;
			}
			if (state.hooks.onMessage && state.hooks.onMessage(hwnd, msg, wParam, lParam)) {
				return 0;
			}

			switch (msg) {
			case WM_NCCALCSIZE:
				if (state.customCaption && wParam != 0) {
					// 客户区覆盖整窗；四条边的缩放命中由 WM_NCHITTEST 自己给。
					return 0;
				}
				break;
			case WM_NCHITTEST: {
				if (!state.customCaption) {
					break;
				}
				POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
				ScreenToClient(hwnd, &pt);
				RECT client{};
				GetClientRect(hwnd, &client);
				const float dpi = state.dpiScale;
				const int border = static_cast<int>(6.0f * dpi);
				const int captionHeight = static_cast<int>(state.captionHeight * dpi);
				const int buttonsWidth = static_cast<int>(state.captionButtonsWidth * dpi);
				const bool left = pt.x < border;
				const bool right = pt.x >= client.right - border;
				const bool top = pt.y < border;
				const bool bottom = pt.y >= client.bottom - border;
				if (top && left) return HTTOPLEFT;
				if (top && right) return HTTOPRIGHT;
				if (bottom && left) return HTBOTTOMLEFT;
				if (bottom && right) return HTBOTTOMRIGHT;
				if (left) return HTLEFT;
				if (right) return HTRIGHT;
				if (top) return HTTOP;
				if (bottom) return HTBOTTOM;
				if (pt.y < captionHeight) {
					// 右侧留给自己画的三个按钮，其余是拖动区。
					return pt.x >= client.right - buttonsWidth ? HTCLIENT : HTCAPTION;
				}
				return HTCLIENT;
			}
			case WM_CREATE: {
				state.dpiScale = QueryDpiScale(hwnd);
				if (!CreateDeviceResources(state) || !CreateSwapChain(state)) {
					return -1;
				}
				const ui::GraphicsContext graphics{ state.d2dFactory, state.d2dDevice, state.d2dContext, state.dwriteFactory };
				ui::HostCallbacks callbacks{};
				if (state.hooks.buildHost) {
					state.host = state.hooks.buildHost(graphics, std::move(callbacks));
				}
				state.frameTimer = SetTimer(hwnd, 1, 16, nullptr);
				if (state.hooks.onCreated) {
					state.hooks.onCreated(hwnd);
				}
				return 0;
			}
			case WM_SIZE:
				ResizeBuffers(state);
				InvalidateRect(hwnd, nullptr, FALSE);
				// 尺寸变化要立刻按新视口重画：窗口静止时既没有动画也不会来 WM_PAINT，
				// 不主动渲染的话画面停在旧尺寸的布局上（卡片只铺到窗口的七成）。
				RenderFrame(state);
				return 0;
			case WM_DPICHANGED: {
				state.dpiScale = static_cast<float>(HIWORD(wParam)) / static_cast<float>(USER_DEFAULT_SCREEN_DPI);
				// 不照抄系统的建议矩形：它按新 DPI 放大窗口，会让窗口大过屏幕。
				// 只更新缩放系数并重建后备缓冲，尺寸交给用户。
				ResizeBuffers(state);
				InvalidateRect(hwnd, nullptr, FALSE);
				return 0;
			}
			case WM_TIMER:
				if (state.host && state.host->NeedsContinuousRedraw()) {
					RenderFrame(state);
				}
				return 0;
			case WM_PAINT: {
				PAINTSTRUCT ps{};
				BeginPaint(hwnd, &ps);
				RenderFrame(state);
				EndPaint(hwnd, &ps);
				return 0;
			}
			case WM_ERASEBKGND:
				return 1;
			case WM_SETCURSOR:
				if (LOWORD(lParam) == HTCLIENT) {
					ApplyCursor(state);
					return TRUE;
				}
				break;
			case WM_MOUSEMOVE:
			case WM_MOUSEWHEEL:
			case WM_MOUSELEAVE:
				ForwardToUi(wParam, lParam, msg);
				return 0;
			case WM_LBUTTONDOWN:
				SetCapture(hwnd);
				ForwardToUi(wParam, lParam, msg);
				return 0;
			case WM_LBUTTONUP:
				ReleaseCapture();
				ForwardToUi(wParam, lParam, msg);
				return 0;
			case WM_RBUTTONDOWN:
			case WM_RBUTTONUP:
			case WM_MBUTTONDOWN:
			case WM_MBUTTONUP:
				ForwardToUi(wParam, lParam, msg);
				return 0;
			case WM_CHAR:
			case WM_KEYDOWN:
			case WM_KEYUP:
			case WM_IME_STARTCOMPOSITION:
			case WM_IME_COMPOSITION:
			case WM_IME_ENDCOMPOSITION:
			case WM_IME_NOTIFY:
				if (msg == WM_IME_STARTCOMPOSITION || msg == WM_IME_COMPOSITION || msg == WM_IME_ENDCOMPOSITION || msg == WM_IME_NOTIFY) {
					fusion::platform::detail::AppendImeTrace(std::format(
						"IME msg=0x{:X} wp=0x{:X} lp=0x{:X}", static_cast<unsigned>(msg),
						static_cast<unsigned long long>(wParam), static_cast<unsigned long long>(lParam)));
				}
				if (msg == WM_KEYDOWN && State().host) {
					// 键盘必须真的送到控件。demo 的窗口过程自己调 HandleKeyDown，
					// 这一层当初少了这一步：打字能进去（WM_CHAR 走另一条路），
					// 但方向键 / Home / End / Delete / PageUp 永远到不了输入框，
					// 表现就是"光标不跟着左右移动"。修饰键从 GetKeyState 取，
					// 和 demo 传的是同一份 KeyModifiers。
					const fusion::ui::KeyModifiers modifiers{
						(GetKeyState(VK_CONTROL) & 0x8000) != 0,
						(GetKeyState(VK_SHIFT) & 0x8000) != 0,
						(GetKeyState(VK_MENU) & 0x8000) != 0 };
					State().host->HandleKeyDown(wParam, modifiers);
				}
				ForwardToUi(wParam, lParam, msg);
				// 不能 return 0：TSF / IME 依赖 DefWindowProcW 完成默认处理。
				// 吞掉这些消息会让输入法彻底收不到按键——表现就是打不出字、
				// 候选框不弹、Ctrl+Space 之类快捷键全部失效，而且不报任何错。
				return DefWindowProcW(hwnd, msg, wParam, lParam);
			case WM_IME_SETCONTEXT:
				fusion::platform::detail::AppendImeTrace(std::format(
					"WM_IME_SETCONTEXT wp={} lp=0x{:X}", static_cast<unsigned long long>(wParam),
					static_cast<unsigned long long>(lParam)));
				// 必须改写 lParam：不显式打开候选窗标志，系统输入法会把候选列表
				// 抑制掉（自绘输入框最常见的"候选框不弹"就是这个）。
				lParam &= ~ISC_SHOWUICOMPOSITIONWINDOW;
				lParam |= ISC_SHOWUIALLCANDIDATEWINDOW;
				return DefWindowProcW(hwnd, msg, wParam, lParam);
			case fusion::ui::kWmAppSyncTextStoreState:
				// SimpleTextStore 写完文本后靠这条消息通知宿主同步。
				// 不转发就会落到 DefWindowProc 被丢掉，输入法写进去的内容
				// 永远到不了输入框——表现就是"打不出中文"，且没有任何报错。
				ForwardToUi(wParam, lParam, msg);
				return 0;
			case WM_KILLFOCUS:
				fusion::platform::BlurTextService();
				ForwardToUi(wParam, lParam, msg);
				return 0;
			case WM_SETFOCUS:
				// TSF 焦点必须随键盘焦点建立，否则输入法不接管本窗口。
				// 这里绝不能调 ImmAssociateContextEx(IACE_DEFAULT)：它会把 IME 上下文
				// 重置为默认状态（通常是英文）。用户已经切到中文再点进输入框，
				// 焦点一变就打回英文——表现正是"中文输入法下打不出中文"。
				fusion::platform::FocusTextService();
				ForwardToUi(wParam, lParam, msg);
				return 0;
			case WM_NCDESTROY:
				// 窗口彻底没了：后续消息走默认路径。
				// 注意这里不销毁场景宿主：它的 UIAnimationSystem 析构会 CoUninitialize，
				// 在窗口销毁回调里卸载 COM 会直接炸掉进程（实测 0xC000041D）。
				// 宿主与设备一起留给进程退出，由操作系统回收。
				state.hwnd = nullptr;
				return DefWindowProcW(hwnd, msg, wParam, lParam);
				break;
			case WM_DESTROY:
				fusion::platform::ShutDownTextService();
				if (state.frameTimer != 0) {
					KillTimer(hwnd, state.frameTimer);
					state.frameTimer = 0;
				}
				PostQuitMessage(0);
				return 0;
			default:
				break;
			}
			return DefWindowProcW(hwnd, msg, wParam, lParam);
		}

	}

	inline int RunUiWindow(const UiWindowConfig& config, UiWindowHooks hooks) {
		detail::WindowState& state = detail::State();
		state.hooks = std::move(hooks);

		// TSF（ITextStoreACP）与 UIAnimation 都走 COM。窗口层自己初始化，
		// 调用方不必记得先 CoInitializeEx——否则 IME 会静默失效（候选窗弹不出来）。
		const HRESULT coInitHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

		SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

		WNDCLASSEXW wc{};
		wc.cbSize = sizeof(wc);
		wc.style = CS_HREDRAW | CS_VREDRAW;
		wc.lpfnWndProc = detail::UiWindowProc;
		wc.hInstance = GetModuleHandleW(nullptr);
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		wc.hbrBackground = nullptr;
		wc.lpszClassName = config.className;
		RegisterClassExW(&wc);

		float scale = 1.0f;
		{
			HDC screen = GetDC(nullptr);
			if (screen) {
				scale = static_cast<float>(GetDeviceCaps(screen, LOGPIXELSX)) / static_cast<float>(USER_DEFAULT_SCREEN_DPI);
				ReleaseDC(nullptr, screen);
			}
		}

		// 物理尺寸别超过屏幕工作区：192dpi 下 1040 逻辑会变成 2080 物理，
		// 宽到屏幕装不下，右边那张卡片就被显示器边缘裁掉了。
		const int screenWidth = GetSystemMetrics(SM_CXSCREEN);
		const int screenHeight = GetSystemMetrics(SM_CYSCREEN);
		int physicalWidth = static_cast<int>(config.logicalWidth * scale);
		int physicalHeight = static_cast<int>(config.logicalHeight * scale);
		physicalWidth = (std::min)(physicalWidth, (std::max)(screenWidth - 80, 320));
		physicalHeight = (std::min)(physicalHeight, (std::max)(screenHeight - 120, 240));

		state.clearColor = config.clearColor;
		state.startMaximized = config.startMaximized;
		state.customCaption = config.customCaption;
		state.captionHeight = config.captionHeight;
		state.captionButtonsWidth = config.captionButtonsWidth;

		DWORD style = config.customCaption
			? (WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX)
			: WS_OVERLAPPEDWINDOW;
		if (!config.resizable) {
			style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
		}
		RECT rc{ 0, 0, physicalWidth, physicalHeight };
		AdjustWindowRectExForDpi(&rc, style, FALSE, 0, static_cast<UINT>(96.0f * scale));
		HWND hwnd = CreateWindowExW(0, wc.lpszClassName, config.title, style,
			CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
			nullptr, nullptr, wc.hInstance, nullptr);
		if (!hwnd) {
			return 1;
		}
		if (config.customCaption) {
			const DWORD corner = 2; // DWMWCP_ROUND
			DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner, sizeof(corner));
			const MARGINS margins{ 1, 1, 1, 1 };
			DwmExtendFrameIntoClientArea(hwnd, &margins);
		}

		ShowWindow(hwnd, state.startMaximized ? SW_SHOWMAXIMIZED : SW_SHOW);
		UpdateWindow(hwnd);

		// 窗口已经可见：挂上 TSF 文本服务，输入框才有候选窗与 TSF 快捷键。
		fusion::platform::InitTextService(hwnd);
		fusion::platform::AttachTextServiceHost(state.host.get());

		// 焦点切换时把输入框交给 TSF 存储。这一步不能省：GetText / GetSelection
		// 都经由它取组合串，绑不上时输入法拿不到上下文，候选框根本不会弹。
		// 单行多行都要走同一条路，所以挂在宿主的统一焦点回调上。
		state.host->SetTextInputFocusChangedCallback([](fusion::ui::detail::TextInput* ti) {
			if (fusion::platform::detail::g_TextStore) {
				fusion::platform::detail::g_TextStore->BindTextInput(ti);
			}
			// 聚焦变化时刷新 TSF 选区/布局状态，让输入法确认"可以接管了"。
			// 这里不再调 ImmAssociateContextEx(IACE_DEFAULT)：它会把 IME 上下文
			// 重置为默认（英文），用户的中文模式会被打掉。
			const HWND hwnd = fusion::platform::detail::g_TsfAssociatedHwnd;
			if (ti && hwnd) {
				// 1:1 对齐 demo 的 WM_APP_SET_TEXTINPUT_IME，顺序不能变：
				// 关联 IMM32 上下文 -> SetFocus(docMgr) -> 通知选区/布局就绪。
				ImmAssociateContextEx(hwnd, nullptr, IACE_DEFAULT);
				if (fusion::platform::detail::g_TfThreadMgr && fusion::platform::detail::g_TfDocMgr) {
					fusion::platform::detail::g_TfThreadMgr->SetFocus(fusion::platform::detail::g_TfDocMgr);
				}
				fusion::platform::NotifyTextServiceSelectionChanged();
				fusion::platform::NotifyTextServiceLayoutChanged();
			}
		});

		MSG msg{};
		while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
		if (SUCCEEDED(coInitHr)) {
			CoUninitialize();
		}
		return static_cast<int>(msg.wParam);
	}

}
