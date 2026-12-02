#ifndef FUSION_PLATFORM_UI_WINDOW_HPP
#define FUSION_PLATFORM_UI_WINDOW_HPP

// 可复用的 UI 窗口宿主（v2：与 demo 同一套线程模型）。
//
// 这一层只做「窗口 + 设备 + 线程」该做的事：
//   注册窗口类 · 建 D3D11/DXGI/DComp/D2D/DWrite 设备 · 跑渲染线程 ·
//   把 WM_* 搬成命令 · resize 握手 · 每帧 Present · 帧计时 · DPI · 光标 · IME 插入符。
// 它不关心场景里摆了什么——场景由调用方通过 UiWindowHooks::buildHost 注入。
//
// 线程模型（与 demo 完全一致，见 docs/FRAME_SCHEDULING.md §1）：
//   UI 线程    ：纯消息泵。只做两件同步的事——WM_NCHITTEST/WM_NCCALCSIZE 这类
//                系统要求立即回答的消息，以及窗口线程专属的系统调用（插入符）。
//   渲染线程   ：拥有 UiHost 与全部 GPU 资源。排空命令队列（含把 CmdWin32Message
//                再喂给 host->HandleWin32Message） → 需要时画一帧 → Present → 等唤醒。
//
// 为什么必须这样：画廊以前是单线程、在 WM_PAINT 里画。那样没有渲染线程帧这个概念（
// 它的 peakMs/over 根本不能用于 R15 验收，输入延迟也被 Present 绑架。
//
// 硬约束：自绘标题栏与菜单条是同一层（titleVisual），且必须位于 UiHost 层之下。
// 见 docs/WINDOW_LAYER.md §3：这条被破坏即验收不合格。

#include "platform/dwm.hpp"
#include "platform/text_service.hpp"
#include "fusion/ui/core/concurrency.hpp"
#include "fusion/ui/api/native_ui.hpp"

#include <windows.h>
#include <windowsx.h>

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_3.h>
#include <wrl.h>


#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "imm32.lib")
#pragma comment(lib, "dwmapi.lib")

namespace fusion::platform {

	// 除窗口里要放原生 Win32 子控件的窗口外，一律用 WS_EX_NOREDIRECTIONBITMAP）
	// 不分配 DWM 重定向位图，窗口内容只由交换链 DComp 合成，少一次整窗拷贝。
	// 少一张全屏大小的位图。纯自绘窗口（画廊、大多数应用窗口）都该这么开。
	//
	// 反过来，老式 Win32 控件（原生 EDIT / BUTTON / COMBOBOX / ListView 等）是画在
	// 重定向表面上的：一旦去掉这张位图，它们就是**不可见**的，而且不报任何错。
	// demo 需要兼容这类控件，所以那里必须把 noRedirectionBitmap 设成 false。
	// 用宏给整体默认值，方便一次性切换（也方便排查"某些子控件看不见"）。
#ifndef FUSION_UI_WINDOW_NOREDIRECTION_BITMAP
#define FUSION_UI_WINDOW_NOREDIRECTION_BITMAP 1
#endif

	// 一层 = 一张可绘制表面 + 一个绘制回调。按 vector 顺序自底向上合成。
	struct UiWindowLayer {
		enum class Surface { SwapChain, Composition };  // 最底层通常是交换链，其余走 DComp surface
		enum class Role { Host, App };                  // Host：由本层画 UiHost；App：交给回调自绘
		Surface surface = Surface::Composition;
		Role role = Role::App;
		// App 层的绘制（demo：画布里的网标准星 / 命中标记；标题栏的位图与文字）。
		std::function<void(ID2D1DeviceContext*, const D2D1_RECT_F& bounds)> draw;
		// Host 层额外决定绘制区域（demo 用 VisibleUiBounds 裁剪，画廊铺满客户区）。
		std::function<D2D1_RECT_F()> hostBounds;
	};

	struct UiWindowConfig {
		const wchar_t* title = L"Fusion UI";
		const wchar_t* className = L"FusionUiWindowClass";
		int logicalWidth = 960;
		int logicalHeight = 600;
		bool resizable = true;
		bool startMaximized = false;
		// 自绘标题栏：去掉系统标题栏与边框，客户区覆盖整窗。
		bool customCaption = false;
		float captionHeight = 36.0f;
		float captionButtonsWidth = 138.0f;
		// 清屏色：最底层（交换链）的背景、
		D2D1_COLOR_F clearColor = D2D1::ColorF(0.953f, 0.953f, 0.957f, 1.0f);
		// 自底向上的层。空 = 单个 Host 层铺在交换链上（画廊用的就是默认）。
		std::vector<UiWindowLayer> layers;
		// 不分配 DWM 重定向位图（WS_EX_NOREDIRECTIONBITMAP）。默认跟随编译期宏；
		// 窗口里要放原生 Win32 子控件时必须显式设 false，否则那些控件不可见。
		bool noRedirectionBitmap = FUSION_UI_WINDOW_NOREDIRECTION_BITMAP != 0;
		// R59：历史字段（R52 的"逐层擦三键矩形"）已停用。DWM 的标题栏/三键
		// 合成在窗口内容**之上**，应用内容既不需要也不允许用 DESTINATION_OUT
		// 擦 alpha：擦出来的透明洞会直接透出后窗（实测 leakPx=290）。
		// 保留字段只为兼容既有配置（ui::App 仍会置 true），渲染路径不再读取。
		bool protectDwmCaptionButtons = false;
		// WS_CLIPCHILDREN：子窗口占的矩形父窗口不再画一遍。窗口里放原生控件面板
		// 时必须开着 ——关掉时父窗口每帧把面板那块重画一次，面板会闪、会露底
		// （实测：去掉这一位，左侧面板直接被父窗口内容盖掉）。
		bool clipChildren = true;
		// 是否由窗口层托管 TSF/IME（默认 true，画廊与纯自绘窗口直接受益）。
		// demo 保留基线自己的 TSF 初始化绑定 / 焦点 / 关闭序列（见 demo/main.cpp），
		// 这里必须设为 false：否则层会再 Init 一次、再绑一次，同一窗口出现两套
		// TSF 客户端，焦点和候选窗会互相覆盖。关掉后层的 InitTextService /
		// AttachTextServiceHost / kHostReadyMessage / kTextInputFocusMessage /
		// 焦点绑定 / ShutDownTextService / 系统插入符全部不参与。
		bool manageTextService = true;
		// 窗口图标（可选）：空 = 用 App 在建窗后填系统默认 IDI_APPLICATION。
		// 只用于 WM_SETICON，任务栏 /Alt-Tab/DWM 标题栏读它；不参与自绘。
		HICON iconSmall = nullptr;
		HICON iconBig = nullptr;
		// 调试用右上角 "Dirty redraws" 浮层（R15 取证）。默认关，demo 显式开。
		bool showDiagnostics = false;
		// 窗口外观（R30）：扩展帧 / 自绘标题栏 / 深色 / 标题栏与边框颜色。
		// 默认全关 = 系统标题栏与系统配色；运行期用 ui::App::frame 属性重新下发。
		dwm::FrameSpec frame;
	};

	// 这一层自己处理的框架命令。应用的业务状态走 UiWindowHooks::onCommand。
	struct FrameCommand {
		enum class Kind { Win32Message, Resize, Quit };
		Kind kind = Kind::Win32Message;
		HWND hwnd = nullptr;
		UINT msg = 0;
		WPARAM wParam = 0;
		LPARAM lParam = 0;
		int width = 0;
		int height = 0;
	};

	struct UiWindowHooks {
		// 渲染线程：设备就绪后建场景宿主。
		// 【弃用】用户自带宿主的入口（gallery/demo 迁移期）。新代码不要设置它：
		// 场景应由 ui::App 拥有（App(config, hooks) 不设 buildHost，Root() 可用）。
		// M1 完成后删除。App 自己安装的 buildHost 会同时置 appOwnsScene=true。
		std::function<std::unique_ptr<ui::UiHost>(ui::GraphicsContext, ui::HostCallbacks)> buildHost;
		// App 拥有场景时由 App 置 true：平台据此区分内部宿主"丢弃用的外部宿主。
		bool appOwnsScene = false;
		// UI 线程：窗口建好之后（建子窗口、挂 TSF、要焦点都在这里）。
		// 渲染线程在它**返回之后**才启动：demo 要在这里把 DComp 目标子窗口建出来。
		std::function<void(HWND)> onCreated;
		// UI 线程同步：在整个 UiWindowProc 的**最前面**调用（先于层的任何逻辑）。
		// 返回 true 表示应用已经处理并给出 LRESULT，层直接返回它；返回 false 才走层。
		// 这是给整套自家窗口过程"留的入口（自绘标题栏拖动、边框缩放、原生菜单…）。
		// 约束：只能做窗口线程该做的事：**不要碰 UiHost**。
		std::function<bool(HWND, UINT, WPARAM, LPARAM, LRESULT&)> windowProc;
		// 渲染线程：DComp / 交换链要绑定的 HWND。demo 绑自己的画布子窗口，
		// 这样 `UiHost` 与自绘标题栏仍然合成在同一张目标上。返回 0 表示用顶层窗口。
		// 注意：返回非顶层窗口时交换链必须是 CreateSwapChainForComposition（层自动切换）。
		std::function<HWND(HWND topLevel)> compositionTarget;
		// 渲染线程：UiHost 的逻辑视口（默认整个客户区）。demo 的界面被左侧原生面板
		// 和自绘标题栏夹在中间，所以这里返回那块内容矩形；画廊不设，行为不变。
		std::function<D2D1_RECT_F()> hostViewport;
		// 渲染线程：每帧根背景色（主题切换要改 swapchain clear color；不设则用 config.clearColor）。
		std::function<D2D1_COLOR_F()> clearColor;
		// 渲染线程：右上角诊断浮层的锚点（默认跟 hostViewport）。demo 的场景视口
		// 为了卡片对齐做了反扩，但浮层必须贴在 caption 下方，所以单独给一个矩形。
		std::function<D2D1_RECT_F()> overlayViewport;
		// UI 线程同步：先于框架处理消息；返回 true 表示已经吃掉。
		// 约束：只能做窗口线程该做的事：**不要碰 UiHost**。
		std::function<bool(HWND, UINT, WPARAM, LPARAM)> onMessage;
		// UI 线程同步：自绘标题栏的命中（菜单条热区、标题栏按钮）。
		// 只允许读原子量或只读几何，不能碰 UiHost。
		std::function<LRESULT(HWND, POINT clientPt, const RECT& client)> onHitTest;
		// UI 线程同步：必须立即回答的其它消息（原生菜单过滤、TSF 同步请求）。
		std::function<bool(HWND, UINT, WPARAM, LPARAM, LRESULT& result)> onSyncMessage;
		// 渲染线程：业务命令（demo 的颜色网格 / 准星半径 / 命中标记……）。
		std::function<void(const FrameCommand&)> onCommand;
		// 渲染线程：每帧一次，在布局与绘制之前——应用推进自己的动画进度。
		std::function<void(ui::UiHost&)> onFrame;
		// 渲染线程：一帧 Present 之后、
		std::function<void()> onAfterPresent;
		// 渲染线程：退出前。
		std::function<void()> onShutdown;
		// 渲染线程：此刻是否还需要下一帧（自检、定时驱动这类非动画需求）。
		// 没有它，空闲时循环会等 INFINITE，onFrame 就再也不会被调用。
		std::function<bool()> wantsFrame;
		// 渲染线程：预热钩子。场景不再是宿主子类时（App 拥有 UiHost、场景只是
		// host 的使用者），宿主虚函数路径没法被重写，改由这三个钩子驱动预热：
		//   warmupPending() 还有没有预热单元；warmupPass() 切到下一个单元并标脏
		//   （返回 false = 结束）；warmupFinish() 收尾（回到第一页）。
		// 只要设了 warmupPending 就走钩子；UiHost 的 WarmupPending/
		// PrepareWarmupPass/FinishWarmup 虚函数路径原样保留给旧宿主（demo）。
		std::function<bool()> warmupPending;
		std::function<bool()> warmupPass;
		std::function<void()> warmupFinish;
		// 渲染线程：D2D 工厂实例。为空时窗口层自建一个（gallery/demo 的现状）。
		// App 把自己的控件工厂注入进来，保证「控件建的资源」与「设备上下文」同源：
		// Direct2D 规定一起使用的对象必须来自同一个工厂实例，两套工厂并用时，
		// 控件用工厂 B 建的 PathGeometry 在工厂 A 的设备上下文一 DrawGeometry 会让
		// 整帧 EndDraw 返回 D2DERR_WRONG_FACTORY(0x88990012)，其后录进命令列表的
		// 绘制命令全部被丢弃（表现为动态控件之后的静态兄弟整段消失）。
		Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory;
	};

	// 窗口过程 / 其它线程向渲染线程投递命令的入口（内部就是队列 + Notify）。
	class UiWindowLoop {
	public:
		static UiWindowLoop& Instance();
		void PostCommand(FrameCommand command);
		void RequestRedraw();
		void Quit();
		[[nodiscard]] bool Running() const;
		// resize 上屏信号：Capture 拿序号 → 把 Resize 命令 → WaitResizeDone(序号)。
		// 与基线 g_ResizeDoneEvent 同语义：UI 线程阻塞到新尺寸的第一帧 Present 完成。
		[[nodiscard]] LONG CaptureResizeSignal() const;
		bool WaitResizeDone(LONG expected, DWORD timeoutMs);
	};

	// 阻塞式跑消息循环，退出码原样返回。
	int RunUiWindow(const UiWindowConfig& config, UiWindowHooks hooks);

	// 窗口线程：系统标题栏三键的 client 矩形（demo 的 GPU 标题栏用）。
	// 应用层不直接碰 DwmGetWindowAttribute；唯一实现来自 platform/dwm.hpp。
	[[nodiscard]] inline RECT CaptionButtonBounds(HWND hwnd) {
		return dwm::CaptionButtonBounds(hwnd);
	}


	// R37 诊断：只读 NC 拖动 / 点击状态机、
	inline std::ostream* NcTrace() {
		static std::ofstream stream = [] {
			std::ofstream file;
			if (const char* path = std::getenv("FUSION_NC_TRACE")) {
				file.open(path, std::ios::app);
			}
			return file;
		}();
		return stream.is_open() ? &stream : nullptr;
	}
	namespace detail {
		// R37.1：整条 band 按下未移动 → 交宿主打开菜单项。
		inline constexpr UINT kMenuOpenMessage = WM_APP + 0x7D;
		inline constexpr UINT kMenuCloseMessage = WM_APP + 0x7E;

		using Microsoft::WRL::ComPtr;

		// 一个合成层的运行时资源。
		struct LayerState {
			UiWindowLayer spec;
			ComPtr<IDCompositionVisual> visual;
			ComPtr<IDCompositionSurface> surface;
			D2D1_RECT_F bounds{};  // 逻辑坐标
		};

		struct WindowState {
			HWND hwnd = nullptr;
			// 前两帧成功 Present 后再 ShowWindow（见 ShowAfterFirstPresent）。
			bool shown = false;
			int presentedFrames = 0;
			// A（296fd78 打字回归）：TSF 必须在窗口**显示之后**才初始化。
			// 隐藏期做 CoCreate ThreadMgr / AssociateFocus / SetFocus，Show 引发的焦点
			// 变化会把文档管理器焦点冲掉——现象就是"点输入框后按键进不了文档"。
			// tsfInitDone：窗口线程独占，保证 InitTextService 只跑一次（幂等）。
			// tsfInitPending：隐藏期收到 kHostReadyMessage 只记这一位。
			bool tsfInitDone = false;
			bool tsfInitPending = false;
			UiWindowConfig config;
			UiWindowHooks hooks;
			// 当前生效的窗口外观（窗口线程读写；运行期用 kApplyFrameMessage 更新）。
			dwm::FrameSpec frame;

			// GPU（全部归渲染线程）
			ComPtr<ID3D11Device> d3dDevice;
			ComPtr<ID3D11DeviceContext> d3dContext;
			ComPtr<IDXGISwapChain1> swapChain;
			ComPtr<IDCompositionDevice> dcompDevice;
			ComPtr<IDCompositionTarget> dcompTarget;
			ComPtr<IDCompositionVisual> rootVisual;
			// compositionTarget 钩子指定、DComp / 交换链真正绑定的窗口（可能是子窗口）。
			HWND targetHwnd = nullptr;
			// 目标不是顶层窗口时，交换链必须是 CreateSwapChainForComposition）
			// 用 DComp 视觉承载（与 demo 原来的 mainVisual 一致）。
			bool swapChainComposition = false;
			ComPtr<IDCompositionVisual> swapChainVisual;
			// 合成路径的上屏表面：交换链仍是渲染目标，但每帧把它的内容画进这张
			// IDCompositionVirtualSurface，由 swapChainVisual 显示；不再 Present。
			// 这样 DWM 的三键/边框合成在我们的内容之上（band 与三键同时可见）。
			ComPtr<IDCompositionVirtualSurface> virtualSurface;
			// resize 双缓冲（复用式）：backSurface 不在视觉上，画好新尺寸后与 virtualSurface
			// 交换。它只建一次，之后只 Resize（清空的是不在显示的那张，安全），
			// 避免每帧 CreateVirtualSurface 的 GPU 分配开销。
			ComPtr<IDCompositionVirtualSurface> backSurface;
			UINT backWidth = 0;
			UINT backHeight = 0;
			// 每帧把交换链后台缓冲拷进一张可采样纹理，D2D 才能把它当 DrawImage 源
			// （交换链后台缓冲是 RENDER_TARGET-only，D2D 位图必须标 CANNOT_DRAW）。
			ComPtr<ID3D11Texture2D> virtualSourceTexture;
			ComPtr<ID2D1Bitmap1> virtualSourceBitmap;
			ComPtr<ID2D1Factory1> d2dFactory;
			ComPtr<ID2D1Device> d2dDevice;
			ComPtr<ID2D1DeviceContext> d2dContext;
			ComPtr<IDWriteFactory> dwriteFactory;
			// 交换链后台缓冲的 D2D 目标位图（合成路径下它是离屏渲染目标，
			// 每帧内容随后被拷进 virtualSurface 上屏）。
			ComPtr<ID2D1Bitmap1> swapChainTarget;
			std::vector<LayerState> layers;
			// 本帧花在 EndDraw（D2D 执行批次 + 表面提交）上的线程 CPU 时间。
			// 之前 ReportFrameDrawTime 只传了两个参数，phases.endDraw 恒为 0——
			// 于是"超预算帧的 endDraw 很大"这种判读永远读不到东西。
			double lastEndDrawCpuMs = 0.0;

			std::unique_ptr<ui::UiHost> host;
			// P0-2: hosts whose frame-request callback was still in flight at Unbind
			// (bounded 2ms wait timed out). Never destroyed while the callback may
			// still touch them; reaped on a later loop or leaked at process exit.
			std::vector<std::unique_ptr<ui::UiHost>> pendingHosts;
			std::atomic<ui::UiHost*> publicHost{ nullptr };
			// 焦点落到哪个输入框：渲染线程写、UI 线程读（给 TSF 存储用）。
			std::atomic<fusion::ui::detail::TextInput*> pendingBind{ nullptr };
			float dpiScale = 1.0f;

			// 跨线程邮箱
			fusion::core::PmrRecyclingSPSCQueue<FrameCommand> commands;
			fusion::core::FutexEvent wake;
			// 一次 resize 真的"上屏"之后才通知：UI 线程阻塞等它，
			// 避免窗口已经变大、新帧还没 Present 之间露出重定向表面（缩放闪烁）。
			fusion::core::FutexEvent resizeDone;
			std::atomic<bool> quitRequested{ false };
			std::atomic<bool> redrawRequested{ false };
			std::atomic<bool> resizePending{ false };
			std::atomic<int> resizeWidth{ 0 };
			std::atomic<int> resizeHeight{ 0 };
			// 已经**画完并 Commit 上屏**的客户区尺寸（渲染线程写）。WM_NCCALCSIZE 用它判断
			// "这个尺寸的新帧已经在 DComp 里了没有"，而不是看 resizeWidth（那只是投递值）。
			std::atomic<int> appliedWidth{ 0 };
			std::atomic<int> appliedHeight{ 0 };
			std::atomic<bool> running{ false };
			std::atomic<bool> deviceReady{ false };
			// 键盘修饰键状态：**必须**在 UI 线程的 WM_KEYDOWN 里取（GetKeyState 对
			// 没有输入队列的渲染线程只会返回 0，Ctrl+Z/Ctrl+A 会全部失效），渲染线程读。
			std::atomic<bool> ctrlDown{ false };
			std::atomic<bool> shiftDown{ false };
			std::atomic<bool> altDown{ false };
			// R37.1：整行拖动的按下状态（只在窗口线程读写）。
			POINT captionPressClient{ 0, 0 };
			RECT captionPressRect{ 0, 0, 0, 0 };
			bool captionPressInBand = false;
			bool captionPressMoved = false;
			bool captionPressCaptured = false;   // R37.1：band 内按下后自己捕获，阈值后才走系统移动
			bool captionSystemMove = false;
			// R46 #2：一次按下只允许投递一条 kMenuOpenMessage。这条按下会同时收到
			// 客户区 WM_LBUTTONUP / WM_NCLBUTTONUP / WM_EXITSIZEMOVE 中的多条（
			// 以前每条都投一次，宿主就会"开 → 关"两次。按下时清零，投递后置位。
			bool captionMenuOpenQueued = false;
			// R13：自绘三键走非客户区命中（HTMINBUTTON/HTMAXBUTTON/HTCLOSE）。
			// 系统因此不发客户区鼠标消息，平台负责把 NC 鼠标转成客户端消息喂给
			// ui::TitleBar 的控件，并在按下时自己捕获释放，保证最短路径是
			// down → up → 控件 OnClick（窗口动作仍由 app.minimize()/close() 执行）。
			bool ncButtonHovered = false;
			// R47：平台合成的 NC move 回放给宿主时抑制 band 输入（伪造坐标不是真实指针）。
			bool suppressHostBandInput = false;
			bool ncButtonPressed = false;
			// R13：App 图标按下只置位，弹出系统菜单放到抬起时做。按下时就 TrackPopupMenu
			// 会把这次点击的 WM_NCLBUTTONUP 灌进菜单循环，菜单可能被自己的抬起立刻选中
			// 并关掉（实测拿不到菜单窗口）；抬起时打开与原生松手出菜单一致。
			bool ncSystemMenuArmed = false;
			std::thread renderThread;

			// IME 插入符：渲染线程发布，UI 线程执行系统调用（CreateCaret 是窗口线程专属）。
			std::atomic<int> caretX{ 0 };
			std::atomic<int> caretY{ 0 };
			std::atomic<int> caretHeight{ 0 };
			std::atomic<bool> caretValid{ false };
			std::atomic<bool> caretDirty{ false };
		};

		inline WindowState*& StatePtr() {
			static WindowState* state = new WindowState();
			return state;
		}

		inline WindowState& State() {
			return *StatePtr();
		}

		// Deterministic teardown for leak-checking: call only after the message
		// loop exited and the render thread joined (RunUiWindowLoop done).
		inline void ReleaseWindowState() {
			if (StatePtr() != nullptr) {
				delete StatePtr();
				StatePtr() = nullptr;
			}
		}

		// R46 #2：把"这一次点击要打开菜单"合并成一次。多个消息路径
		// （客户区 WM_LBUTTONUP / WM_NCLBUTTONUP / WM_EXITSIZEMOVE）都会走到这里，
		// 但一次按下只能产生一次 toggle。point 是客户区像素坐标。
		inline void QueueCaptionMenuOpen(HWND hwnd, WindowState& state, POINT clientPt) {
			if (state.captionMenuOpenQueued) {
				return;
			}
			state.captionMenuOpenQueued = true;
			FrameCommand command;
			command.kind = FrameCommand::Kind::Win32Message;
			command.hwnd = hwnd;
			command.msg = kMenuOpenMessage;
			command.wParam = 0;
			const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
			command.lParam = MAKELPARAM(static_cast<int>(clientPt.x / dpi), static_cast<int>(clientPt.y / dpi));
			state.commands.push(command);
			state.wake.Notify();
			state.redrawRequested.store(true, std::memory_order_relaxed);
		}

		// R13：把非客户区的鼠标消息转成客户端消息喂给 ui::TitleBar 的控件。
		// 只投递、不等待；渲染线程在帧首按正常路径派发（与真实输入同一条路）。
		inline void QueueHostInput(WindowState& state, HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
			FrameCommand command;
			command.kind = FrameCommand::Kind::Win32Message;
			command.hwnd = hwnd;
			command.msg = msg;
			command.wParam = wParam;
			command.lParam = lParam;
			state.commands.push(command);
			state.wake.Notify();
			state.redrawRequested.store(true, std::memory_order_relaxed);
		}

		[[nodiscard]] inline bool IsCaptionButtonHit(LRESULT hit) {
			return hit == HTMINBUTTON || hit == HTMAXBUTTON || hit == HTCLOSE;
		}

		// R51：caption 带的真实高度 = 扩展帧实际下发的高度（frame.captionHeightLogical），
		// 不能用 config.captionHeight 的默认 36 DIP。demo 的带是 28 DIP（56px），若按 36 DIP
		// 判命中，DWM 三键下方会多出一条 16px 的"假 caption"：指针从关闭键竖直下移会先经过
		// 它并收到 NC move，把 ncButtonHovered 清掉；真正进入客户区时补发 leave 的条件已不成立，
		// 三键 hot 就停在红色（用户录屏 600ms 不淡出）。命中必须与扩展帧同高。
		[[nodiscard]] inline int CaptionBandHeightPx(const WindowState& state, float dpiScale) {
			const float logical = state.frame.captionHeightLogical > 0.0f
				? state.frame.captionHeightLogical
				: state.config.captionHeight;
			const float scale = dpiScale > 0.0f ? dpiScale : 1.0f;
			return (std::max)(1, static_cast<int>(logical * scale));
		}

		// 曾用 WM_APP + 0x51，与 demo 的模拟 TSF 合成"测试消息（x8051）撞车：
		// 应用的 windowProc 先于层执行，会把层的插入符同步整条吃掉。x54 起避开。
		inline constexpr UINT kSyncCaretMessage = WM_APP + 0x54;
		// 宿主在渲染线程建好之后，需要回到 UI 线程做 TSF 初始化（TF 线程管理器是窗口线程专属）。
		inline constexpr UINT kHostReadyMessage = WM_APP + 0x52;
		// 焦点落到输入框：把绑定文本存储"这件事搬回 UI 线程（TSF API 全是窗口线程的）。
		inline constexpr UINT kTextInputFocusMessage = WM_APP + 0x53;

		// 受控诊断：设了 FUSION_WINDOW_TRACE_LOG=<path> 才输出（写文件走异步日志，
		// 不在渲染线程上做同步 I/O）。窗口层出问题最常见的是"窗口开着但一片白"，
		// 没有这些行只能靠猜。
		inline bool TraceEnabled() {
			static const bool enabled = std::getenv("FUSION_WINDOW_TRACE_LOG") != nullptr;
			return enabled;
		}

		inline std::ostream* TraceStream() {
			// 函数内静态*对象**（不是 new 出来的指针）：进程退出时由析构函数
			// flush + 关闭，不存在泄漏。返回的指针指向这个静态对象，生命期到程序结束。
			static std::ofstream stream = [] {
				std::ofstream file;
				if (const char* path = std::getenv("FUSION_WINDOW_TRACE_LOG")) {
					file.open(path, std::ios::binary | std::ios::trunc);
				}
				return file;
			}();
			return stream.is_open() ? &stream : nullptr;
		}

		template <typename... Args>
		inline void Trace(const utils::log_format& fmt, Args&&... args) {
			if (!TraceEnabled()) {
				return;
			}
			if (std::ostream* stream = TraceStream()) {
				utils::console(*stream, fmt, std::forward<Args>(args)...);
			}
		}

		// 临时的生命周期探针：和 demo 的 CaptionProbeStream 写同一个文件。
		// 只用于确认 WM_CLOSE -> DestroyWindow -> WM_DESTROY -> join 卡在哪一步、
		inline std::ostream* LifecycleProbeStream() {
			static std::ofstream stream = [] {
				// 函数内静态对象持有，不再 new、也不走 utils::async_log_file）
				// 新版 console.hpp（MPMC）没有这个函数，堆上的流没人释放就是泄漏。
				// 没设环境变量时保持未打开，调用方直接跳过，零开销。
				const wchar_t* path = _wgetenv(L"FUSION_UI_TEST_DUMP");
				if (!path || !*path) {
					return std::ofstream{};
				}
				return std::ofstream(path, std::ios::binary | std::ios::out | std::ios::app);
			}();
			return stream.is_open() ? &stream : nullptr;
		}

		// 首帧可见性探针：FUSION_WINDOW_SHOW_TRACE=<path> 时记录
		// create / first-present / show 三个时刻及 ShowWindow 前后的 IsWindowVisible。
		inline std::ostream* ShowTraceStream() {
			static std::ofstream stream = [] {
				std::ofstream file;
				if (const char* path = std::getenv("FUSION_WINDOW_SHOW_TRACE")) {
					file.open(path, std::ios::binary | std::ios::app);
				}
				return file;
			}();
			return stream.is_open() ? &stream : nullptr;
		}

		inline void ShowTrace(const char* phase, const WindowState& state) {
			if (std::ostream* stream = ShowTraceStream()) {
				RECT rc{};
				if (state.hwnd) {
					GetWindowRect(state.hwnd, &rc);
				}
				*stream << phase << " t=" << GetTickCount64()
					<< " visible=" << (state.hwnd && IsWindowVisible(state.hwnd) ? 1 : 0)
					<< " rect=" << rc.left << ',' << rc.top << ',' << rc.right << ',' << rc.bottom
					<< '\n';
				stream->flush();
			}
		}

		// A（296fd78 打字回归）：在窗口线程、且只在窗口**已经显示**之后初始化 TSF。
		//
		// 为什么不能提前：TSF 的 AssociateFocus/SetFocus 绑定的是"当时那个焦点状态"。
		// 296fd78 之后窗口以 SW_HIDE 创建、首帧 Present 后才 Show；隐藏期初始化的
		// 文档管理器焦点会被随后的 Show 焦点变化冲掉，之后点输入框，按键进不了文档。
		//
		// 幂等：InitTextService（CoCreate ThreadMgr / AssociateFocus）只跑一次；
		// 后续消息只重挂 caret provider（一个 std::function 赋值，不做任何 COM 调用）。
		inline void InitializeTextServiceAfterShow(HWND hwnd, WindowState& state) {
			if (!hwnd || !state.config.manageTextService) {
				return;
			}
			const bool firstInit = !state.tsfInitDone;
			if (firstInit) {
				state.tsfInitDone = true;
				InitTextService(hwnd);
			}
			const bool attached = AttachTextServiceHost(state.publicHost.load(std::memory_order_acquire));
			state.tsfInitPending = false;
			TextService::Instance().Trace(std::format(
				"tsf-init after-show=1 visible={} first={} attach={} ready={}",
				IsWindowVisible(hwnd) ? 1 : 0, firstInit ? 1 : 0, attached ? 1 : 0,
				TextServiceReady() ? 1 : 0));
			// Show 引发的 WM_SETFOCUS 早于 TSF 初始化到过（那时 SetFocus 无处可落）。
			// 现在补一次：TSF 焦点落到本窗口文档管理器，并把"已聚焦"重喂给宿主。
			if (GetFocus() == hwnd) {
				FocusTextService();
				FrameCommand focusCommand;
				focusCommand.kind = FrameCommand::Kind::Win32Message;
				focusCommand.hwnd = hwnd;
				focusCommand.msg = WM_SETFOCUS;
				focusCommand.wParam = 0;
				focusCommand.lParam = 0;
				state.commands.push(focusCommand);
				state.wake.Notify();
			}
		}

		// 窗口以隐藏状态创建；第一次成功 Present（或 DComp Commit）之后才显示。
		// 必须由渲染线程在 Present 路径上调用，不能用 sleep/定时器猜。
		inline void ShowAfterFirstPresent(WindowState& state) {
			if (state.shown) {
				return;
			}
			state.shown = true;
			if (!state.hwnd) {
				return;
			}
			ShowWindow(state.hwnd, state.config.startMaximized ? SW_SHOWMAXIMIZED : SW_SHOW);
			SetForegroundWindow(state.hwnd);
			// 扩展帧用 SWP_FRAMECHANGED 逼 DWM 重算三键/客户区；普通 System 帧
			// 隐藏时已按最终几何下发，Show 后再强制一次只会让首个可见帧重录段。
			if (state.frame.extendIntoClientArea) {
				SetWindowPos(state.hwnd, nullptr, 0, 0, 0, 0,
					SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
				dwm::ApplyFrameStyle(state.hwnd, state.frame, state.dpiScale);
			}
			// 首帧在隐藏状态录制；Show 本身不改变客户区几何，缓存可复用。
			// 若显示确实触发尺寸/DPI 变化，CommitFrame 的 geometry 脏位会按 #4
			// 自动失效对应段，不需要在这里无条件全量清缓存（那会让第 2 个
			// 计数帧重录 14 个控件并超 3ms）。
			state.redrawRequested.store(true, std::memory_order_release);
			state.wake.Notify();
			ShowTrace("show", state);
			// A：TSF 初始化必须排在 Show **之后**，而且仍然回到窗口线程执行
			// （TSF 的 ITfThreadMgr / AssociateFocus 是创建它的线程专属的）。
			// 隐藏期收到的那条 kHostReadyMessage 只置 tsfInitPending，不 CoCreate。
			if (state.config.manageTextService) {
				PostMessageW(state.hwnd, kHostReadyMessage, 0, 0);
			}
		}

		inline float QueryDpiScale(HWND hwnd) {
			const UINT dpi = hwnd ? GetDpiForWindow(hwnd) : USER_DEFAULT_SCREEN_DPI;
			return dpi == 0 ? 1.0f : static_cast<float>(dpi) / static_cast<float>(USER_DEFAULT_SCREEN_DPI);
		}

		inline void DiscardTargets(WindowState& state) {
			state.swapChainTarget.Reset();
			state.virtualSourceBitmap.Reset();
			state.virtualSourceTexture.Reset();
			for (auto& layer : state.layers) {
				layer.surface.Reset();
			}
			if (state.d2dContext) {
				state.d2dContext->SetTarget(nullptr);
			}
		}

		inline bool CreateDeviceResources(WindowState& state) {
			if (state.d3dDevice) {
				return true;
			}
			D3D_FEATURE_LEVEL levels[]{ D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
			const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
			if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
				levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
				&state.d3dDevice, nullptr, &state.d3dContext))) {
				return false;
			}
			ComPtr<IDXGIDevice> dxgiDevice;
			if (FAILED(state.d3dDevice.As(&dxgiDevice))) {
				return false;
			}
			if (state.hooks.d2dFactory) {
				// App 注入的工厂：必须与控件创建几何时用的那一份是同一个实例，
				// 否则 DrawGeometry 会以 D2DERR_WRONG_FACTORY 结束整帧（见 hooks 注释）。
				state.d2dFactory = state.hooks.d2dFactory;
			}
			else if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1),
				reinterpret_cast<void**>(state.d2dFactory.GetAddressOf())))) {
				return false;
			}
			if (FAILED(state.d2dFactory->CreateDevice(dxgiDevice.Get(), &state.d2dDevice))) {
				return false;
			}
			if (FAILED(state.d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &state.d2dContext))) {
				return false;
			}
			if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
				reinterpret_cast<IUnknown**>(state.dwriteFactory.GetAddressOf())))) {
				return false;
			}
			return true;
		}

		// 交换链的 alpha 模式：合成交换链必须 PREMULTIPLIED（D2D 目标位图也要一致，
		// 否则 CreateBitmapFromDxgiSurface 直接拒绝）。绑 HWND 时保持原来的 IGNORE。
		inline D2D1_ALPHA_MODE SwapChainAlphaMode(const WindowState& state) {
			return state.swapChainComposition ? D2D1_ALPHA_MODE_PREMULTIPLIED : D2D1_ALPHA_MODE_IGNORE;
		}

		// 合成路径的上屏表面（客户区像素尺寸）。必须在 EnsureDcomp 之后调用：
		// 虚拟表面挂在 dcompDevice 上，显示由 BuildLayers 里的 swapChainVisual 承担。
		inline bool EnsureDcomp(WindowState& state);
		inline bool EnsureVirtualSurface(WindowState& state) {
			if (state.virtualSurface) {
				return true;
			}
			if (!state.dcompDevice) {
				return false;
			}
			RECT client{};
			GetClientRect(state.hwnd, &client);
			const UINT width = static_cast<UINT>((std::max)(client.right - client.left, 1L));
			const UINT height = static_cast<UINT>((std::max)(client.bottom - client.top, 1L));
			const HRESULT hr = state.dcompDevice->CreateVirtualSurface(
				width, height, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED,
				&state.virtualSurface);
			if (FAILED(hr)) {
				Trace("EnsureVirtualSurface: hr=0x{:08X} {}x{}\n", static_cast<unsigned>(hr), width, height);
				return false;
			}
			Trace("virtual surface created {}x{} (swapchain stays as render target)\n", width, height);
			return true;
		}

		// 按指定尺寸新建一张虚拟表面（resize 双缓冲用；不动正在显示的旧表面）。
		inline bool CreateVirtualSurfaceSized(WindowState& state, UINT width, UINT height,
			ComPtr<IDCompositionVirtualSurface>& out) {
			if (!state.dcompDevice || width == 0 || height == 0) {
				return false;
			}
			const HRESULT hr = state.dcompDevice->CreateVirtualSurface(
				width, height, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED, &out);
			if (FAILED(hr)) {
				Trace("CreateVirtualSurfaceSized: hr=0x{:08X} {}x{}\n",
					static_cast<unsigned>(hr), width, height);
				return false;
			}
			return true;
		}

		inline bool EnsureSwapChain(WindowState& state) {
			if (state.swapChain && (!state.swapChainComposition || state.virtualSurface)) {
				return true;
			}
			// 合成路径先有 DComp 设备与根视觉，虚拟表面才有宿主。
			if (state.swapChainComposition && !EnsureDcomp(state)) {
				return false;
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
			desc.Width = static_cast<UINT>((std::max)(client.right - client.left, 1L));
			desc.Height = static_cast<UINT>((std::max)(client.bottom - client.top, 1L));
			desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
			desc.SampleDesc.Count = 1;
			desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
			desc.BufferCount = 2;
			desc.Scaling = DXGI_SCALING_STRETCH;
			desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
			desc.AlphaMode = state.swapChainComposition ? DXGI_ALPHA_MODE_PREMULTIPLIED : DXGI_ALPHA_MODE_IGNORE;
			if (state.swapChainComposition) {
				// 交换链仍然创建并作为渲染目标使用（所有绘制代码不动），只是不再
				// Present：每帧内容会被拷进虚拟表面，由视觉显示。
				HRESULT hr = S_OK;
				if (!state.swapChain) {
					hr = factory->CreateSwapChainForComposition(
						state.d3dDevice.Get(), &desc, nullptr, &state.swapChain);
				}
				if (FAILED(hr)) {
					return false;
				}
				return EnsureVirtualSurface(state);
			}
			return SUCCEEDED(factory->CreateSwapChainForHwnd(state.d3dDevice.Get(), state.hwnd, &desc, nullptr, nullptr, &state.swapChain));
		}

		inline bool EnsureSwapChainTarget(WindowState& state) {
			if (state.swapChainTarget) {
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
				D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, SwapChainAlphaMode(state)));
			return SUCCEEDED(state.d2dContext->CreateBitmapFromDxgiSurface(surface.Get(), &props, &state.swapChainTarget));
		}

		// 合成层：DComp surface + 每帧 BeginDraw/EndDraw、
		inline void ReleaseLayerSurfaces(WindowState& state) {
			for (auto& layer : state.layers) {
				layer.surface.Reset();
			}
		}

		inline bool EnsureDcomp(WindowState& state) {
			if (state.dcompDevice) {
				return true;
			}
			ComPtr<IDXGIDevice> dxgiDevice;
			if (FAILED(state.d3dDevice.As(&dxgiDevice))) {
				return false;
			}
			if (FAILED(DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&state.dcompDevice)))) {
				return false;
			}
			if (FAILED(state.dcompDevice->CreateTargetForHwnd(
				state.targetHwnd ? state.targetHwnd : state.hwnd, TRUE, &state.dcompTarget))) {
				return false;
			}
			if (FAILED(state.dcompDevice->CreateVisual(&state.rootVisual))) {
				return false;
			}
			return SUCCEEDED(state.dcompTarget->SetRoot(state.rootVisual.Get()));
		}

		// 建层：交换链层是底，其余依次生成 DComp visual 叠上去。
		// commitVisuals=false 用于 resize：新建的 DComp surface 是空的，此时提交
		// 会让 DWM 先合成一张空表面（黑 / 透明）——每拖一格闪一次就是这个。必须
		// 等 RenderFrame 画完、Present 之后再统一提交（RenderFrame 末尾的 Commit）。
		inline bool BuildLayers(WindowState& state, bool commitVisuals = true) {
			// 第一次进来时按 config.layers 铺开运行时层表；之后（resize）只重建表面（
			// 不能重复 push，否则每次缩放都会多出一层。
			if (state.layers.empty()) {
				state.layers.reserve(state.config.layers.size());
				for (const auto& spec : state.config.layers) {
					LayerState layer;
					layer.spec = spec;
					state.layers.push_back(std::move(layer));
				}
			}
			RECT client{};
			GetClientRect(state.hwnd, &client);
			const UINT pixelWidth = static_cast<UINT>((std::max)(client.right - client.left, 1L));
			const UINT pixelHeight = static_cast<UINT>((std::max)(client.bottom - client.top, 1L));
			const float logicalWidth = static_cast<float>(pixelWidth) / state.dpiScale;
			const float logicalHeight = static_cast<float>(pixelHeight) / state.dpiScale;

			bool hasComposition = false;
			for (const auto& layer : state.config.layers) {
				if (layer.surface == UiWindowLayer::Surface::Composition) {
					hasComposition = true;
				}
			}
			// 合成交换链也要 DComp：它自己就是 root 最底下的那张视觉。
			if ((hasComposition || state.swapChainComposition) && !EnsureDcomp(state)) {
				Trace("BuildLayers: EnsureDcomp FAILED target={} top={}\n",
					static_cast<const void*>(state.targetHwnd), static_cast<const void*>(state.hwnd));
				return false;
			}

			ComPtr<IDCompositionVisual> previous;
			if (state.swapChainComposition && state.dcompDevice) {
				// 交换链视觉垫在最底下；后面所有合成层都挂在它之上。
				// 这就是 demo 原来的 mainVisual -> titleVisual -> uiVisual 的次序、
				if (!state.swapChainVisual) {
					if (FAILED(state.dcompDevice->CreateVisual(&state.swapChainVisual))) {
						return false;
					}
					if (FAILED(state.rootVisual->AddVisual(state.swapChainVisual.Get(), FALSE, nullptr))) {
						return false;
					}
				}
				// 视觉内容 = 虚拟表面（上屏表面），不再是交换链本身：交换链只作
				// 离屏渲染目标，这样 DWM 三键/边框合成在我们的内容之上（R59）。
				IDCompositionSurface* content = state.virtualSurface
					? static_cast<IDCompositionSurface*>(state.virtualSurface.Get())
					: static_cast<IDCompositionSurface*>(nullptr);
				if (content) {
					if (FAILED(state.swapChainVisual->SetContent(content))) {
						return false;
					}
				}
				else if (FAILED(state.swapChainVisual->SetContent(state.swapChain.Get()))) {
					return false;
				}
				previous = state.swapChainVisual;
			}
			for (auto& layer : state.layers) {
				layer.bounds = layer.spec.hostBounds ? layer.spec.hostBounds() : D2D1::RectF(0.0f, 0.0f, logicalWidth, logicalHeight);
				if (layer.spec.surface == UiWindowLayer::Surface::SwapChain) {
					continue;
				}
				layer.surface.Reset();
				if (FAILED(state.dcompDevice->CreateSurface(pixelWidth, pixelHeight,
					DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED, &layer.surface))) {
					return false;
				}
				if (!layer.visual) {
					if (FAILED(state.dcompDevice->CreateVisual(&layer.visual))) {
						return false;
					}
					layer.visual->SetContent(layer.surface.Get());
					// 自底向上：第一个层挂到 root，之后挂到前一层之上。
					if (previous) {
						state.rootVisual->AddVisual(layer.visual.Get(), TRUE, previous.Get());
					}
					else {
						state.rootVisual->AddVisual(layer.visual.Get(), TRUE, nullptr);
					}
				}
				else {
					layer.visual->SetContent(layer.surface.Get());
				}
				previous = layer.visual;
			}
			if (commitVisuals && state.dcompDevice) {
				state.dcompDevice->Commit();
			}
			return true;
		}

		// 尺寸由调用方给：WM_NCCALCSIZE 期间 GetClientRect 可能还是旧值，用窗口算出来的
		// 新客户区尺寸才不会把交换链 resize 回旧尺寸（noflicker_directx_window 的核心时序）。
		inline void ResizeSwapChain(WindowState& state, LONG width, LONG height) {
			if (!state.swapChain && !state.virtualSurface) {
				return;
			}
			const UINT widthPx = static_cast<UINT>((std::max)(width, 1L));
			const UINT heightPx = static_cast<UINT>((std::max)(height, 1L));
			DiscardTargets(state);
			// 尺寸变了：拷贝用的源纹理/D2D 位图必须重建。
			state.virtualSourceBitmap.Reset();
			state.virtualSourceTexture.Reset();
			if (state.swapChain
				&& SUCCEEDED(state.swapChain->ResizeBuffers(0, widthPx, heightPx, DXGI_FORMAT_UNKNOWN, 0))) {
				state.dpiScale = QueryDpiScale(state.hwnd);
			}
			// resize 双缓冲（复用）：back 只建一次，之后只 Resize 它——它不在视觉上，
			// Resize 清空的是屏幕看不到的那张，DWM 永远拿不到空表面。
			if (state.virtualSurface) {
				if (!state.backSurface) {
					(void)CreateVirtualSurfaceSized(state, widthPx, heightPx, state.backSurface);
					state.backWidth = widthPx;
					state.backHeight = heightPx;
				}
				else if (state.backWidth != widthPx || state.backHeight != heightPx) {
					if (SUCCEEDED(state.backSurface->Resize(widthPx, heightPx))) {
						state.backWidth = widthPx;
						state.backHeight = heightPx;
					}
					else {
						state.backSurface.Reset();
						(void)CreateVirtualSurfaceSized(state, widthPx, heightPx, state.backSurface);
						state.backWidth = widthPx;
						state.backHeight = heightPx;
					}
				}
			}
			// 不在这里提交：新表面还是空的，提交出去就是一帧黑。
			// 让随后的 RenderFrame 画完再提交（它末尾本来就有 Commit）。
			(void)BuildLayers(state, false);
		}

		// noflicker_directx_window 的三步：ResizeBuffers 放在 WM_NCCALCSIZE（不是 WM_SIZE）、
		// 并在返回前把新帧送出去。本项目的渲染在独立线程，所以这里投 Resize 命令后
		// **阻塞等一帧**（自旋 1.5ms + 最多 16ms 超时兜底）：DWM 合成本帧时，
		// 虚拟表面里已经是新尺寸的内容，而不是还没画完的旧表面/空表面。
		inline void RequestResizeAndWait(WindowState& state, LONG width, LONG height) {
			if (width <= 0 || height <= 0) {
				return;
			}
			if (!state.running.load(std::memory_order_acquire)) {
				// 渲染线程还没起来（CreateWindow 的首条 WM_NCCALCSIZE）：不投也不等。
				return;
			}
			const int w = static_cast<int>(width);
			const int h = static_cast<int>(height);
			// WM_NCCALCSIZE 会被系统在多种场合重发；这个尺寸的新帧已经上屏就不再打扰渲染线程。
			if (state.appliedWidth.load(std::memory_order_acquire) == w
				&& state.appliedHeight.load(std::memory_order_acquire) == h) {
				return;
			}
			FrameCommand command;
			command.kind = FrameCommand::Kind::Resize;
			command.width = w;
			command.height = h;
			state.commands.push(command);
			state.wake.Notify();
			// 等到「这个尺寸真的上屏」（applied 达标），而不是「信号变了」：渲染线程可能
			// 先处理了 WM_SIZE 的同尺寸命令、Notify 一次，但新尺寸的帧还没画出来。
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(16);
			while (std::chrono::steady_clock::now() < deadline) {
				if (state.appliedWidth.load(std::memory_order_acquire) == w
					&& state.appliedHeight.load(std::memory_order_acquire) == h) {
					Trace("nc resize w={} h={} waited=1\n", w, h);
					return;
				}
				(void)state.resizeDone.HybridWait(state.resizeDone.Capture(), 300, 4);
			}
			Trace("nc resize w={} h={} waited=0\n", w, h);
		}

		// 当前线程累计 CPU 时间（毫秒）。用 QueryThreadCycleTime：分辨率高，
		// 而且只累计线程真正在跑"的周期，天然把被系统抢占的时间排除在外。
		inline double ThreadCpuMs() {
			static const double cyclesPerMs = []() -> double {
				LARGE_INTEGER frequency{};
				QueryPerformanceFrequency(&frequency);
				unsigned long long startCycles = 0;
				unsigned long long endCycles = 0;
				QueryThreadCycleTime(GetCurrentThread(), &startCycles);
				LARGE_INTEGER start{}, now{};
				QueryPerformanceCounter(&start);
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

		// 画一层。返回 false 表示要丢弃目标（设备丢失）。
		// R59：不再擦三键区。DWM 的 caption/三键合成在窗口内容**之上**，应用内容
		// 不需要（也不允许）用 DESTINATION_OUT 擦 alpha：擦出来的透明洞会直接透出
		// 后窗（实测三键矩形底缘那一行 leakPx=290），而三键本来就由 DWM 画在上面。
		// band 的视觉右端止于三键左边界（R7），三键像素永远不会被我们覆盖。
		inline bool DrawLayer(WindowState& state, LayerState& layer) {
			ID2D1DeviceContext* context = state.d2dContext.Get();
			if (!context) {
				return false;
			}
			ComPtr<IDXGISurface> pendingSurface;
			bool swapChainLayer = layer.spec.surface == UiWindowLayer::Surface::SwapChain;
			POINT offset{ 0, 0 };
			if (swapChainLayer) {
				if (!EnsureSwapChainTarget(state)) {
					return false;
				}
				context->SetTarget(state.swapChainTarget.Get());
			}
			else {
				if (!layer.surface) {
					return true;
				}
				ComPtr<IDXGISurface> dxgiSurface;
				if (FAILED(layer.surface->BeginDraw(nullptr, IID_PPV_ARGS(&dxgiSurface), &offset))) {
					return true;
				}
				pendingSurface = dxgiSurface;
				const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
					D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
					D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
				ComPtr<ID2D1Bitmap1> bitmap;
				if (FAILED(context->CreateBitmapFromDxgiSurface(dxgiSurface.Get(), &props, &bitmap))) {
					(void)layer.surface->EndDraw();
					return true;
				}
				context->SetTarget(bitmap.Get());
			}

			context->SetDpi(96.0f * state.dpiScale, 96.0f * state.dpiScale);
			context->BeginDraw();
			// DComp 返回的 offset 是图集里的物理像素偏移，必须按逻辑像素平移，
			// 交换链层要显式复位成单位矩阵，否则会继承上一个合成层的平移。
			if (swapChainLayer) {
				context->SetTransform(D2D1::Matrix3x2F::Identity());
			}
			else {
				context->SetTransform(D2D1::Matrix3x2F::Translation(
					static_cast<float>(offset.x) / state.dpiScale,
					static_cast<float>(offset.y) / state.dpiScale));
			}
			if (swapChainLayer) {
				// R19：主题切换要改根背景；钩子由 App 提供（每帧取一次，避免 Config 是 const 快照）。
				context->Clear(state.hooks.clearColor ? state.hooks.clearColor() : state.config.clearColor);
			}
			else {
				context->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
			}
			if (layer.spec.role == UiWindowLayer::Role::Host) {
				// 宿主层的绘制区域用 hostBounds 决定（demo 会 VisibleUiBounds）。
				// 每帧现取：宿主布局（卡片位置）会随窗口尺寸 /DPI 变。
				D2D1_RECT_F clip = layer.spec.hostBounds ? layer.spec.hostBounds() : layer.bounds;
				const bool clipValid = clip.right > clip.left && clip.bottom > clip.top;
				if (clipValid) {
					context->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				}
				if (state.host) {
					state.host->Render(context);
				}
				if (clipValid) {
					context->PopAxisAlignedClip();
				}
			}
			else if (layer.spec.draw) {
				layer.spec.draw(context, layer.bounds);
			}
			// R59：三键由 DWM 合成在内容之上，这里不再擦三键区（见 DrawLayer 注释）。
			const double endDrawStartedMs = ThreadCpuMs();
			const HRESULT hr = context->EndDraw();
			context->SetTarget(nullptr);
			if (!swapChainLayer) {
				(void)layer.surface->EndDraw();
			}
			state.lastEndDrawCpuMs += ThreadCpuMs() - endDrawStartedMs;
			if (hr == D2DERR_RECREATE_TARGET) {
				return false;
			}
			return true;
		}

		// 交换链（离屏渲染目标）→ 虚拟表面（上屏表面）。
		// 交换链后台缓冲是 RENDER_TARGET-only：D2D 只能把它做成 CANNOT_DRAW 的
		// 目标位图，不能当 DrawImage 的源。所以先用 D3D 拷进一张带
		// D3D11_BIND_SHADER_RESOURCE 的纹理，再给 D2D 建可采样的源位图。
		// 参数全部按物理像素：目标上下文临时用 96 DPI（1 DIP = 1 px），
		// 只做 SOURCE_COPY 直拷（premultiplied alpha 原样搬运，不二次混色）。
		inline bool PresentVirtualSurface(WindowState& state) {
			if (!state.virtualSurface || !state.swapChain || !state.swapChainTarget
				|| !state.d2dContext || !state.d3dContext) {
				return false;
			}
			ComPtr<IDXGISurface> backBufferSurface;
			if (FAILED(state.swapChain->GetBuffer(0, IID_PPV_ARGS(&backBufferSurface)))) {
				return false;
			}
			ComPtr<ID3D11Texture2D> backBufferTexture;
			if (FAILED(backBufferSurface.As(&backBufferTexture))) {
				return false;
			}
			D3D11_TEXTURE2D_DESC sourceDesc{};
			backBufferTexture->GetDesc(&sourceDesc);
			if (!state.virtualSourceTexture) {
				sourceDesc.Usage = D3D11_USAGE_DEFAULT;
				sourceDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
				sourceDesc.CPUAccessFlags = 0;
				sourceDesc.MiscFlags = 0;
				sourceDesc.SampleDesc.Count = 1;
				sourceDesc.SampleDesc.Quality = 0;
				if (FAILED(state.d3dDevice->CreateTexture2D(&sourceDesc, nullptr,
					&state.virtualSourceTexture))) {
					return false;
				}
			}
			state.d3dContext->CopyResource(state.virtualSourceTexture.Get(), backBufferTexture.Get());
			if (!state.virtualSourceBitmap) {
				ComPtr<IDXGISurface> sourceSurface;
				if (FAILED(state.virtualSourceTexture.As(&sourceSurface))) {
					return false;
				}
				const D2D1_BITMAP_PROPERTIES1 sourceProps = D2D1::BitmapProperties1(
					D2D1_BITMAP_OPTIONS_NONE,
					D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
				if (FAILED(state.d2dContext->CreateBitmapFromDxgiSurface(
					sourceSurface.Get(), &sourceProps, &state.virtualSourceBitmap))) {
					return false;
				}
			}

			ComPtr<IDXGISurface> surface;
			POINT offset{ 0, 0 };
			// resize 期间画在 backSurface 上；没有 back 就是常规表面。
			IDCompositionVirtualSurface* target = state.backSurface
				? state.backSurface.Get()
				: state.virtualSurface.Get();
			const HRESULT begin = target->BeginDraw(nullptr, IID_PPV_ARGS(&surface), &offset);
			if (FAILED(begin)) {
				Trace("virtual surface BeginDraw: hr=0x{:08X}\n", static_cast<unsigned>(begin));
				return false;
			}
			HRESULT drawResult = E_FAIL;
			{
				const D2D1_BITMAP_PROPERTIES1 targetProps = D2D1::BitmapProperties1(
					D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
					D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
				ComPtr<ID2D1Bitmap1> targetBitmap;
				if (SUCCEEDED(state.d2dContext->CreateBitmapFromDxgiSurface(surface.Get(), &targetProps, &targetBitmap))) {
					state.d2dContext->SetTarget(targetBitmap.Get());
					state.d2dContext->SetDpi(96.0f, 96.0f);
					state.d2dContext->BeginDraw();
					state.d2dContext->SetTransform(D2D1::Matrix3x2F::Translation(
						static_cast<float>(offset.x), static_cast<float>(offset.y)));
					state.d2dContext->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
					const D2D1_SIZE_F size = state.virtualSourceBitmap->GetSize();
					state.d2dContext->DrawImage(state.virtualSourceBitmap.Get(),
						D2D1::Point2F(0.0f, 0.0f), D2D1::RectF(0.0f, 0.0f, size.width, size.height),
						D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR, D2D1_COMPOSITE_MODE_SOURCE_COPY);
					drawResult = state.d2dContext->EndDraw();
					state.d2dContext->SetTarget(nullptr);
				}
			}
			const HRESULT end = target->EndDraw();
			if (FAILED(end)) {
				Trace("virtual surface EndDraw: hr=0x{:08X}\n", static_cast<unsigned>(end));
				return false;
			}
			if (FAILED(drawResult)) {
				Trace("virtual surface blit: hr=0x{:08X}\n", static_cast<unsigned>(drawResult));
				return false;
			}
			// 新尺寸那一帧已经画进 backSurface：先把它挂到视觉上，Commit 才生效
			// （Commit 在 RenderFrame 末尾；生效后 RenderFrame 再把 back 换成当前表面）。
			if (state.backSurface && state.swapChainVisual) {
				state.swapChainVisual->SetContent(state.backSurface.Get());
			}
			return true;
		}

		inline void PublishCaret(WindowState& state) {
			if (!state.host || !state.config.manageTextService) {
				return;
			}
			const ui::ImeCaretRect caret = state.host->ImeCaret();
			const int x = caret.clientX;
			const int y = caret.clientY;
			const int h = (std::max)(1, caret.lineHeight);
			const bool valid = caret.valid;
			const bool changed = x != state.caretX.load(std::memory_order_relaxed)
				|| y != state.caretY.load(std::memory_order_relaxed)
				|| h != state.caretHeight.load(std::memory_order_relaxed)
				|| valid != state.caretValid.load(std::memory_order_relaxed);
			state.caretX.store(x, std::memory_order_relaxed);
			state.caretY.store(y, std::memory_order_relaxed);
			state.caretHeight.store(h, std::memory_order_relaxed);
			state.caretValid.store(valid, std::memory_order_relaxed);
			if (changed) {
				state.caretDirty.store(true, std::memory_order_relaxed);
				PostMessageW(state.hwnd, kSyncCaretMessage, 0, 0);
			}
		}

		// 一帧：把每层画一遍 → Present → DComp 提交。
		inline void RenderFrame(WindowState& state) {
			if (!state.host || !state.d2dContext || !state.swapChain || state.layers.empty()) {
				return;
			}
			RECT client{};
			GetClientRect(state.hwnd, &client);
			const float logicalWidth = static_cast<float>((std::max)(client.right - client.left, 1L)) / state.dpiScale;
			const float logicalHeight = static_cast<float>((std::max)(client.bottom - client.top, 1L)) / state.dpiScale;

			// R59：三键由 DWM 合成在我们的内容之上；不再计算/擦除三键矩形。
			state.d2dContext->SetDpi(96.0f * state.dpiScale, 96.0f * state.dpiScale);
			D2D1_RECT_F viewport = D2D1::RectF(0.0f, 0.0f, logicalWidth, logicalHeight);
			if (state.hooks.hostViewport) {
				const D2D1_RECT_F requested = state.hooks.hostViewport();
				if (requested.right > requested.left && requested.bottom > requested.top) {
					viewport = requested;
				}
			}
			state.host->UpdateViewport(viewport, state.dpiScale);
			if (state.hooks.overlayViewport) {
				const D2D1_RECT_F overlay = state.hooks.overlayViewport();
				if (overlay.right > overlay.left && overlay.bottom > overlay.top) {
					state.host->SetOverlayViewport(overlay);
				}
			}

			// 预热：把还没画过、因而还没有命令列表缓存的界面提前录一遍。只录制与 Present。
			// 优先用 hooks 里的预热钩子（场景不是宿主子类的文 API）；没设时回落到
			// UiHost 的虚函数路径（旧宿主，demo/gallery 迁移期）。两条路径互斥。
			const bool warmupPending = state.hooks.warmupPending
				? state.hooks.warmupPending()
				: state.host->WarmupPending();
			if (warmupPending) {
				for (int pass = 0; pass < 128; ++pass) {
					const bool more = state.hooks.warmupPass
						? state.hooks.warmupPass()
						: state.host->PrepareWarmupPass();
					if (!more) {
						break;
					}
					for (auto& layer : state.layers) {
						(void)DrawLayer(state, layer);
					}
				}
				if (state.hooks.warmupFinish) {
					state.hooks.warmupFinish();
				}
				else {
					state.host->FinishWarmup();
				}
			}

			const auto drawStartedAt = std::chrono::steady_clock::now();
			state.lastEndDrawCpuMs = 0.0;
			const double cpuStartedMs = ThreadCpuMs();
			bool recreate = false;
			for (auto& layer : state.layers) {
				if (!DrawLayer(state, layer)) {
					recreate = true;
					break;
				}
			}
			const double frameCpuMs = ThreadCpuMs() - cpuStartedMs;
			const auto drawFinishedAt = std::chrono::steady_clock::now();
			const double wallMs = std::chrono::duration<double, std::milli>(drawFinishedAt - drawStartedAt).count();
			// 第三参是 EndDraw 那一段的子耗时，供 phases.endDraw 用（R15 判读要看它）。
			state.host->ReportFrameDrawTime(wallMs, frameCpuMs, state.lastEndDrawCpuMs);
			// 动画帧尾派发：EndDraw 之后、下一轮消息之前；派发前已完成 track 已摘表，
			// 回调里再 cancel/animate 也不会二次触发（docs/ANIMATION_API.md §3.3）。
			state.host->DispatchAnimationFrameEnd();
			if (recreate) {
				DiscardTargets(state);
				return;
			}

			bool hasSwapChainLayer = false;
			for (const auto& layer : state.layers) {
				if (layer.spec.surface == UiWindowLayer::Surface::SwapChain) {
					hasSwapChainLayer = true;
					break;
				}
			}
			bool presented = false;
			if (state.swapChainComposition) {
				// 不再 Present/Present1：交换链只是离屏渲染目标，上屏走虚拟表面。
				// 先 blit 再 Commit；presentedFrames 由 Commit 成功驱动。
				static bool presentSkippedTraced = false;
				if (!presentSkippedTraced) {
					presentSkippedTraced = true;
					Trace("present: skipped (virtual surface), swapchain Present1 not called\n");
				}
				if (hasSwapChainLayer) {
					presented = PresentVirtualSurface(state);
					if (!presented) {
						Trace("present: virtual surface blit failed\n");
					}
				}
				if (state.dcompDevice) {
					const HRESULT commit = state.dcompDevice->Commit();
					if (FAILED(commit)) {
						Trace("commit: hr=0x{:08X}\n", static_cast<unsigned>(commit));
						presented = false;
					}
					else {
						presented = true;
						// 新尺寸的帧已经上屏：与 back 交换（旧 current 变成 back，下次只 Resize 它）。
						if (state.backSurface) {
							std::swap(state.virtualSurface, state.backSurface);
							state.backWidth = static_cast<UINT>(state.resizeWidth.load(std::memory_order_relaxed));
							state.backHeight = static_cast<UINT>(state.resizeHeight.load(std::memory_order_relaxed));
							// 关键：Commit 只是把改动排进 DWM 队列。窗口尺寸变化生效时 DWM 手里
							// 可能还是旧尺寸的表面（拉伸/内容滞后一帧），所以这里等它把这一帧真正
							// 合成一次再往下走；UI 线程等到 applied 时，画面已经是新内容。
							if (IsWindowVisible(state.hwnd) && !IsIconic(state.hwnd)) {
								(void)DwmFlush();
							}
						}
					}
				}
			}
			else {
				if (hasSwapChainLayer) {
					DXGI_PRESENT_PARAMETERS present{};
					const HRESULT presentResult = state.swapChain->Present1(1, 0, &present);
					presented = SUCCEEDED(presentResult);
					if (FAILED(presentResult)) {
						Trace("present: hr=0x{:08X}\n", static_cast<unsigned>(presentResult));
					}
				}
				if (state.dcompDevice) {
					state.dcompDevice->Commit();
					presented = true;
				}
			}
			if (presented) {
				++state.presentedFrames;
				if (!state.shown && state.presentedFrames >= 2) {
					// 第二帧内容已经上屏再显示：首帧负责暖 D2D/DWM，避免首个可见帧
					// 同时承担管线/可见绑定的一次性成本。
					ShowTrace("second-present", state);
					ShowAfterFirstPresent(state);
				}
			}
			PublishCaret(state);
			if (state.hooks.onAfterPresent) {
				state.hooks.onAfterPresent();
			}
		}

		inline void ApplyCursor(WindowState& state) {
			if (!state.host) {
				SetCursor(LoadCursor(nullptr, IDC_ARROW));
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
			// R33：尺寸调整区域必须换系统光标，否则用户不知道能拖。
			case ui::CursorKind::SizeWE:
				id = IDC_SIZEWE;
				break;
			case ui::CursorKind::SizeNS:
				id = IDC_SIZENS;
				break;
			case ui::CursorKind::SizeNWSE:
				id = IDC_SIZENWSE;
				break;
			case ui::CursorKind::SizeNESW:
				id = IDC_SIZENESW;
				break;
			default:
				break;
			}
			SetCursor(LoadCursor(nullptr, id));
		}

		[[nodiscard]] inline bool AnyPopupOpen(const WindowState& state) {
			return false;  // 弹层的置顶由 UiHost 自己处理；这里保留挂点。
		}

		inline void DispatchCommand(WindowState& state, const FrameCommand& command) {
			switch (command.kind) {
			case FrameCommand::Kind::Win32Message:
				if (state.host && command.msg == kMenuCloseMessage) {
					state.host->CloseMenu();
					break;
				}
				if (state.host && command.msg == kMenuOpenMessage) {
					// 坐标已经是客户区逻辑坐标（窗口线程按 DPI 换算过）。
					state.host->OpenMenuAt(D2D1::Point2F(
						static_cast<float>(GET_X_LPARAM(command.lParam)),
						static_cast<float>(GET_Y_LPARAM(command.lParam))));
					break;
				}
				if (state.host) {
					if (command.msg == WM_KEYDOWN || command.msg == WM_SYSKEYDOWN) {
						// 键盘必须真的送到控件。以前这一层少了这一步：打字能进去
						// （WM_CHAR 走另一条路），但方向键 /Home/End/Delete/PageUp
						// 永远到不了输入框，表现是"光标不跟着左右移动"。
						// 修饰键用 UI 线程抓好的快照（本地 GetKeyState 在这里恒为 0）。
						const ui::KeyModifiers modifiers{
							state.ctrlDown.load(std::memory_order_relaxed),
							state.shiftDown.load(std::memory_order_relaxed),
							state.altDown.load(std::memory_order_relaxed) };
						state.host->HandleKeyDown(command.wParam, modifiers);
					}
					state.host->HandleWin32Message(command.hwnd, command.msg, command.wParam, command.lParam);
				}
				// 这里**不再**对每条消息做 TSF 核对：鼠标移动定时器每秒上百条（
				// 每条都去抢渲染线程的文本锁 + 比版本号，是纯粹的抖动源。
				// 真正的脏由编辑选区 / 布局变化的入口自己置位（见 TextInput）。
				break;
			case FrameCommand::Kind::Resize:
				// 同一尺寸重复投递（WM_NCCALCSIZE 握手之后紧跟的 WM_SIZE 就是这种）
				// 不重复 ResizeBuffers：多一次重建只会拖长帧，不改善时序。
				if (state.resizeWidth.load(std::memory_order_relaxed) != command.width
					|| state.resizeHeight.load(std::memory_order_relaxed) != command.height) {
					state.resizeWidth.store(command.width, std::memory_order_relaxed);
					state.resizeHeight.store(command.height, std::memory_order_relaxed);
					state.resizePending.store(true, std::memory_order_relaxed);
				}
				break;
			case FrameCommand::Kind::Quit:
				state.quitRequested.store(true, std::memory_order_relaxed);
				break;
			}
			if (state.hooks.onCommand) {
				state.hooks.onCommand(command);
			}
		}

		inline void RenderThreadMain() {
			// 1ms timer resolution: WaitOnAddress(16ms) rounds up to ~31ms with the default 15.625ms
			// tick, capping animation at ~32fps. Scoped to the render thread (product scheduling fix).
			fusion::core::ScopedTimerResolution timerResolution;
			Trace("render thread: timerResolution={}\n", timerResolution.Active() ? 1 : 0);
			WindowState& state = State();
			state.running.store(true, std::memory_order_release);

			if (!CreateDeviceResources(state)) {
				Trace("render thread: CreateDeviceResources FAILED\n");
				state.running.store(false, std::memory_order_release);
				return;
			}
			// 目标窗口必须在建交换链之前定下来：合成交换链和 DComp target 都绑它。
			state.targetHwnd = state.hwnd;
			if (state.hooks.compositionTarget) {
				const HWND target = state.hooks.compositionTarget(state.hwnd);
				if (target) {
					state.targetHwnd = target;
				}
			}
			// 交换链什么时候必须是"DComp 视觉承载的合成交换链"，
			//   a) 目标是子窗口（CreateSwapChainForHwnd 绑不到子窗口上），
			//   b) 最底 Composition 层——那就一定会按 DComp 视觉树，交换链必须
			//      垫在视觉树最底下（基线 demo 就是 mainVisual 在根节点下）。
			// 只有"没有合成层、目标就是顶层窗口时才走 CreateSwapChainForHwnd）
			// 画廊走的正是这条（默认层配置里没有 Composition 层）。
			bool hasCompositionLayer = false;
			for (const auto& layer : state.config.layers) {
				if (layer.surface == UiWindowLayer::Surface::Composition) {
					hasCompositionLayer = true;
					break;
				}
			}
			state.swapChainComposition = (state.targetHwnd != state.hwnd) || hasCompositionLayer;
			Trace("render thread: target={} top={} compositionSwapChain={}\n",
				static_cast<const void*>(state.targetHwnd), static_cast<const void*>(state.hwnd),
				state.swapChainComposition);
			if (!EnsureSwapChain(state)) {
				Trace("render thread: EnsureSwapChain FAILED\n");
				state.running.store(false, std::memory_order_release);
				return;
			}
			Trace("render thread: device+swapchain ok client={}x{}\n",
				static_cast<int>(state.config.logicalWidth), static_cast<int>(state.config.logicalHeight));
			state.dpiScale = QueryDpiScale(state.hwnd);
			if (!BuildLayers(state)) {
				Trace("render thread: BuildLayers FAILED layers={}\n", state.layers.size());
				state.running.store(false, std::memory_order_release);
				return;
			}
			Trace("render thread: layers={}\n", state.layers.size());
			if (state.hooks.buildHost) {
				// 弃用路径：外部宿主（gallery/demo 迁移期）。App 拥有场景时会把
				// appOwnsScene 置 true，平台就不再打这条弃用提示；M1 后删除外部入口。
				if (!state.hooks.appOwnsScene) {
					Trace("platform: external hooks.buildHost (deprecated)\n");
				}
				const ui::GraphicsContext graphics{ state.d2dFactory, state.d2dDevice, state.d2dContext, state.dwriteFactory };
				ui::HostCallbacks callbacks{};
				state.host = state.hooks.buildHost(graphics, std::move(callbacks));
				state.publicHost.store(state.host.get(), std::memory_order_release);
				if (state.host && state.config.manageTextService) {
					// 焦点切换时把输入框交给 TSF 存储。TSF 的接口全部是窗口线程专属（
					// 所以这里只把指针塞进原子量、发一条消息回 UI 线程去做真正的绑定。
					state.host->SetTextInputFocusChangedCallback([](fusion::ui::detail::TextInput* textInput) {
						WindowState& windowState = State();
						windowState.pendingBind.store(textInput, std::memory_order_release);
						PostMessageW(windowState.hwnd, kTextInputFocusMessage, 0, 0);
					});
				}
				if (state.config.manageTextService) {
					// 宿主就绪 -> UI 线程初始化 TSF（InitTextService/AttachTextServiceHost）。
					PostMessageW(state.hwnd, kHostReadyMessage, 0, 0);
				}
			}
			if (state.host) {
				// 宿主在 UI 线程直接改场景时要能叫醒渲染线程。停帧时渲染线程
				// 睡在 HybridWait(INFINITE) 上，只标脏不发通知的话，新页新布局
				// 要等下一次输入才被画出来。
				state.host->SetFrameRequestCallback([] {
					WindowState& windowState = State();
					windowState.redrawRequested.store(true, std::memory_order_relaxed);
					windowState.wake.Notify();
				});
			}
			Trace("render thread: host={}\n", state.host ? "ok" : "null");
			state.deviceReady.store(true, std::memory_order_release);

			for (;;) {
				// 必须先取序号再干活：干活期间到达的 Notify 会把序号推高（
				// 下面的 HybridWait(signal) 立刻返回。反过来（干完活再取序号）
				// 会把"干活期间"的唤醒折进新序号里，等待者以为没有新通知）
				// 命令就躺在队列里没人派发——停帧后按 Tab 会卡满整个超时窗口。
				const LONG signal = state.wake.Capture();
				FrameCommand command;
				bool received = false;
				while (state.commands.pop(command)) {
					received = true;
					DispatchCommand(state, command);
				}
				if (state.quitRequested.load(std::memory_order_relaxed)) {
					if (std::ostream* stream = LifecycleProbeStream()) {
						utils::console(*stream, "render quit at loop top\n");
					}
					break;
				}
				// 注意：exchange 之后再读 resizePending 一定是 false，所以必须把
				// "这一轮刚做过 resize" 单独记下来喂给 shouldDraw ——否则交换链
				// ResizeBuffers 了却不画一 Present，窗口露出重定向表面就是缩放闪烁。
				const bool resizedThisPass = state.resizePending.exchange(false, std::memory_order_relaxed);
				const auto frameStartedAt = std::chrono::steady_clock::now();
				if (resizedThisPass) {
					const int resizeW = state.resizeWidth.load(std::memory_order_relaxed);
					const int resizeH = state.resizeHeight.load(std::memory_order_relaxed);
					if (resizeW > 0 && resizeH > 0) {
						ResizeSwapChain(state, resizeW, resizeH);
					}
					else {
						RECT client{};
						GetClientRect(state.hwnd, &client);
						ResizeSwapChain(state, client.right - client.left, client.bottom - client.top);
					}
					(void)received;
				}
				// 动画红线：整帧（onFrame / wantsFrame / Render / onAfterPresent）都必须
				// 挂在**本宿主**的 runtime 上。缺这层作用域时，帧回调里（以及由它派生的
				// 任何模块/消费端 TU）调 ui::animate/transition/facade.animate 会回退到
				// 从未 Bind 的进程级 AnimationRuntime::Instance()：Submit 因 bindToken==0
				// 被静默丢弃，宿主既不 Pump 也不出帧，表现为"所有动画 API 都不动"。
				// 每个窗口一个渲染线程、一个宿主，所以这一帧的作用域就是本线程的当前 runtime。
				::ui::AnimationRuntime::ScopedCurrentRuntime frameRuntimeScope(
					state.host ? &state.host->AnimationRuntimeRef() : nullptr);
				if (state.host && state.hooks.onFrame) {
					state.hooks.onFrame(*state.host);
				}
				const bool wantsTick = state.hooks.wantsFrame && state.hooks.wantsFrame();
				const bool animating = (state.host && state.host->NeedsContinuousRedraw()) || wantsTick;
				const bool shouldDraw = animating || resizedThisPass
					|| state.redrawRequested.exchange(false, std::memory_order_relaxed)
					|| state.resizePending.load(std::memory_order_relaxed);
				Trace("loop: animating={} redraw={} resize={} host={}\n", animating,
					static_cast<bool>(state.redrawRequested.load(std::memory_order_relaxed)),
					static_cast<bool>(state.resizePending.load(std::memory_order_relaxed)),
					state.host ? "ok" : "null");
				if (shouldDraw) {
					RenderFrame(state);
				}
				if (resizedThisPass) {
					// 新尺寸的第一帧已经画完并 Commit：先记"已上屏尺寸"，再放行
					// 在 WM_NCCALCSIZE 里等待的 UI 线程。
					state.appliedWidth.store(state.resizeWidth.load(std::memory_order_relaxed),
						std::memory_order_release);
					state.appliedHeight.store(state.resizeHeight.load(std::memory_order_relaxed),
						std::memory_order_release);
					// 新尺寸的第一帧已经 Present，放行在 WM_NCCALCSIZE 里等待的 UI 线程，
					state.resizeDone.Notify();
					// R30：DWM 只在少数事件上重算扩展帧，缩放后必须等新帧上屏再重设一次，
					// 否则 caption 三键会沿用旧几何整块消失（以前是 demo 自己投消息做）。
					if (state.frame.extendIntoClientArea) {
						PostMessageW(state.hwnd, dwm::kApplyFrameMessage, 0, 0);
					}
				}
				// 序号已经在循环顶部取过：干活期间来的通知一定比它新（
				// HybridWait 不会漏掉，也就不会永久睡死。
				if (state.quitRequested.load(std::memory_order_acquire)) {
					if (std::ostream* stream = LifecycleProbeStream()) {
						utils::console(*stream, "render quit before wait\n");
					}
					break;
				}
				// 睡多久统一在这里算，三档：
				//   1. 有人要现在就画"（脏区 / 补间在跑 / 自报要帧） → 按 16ms 帧间隔；
				//   2. 否则睡到最近的"到点事件"（caret 下一次翻转、延时动作），
				//   3. 都没有才真睡死（INFINITE）。
				// 这里等的是 WaitOnAddress：输入与场景改动带来的 Notify 都会立刻唤醒）
				// 所以睡多久与输入响应性无关，只影响没人叫醒时多久兜底醒来一次。
				// animating 在画之前已经算过一次，这里直接复用：NeedsContinuousRedraw()
				// 是 O(组件数 的虚调用扫描，每轮循环只该做一次（原来这里是两次）。
				const bool needsFrames = animating;
				int waitSpinUs = 1500;
				DWORD waitTimeoutMs = INFINITE;
				if (needsFrames) {
					waitSpinUs = 500;
					// 帧间隔按"帧首→帧首"算：等待 = 16ms 预算 - 本帧已花时间。
					// 直接等 16ms 会把每帧拉成 16.7+render（实测 19-21ms，p99 超 20ms）。
					const auto spentUs = std::chrono::duration_cast<std::chrono::microseconds>(
						std::chrono::steady_clock::now() - frameStartedAt).count();
					const long remainingMs = (std::max)(1L, 16L - static_cast<long>(spentUs / 1000));
					waitTimeoutMs = static_cast<DWORD>(remainingMs);
				}
				else if (state.host) {
					if (const auto deadline = state.host->NextScheduledFrame()) {
						const auto now = std::chrono::steady_clock::now();
						const auto delta = deadline > now ? *deadline - now : std::chrono::steady_clock::duration::zero();
						const auto deltaUs = std::chrono::duration_cast<std::chrono::microseconds>(delta).count();
						// 1ms 起步（已经过点就立刻醒），1000ms 封顶（算错也不至于睡死）。
						waitSpinUs = 200;
						waitTimeoutMs = static_cast<DWORD>((std::clamp)(deltaUs / 1000, 1LL, 1000LL));
					}
				}
				// Animating frames: Notify() from this frame's own property setters is already reflected in
				// the captured signal. Waiting on the top-of-loop signal would swallow the wait every frame and
				// spin a layout animation at ~1000fps; use the signal captured at wait time instead. Idle frames
				// keep the top-of-loop signal so external notifications during work are not lost.
				const LONG waitSignal = needsFrames ? state.wake.Capture() : signal;
				state.wake.HybridWait(waitSignal, waitSpinUs, waitTimeoutMs);
			}

			if (std::ostream* stream = LifecycleProbeStream()) {
				utils::console(*stream, "render shutdown enter\n");
			}
			if (state.hooks.onShutdown) {
				state.hooks.onShutdown();
			}
			if (std::ostream* stream = LifecycleProbeStream()) {
				utils::console(*stream, "render shutdown after hook\n");
			}
			state.publicHost.store(nullptr, std::memory_order_release);
			// P0-2: the frame-request callback may still be in flight (Unbind only
			// waits 2ms). Destroying the host here would be a use-after-free, so
			// move it to pendingHosts and reap once in-flight reaches zero.
			if (state.host) {
				const bool safe = state.host->Shutdown();
				if (!safe) {
					state.pendingHosts.push_back(std::move(state.host));
					if (std::ostream* stream = LifecycleProbeStream()) {
						utils::console(*stream, "render shutdown deferred_destroy=1 inFlight\n");
					}
				}
				else {
					// 动画无 in-flight：此刻仍在渲染线程上，host 与设备/场景都有效，
					// 直接销毁是安全点；留给进程退出会泄漏整棵场景（Debug CRT 会报）。
					state.host.reset();
				}
			}
			// R31：每个宿主一个 runtime，in-flight 必须问**该宿主自己的** runtime。
			// 问进程级 Instance() 恒为 0，会在回调还在飞时提前销毁宿主（UAF）；
			// 也正因如此 P0-2 的 deferred_destroy 注入必须落到宿主 runtime 上。
			for (int attempt = 0; attempt < 50 && !state.pendingHosts.empty(); ++attempt) {
				bool anyInFlight = false;
				for (const auto& host : state.pendingHosts) {
					if (host && host->AnimationRuntimeRef().FrameRequestInFlight()) {
						anyInFlight = true;
						break;
					}
				}
				if (!anyInFlight) {
					state.pendingHosts.clear();
					break;
				}
				Sleep(1);
			}
			if (!state.pendingHosts.empty()) {
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "render shutdown deferred_destroy_pending=1\n");
				}
			}
			if (std::ostream* stream = LifecycleProbeStream()) {
				utils::console(*stream, "render shutdown after host reset\n");
			}
			state.running.store(false, std::memory_order_release);
			if (std::ostream* stream = LifecycleProbeStream()) {
				utils::console(*stream, "render shutdown leave\n");
			}
		}

		inline bool ShouldForwardToHost(UINT msg);

		// R30：应用窗口过程吃掉 WM_ACTIVATE/WM_DPICHANGED 时，平台仍要在
		// 它返回之后维护扩展帧（demo 的自绘标题栏依赖这一步，顺序与基线一致：
		// 先让它 SetWindowPos(FRAMECHANGED)，再由平台重设 DWM 边距）。
		inline void MaintainFrameAfterApp(HWND hwnd, UINT msg) {
			auto& state = State();
			if (!state.frame.extendIntoClientArea) {
				return;
			}
			if (msg == WM_DPICHANGED) {
				state.dpiScale = QueryDpiScale(hwnd);
			}
			else if (msg != WM_ACTIVATE && msg != WM_ACTIVATEAPP && msg != WM_NCACTIVATE) {
				return;
			}
			dwm::ApplyFrameStyle(hwnd, state.frame, state.dpiScale);
		}

		// R51：扩展帧把 caption 并进客户区后，指针从 DWM 三键直接进入客户区时
		// user32 不会产生任何 band 的 WM_NCMOUSEMOVE，DWM 的 hot 状态失去驱动，
		// 淡出会卡在高亮（实测 800ms 仍是 #C42B1C）。补一条落在 caption band
		// 中间空白处的默认 NC move，让 DWM 把淡出播完；坐标必须避开窗口边框
		// （y 取 band 中线）和 App 图标（x 取客户区中线），否则 DWM 不认。
		inline void DriveDwmCaptionLeave(WindowState& state, HWND hwnd) {
			if (hwnd == nullptr) {
				return;
			}
			POINT origin{ 0, 0 };
			ClientToScreen(hwnd, &origin);
			RECT client{};
			GetClientRect(hwnd, &client);
			const int captionPx = dwm::StandardCaptionHeight(hwnd);
			const LONG x = origin.x + (std::max)(client.right / 2, 8L);
			const LONG y = origin.y + (captionPx > 1 ? captionPx / 2 : 1);
			const LPARAM bandPoint = MAKELPARAM(x, y);
			// 走完整的默认 NC 处理路径（本窗口过程 → DwmDefWindowProc 应答
			// HTCAPTION → DefWindowProc 的 hot-track）。这是唯一能驱动 DWM
			// 清掉三键 hot 并播完淡出的路径；直接调 DefWindowProc 不够。
			// R47：这条消息是**平台合成**的，不能当成"指针还在 band 里"告诉宿主，
			// 否则 band 会被推回菜单态，标题/菜单交叉淡入淡出停在中间态。
			const bool previousSuppress = state.suppressHostBandInput;
			state.suppressHostBandInput = true;
			SendMessageW(hwnd, WM_NCMOUSEMOVE, 0, bandPoint);
			state.suppressHostBandInput = previousSuppress;
		}

		inline LRESULT CALLBACK UiWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
			WindowState& state = State();

			// R51 诊断：WM_MOUSEMOVE 到达时间戳/坐标/hover 状态（FUSION_NC_TRACE 开启时才写）。
			if (msg == WM_MOUSEMOVE) {
				if (std::ostream* stream = NcTrace()) {
					utils::console(*stream, "t={} WM_MOUSEMOVE pt=({},{}) ncHover={}\n",
						GetTickCount64(), GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam),
						state.ncButtonHovered);
				}
			}

			// 键盘修饰键必须在**这个线程**取：渲染线程没有输入队列，GetKeyState 一律 0。
			// 而且不能只信 GetKeyState ——测试 / 注入的按键（PostMessage/SendInput 的
			// 部分路径）不会改线程键状态，Ctrl+Z 会整段失效；所以自己按 keydown/up 记账。
			if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
				if (wParam == VK_CONTROL) state.ctrlDown.store(true, std::memory_order_relaxed);
				else if (wParam == VK_SHIFT) state.shiftDown.store(true, std::memory_order_relaxed);
				else if (wParam == VK_MENU) state.altDown.store(true, std::memory_order_relaxed);
				else {
					// 只做"或：注入的 Ctrl 没有真实键状态，直接覆盖会把它擦掉，
					// 表现就是 Ctrl+Z 永远收到 ctrl=0。
					state.ctrlDown.store(state.ctrlDown.load(std::memory_order_relaxed) || (GetKeyState(VK_CONTROL) & 0x8000) != 0, std::memory_order_relaxed);
					state.shiftDown.store(state.shiftDown.load(std::memory_order_relaxed) || (GetKeyState(VK_SHIFT) & 0x8000) != 0, std::memory_order_relaxed);
					state.altDown.store(state.altDown.load(std::memory_order_relaxed) || (GetKeyState(VK_MENU) & 0x8000) != 0, std::memory_order_relaxed);
				}
			}
			else if (msg == WM_KEYUP || msg == WM_SYSKEYUP) {
				if (wParam == VK_CONTROL) state.ctrlDown.store(false, std::memory_order_relaxed);
				else if (wParam == VK_SHIFT) state.shiftDown.store(false, std::memory_order_relaxed);
				else if (wParam == VK_MENU) state.altDown.store(false, std::memory_order_relaxed);
			}

			// R37.1：band 内按下后由平台自己捕获。移动超过 3 DIP 才把消息交给
			// DefWindowProc 的系统移动循环；原地松开则打开按下的菜单项。
			if (state.captionPressCaptured && msg == WM_MOUSEMOVE) {
				const POINT clientPt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
				const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
				const int tolerance = static_cast<int>(3.0f * dpi);
				if (std::abs(clientPt.x - state.captionPressClient.x) > tolerance
					|| std::abs(clientPt.y - state.captionPressClient.y) > tolerance) {
					state.captionPressCaptured = false;
					state.captionPressMoved = true;
					{
						FrameCommand closeCommand;
						closeCommand.kind = FrameCommand::Kind::Win32Message;
						closeCommand.hwnd = hwnd;
						closeCommand.msg = kMenuCloseMessage;
						closeCommand.wParam = 0;
						closeCommand.lParam = 0;
						state.commands.push(closeCommand);
						state.wake.Notify();
					}
					ReleaseCapture();
					POINT screen = state.captionPressClient;
					ClientToScreen(hwnd, &screen);
					state.captionSystemMove = true;
					SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(screen.x, screen.y));
					return 0;
				}
				return 0;
			}
			if (state.captionPressCaptured && msg == WM_LBUTTONUP) {
				state.captionPressCaptured = false;
				ReleaseCapture();
				if (!state.captionPressMoved) {
					QueueCaptionMenuOpen(hwnd, state, state.captionPressClient);
				}
				return 0;
			}
			// R13：三键按下时平台自己 SetCapture；之后的抬起会以**客户区**
			// WM_LBUTTONUP 到达（捕获会把非客户区输入变成客户区消息）。这里必须
			// 释放捕获，否则窗口一直持有鼠标，后续点击不再经过 NCHITTEST。
			// 标题栏的 HT* 命中与图标系统菜单全部失效。
			if (state.ncButtonPressed && (msg == WM_LBUTTONUP || msg == WM_CAPTURECHANGED)) {
				state.ncButtonPressed = false;
				if (GetCapture() == hwnd) {
					ReleaseCapture();
				}
			}

			// R51：扩展帧把 caption 并进客户区后，指针从 DWM 三键**直接进入客户区**时
			// user32 不会产生 band 的 WM_NCMOUSEMOVE，DWM 的 hot 状态失去驱动，
			// 淡出会卡在高亮。这里在应用 hook 之前拦住客户区 WM_MOUSEMOVE：
			// 补一条真正的 WM_NCMOUSELEAVE + 强制重画 NC 框架（合成 NC move 已被
			// 用户录屏证明 DWM 不认），并通知宿主收掉 band hover；只此一处，
			// 不碰三键像素。
			if (msg == WM_MOUSEMOVE && state.ncButtonHovered && !state.frame.customCaption) {
				state.ncButtonHovered = false;
				QueueHostInput(state, hwnd, WM_MOUSELEAVE, 0, 0);
				// R51：合成 WM_NCMOUSEMOVE 骗不过 DWM（用户逐帧录屏：离开按钮后 600ms
				// 仍是整块红）。这里补一条**真正的** WM_NCMOUSELEAVE 交给 DefWindowProc
				// （DWM 只认这条离开事件），再强制重画非客户区框架，让三键立刻以常态绘制。
				SendMessageW(hwnd, WM_NCMOUSELEAVE, 0, 0);
				// 合成一条落在 caption band 的默认 NC move：DWM 的三键 hot 只有经过
				// DefWindowProc 的 NC tracking 才会清（实测 NCLEAVE/SWP_FRAMECHANGED/RDW 单独都不行）。
				// band 修正后这条路径在"连续下移"时才会真正执行（此前被假 caption 条清掉 hover）。
				DriveDwmCaptionLeave(state, hwnd);
				RedrawWindow(hwnd, nullptr, nullptr,
					RDW_FRAME | RDW_INVALIDATE | RDW_UPDATENOW);
				if (std::ostream* stream = NcTrace()) {
					utils::console(*stream, "t={} client enter while ncHovered -> NCLEAVE+DRIVE+RDW\n",
						GetTickCount64());
				}
			}

			// 0) 应用优先：整套自家窗口过程挂在这里。返回 true 表示它已经给出答案，
			//    层连自己的逻辑都不再走（demo 的标题栏拖动 / 边框缩放 / 原生菜单都在那）。
			if (state.hooks.windowProc) {
				LRESULT result = 0;
				if (state.hooks.windowProc(hwnd, msg, wParam, lParam, result)) {
					MaintainFrameAfterApp(hwnd, msg);
					return result;
				}
			}

			// 1) 应用自己的同步钩子（窗口线程，不碰 UiHost）。
			if (state.hooks.onSyncMessage) {
				LRESULT result = 0;
				if (state.hooks.onSyncMessage(hwnd, msg, wParam, lParam, result)) {
					return result;
				}
			}
			if (state.hooks.onMessage && state.hooks.onMessage(hwnd, msg, wParam, lParam)) {
				return 0;
			}

			switch (msg) {
			case WM_NCCALCSIZE:
				// 自绘标题栏：客户区按缩放边框内缩，顶部保留给自绘标题栏、
				// 应用自己的 windowProc/onSyncMessage 先跑（demo 在里面做 resize 握手）；
				// 只有没人处理时才走这条通用实现。
				// 扩展帧（System 下把 caption 带并进客户区）同样要保留顶部（
				// 客户区原点必须仍在窗口顶边，否则 caption/ 菜单带会整体下移。
				if (wParam && state.frame.customCaption) {
					auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
					// R13.6：Frameless 下去掉标准标题栏，但右下保留系统缩放边框：
					// DWM 的阴影、圆角与缩放动画就挂在这圈上。顶部整条并进客户区（
					// 客户区原点仍在窗口顶边（自绘标题栏从 y=0 开始）。
					// 黑色 hack 在 frameless 下不装（见 dwm.hpp InstallBlackHack），
					// 这圈用 DWM 主题绘制，不会变成黑边、
					if (IsZoomed(hwnd)) {
						MONITORINFO monitor{ sizeof(MONITORINFO) };
						if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
							params->rgrc[0] = monitor.rcWork;
							RequestResizeAndWait(state,
								params->rgrc[0].right - params->rgrc[0].left,
								params->rgrc[0].bottom - params->rgrc[0].top);
							return 0;
						}
					}
					const UINT dpi = GetDpiForWindow(hwnd);
					const int frameX = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi)
						+ GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
					const int frameY = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi)
						+ GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
					params->rgrc[0].left += frameX;
					params->rgrc[0].right -= frameX;
					params->rgrc[0].bottom -= frameY;
					RequestResizeAndWait(state,
						params->rgrc[0].right - params->rgrc[0].left,
						params->rgrc[0].bottom - params->rgrc[0].top);
					return 0;
				}
				if (wParam && state.frame.extendIntoClientArea) {
					// System + 扩展帧（demo）：保留原来的左 / 右下缩放边框，
					// 顶部整条并进客户区给菜单带。
					auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
					const UINT dpi = GetDpiForWindow(hwnd);
					const int frameX = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi)
						+ GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
					const int frameY = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi)
						+ GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
					params->rgrc[0].left += frameX;
					params->rgrc[0].right -= frameX;
					params->rgrc[0].bottom -= frameY;
					RequestResizeAndWait(state,
						params->rgrc[0].right - params->rgrc[0].left,
						params->rgrc[0].bottom - params->rgrc[0].top);
					return 0;
				}
				// 普通 System 窗口（无扩展帧/自绘标题栏）：客户区交给系统算，但同样要在
				// 返回前把新尺寸的帧送上去——否则拖动时 DWM 先合成旧内容，看起来就是
				// "窗口变大了、内容没跟上"。先让 DefWindowProc 写好 rgrc[0]，再拿它的
				// 结果做握手，最后把它的返回值原样交回去。
				if (wParam) {
					auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
					const LRESULT result = DefWindowProcW(hwnd, msg, wParam, lParam);
					RequestResizeAndWait(state,
						params->rgrc[0].right - params->rgrc[0].left,
						params->rgrc[0].bottom - params->rgrc[0].top);
					return result;
				}
				break;
			case WM_NCHITTEST: {
				// 客户区覆盖了标题栏（extend 或自绘）时才轮到平台回答（
				// 普通 System 窗口原样交给 DefWindowProc。
				if (!state.frame.customCaption && !state.frame.extendIntoClientArea) {
					break;
				}
				POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
				ScreenToClient(hwnd, &pt);
				RECT client{};
				GetClientRect(hwnd, &client);
				// 应用优先：菜单条热区、标题栏拖动带（demo 的私有几何）。
				// R14：System（非 Frameless）先由平台判定三键标题帧边框 ——
				// DWM 三键点击必须返回 HTMINBUTTON/HTMAXBUTTON/HTCLOSE）
				// 否则会被 band 的 HTCAPTION 吃成拖拽。菜单命中区优先走场景命中、
				if (!state.frame.customCaption) {
					const float sysDpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
					const auto& menuBand = state.frame.captionContentRect;
					const float mlx = static_cast<float>(pt.x) / sysDpi;
					const float mly = static_cast<float>(pt.y) / sysDpi;
					const bool inMenuBand = menuBand.right > menuBand.left
						&& mlx >= menuBand.left && mlx < menuBand.right
						&& mly >= menuBand.top && mly < menuBand.bottom;
					// R14：DWM 三键区域**永远**优先于菜单命中带 ——captionContentRect 若被算成
					// 整条 band（demo 曾经如此），会把三键的悬停点击吃成 HTCAPTION，表现为
					// "鼠标悬停没有任何高亮、点击也没反应。
					const UINT sysDpiPx = GetDpiForWindow(hwnd) != 0 ? GetDpiForWindow(hwnd) : USER_DEFAULT_SCREEN_DPI;
					const LONG buttonW = GetSystemMetricsForDpi(SM_CXSIZE, sysDpiPx);
					const LONG buttonsLeftPx = client.right - 3 * buttonW;
					const bool overDwmButtons = buttonW > 0
						&& pt.y < static_cast<LONG>(CaptionBandHeightPx(state, sysDpi))
						&& pt.x >= buttonsLeftPx;
					if (std::ostream* stream = NcTrace()) {
						utils::console(*stream, "t={} hit16 pt=({},{}) cfgCapDip={} scale={} btnW={} buttonsLeft={} inMenu={} overBtns={}\n",
							GetTickCount64(), pt.x, pt.y, state.config.captionHeight, sysDpi, buttonW, buttonsLeftPx, inMenuBand, overDwmButtons);
					}					if (!inMenuBand || overDwmButtons) {
						const LRESULT sysHit = dwm::HitTest(hwnd, state.frame, pt, client, sysDpi,
							CaptionBandHeightPx(state, sysDpi),
							static_cast<int>(state.config.captionButtonsWidth * sysDpi),
							msg, wParam, lParam);
						if (sysHit != -1) {
							return sysHit;
						}
						break;
					}
				}
				if (state.hooks.onHitTest) {
					const LRESULT hit = state.hooks.onHitTest(hwnd, pt, client);
					if (hit != -1) {
						return hit;
					}
				}
				// R13.5：分区只写在 platform/dwm.hpp（icon / 三键 / 标题 / 四边四角）。
				const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
				const LRESULT hit = dwm::HitTest(hwnd, state.frame, pt, client, dpi,
					CaptionBandHeightPx(state, dpi),
					static_cast<int>(state.config.captionButtonsWidth * dpi),
					msg, wParam, lParam);
				if (hit != -1) {
					return hit;
				}
				break;
			}
			case dwm::kApplyFrameMessage: {
				// R30 运行期改 app.frame：属性路径只发布 + 投递，DWM 调用落在这里。
				state.frame = dwm::TakePending();
				// R13：Frameless 下 caption 高度不为 0（调用方没填）时在这里补系统标准值，
				// 保证运行期换 frame 同 NCHITTEST/hover 带不会退回任何写死常量。
				if (state.frame.customCaption && state.frame.captionHeightLogical <= 0.0f) {
					state.frame.captionHeightLogical = static_cast<float>(dwm::StandardCaptionHeight(hwnd))
						/ (state.dpiScale > 0.0f ? state.dpiScale : 1.0f);
					state.config.captionHeight = state.frame.captionHeightLogical;
				}
				dwm::ApplyFrameStyle(hwnd, state.frame, state.dpiScale);
				return 0;
			}
			// R37.1：整条 caption 帧 HTCAPTION。记录按下点 / 窗口起始 rect；松开时若没移动
			// 且按在 band 内，就把点交给宿主打开对应菜单项；移动过则不打开（拖动优先）。
			case WM_NCLBUTTONDOWN:
			case WM_NCLBUTTONDBLCLK: {
				if (msg == WM_NCLBUTTONDOWN && wParam != HTSYSMENU) {
					state.ncSystemMenuArmed = false;
				}
				if (msg == WM_NCLBUTTONDBLCLK) {
					// R13：三键在非客户区命中，双击不重复触发（第一次单击已经执行动作）。
					if (wParam == HTMINBUTTON || wParam == HTMAXBUTTON || wParam == HTCLOSE) {
						return 0;
					}
					// R40：双击同一菜单项 = 再点一次（toggle），不最大化；空白标题
					// 双击仍交 DefWindowProc（最大化 / 还原）。
					POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
					ScreenToClient(hwnd, &pt);
					const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
					const auto& content = state.frame.captionContentRect;
					const float lx = static_cast<float>(pt.x) / dpi;
					const float ly = static_cast<float>(pt.y) / dpi;
					if (content.right > content.left && lx >= content.left && lx <= content.right
						&& ly >= content.top && ly <= content.bottom) {
						// R46 #2：双击是新的一次点击，允许它再投一次 toggle。
						state.captionMenuOpenQueued = false;
						QueueCaptionMenuOpen(hwnd, state, pt);
						return 0;
					}
					break;   // 空白 / 标题：交 DefWindowProc（最大化 / 还原，
				}
				if (state.captionSystemMove) {
					state.captionSystemMove = false;
					break;   // 阈值到了：交 DefWindowProc 走系统移动循环
				}
				// R13.4：App 图标单击 = 系统菜单（等价 HTSYSMENU 的原生行为）。
				// 这里只武装"，真正 TrackPopupMenu 放在 WM_NCLBUTTONUP（见下）。
				if (wParam == HTSYSMENU) {
					state.ncSystemMenuArmed = true;
					if (std::ostream* stream = NcTrace()) {
						utils::console(*stream, "nc sysmenu armed pt=({},{})\n",
							GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
					}
					return 0;
				}
				// R13：三键（HTMINBUTTON/HTMAXBUTTON/HTCLOSE）由 TitleBar 的控件执行
				// hover/press 不 OnClick，窗口动作仍是 app.minimize()/maximize()/close()。
				// R14：System（非 Frameless）的三键由 DWM 画、由系统处理，必须交回
				// DefWindowProc；以前这里无条件把三键点击路由给 TitleBar 控件，System 不
				// 根本没有这些控件，结果就是点了没反应。
				if ((wParam == HTMINBUTTON || wParam == HTMAXBUTTON || wParam == HTCLOSE)
					&& !state.frame.customCaption) {
					break;
				}
				if (wParam == HTMINBUTTON || wParam == HTMAXBUTTON || wParam == HTCLOSE) {
					POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
					ScreenToClient(hwnd, &pt);
					state.ncButtonPressed = true;
					SetCapture(hwnd);
					QueueHostInput(state, hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(pt.x, pt.y));
					return 0;
				}
				if (wParam == HTCAPTION) {
					POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
					ScreenToClient(hwnd, &pt);
					state.captionPressClient = pt;
					GetWindowRect(hwnd, &state.captionPressRect);
					state.captionPressMoved = false;
					// R46 #2：新的一次按下 → 允许投递一次菜单 toggle。
					state.captionMenuOpenQueued = false;
					const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
					state.captionPressInBand = pt.y >= 0
						&& static_cast<float>(pt.y) < static_cast<float>(CaptionBandHeightPx(state, dpi));
					if (state.captionPressInBand) {
						state.captionPressCaptured = true;
						SetCapture(hwnd);
						return 0;
					}
				}
				break;   // 交 DefWindowProc：系统移动循环 / 双击最大化
			}
			case WM_NCLBUTTONUP: {
				// R13.4：图标按下后在抬起时弹系统菜单（原生 HTSYSMENU 行为）。
				if (state.ncSystemMenuArmed) {
					state.ncSystemMenuArmed = false;
					HMENU menu = GetSystemMenu(hwnd, FALSE);
					if (std::ostream* stream = NcTrace()) {
						utils::console(*stream, "nc sysmenu up hwnd={} menu={} pt=({},{})\n",
							static_cast<const void*>(hwnd), static_cast<const void*>(menu),
							GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
					}
					if (menu != nullptr) {
						POINT screen{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
						(void)SetForegroundWindow(hwnd);
						const UINT command = TrackPopupMenu(menu,
							TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
							screen.x, screen.y, 0, hwnd, nullptr);
						if (std::ostream* stream = NcTrace()) {
							utils::console(*stream, "nc sysmenu done command={}\n", command);
						}
						if (command != 0) {
							PostMessageW(hwnd, WM_SYSCOMMAND, command, 0);
						}
					}
					return 0;
				}
				// R13：三键的抬起送到控件，由控件决定是否触发 OnClick（点外不触发）。
				if (state.ncButtonPressed) {
					POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
					ScreenToClient(hwnd, &pt);
					state.ncButtonPressed = false;
					ReleaseCapture();
					QueueHostInput(state, hwnd, WM_LBUTTONUP, 0, MAKELPARAM(pt.x, pt.y));
					return 0;
				}
				// R37.1：原地点击（未移动） → 打开按下的菜单项。拖动时 moved=true，不打开。
				// R46 #2：与客户区 WM_LBUTTONUP 共用同一个去重标志，一次按下只开一次。
				if (wParam == HTCAPTION && state.captionPressInBand && !state.captionPressMoved) {
					QueueCaptionMenuOpen(hwnd, state, state.captionPressClient);
				}
				if (std::ostream* stream = NcTrace()) {
					utils::console(*stream, "nc up band={} moved={}\n", state.captionPressInBand, state.captionPressMoved);
				}
				state.captionPressInBand = false;
				state.captionPressMoved = false;
				break;   // 交 DefWindowProc
			}
			case WM_MOVING: {
				// R37.1：只有窗口 rect 真的动了（≥3 DIP）才算拖动；原地点击也会收到
				// WM_MOVING（rect 不变），不能因此判成拖动。
				const auto* proposed = reinterpret_cast<const RECT*>(lParam);
				const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
				const int tolerance = static_cast<int>(3.0f * dpi);
				if (proposed != nullptr && (std::abs(proposed->left - state.captionPressRect.left) > tolerance
					|| std::abs(proposed->top - state.captionPressRect.top) > tolerance)) {
					state.captionPressMoved = true;
				}
				break;
			}
			case WM_NCMOUSEMOVE: {
				// R13：三键在非客户区，系统只发 WM_NCMOUSEMOVE；转成客户端
				// WM_MOUSEMOVE 记 TitleBar 控件路 hover 渐变（不瞬变）。
				POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
				ScreenToClient(hwnd, &pt);
				RECT client{};
				GetClientRect(hwnd, &client);
				const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
				const LRESULT hit = dwm::HitTest(hwnd, state.frame, pt, client, dpi,
					CaptionBandHeightPx(state, dpi),
					static_cast<int>(state.config.captionButtonsWidth * dpi),
					WM_NCHITTEST, 0, lParam);
				if (std::ostream* stream = NcTrace()) {
					utils::console(*stream, "t={} nc move pt=({},{}) hit={} hover={} sys={}\n",
						GetTickCount64(), pt.x, pt.y, static_cast<long long>(hit),
						state.ncButtonHovered, !state.frame.customCaption);
				}
				if (IsCaptionButtonHit(hit)) {
					state.ncButtonHovered = true;
					// R14：System 的三键由系统绘制，悬停高亮必须让 DefWindowProc 走默认
					// NC 处理（它会在 WM_NCMOUSEMOVE 里重绘按钮）；Frameless 才由自绘控件负责。
					if (state.frame.customCaption) {
						TRACKMOUSEEVENT track{};
						track.cbSize = sizeof(track);
						track.dwFlags = TME_LEAVE | TME_NONCLIENT;
						track.hwndTrack = hwnd;
						TrackMouseEvent(&track);
						QueueHostInput(state, hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(pt.x, pt.y));
						return 0;
					}
					// R51：System 三键的 NC 消息原样交回系统（不吞、不捕获）。
					// 关键：System 下**不能**注册 TME_NONCLIENT。扩展帧把 caption 并进
					// 客户区后 user32 认为指针一直在客户区，TME_NONCLIENT 会在每次
					// WM_NCMOUSEMOVE 后立刻补一条**假的** WM_NCMOUSELEAVE；把它交给
					// DefWindowProc 会让 DWM 在淡入途中反向淡出 → 停在 ~60% 再跳终值。
					return DefWindowProcW(hwnd, msg, wParam, lParam);
				}
				if (state.ncButtonHovered) {
					// 从三键移到标题带 / 窗口其它地方：清 hover（否则高亮卡住）。
					state.ncButtonHovered = false;
					QueueHostInput(state, hwnd, WM_MOUSELEAVE, 0, 0);
				}
				// R47：band 的指针是否还在带内"必须靠系统离窗通知兜底——
				// 指针直接从 band 移出窗口时不会再收到 WM_MOUSEMOVE，菜单态会卡住。
				TRACKMOUSEEVENT track{};
				track.cbSize = sizeof(track);
				track.dwFlags = TME_LEAVE | TME_NONCLIENT;
				track.hwndTrack = hwnd;
				TrackMouseEvent(&track);
				// band 是 HTCAPTION，客户端收不到 WM_MOUSEMOVE；这里补一条给宿主停 hover。
				// R44：拖拽期间不转发 hover，避免菜单被重新打开。
				if (state.captionPressMoved) {
					break;
				}
				if (hit == HTCAPTION) {
					if (pt.y >= 0 && static_cast<float>(pt.y) < static_cast<float>(CaptionBandHeightPx(state, dpi))) {
						// R47：平台合成的 NC move 只用来驱动 DWM，不是真实指针位置；
						// 回放给宿主会把 band 误判成"指针在带内"，交叉淡入淡出停在中间态。
						if (!state.suppressHostBandInput) {
							QueueHostInput(state, hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(pt.x, pt.y));
						}
						if (state.frame.customCaption) {
							return 0;
						}
						// R51：System 下 band 的 NC 消息同样原样交回系统。
						return DefWindowProcW(hwnd, msg, wParam, lParam);
					}
				}
				break;
			}
			case WM_EXITSIZEMOVE: {
				if (std::ostream* stream = NcTrace()) {
					utils::console(*stream, "nc exitsizemove band={} moved={}\n", state.captionPressInBand, state.captionPressMoved);
				}
				if (state.captionPressInBand && !state.captionPressMoved) {
					// R46 #2：这是第三条会到达"点击"的路径；去重后最多投一次。
					QueueCaptionMenuOpen(hwnd, state, state.captionPressClient);
				}
				state.captionPressInBand = false;
				state.captionPressMoved = false;
				return 0;
			}
			case WM_SIZE: {
				FrameCommand command;
				command.kind = FrameCommand::Kind::Resize;
				command.width = LOWORD(lParam);
				command.height = HIWORD(lParam);
				state.commands.push(command);
				state.redrawRequested.store(true, std::memory_order_relaxed);
				state.wake.Notify();
				// 拖边缩放后 DWM 会沿用旧的扩展帧区域（三键整块消失）；重新下发一次。
				if (state.frame.extendIntoClientArea) {
					dwm::ApplyFrameStyle(hwnd, state.frame, state.dpiScale);
				}
				return 0;
			}
			case WM_DPICHANGED: {
				state.dpiScale = detail::QueryDpiScale(hwnd);
				FrameCommand command;
				command.kind = FrameCommand::Kind::Resize;
				RECT client{};
				GetClientRect(hwnd, &client);
				command.width = client.right - client.left;
				command.height = client.bottom - client.top;
				state.commands.push(command);
				state.redrawRequested.store(true, std::memory_order_relaxed);
				state.wake.Notify();
				dwm::ApplyFrameStyle(hwnd, state.frame, state.dpiScale);
				return 0;
			}
			case kHostReadyMessage: {
				if (!state.config.manageTextService) {
					return 0;
				}
				// A（296fd78 打字回归）：TSF 只能在窗口**已显示**之后初始化。
				// 渲染线程建好宿主时窗口还是 SW_HIDE（首帧 Present 后才 Show），
				// 此时做 InitTextService/AssociateFocus/SetFocus 会被随后的 Show
				// 焦点变化冲掉：点输入框后按键进不了文档。这里只记 pending。
				if (!state.tsfInitDone && !IsWindowVisible(hwnd)) {
					state.tsfInitPending = true;
					TextService::Instance().Trace("tsf-init deferred: window not shown");
					return 0;
				}
				// TSF 是窗口线程专属：渲染线程只能发消息，真正的初始化在这里做。
				// 幂等由 InitializeTextServiceAfterShow 内部的 tsfInitDone 保证。
				InitializeTextServiceAfterShow(hwnd, state);
				return 0;
			}
			case kTextInputFocusMessage: {
				if (!state.config.manageTextService) {
					return 0;
				}
				auto* textInput = state.pendingBind.load(std::memory_order_acquire);
					fusion::platform::detail::TextService::Instance().BindTextInput(textInput);
				const HWND associated = fusion::platform::detail::TextService::Instance().AssociatedWindow();
				if (textInput && associated && fusion::platform::detail::TextService::Instance().ThreadMgr()) {
					ImmAssociateContextEx(associated, nullptr, IACE_DEFAULT);
					fusion::platform::detail::TextService::Instance().Focus();
					NotifyTextServiceSelectionChanged();
					NotifyTextServiceLayoutChanged();
				}
				return 0;
			}
			case WM_SETFOCUS:
				if (state.config.manageTextService) {
					FocusTextService();
				}
				// 焦点不是宿主消息：基线在 WndProc 里处理完就返回，平台兜底也必须
				// 交回 DefWindowProcW，不能转给宿主队列后 return 0。
				return DefWindowProcW(hwnd, msg, wParam, lParam);
			case WM_KILLFOCUS:
				if (state.config.manageTextService) {
					BlurTextService();
				}
				return DefWindowProcW(hwnd, msg, wParam, lParam);
			case fusion::ui::kWmAppImeGrantQueuedLock: {
				// 把 RequestLock 时排队的文档锁补授出去（TSF 线程、锁外、分批）。
				if (auto* store = TextService::Instance().Store()) {
					store->GrantQueuedLock();
				}
				return 0;
			}
			case fusion::ui::kWmAppImeReportHostEdit: {
				// 窗口线程就是创建 ITfThreadMgr 的线程：在这里核对宿主改动并发通知。
				if (auto* store = TextService::Instance().Store()) {
					store->RunHostEditSession();
				}
				return 0;
			}
			case kSyncCaretMessage: {
				if (!state.config.manageTextService) {
					return 0;
				}
				// 系统插入符是窗口线程专属：渲染线程只发布坐标，这里做系统调用。
				if (state.caretDirty.exchange(false, std::memory_order_relaxed)) {
					ui::ImeCaretRect caret{};
					caret.clientX = state.caretX.load(std::memory_order_relaxed);
					caret.clientY = state.caretY.load(std::memory_order_relaxed);
					caret.lineHeight = state.caretHeight.load(std::memory_order_relaxed);
					caret.valid = state.caretValid.load(std::memory_order_relaxed);
					SyncImeCaretToSystem(hwnd, caret);
				}
				return 0;
			}
			case WM_PAINT:
				// 不在窗口线程绘制：要一帧就唤醒渲染线程、
				ValidateRect(hwnd, nullptr);
				UiWindowLoop::Instance().RequestRedraw();
				return 0;
			case WM_ERASEBKGND:
				// 黑色 hack 收口在 platform/dwm.hpp：类背景 + 这里填黑，DWM 的
				// 透明三键才有不透明底。demo 不再自己刷首帧 WM_PAINT。
				return dwm::EraseBackground(hwnd, wParam);
			case WM_SETCURSOR:
				if (LOWORD(lParam) == HTCLIENT) {
					ApplyCursor(state);
					return TRUE;
				}
				// 静态 HTCLIENT 必须交给 DefWindowProcW：系统按 HTLEFT/HTTOP...
				// 设置 IDC_SIZEWE/IDC_SIZENS 等尺寸光标。不能 break 后走
				// ShouldForwardToHost 的 `return 0`，那会吞掉这条系统链。
				return DefWindowProcW(hwnd, msg, wParam, lParam);
			case WM_CLOSE: {
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform close enter\n");
				}
				const LRESULT closeResult = DefWindowProcW(hwnd, msg, wParam, lParam);
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform close leave ret={}\n",
						static_cast<long long>(closeResult));
				}
				return closeResult;
			}
			case WM_ACTIVATE:
			case WM_ACTIVATEAPP:
			case WM_NCACTIVATE:
				// 激活去激活时 DWM 会重算非客户区；扩展帧需要跟着重新下发。
				if (state.frame.extendIntoClientArea) {
					dwm::ApplyFrameStyle(hwnd, state.frame, state.dpiScale);
				}
				return DefWindowProcW(hwnd, msg, wParam, lParam);
			case WM_NCMOUSELEAVE: {
				// R47：指针离开非客户区（band） → 转成宿主认识的 WM_MOUSELEAVE）
				// 记 MenuBar 把指针已不在带内落成标题态。不能交回 DefWindowProc）
				// 系统默认处理不会通知宿主，菜单态会一直卡住。
				// R13：三键 hover 也在这里收尾（TME_NONCLIENT 只对非客户区生效）。
				// R51：扩展帧下 user32 会补"假 leave"（指针明明还在三键上）。
				// 此时若交给 DefWindowProc，DWM 会在淡入途中反向淡出 —— 这正是
				// "停在 ~60% 再跳终值"的来源。指针仍命中三键就保持 hover。
				if (!state.frame.customCaption && state.ncButtonHovered) {
					POINT cursor{};
					GetCursorPos(&cursor);
					POINT cursorClient = cursor;
					ScreenToClient(hwnd, &cursorClient);
					RECT client{};
					GetClientRect(hwnd, &client);
					const float dpi = state.dpiScale > 0.0f ? state.dpiScale : 1.0f;
					const LRESULT hit = dwm::HitTest(hwnd, state.frame, cursorClient, client, dpi,
						CaptionBandHeightPx(state, dpi),
						static_cast<int>(state.config.captionButtonsWidth * dpi),
						0, 0, 0);
					if (IsCaptionButtonHit(hit)) {
						return DefWindowProcW(hwnd, msg, wParam, lParam);
					}
				}
				// 指针已离开三键（进客户区或直接离开窗口都算）。扩展帧下
				// user32/DWM 不一定能自己收尾，统一补一条 band 的默认
				// NC move，保证淡出开始并播完。
				if (!state.frame.customCaption && state.ncButtonHovered) {
					DriveDwmCaptionLeave(state, hwnd);
				}
				state.ncButtonHovered = false;
				if (std::ostream* stream = NcTrace()) {
					POINT cursor{};
					GetCursorPos(&cursor);
					utils::console(*stream, "t={} nc leave hover->0 sys={} frame={} cursor=({},{})\n",
						GetTickCount64(), !state.frame.customCaption, state.frame.extendIntoClientArea,
						cursor.x, cursor.y);
				}
				FrameCommand command;
				command.kind = FrameCommand::Kind::Win32Message;
				command.hwnd = hwnd;
				command.msg = WM_MOUSELEAVE;
				command.wParam = 0;
				command.lParam = 0;
				state.commands.push(command);
				state.wake.Notify();
				state.redrawRequested.store(true, std::memory_order_relaxed);
				if (!state.frame.customCaption) {
					// R51：System 三键的 WM_NCMOUSELEAVE 必须原样交给系统，
					// 否则 DWM 收不到离开事件，淡出会停在中值/卡在高亮。
					return DefWindowProcW(hwnd, msg, wParam, lParam);
				}
				return 0;
			}
			case WM_NCRBUTTONDOWN:
			case WM_NCRBUTTONUP:
			case WM_NCRBUTTONDBLCLK:
			case WM_NCMBUTTONDOWN:
			case WM_NCMBUTTONUP:
			case WM_NCMBUTTONDBLCLK:
				// 这些是窗口非客户区语义，不属于宿主的客户区输入。
				// 钩子不处理时必须原样交回系统，尤其 WM_NCLBUTTONDOWN +
				// HTCLOSE 的默认处理会变 WM_CLOSE；`return 0` 会让三键失效。
				return DefWindowProcW(hwnd, msg, wParam, lParam);
			case WM_DESTROY:
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform destroy enter\n");
				}
				// TSF 的 ShutDownTextService 必须走在这里、join 之前：UiHost 归渲染
				// 线程所有，全 join 会让 TSF 还持有的 store/host 指针指向已经析构的
				// 宿主（UAF）。demo 自己算 TSF 时在 hooks.windowProc 里已先关，层这里
				// 只负责 gallery 的 manageTextService=true 路径，顺序与基线一致。
				if (state.config.manageTextService) {
					ShutDownTextService();
				}
				// 必须先停渲染线程再让窗口真的走掉：窗口一销毁，渲染线程写
				// Present 就是对着已释放的 HWND/ 交换链写，实测直接 0xC0000005、
				UiWindowLoop::Instance().Quit();
				state.wake.Notify();
				// 先把 WM_QUIT 放进线程队列，再 join：join 正常返回后，
				// DispatchMessage 结束即可退出消息循环，不再依赖 join 之后
				// 的语句。注意 PostQuitMessage 不切换线程，若 join 真死锁，
				// UI 线程仍然回不到 GetMessage；下面的探针用于定位这种情形。
				PostQuitMessage(0);
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform destroy before join\n");
				}
				if (state.renderThread.joinable()
					&& state.renderThread.get_id() != std::this_thread::get_id()) {
					state.renderThread.join();
				}
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform destroy after join\n");
				}
				return 0;
			default:
				break;
			}

			// 其余消息：只有宿主真正关心的才搬给渲染线程（它拥有 UiHost）
			// 命中 / 焦点 / 文本都在那边完成）；其它一律交回系统。
			// 这里必须是白名单：以前那段全部入队并 return 0"会把 WM_CLOSE。
			// 激活、系统菜单之类的默认处理一起吞掉，窗口关都关不掉。
			if (msg == WM_IME_SETCONTEXT) {
				// 不显式打开候选窗标志，系统输入法会把候选列表抑制掉
				// （自绘输入框最常见的候选框不弹"就是这个）。改写后仍要交回系统。
				lParam &= ~ISC_SHOWUICOMPOSITIONWINDOW;
				lParam |= ISC_SHOWUIALLCANDIDATEWINDOW;
				if (ShouldForwardToHost(msg)) {
					FrameCommand imeCommand;
					imeCommand.kind = FrameCommand::Kind::Win32Message;
					imeCommand.hwnd = hwnd;
					imeCommand.msg = msg;
					imeCommand.wParam = wParam;
					imeCommand.lParam = lParam;
					state.commands.push(imeCommand);
					state.wake.Notify();
				}
				return DefWindowProcW(hwnd, msg, wParam, lParam);
			}
			if (msg == WM_MOUSEMOVE) {
				if (std::ostream* stream = NcTrace()) {
					utils::console(*stream, "t={} client move pt=({},{}) ncHover={}\n",
						GetTickCount64(), GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam),
						state.ncButtonHovered);
				}
				// R47：指针从客户区直接移出窗口时也要收到 WM_MOUSELEAVE）
				// 否则菜单 / 悬停态会一直停在指针还在"。
				TRACKMOUSEEVENT track{};
				track.cbSize = sizeof(track);
				track.dwFlags = TME_LEAVE;
				track.hwndTrack = hwnd;
				TrackMouseEvent(&track);
			}
			if (ShouldForwardToHost(msg)) {
				// 诊断（FUSION_WINDOW_TRACE_LOG）：键盘 / IME 消息到没到窗口线程。
				// "打了字没反应"要先分清是"消息没到"还是"到了没人处理"。
				if (msg == WM_KEYDOWN || msg == WM_CHAR || msg == WM_IME_STARTCOMPOSITION
					|| msg == WM_IME_COMPOSITION || msg == WM_IME_ENDCOMPOSITION) {
					Trace("wnd msg=0x{:04X} w=0x{:X} focus={}\n", msg, wParam,
						GetFocus() == hwnd ? 1 : 0);
				}
				FrameCommand command;
				command.kind = FrameCommand::Kind::Win32Message;
				command.hwnd = hwnd;
				command.msg = msg;
				command.wParam = wParam;
				command.lParam = lParam;
				state.commands.push(command);
				state.wake.Notify();
				// R48：WM_MOUSEMOVE 不再无条件请求帧——指针只是移动、hover 目标
				// 没变时由宿主（UiHost）在"hover/捕获拖拽/滚动真的变化"时通过
				// frameRequest_ 请求一帧；这里只转发消息，不再假造重绘。
				// 键盘/点击/滚轮/WM_TIMER 必然改状态或需要响应，仍照旧请求帧。
				if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP
					|| msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP || msg == WM_MOUSEWHEEL
					|| msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_CHAR || msg == WM_TIMER) {
					state.redrawRequested.store(true, std::memory_order_relaxed);
				}
				// 键盘不 IME 不能吞：TSF 依赖 DefWindowProcW 的默认处理，
				// 吞掉会让输入法彻底收不到按键（打不出字、候选框不弹，且不报错）。
				// 非客户区 / 关闭类消息已在 switch 里显式交回 DefWindowProcW（
				// 不会进入这个客户区白名单、
				if (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR
					|| msg == WM_SYSKEYDOWN
					|| msg == WM_SYSKEYUP || msg == WM_SYSCHAR || msg == WM_IME_STARTCOMPOSITION
					|| msg == WM_IME_COMPOSITION || msg == WM_IME_ENDCOMPOSITION || msg == WM_IME_NOTIFY) {
					return DefWindowProcW(hwnd, msg, wParam, lParam);
				}
				return 0;
			}
			return DefWindowProcW(hwnd, msg, wParam, lParam);
		}

		// 需要搬给渲染线程的唯一一类窗口消息：客户区鼠标、键盘、IME、计时器
		// 不 WM_APP 自定义消息。非客户区焦点 / 激活关闭 / 光标一律在 UiWindowProc
		// 里走系统默认处理，不能进这个白名单、
		inline bool ShouldForwardToHost(UINT msg) {
			switch (msg) {
			case WM_MOUSEMOVE:
			case WM_LBUTTONDOWN:
			case WM_LBUTTONUP:
			case WM_LBUTTONDBLCLK:
			case WM_RBUTTONDOWN:
			case WM_RBUTTONUP:
			case WM_RBUTTONDBLCLK:
			case WM_MBUTTONDOWN:
			case WM_MBUTTONUP:
			case WM_MOUSEWHEEL:
			case WM_MOUSEHWHEEL:
			case WM_MOUSELEAVE:
			case WM_KEYDOWN:
			case WM_KEYUP:
			case WM_CHAR:
			case WM_SYSKEYDOWN:
			case WM_SYSKEYUP:
			case WM_SYSCHAR:
			case WM_TIMER:
			case WM_IME_STARTCOMPOSITION:
			case WM_IME_COMPOSITION:
			case WM_IME_ENDCOMPOSITION:
			case WM_IME_NOTIFY:
			case WM_IME_SETCONTEXT:
				return true;
			default:
				// WM_APP 起的自定义消息：宿主自己发给自己用（页面切换、同步请求等）。
				return msg >= WM_APP;
			}
		}

	} // namespace detail

	inline UiWindowLoop& UiWindowLoop::Instance() {
		static UiWindowLoop loop;
		return loop;
	}

	inline void UiWindowLoop::PostCommand(FrameCommand command) {
		auto& state = detail::State();
		state.commands.push(command);
		state.wake.Notify();
	}

	inline void UiWindowLoop::RequestRedraw() {
		auto& state = detail::State();
		state.redrawRequested.store(true, std::memory_order_relaxed);
		state.wake.Notify();
	}

	inline void UiWindowLoop::Quit() {
		auto& state = detail::State();
		state.quitRequested.store(true, std::memory_order_release);
		state.wake.Notify();
	}

	inline bool UiWindowLoop::Running() const {
		return detail::State().running.load(std::memory_order_acquire);
	}

	inline LONG UiWindowLoop::CaptureResizeSignal() const {
		return detail::State().resizeDone.Capture();
	}

	inline bool UiWindowLoop::WaitResizeDone(LONG expected, DWORD timeoutMs) {
		auto& state = detail::State();
		// 捕获态等待：渲染线程在 ResizeSwapChain 之后、Present 之后 Notify。
		// 超时也要返回，绝不能把 UI 线程永久挂住（基线同样是 1500ms 超时）。
		return state.resizeDone.HybridWait(expected, 1500, timeoutMs);
	}

	namespace detail {

		// 建窗 + 路 onCreated + 起渲染线程：只做到「窗口就绪」，不跑消息循环。
		// 窗口在哪个线程创建，消息循环就必须在哪个线程跑（Win32 的线程亲和），
		// ui::App 在调用线程上 Begin，Run() 时再在*同一条线程*上跑 RunUiWindowLoop。
		// 成功返回窗口句柄；类注册成 CreateWindowEx 失败返回 nullptr。
		inline HWND BeginUiWindow(const UiWindowConfig& config, UiWindowHooks hooks) {
			auto& state = State();
			state.config = config;
			state.hooks = std::move(hooks);
			if (state.config.layers.empty()) {
				UiWindowLayer host{};
				host.surface = UiWindowLayer::Surface::SwapChain;
				host.role = UiWindowLayer::Role::Host;
				state.config.layers.push_back(host);
			}

			const HINSTANCE instance = GetModuleHandleW(nullptr);
			WNDCLASSEXW wc{};
			wc.cbSize = sizeof(wc);
			// 不能帧 CS_HREDRAW/CS_VREDRAW（基线窗口类就是 0）：这两个标志让系统在
			// 每次改宽高时把整个客户区标脏，平台又在 WM_PAINT 里只 ValidateRect 不重绘，
			// 顶部 caption 带（demo 首帧刷的黑底，DWM 靠它合成透明三键）被作废。
			// 结果就是拖顶边改尺寸后 caption 三键整块消失，且 DWM 属性仍报正常。
			// 平台的内容重绘由 WM_SIZE → Resize 命令 → Present 驱动，不需要类级重绘。
			wc.style = 0;
			wc.lpfnWndProc = detail::UiWindowProc;
			wc.hInstance = instance;
			wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
			wc.hbrBackground = nullptr;
			wc.lpszClassName = state.config.className;
			if (!RegisterClassExW(&wc)) {
				// R31：同一进程里创建第二个 App/窗口时，窗口类已注册过是正常情况
				//（同一个 UiWindowProc、同一实例），不能当成失败——否则多窗口/多 App
				// 场景会直接 abort（date_picker_test 就踩到了）。
				if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
					return nullptr;
				}
			}

			// 必须为 demo 一致：Per-Monitor V2。少了这一句，进程在 200% 屏上被 DWM
			// 当位图整体拉伸，整个界面都会糊（文字边缘发虚，一眼就能看出来）。
			SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
			state.dpiScale = static_cast<float>(GetDpiForSystem()) / static_cast<float>(USER_DEFAULT_SCREEN_DPI);

			DWORD style = WS_OVERLAPPEDWINDOW;
			if (state.config.customCaption) {
				style = WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU;
			}
			// 有子窗口（demo 的面板）时必须裁剪子窗口区域，否则父窗口一擦背景
			// 就会盖在子窗口上。对没有子窗口的窗口无副作用。
			if (state.config.clipChildren) {
				style |= WS_CLIPCHILDREN;
			}
			if (!state.config.resizable) {
				style &= ~WS_THICKFRAME;
			}
			const int width = static_cast<int>(static_cast<float>(state.config.logicalWidth) * state.dpiScale);
			const int height = static_cast<int>(static_cast<float>(state.config.logicalHeight) * state.dpiScale);
			RECT rect{ 0, 0, width, height };
			AdjustWindowRectExForDpi(&rect, style, FALSE, 0, GetDpiForSystem());
			// 默认去掉重定向位图：纯自绘窗口不需要它。需要原生子控件的窗口（demo）
			// 在 config 里关掉——否则老式控件没有可画的表面，直接不可见。
			const DWORD exStyle = state.config.noRedirectionBitmap ? WS_EX_NOREDIRECTIONBITMAP : 0;
			detail::Trace("create window: exStyle=0x{:08X} noRedirectionBitmap={}\n",
				static_cast<unsigned>(exStyle), state.config.noRedirectionBitmap);
			const HWND hwnd = CreateWindowExW(exStyle, state.config.className, state.config.title, style,
				CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
				nullptr, nullptr, instance, nullptr);
			if (!hwnd) {
				return nullptr;
			}
			state.hwnd = hwnd;
			state.dpiScale = detail::QueryDpiScale(hwnd);
			// R30：窗口外观在 onCreated 之前落地（demo 的 onCreated 要读三键矩形（
			// 必须在扩展帧生效之后再推给 GPU；运行期更新起 kApplyFrameMessage）。
			state.frame = state.config.frame;
			// R13：Frameless 的标题栏高度不是常量，按系统标准 caption 高度（物理）
			// 换算成 DIP，写回 frame + config（NCHITTEST 兜底、NC hover 带都读它）。
			if (state.frame.customCaption) {
				const float captionDip = static_cast<float>(dwm::StandardCaptionHeight(hwnd)) / state.dpiScale;
				state.frame.captionHeightLogical = captionDip;
				state.config.captionHeight = captionDip;
				if (state.config.captionButtonsWidth <= 0.0f) {
					// 三键总宽同样按系统度量（3 × SM_CXSIZE），不写死 138、
					const int buttonPixels = GetSystemMetricsForDpi(SM_CXSIZE, GetDpiForWindow(hwnd));
					state.config.captionButtonsWidth = static_cast<float>(3 * buttonPixels) / state.dpiScale;
				}
			}
			// 运行期 kApplyFrameMessage 会从 pending 槽取最新 frame；先把它播种成
			// 初始值，否则平台自己发的"缩放后重让消息会把 frame 清成全默认。
			dwm::detail::Pending().Store(state.frame);
			dwm::ApplyFrameStyle(hwnd, state.frame, state.dpiScale);

			// 以隐藏状态创建：首帧 Present 之前绝不显示，避免高负载下先弹空白窗口。
			ShowWindow(hwnd, SW_HIDE);
			ShowTrace("create", state);

			// 先让应用把子窗口建出来（demo 的 DComp 目标就是画布子窗口），
			// 再起渲染线程：否则渲染线程会拿着还没创建的 HWND 去建交换链。
			if (state.hooks.onCreated) {
				state.hooks.onCreated(hwnd);
			}

			// 渲染线程在隐藏状态启动：首帧真正上屏后才由渲染线程 ShowWindow，
			// 子窗口已就绪，swapchain 绑定的客户区尺寸稳定。
			state.renderThread = std::thread(RenderThreadMain);
			return hwnd;
		}

		// 在当前线程（必须是 BeginUiWindow 的调用线程）上跑消息循环）
		// join 渲染线程后返回退出码。只能在 BeginUiWindow 成功之后调用。
		inline int RunUiWindowLoop() {
		auto& state = State();
		MSG msg{};
		while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}

		state.quitRequested.store(true, std::memory_order_release);
		state.wake.Notify();
		if (state.renderThread.joinable()) {
			state.renderThread.join();
		}
		return static_cast<int>(msg.wParam);
		}

	} // namespace detail

	// 兼容入口：建窗后在*当前线程**上把消息循环跑完。新代码（ui::App）用
	// detail::BeginUiWindow + detail::RunUiWindowLoop 把两段放到同一条线程的不同时刻。
	inline int RunUiWindow(const UiWindowConfig& config, UiWindowHooks hooks) {
		if (!detail::BeginUiWindow(config, std::move(hooks))) {
			return -1;
		}
		return detail::RunUiWindowLoop();
	}

} // namespace fusion::platform

#endif  // FUSION_PLATFORM_UI_WINDOW_HPP
