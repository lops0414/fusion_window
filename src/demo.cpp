#include <atomic>
#include <format>
#include <iostream>
#include <optional>
#include <ranges>
#include <sstream>
#include <string_view>
#include <vector>
#include <thread>
#include <chrono>
#include <functional>
#include <fstream>
#include <filesystem>
#include <mutex>
#include <syncstream>
#include <source_location>
#include <type_traits>
#include <bit>
#include <cstdlib>

#include "utils/console.hpp"



#pragma comment(linker,"\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

#include <windows.h>
// TSF（ITextStoreACP）已抽到 platform/text_service.hpp，这里只做别名，
// 避免同一份协议实现存在两处、行为慢慢走偏。
#include "platform/text_service.hpp"
// 层：窗口创建/设备/交换链/DComp/Present/渲染线程循环/DPI/消息泵全部改用
// platform/ui_window.hpp 的 RunUiWindow + RenderThreadMain；demo 只留业务。
#include "platform/ui_window.hpp"
// v2 第 3 步：入口经 ui::App 门面建窗；配置与 hooks 仍由本文件给，
// App 只接管窗口创建/消息循环/生命周期。
#include "ui/app.hpp"
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <imm.h>
#include <textstor.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <avrt.h>
#include <iostream>
#include <thread>
#include <atomic>
#include <variant>
#include <vector>
#include <array>
#include <memory>
#include <chrono>
#include <memory_resource>

#include <d3d11.h>
#include <dxgi1_3.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <dcomp.h>
#include <wrl.h>
#include <uianimation.h>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "imm32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "avrt.lib")
#pragma comment(lib, "Synchronization.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")

using namespace Microsoft::WRL;
namespace uiwin = fusion::platform;

#ifndef WS_EX_NOREDIRECTIONBITMAP
#define WS_EX_NOREDIRECTIONBITMAP 0x00200000L
#endif

constexpr UINT WM_APP_SET_TEXTINPUT_IME = WM_APP + 0x4A;
constexpr UINT WM_APP_SYNC_TEXTINPUT_CARET = WM_APP + 0x4B;
constexpr UINT WM_APP_SYNC_TEXTSTORE_STATE = WM_APP + 0x4C;
// 测试专用：核对 TSF 合成状态机（正常上屏 / Esc 取消 / 两框隔离）。
constexpr UINT WM_APP_SELFTEST_TSF_COMPOSITION = WM_APP + 0x55;
// 缩放后等新帧真正 Present 完成，再让 DWM 重算扩展帧。
constexpr UINT WM_APP_REFRESH_CAPTION_FRAME = WM_APP + 0x7E;
constexpr UINT WM_UPDATE_PROGRESS = WM_USER + 100;

#include "ui/native_ui.hpp"
// 默认演示场景不在库聚合头里（库本体不依赖它），demo 自己拿。
#include "ui/core/default_host.hpp"

namespace ui_detail = fusion::ui::detail;

// =========================================================
// 【架构开关】：ImGui 桥接
// =========================================================
// #define USE_IMGUI

#ifdef USE_IMGUI
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
#endif

// =========================================================
// 1. 动态 DPI 标题栏高度与 DWM 热区计算 (致敬你的代码)
// =========================================================
float g_dpiScale = 1.0f;
std::atomic<int> g_CaptionHeight{ 32 };
// 缩放发生、但新尺寸的首帧还没上屏时置真；Present 之后再刷新扩展帧。
std::atomic<bool> g_captionFrameRefreshPending{ false };
inline int S(int val) { return (int)(val * g_dpiScale + 0.5f); }

enum class UiCursorState : int {
	CanvasHidden = 0,
	Arrow = 1,
	Hand = 2,
	IBeam = 3,
};

std::atomic<int> g_UiCursorState{ static_cast<int>(UiCursorState::CanvasHidden) };
std::atomic<int> g_UiVisualLeft{ 0 };
std::atomic<int> g_UiVisualTop{ 0 };
std::atomic<int> g_UiVisualRight{ 0 };
std::atomic<int> g_UiVisualBottom{ 0 };
std::atomic<bool> g_InjectedCtrlDown{ false };
std::atomic<bool> g_InjectedShiftDown{ false };
std::atomic<bool> g_InjectedAltDown{ false };

HIMC g_MainWindowImeContext = nullptr;
bool g_TextInputImeFocused = false;
bool g_SystemCaretCreated = false;
int g_SystemCaretHeight = 0;

// 从可执行文件目录向上回溯到工程根目录（含 artifacts 的那一层），
// 找不到时退回到可执行文件目录，保证任何启动方式都能落到工程内的 artifacts/log。
std::filesystem::path ResolveArtifactsLogDirectory() {
	std::error_code ec;
	std::filesystem::path base;
	wchar_t modulePath[MAX_PATH]{};
	const DWORD moduleLength = GetModuleFileNameW(nullptr, modulePath, MAX_PATH);
	if (moduleLength != 0 && moduleLength < MAX_PATH) {
		base = std::filesystem::path(modulePath).parent_path();
	}
	if (base.empty()) {
		base = std::filesystem::current_path(ec);
	}
	for (auto directory = base; !directory.empty();) {
		if (std::filesystem::is_directory(directory / L"artifacts", ec)) {
			return directory / L"artifacts" / L"log";
		}
		const auto parent = directory.parent_path();
		if (parent == directory) {
			break;
		}
		directory = parent;
	}
	return base / L"artifacts" / L"log";
}

void AppendImeTrace(const std::string& message) {
	static std::mutex s_mutex;
	std::lock_guard<std::mutex> lock(s_mutex);
	static std::ofstream out = [] {
		const auto directory = ResolveArtifactsLogDirectory();
		std::error_code ec;
		std::filesystem::create_directories(directory, ec);
		return std::ofstream(directory / L"ime_trace.txt", std::ios::app);
	}();
	if (!out) {
		return;
	}
	utils::console(out, "{} {}\n", utils::timestamp_prefix(), message);
}

void SyncImm32CandidatePosition(HWND hwnd);

void DestroySystemImeCaret() {
	if (g_SystemCaretCreated) {
		DestroyCaret();
		g_SystemCaretCreated = false;
		g_SystemCaretHeight = 0;
	}
}

// 插入符矩形现在由宿主实例持有（多窗口不再互相覆盖），这里只做一次转发。
namespace {
	// 主程序是单窗口宿主；这里只保留一个转发指针，真正的插入符矩形仍由宿主实例持有。
	fusion::ui::UiHost* g_pUiHost = nullptr;
}

fusion::ui::ImeCaretRect ReadHostImeCaret() {
	return g_pUiHost ? g_pUiHost->ImeCaret() : fusion::ui::ImeCaretRect{};
}

void SyncSystemImeCaretFromSharedState(HWND hwnd) {
	if (!hwnd || !g_TextInputImeFocused) {
		return;
	}
	const fusion::ui::ImeCaretRect caret = ReadHostImeCaret();
	if (!caret.valid) {
	}
	const int caretX = caret.clientX;
	const int caretY = caret.clientY;
	const int caretH = (std::max)(1, caret.lineHeight);
	if (!g_SystemCaretCreated || g_SystemCaretHeight != caretH) {
		DestroySystemImeCaret();
		if (CreateCaret(hwnd, nullptr, 1, caretH)) {
			ShowCaret(hwnd);
			HideCaret(hwnd);
			g_SystemCaretCreated = true;
			g_SystemCaretHeight = caretH;
		}
	}
	if (g_SystemCaretCreated) {
		SetCaretPos(caretX, caretY);
	}
	SyncImm32CandidatePosition(hwnd);
	fusion::platform::NotifyTextServiceLayoutChanged();
}

// 同步 IMM32 候选窗位置（兼容层）
void SyncImm32CandidatePosition(HWND hwnd) {
	if (!hwnd || !g_TextInputImeFocused) return;
	const fusion::ui::ImeCaretRect caret = ReadHostImeCaret();
	if (!caret.valid) return;
	HIMC himc = ImmGetContext(hwnd);
	if (!himc) return;
	const int cx = caret.clientX;
	const int cy = caret.clientY;
	const int h  = (std::max)(1, caret.lineHeight);
	CANDIDATEFORM cf{};
	cf.dwIndex          = 0;
	cf.dwStyle          = CFS_CANDIDATEPOS;
	cf.ptCurrentPos.x   = cx;
	cf.ptCurrentPos.y   = cy + h + static_cast<int>(fusion::ui::detail::TextInput::CandidateWindowUnderlineSpacingPx());
	ImmSetCandidateWindow(himc, &cf);
	// 同时同步组合文字窗口位置
	COMPOSITIONFORM cmpf{};
	cmpf.dwStyle          = CFS_POINT;
	cmpf.ptCurrentPos.x   = cx;
	cmpf.ptCurrentPos.y   = cy;
	ImmSetCompositionWindow(himc, &cmpf);
	ImmReleaseContext(hwnd, himc);
}

// =========================================================

namespace tsf = fusion::platform::detail;
using fusion::platform::InitTextService;
using fusion::platform::ShutDownTextService;

RECT GetCaptionButtonBounds(HWND hwnd) {
	RECT rc{ 0, 0, 0, 0 };
	DwmGetWindowAttribute(hwnd, DWMWA_CAPTION_BUTTON_BOUNDS, &rc, sizeof(rc));
	return rc;
}

bool IsPointInCaptionButtons(HWND hwnd, POINT clientPt) {
	RECT rc = GetCaptionButtonBounds(hwnd);
	//utils::console("\nrc :(left:{},top:{},right:{},bottom:{}) PtInRect->{}\n\n", rc.left, rc.top, rc.right, rc.bottom, PtInRect(&rc, clientPt));
	return !IsRectEmpty(&rc) && PtInRect(&rc, clientPt);
}

void ExtendFrameIntoClient(HWND hwnd) {
	UINT dpi = GetDpiForWindow(hwnd);
	MARGINS margins{};
	margins.cyTopHeight = g_CaptionHeight.load(std::memory_order_relaxed);
	DwmExtendFrameIntoClientArea(hwnd, &margins);

	//MARGINS margins = { -1, -1, -1, -1 };
	//DwmExtendFrameIntoClientArea(hwnd, &margins);
}

// DWM 只在少数事件上重算扩展帧。从顶边拖拽缩放后，它会沿用旧的玻璃区域，
// caption 三键随之整块消失，而且之后只移动窗口也不会恢复
// （用户实测：全部消失、移窗不回来）。先把边距清零再重新设置一次，
// 等于强制 DWM 按当前窗口几何重算扩展帧。
void ResetAndExtendFrameIntoClient(HWND hwnd) {
	MARGINS none{};
	DwmExtendFrameIntoClientArea(hwnd, &none);
	ExtendFrameIntoClient(hwnd);
}

inline auto compute_standard_caption_height_for_window(HWND window_handle) {
	auto const accounting_for_borders = 2;
	auto dpi = GetDpiForWindow(window_handle);
	RECT rcFrame = { 0 };
	AdjustWindowRectExForDpi(&rcFrame, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
	return -rcFrame.top - accounting_for_borders;
}

ComPtr<IDWriteTextFormat> CreateCaptionTextFormat(IDWriteFactory* factory, HWND hwnd) {
	NONCLIENTMETRICSW ncm{ sizeof(ncm) };
	if (!SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, GetDpiForWindow(hwnd))) {
		return nullptr;
	}
	// lfHeight 是设备像素（负值），DWrite fontSize 是 DIP（96dpi基准），必须换算
	float fontSize = (float)abs(ncm.lfCaptionFont.lfHeight) * 96.0f / (float)GetDpiForWindow(hwnd);
	if (fontSize < 8.0f) fontSize = 12.0f;
	ComPtr<IDWriteTextFormat> format;
	if (FAILED(factory->CreateTextFormat(ncm.lfCaptionFont.lfFaceName, NULL,
		static_cast<DWRITE_FONT_WEIGHT>(ncm.lfCaptionFont.lfWeight),
		ncm.lfCaptionFont.lfItalic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
		DWRITE_FONT_STRETCH_NORMAL, fontSize, L"zh-cn", &format))) {
		return nullptr;
	}
	format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
	format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
	return format;
}

inline auto compute_sector_of_window(HWND window_handle, WPARAM, LPARAM lparam, int caption_height) -> LRESULT {
	RECT window_rectangle;
	GetWindowRect(window_handle, &window_rectangle);
	auto offset = 10;
	POINT cursor_position{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };

	if (cursor_position.y < window_rectangle.top + offset && cursor_position.x < window_rectangle.left + offset) return HTTOPLEFT;
	if (cursor_position.y < window_rectangle.top + offset && cursor_position.x > window_rectangle.right - offset) return HTTOPRIGHT;
	if (cursor_position.y > window_rectangle.bottom - offset && cursor_position.x > window_rectangle.right - offset) return HTBOTTOMRIGHT;
	if (cursor_position.y > window_rectangle.bottom - offset && cursor_position.x < window_rectangle.left + offset) return HTBOTTOMLEFT;

	if (cursor_position.x > window_rectangle.left && cursor_position.x < window_rectangle.right) {
		if (cursor_position.y < window_rectangle.top + offset) return HTTOP;
		else if (cursor_position.y > window_rectangle.bottom - offset) return HTBOTTOM;
	}
	if (cursor_position.y > window_rectangle.top && cursor_position.y < window_rectangle.bottom) {
		if (cursor_position.x < window_rectangle.left + offset) return HTLEFT;
		else if (cursor_position.x > window_rectangle.right - offset) return HTRIGHT;
	}
	if (cursor_position.x > window_rectangle.left && cursor_position.x < window_rectangle.right) {
		if (cursor_position.y < window_rectangle.top + caption_height) return HTCAPTION;
	}
	return HTNOWHERE;
}

// =========================================================
// 【修复 C3861】：提前声明菜单相关函数和数据
// =========================================================
struct MenuItemInfo { const wchar_t* text; float width; };
MenuItemInfo g_MenuItems[] = { { L"文件(F)", 0.0f }, { L"编辑(E)", 0.0f }, { L"视图(V)", 0.0f }, { L"帮助(H)", 0.0f } };
const int g_MenuCount = 4;
const float g_MenuPadding = 20.0f;
const float g_MenuStartX = 210.0f;

float GetMenuStartLogicalX();
float GetMenuEndLogicalX();

inline int GetPanelWidth() {
	return S(200);
}

inline int GetPanelContentTop() {
	return g_CaptionHeight.load(std::memory_order_relaxed) + S(10);
}

float GetTotalMenuWidth() {
	float total = 0.0f;
	for (int i = 0; i < g_MenuCount; ++i) total += g_MenuItems[i].width;
	return total;
}

void CalculateMenuWidths() {
	ComPtr<IDWriteFactory> dwriteFactory;
	if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwriteFactory.GetAddressOf())))) return;
	ComPtr<IDWriteTextFormat> menuFormat;
	// 菜单字体 14px，标准样式
	dwriteFactory->CreateTextFormat(L"Microsoft YaHei UI", NULL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.0f, L"zh-cn", &menuFormat);
	for (int i = 0; i < g_MenuCount; ++i) {
		ComPtr<IDWriteTextLayout> textLayout;
		dwriteFactory->CreateTextLayout(g_MenuItems[i].text, static_cast<UINT32>(wcslen(g_MenuItems[i].text)), menuFormat.Get(), 10000.0f, 10000.0f, &textLayout);
		DWRITE_TEXT_METRICS metrics; textLayout->GetMetrics(&metrics);
		g_MenuItems[i].width = metrics.width + g_MenuPadding;
	}
}

int GetMenuIndexFromLogicalX(float logicalX) {
	float currentX = GetMenuStartLogicalX();
	for (int i = 0; i < g_MenuCount; ++i) {
		if (logicalX >= currentX && logicalX < currentX + g_MenuItems[i].width) return i;
		currentX += g_MenuItems[i].width;
	}
	return -1;
}

HFONT g_hFont = NULL;
void UpdateGlobalFont() {
	if (g_hFont) DeleteObject(g_hFont);
	NONCLIENTMETRICSW ncm = { sizeof(ncm) };
	SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, (UINT)(96 * g_dpiScale));
	ncm.lfMessageFont.lfHeight = -S(14); // 字体调大，更加和谐
	ncm.lfMessageFont.lfWeight = FW_NORMAL;
	ncm.lfMessageFont.lfItalic = FALSE;
	g_hFont = CreateFontIndirectW(&ncm.lfMessageFont);
}

// =========================================================
// 2. 层：命令投递（原来的无锁变体指令集 + SPSC 队列）
// =========================================================
// 基线这里是一整套 RenderCommand 变体 + PmrRecyclingSPSCQueue + FutexEvent。
// 迁移后队列/唤醒/分发全部归 platform/ui_window.hpp 的 UiWindowLoop；
// demo 只保留命令号与负载投递，负载借用 FrameCommand 的空闲字段。
extern HWND g_hMainWindow;

constexpr UINT WM_APP_DEMO_WIN32 = WM_APP + 0x60;
constexpr UINT WM_APP_DEMO_KEYDOWN = WM_APP + 0x61;
constexpr UINT WM_APP_DEMO_CHANGE_COLOR = WM_APP + 0x62;
constexpr UINT WM_APP_DEMO_SET_GRID = WM_APP + 0x63;
constexpr UINT WM_APP_DEMO_SET_AIM_RADIUS = WM_APP + 0x64;
constexpr UINT WM_APP_DEMO_SET_AIM_STYLE = WM_APP + 0x65;
constexpr UINT WM_APP_DEMO_ADD_HITMARK = WM_APP + 0x66;
constexpr UINT WM_APP_DEMO_RESET_CANVAS = WM_APP + 0x67;
constexpr UINT WM_APP_DEMO_UPDATE_ANIM = WM_APP + 0x68;
constexpr UINT WM_APP_DEMO_UPDATE_TITLEBAR = WM_APP + 0x69;

WPARAM PackFloat(float value) {
	return static_cast<WPARAM>(std::bit_cast<uint32_t>(value));
}

float UnpackFloat(WPARAM packed) {
	return std::bit_cast<float>(static_cast<uint32_t>(packed));
}

void PostDemoCommand(UINT msg, WPARAM wParam = 0, LPARAM lParam = 0) {
	uiwin::FrameCommand command;
	command.kind = uiwin::FrameCommand::Kind::Win32Message;
	command.hwnd = g_hMainWindow;
	command.msg = msg;
	command.wParam = wParam;
	command.lParam = lParam;
	uiwin::UiWindowLoop::Instance().PostCommand(std::move(command));
}

// 原来的 CmdWin32Msg 走同一条队列；原消息号放在 FrameCommand::width 里
// （Kind::Win32Message 不使用 width/height，层只在 Kind::Resize 读它们）。
void PostWin32Message(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
	uiwin::FrameCommand command;
	command.kind = uiwin::FrameCommand::Kind::Win32Message;
	command.hwnd = hwnd;
	command.msg = WM_APP_DEMO_WIN32;
	command.width = static_cast<int>(msg);
	command.wParam = wParam;
	command.lParam = lParam;
	uiwin::UiWindowLoop::Instance().PostCommand(std::move(command));
}

void RequestRedraw() {
	uiwin::UiWindowLoop::Instance().RequestRedraw();
}

// 基线 CmdUpdateAnim 的负载（menuAlpha / progress / 4 个 hover alpha）。
// UIAnimation 回调在 UI 线程，渲染线程取用时加锁；值很小，锁的争用可忽略。
struct AnimationSnapshot {
	std::mutex mutex;
	float menuAlpha = 0.0f;
	float progress = 0.0f;
	std::array<float, 4> hoverAlpha{};
};
AnimationSnapshot g_AnimationSnapshot;

// =========================================================
// 4. 全局状态（原来的 FutexEvent / 运行标志由窗口层承担）
// =========================================================
HWND g_hMainWindow = NULL, g_hCanvas = NULL, g_hPanel = NULL;
std::atomic<bool> g_bMouseInCanvas(false);
std::atomic<uint64_t> g_LastMousePosPacked(0);
std::atomic<bool> g_ImGuiWantCaptureMouse(false);

// 渲染线程的 AVRT 句柄：线程特性在层起的渲染线程里设置，退出时还原。
HANDLE g_avrtHandle = nullptr;

bool g_MenuVisibleState = false;
int g_HoveredMenuIndex = -1;
std::atomic<bool> g_IsMenuPopupActive(false);
std::atomic<int> g_NextMenuIndex{-1};
std::atomic<bool> g_IsTitleMenuVisible(false);
std::atomic<int> g_PressedMenuIndexForRender{ -1 };
constexpr int kCloseMenuRequest = -2;

POINT g_CaptionPressPoint{ 0, 0 };
int g_PressedMenuIndex = -1;
bool g_IsCaptionPressActive = false;
bool g_IsCaptionDragStarted = false;


constexpr float kCaptionLogicalInset = 8.0f;
constexpr float kCaptionTextGap = 8.0f;

float GetMenuStartLogicalX() {
	return (float)GetPanelWidth() / g_dpiScale + kCaptionLogicalInset;
}

float GetMenuEndLogicalX() {
	return GetMenuStartLogicalX() + GetTotalMenuWidth();
}

bool IsInCustomCaptionBand(POINT clientPt) {
	//utils::console("\nPOINT client:({},{}) GetPanelWidth()={}\n\n", clientPt.x, clientPt.y, GetPanelWidth());
	return clientPt.y >= 0
		&& clientPt.y <= g_CaptionHeight.load(std::memory_order_relaxed)
		&& clientPt.x > GetPanelWidth()
		&& !IsPointInCaptionButtons(g_hMainWindow, clientPt);
}

bool IsInMenuBarBand(POINT clientPt) {
	if (!IsInCustomCaptionBand(clientPt)) {
		return false;
	}
	float logicalX = (float)clientPt.x / g_dpiScale;
	return logicalX >= GetMenuStartLogicalX() && logicalX < GetMenuEndLogicalX();
}

bool IsInDraggableCaptionBand(POINT clientPt) {
	return clientPt.y >= 0
		&& clientPt.y <= g_CaptionHeight.load(std::memory_order_relaxed)
		&& !IsInMenuBarBand(clientPt)
		&& !IsPointInCaptionButtons(g_hMainWindow, clientPt);
}

void UpdateTitleMenuVisibilityFromPoint(POINT clientPt, bool pointerInWindow) {
	bool shouldShowMenu = g_IsMenuPopupActive.load(std::memory_order_relaxed)
		|| (pointerInWindow && IsInCustomCaptionBand(clientPt));
	g_IsTitleMenuVisible.store(shouldShowMenu, std::memory_order_relaxed);
}

void UpdateTitleMenuVisibilityFromCursor(HWND hwnd) {
	POINT screenPt{};
	GetCursorPos(&screenPt);
	POINT clientPt = screenPt;
	ScreenToClient(hwnd, &clientPt);
	RECT clientRect{};
	GetClientRect(hwnd, &clientRect);
	UpdateTitleMenuVisibilityFromPoint(clientPt, PtInRect(&clientRect, clientPt));
	uint64_t packed = ((uint64_t)(uint32_t)clientPt.y << 32) | (uint64_t)(uint32_t)clientPt.x;
	g_LastMousePosPacked.store(packed, std::memory_order_relaxed);
}

ComPtr<ID2D1Bitmap1> CreateBitmapFromHicon(ID2D1DeviceContext* d2dContext, HICON hIcon, UINT size) {
	if (!d2dContext || !hIcon || size == 0) {
		return nullptr;
	}

	BITMAPV5HEADER bi{};
	bi.bV5Size = sizeof(bi);
	bi.bV5Width = static_cast<LONG>(size);
	bi.bV5Height = -static_cast<LONG>(size);
	bi.bV5Planes = 1;
	bi.bV5BitCount = 32;
	bi.bV5Compression = BI_BITFIELDS;
	bi.bV5RedMask = 0x00FF0000;
	bi.bV5GreenMask = 0x0000FF00;
	bi.bV5BlueMask = 0x000000FF;
	bi.bV5AlphaMask = 0xFF000000;

	void* bits = nullptr;
	HDC screenDc = GetDC(nullptr);
	HBITMAP dib = CreateDIBSection(screenDc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
	HDC memDc = CreateCompatibleDC(screenDc);
	ReleaseDC(nullptr, screenDc);
	if (!dib || !memDc || !bits) {
		if (memDc) {
			DeleteDC(memDc);
		}
		if (dib) {
			DeleteObject(dib);
		}
		return nullptr;
	}

	HGDIOBJ oldBitmap = SelectObject(memDc, dib);
	PatBlt(memDc, 0, 0, size, size, BLACKNESS);
	DrawIconEx(memDc, 0, 0, hIcon, size, size, 0, nullptr, DI_NORMAL);

	D2D1_BITMAP_PROPERTIES1 bitmapProperties = D2D1::BitmapProperties1(
		D2D1_BITMAP_OPTIONS_NONE,
		D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
		96.0f,
		96.0f);

	ComPtr<ID2D1Bitmap1> bitmap;
	d2dContext->CreateBitmap(D2D1::SizeU(size, size), bits, size * 4, &bitmapProperties, &bitmap);

	SelectObject(memDc, oldBitmap);
	DeleteDC(memDc);
	DeleteObject(dib);
	return bitmap;
}

// =========================================================
// 5. UIAnimation 硬件定时器引擎
// =========================================================
ComPtr<IUIAnimationManager> g_AnimManager;
ComPtr<IUIAnimationTimer> g_AnimTimer;
ComPtr<IUIAnimationTransitionLibrary> g_AnimLibrary;
ComPtr<IUIAnimationVariable> g_AnimProgressVar;
ComPtr<IUIAnimationVariable> g_VarMenuAlpha; // 0.0: Title visible, 1.0: Menu visible
ComPtr<IUIAnimationVariable> g_VarHoverAlpha[4];

void PlayAnimation(ComPtr<IUIAnimationVariable>& var, double target, double duration) {
	if (!g_AnimManager || !var) return;
	double current = 0; var->GetValue(&current);
	if (current == target) return;
	ComPtr<IUIAnimationStoryboard> sb; g_AnimManager->CreateStoryboard(&sb);
	ComPtr<IUIAnimationTransition> trans;
	g_AnimLibrary->CreateAccelerateDecelerateTransition(duration, target, 0.3, 0.3, &trans);
	sb->AddTransition(var.Get(), trans.Get());
	UI_ANIMATION_SECONDS now; g_AnimTimer->GetTime(&now); sb->Schedule(now);

}

void StartProgressPingPongAnimation() {
	if (!g_AnimManager || !g_AnimProgressVar) return;
	double currentValue = 0; g_AnimProgressVar->GetValue(&currentValue);
	PlayAnimation(g_AnimProgressVar, (currentValue < 50.0) ? 100.0 : 0.0, 2.0);
}

class CAnimationEventHandler : public IUIAnimationTimerEventHandler {
	ULONG m_refCount = 1;
public:
	IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
		if (riid == __uuidof(IUnknown) || riid == __uuidof(IUIAnimationTimerEventHandler)) { *ppv = static_cast<IUIAnimationTimerEventHandler*>(this); AddRef(); return S_OK; }
		*ppv = nullptr; return E_NOINTERFACE;
	}
	IFACEMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_refCount); }
	IFACEMETHODIMP_(ULONG) Release() override { ULONG res = InterlockedDecrement(&m_refCount); if (res == 0) delete this; return res; }
	IFACEMETHODIMP OnPreUpdate() override { return S_OK; }
	IFACEMETHODIMP OnPostUpdate() override {
		if (!g_AnimProgressVar || !g_hPanel) return S_OK;

		double progressVal = 0; g_AnimProgressVar->GetValue(&progressVal);
		PostMessage(g_hPanel, WM_UPDATE_PROGRESS, (WPARAM)progressVal, 0);
		double menuA = 0; g_VarMenuAlpha->GetValue(&menuA);
		std::array<float, 4> hoverA = { 0 };
		for (int i = 0; i < g_MenuCount; ++i) {
			double val = 0; g_VarHoverAlpha[i]->GetValue(&val);
			hoverA[i] = static_cast<float>(val);
		}
		// 层：原来 push(CmdUpdateAnim{...}) + g_RenderEvent.Notify()；现在写跨线程
		// 快照并经层命令队列唤醒渲染线程。数值和顺序与基线一致。
		{
			std::lock_guard<std::mutex> lock(g_AnimationSnapshot.mutex);
			g_AnimationSnapshot.menuAlpha = static_cast<float>(menuA);
			g_AnimationSnapshot.progress = static_cast<float>(progressVal) / 100.0f;
			g_AnimationSnapshot.hoverAlpha = hoverA;
		}
		PostDemoCommand(WM_APP_DEMO_UPDATE_ANIM);

		UI_ANIMATION_MANAGER_STATUS status; g_AnimManager->GetStatus(&status);
		if (status == UI_ANIMATION_MANAGER_IDLE) StartProgressPingPongAnimation(); return S_OK;
	}
	IFACEMETHODIMP OnRenderingTooSlow(UINT32 framesPerSecond) override { return S_OK; }
};

void InitUIAnimation() {
	const HRESULT coinitHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	if (FAILED(coinitHr) && coinitHr != RPC_E_CHANGED_MODE) {
		return;
	}
	CoCreateInstance(CLSID_UIAnimationManager, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_AnimManager));
	CoCreateInstance(CLSID_UIAnimationTimer, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_AnimTimer));
	CoCreateInstance(CLSID_UIAnimationTransitionLibrary, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_AnimLibrary));
	g_AnimManager->CreateAnimationVariable(0.0, &g_AnimProgressVar);
	g_AnimManager->CreateAnimationVariable(0.0, &g_VarMenuAlpha);
	for (int i = 0; i < g_MenuCount; ++i) g_AnimManager->CreateAnimationVariable(0.0, &g_VarHoverAlpha[i]);
	ComPtr<IUIAnimationTimerUpdateHandler> updateHandler; g_AnimManager.As(&updateHandler);
	g_AnimTimer->SetTimerUpdateHandler(updateHandler.Get(), UI_ANIMATION_IDLE_BEHAVIOR_DISABLE);
	ComPtr<CAnimationEventHandler> pEventHandler = new CAnimationEventHandler();
	g_AnimTimer->SetTimerEventHandler(pEventHandler.Get());
	// 初始化 TSF，让微软拼音等输入法可以查询光标屏幕位置
	InitTextService(g_hCanvas);
}

DWORD_PTR GetPCoreMask() {
	DWORD length = 0; GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &length);
	if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) return 0;
	std::vector<BYTE> buffer(length);
	if (!GetLogicalProcessorInformationEx(RelationProcessorCore, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buffer.data(), &length)) return 0;
	BYTE maxEfficiency = 0;
	for (BYTE* p = buffer.data(); p < buffer.data() + length; p += ((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)p)->Size) {
		auto info = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)p;
		if (info->Relationship == RelationProcessorCore) maxEfficiency = max(maxEfficiency, info->Processor.EfficiencyClass);
	}
	DWORD_PTR pCoreMask = 0;
	for (BYTE* p = buffer.data(); p < buffer.data() + length; p += ((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)p)->Size) {
		auto info = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)p;
		if (info->Relationship == RelationProcessorCore && info->Processor.EfficiencyClass == maxEfficiency) {
			pCoreMask |= info->Processor.GroupMask[0].Mask;
		}
	}
	return pCoreMask & ~(pCoreMask - 1);
}

// =========================================================
// 6. ImGui Pimpl 桥接层
// =========================================================
class ImGuiBridge {
public:
	virtual ~ImGuiBridge() = default;
	virtual void Init(HWND hwnd, ID3D11Device* device, ID3D11DeviceContext* context) = 0;
	virtual void ResizeOffscreenTarget(ID3D11Device* device, ID2D1DeviceContext* d2dContext, int width, int height) = 0;
	virtual void HandleWin32Message(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) = 0;
	virtual void RenderFrame(ID3D11DeviceContext* context, float menuAlpha, bool& outShowGrid) = 0;
	virtual ID2D1Bitmap1* GetD2DTexture() = 0;
	virtual void Shutdown() = 0;
};

#ifdef USE_IMGUI
class ImGuiBridgeImpl : public ImGuiBridge {
private:
	ComPtr<ID3D11Texture2D> imguiTex;
	ComPtr<ID3D11RenderTargetView> imguiRTV;
	ComPtr<ID2D1Bitmap1> imguiD2DBitmap;
public:
	void Init(HWND hwnd, ID3D11Device* device, ID3D11DeviceContext* context) override {
		ImGui::CreateContext();
		ImGui::GetIO().IniFilename = NULL;
		ImGui_ImplWin32_Init(hwnd);
		ImGui_ImplDX11_Init(device, context);
	}
	void ResizeOffscreenTarget(ID3D11Device* device, ID2D1DeviceContext* d2dContext, int width, int height) override {
		imguiTex.Reset(); imguiRTV.Reset(); imguiD2DBitmap.Reset();
		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width = width; desc.Height = height;
		desc.MipLevels = 1; desc.ArraySize = 1;
		desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM; desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
		device->CreateTexture2D(&desc, nullptr, &imguiTex);
		device->CreateRenderTargetView(imguiTex.Get(), nullptr, &imguiRTV);
		ComPtr<IDXGISurface> imguiSurface;
		imguiTex.As(&imguiSurface);
		D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_STRAIGHT));
		d2dContext->CreateBitmapFromDxgiSurface(imguiSurface.Get(), &bp, &imguiD2DBitmap);
	}
	void HandleWin32Message(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) override {
		ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);
	}

	// 【你原原本本要求贴回的代码！】
	void RenderFrame(ID3D11DeviceContext* context, float menuAlpha, bool& outShowGrid) override {
		const float clearColor[4] = { 0.f, 0.f, 0.f, 0.f };
		context->OMSetRenderTargets(1, imguiRTV.GetAddressOf(), nullptr); context->ClearRenderTargetView(imguiRTV.Get(), clearColor);
		ImGui_ImplDX11_NewFrame(); ImGui_ImplWin32_NewFrame(); ImGui::NewFrame();
		g_ImGuiWantCaptureMouse.store(ImGui::GetIO().WantCaptureMouse, std::memory_order_relaxed);
		if (menuAlpha > 0.01f) {
			ImGui::PushStyleVar(ImGuiStyleVar_Alpha, menuAlpha);
			if (ImGui::BeginMainMenuBar()) {
				if (ImGui::BeginMenu("File")) { if (ImGui::MenuItem("Exit (ImGui)")) PostMessageW(g_hMainWindow, WM_CLOSE, 0, 0); ImGui::EndMenu(); }
				if (ImGui::BeginMenu("Settings")) { ImGui::MenuItem("Grid Enabled", NULL, &outShowGrid); ImGui::EndMenu(); }
				ImGui::EndMainMenuBar();
			}
			ImGui::PopStyleVar();
		}
		ImGui::Render(); ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
	}
	ID2D1Bitmap1* GetD2DTexture() override { return imguiD2DBitmap.Get(); }
	void Shutdown() override { ImGui_ImplDX11_Shutdown(); ImGui_ImplWin32_Shutdown(); ImGui::DestroyContext(); }
};
#else
class ImGuiBridgeImpl : public ImGuiBridge {
public:
	void Init(HWND, ID3D11Device*, ID3D11DeviceContext*) override { g_ImGuiWantCaptureMouse.store(false, std::memory_order_relaxed); }
	void ResizeOffscreenTarget(ID3D11Device*, ID2D1DeviceContext*, int, int) override {}
	void HandleWin32Message(HWND, UINT, WPARAM, LPARAM) override {}
	void RenderFrame(ID3D11DeviceContext*, float, bool&) override {}
	ID2D1Bitmap1* GetD2DTexture() override { return nullptr; }
	void Shutdown() override {}
};
#endif

// 层：ImGui 桥的实例原来挂在 RenderThreadScope 上；现在线程归层，实例放全局。
std::unique_ptr<ImGuiBridge> g_guiBridge;

// =========================================================
// 8. 层：GPU 渲染线程由 platform/ui_window.hpp 的 RenderThreadMain 承担
// =========================================================
// 基线这里是一整个 RenderThreadScope<Derived>：建设备、交换链、DComp 视觉树、
// 命令泵、Present 都在里面。迁移后这些整段由层负责；demo 只保留三层绘制
// 回调（画布 / 标题栏+菜单栏 / Role::Host）和基线原来的绘制状态。
void InitializeRenderThread() {
	DWORD_PTR pCoreMask = GetPCoreMask();
	if (pCoreMask) SetThreadAffinityMask(GetCurrentThread(), pCoreMask);

	DWORD taskIndex = 0;
	g_avrtHandle = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
	if (g_avrtHandle) AvSetMmThreadPriority(g_avrtHandle, AVRT_PRIORITY_CRITICAL);
}

// 基线 CmdUpdateTitleBar 的负载。UI 线程写快照，渲染线程在 onCommand 里取。
struct CmdUpdateTitleBar {
	HICON hIcon;
	int iconSizePx;
	std::array<wchar_t, 256> title;
	RECT buttonRect;
};
struct TitleBarSnapshot {
	std::mutex mutex;
	CmdUpdateTitleBar command{};
};
TitleBarSnapshot g_titleBarSnapshot;

class FusionRenderer {
public:
	fusion::ui::HostCallbacks CreateUiCallbacks() {
		return fusion::ui::HostCallbacks{
			[this](bool show) { showGrid = show; },
			[this](int style) { aimStyle = style; },
			[this](float radius) { aimRadius = radius; },
			[this]() { hitMarks.clear(); },
			[](bool focusedTextInput) {
				if (g_hCanvas) {
					PostMessageW(g_hCanvas, WM_APP_SET_TEXTINPUT_IME, focusedTextInput ? 1 : 0, 0);
				}
			}
		};
	}

	// 层：设备归层所有；这里只拿层的设备上下文建基线原有的画刷与文字格式。
	void Initialize(ID2D1DeviceContext* context, IDWriteFactory* factory) {
		d2dContext = context;
		dwriteFactory = factory;
		InitializeWriteFormats();
		InitializeBrushes();
		showGrid = true; aimRadius = 18.0f; aimStyle = 0;
		hitMarks.clear();
		currentMenuAlpha = 0.0f; currentHoverAlphas = { 0 };
	}

	void InitializeWriteFormats() {
		titleFormat = CreateCaptionTextFormat(dwriteFactory.Get(), g_hMainWindow);
		if (!titleFormat) {
			dwriteFactory->CreateTextFormat(L"Microsoft YaHei UI", NULL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 16.0f, L"zh-cn", &titleFormat);
			if (titleFormat) { titleFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING); titleFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); }
		}
		dwriteFactory->CreateTextFormat(L"Microsoft YaHei UI", NULL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.0f, L"zh-cn", &menuFormat);
		if (menuFormat) { menuFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING); menuFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); }
	}

	void InitializeBrushes() {
		if (d2dContext) {
			d2dContext->CreateSolidColorBrush(D2D1::ColorF(1.f, 0.f, 0.f, 1.0f), &brushPaint);
			d2dContext->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.95f, 0.98f, 1.0f), &brushBackground);
			d2dContext->CreateSolidColorBrush(D2D1::ColorF(0.3f, 0.3f, 0.3f), &brushGrid);
			d2dContext->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.6f, 0.2f), &brushAim);
			d2dContext->CreateSolidColorBrush(D2D1::ColorF(1.0f, 0.2f, 0.0f), &brushHit);
			d2dContext->CreateSolidColorBrush(D2D1::ColorF(0.1f, 0.1f, 0.1f), &brushMenuText);
			d2dContext->CreateSolidColorBrush(D2D1::ColorF(0.1f, 0.1f, 0.1f), &brushTitleText);
		}
	}

	void ApplyAnimation() {
		float menuAlpha = 0.0f;
		float progress = 0.0f;
		std::array<float, 4> hoverAlpha{};
		{
			std::lock_guard<std::mutex> lock(g_AnimationSnapshot.mutex);
			menuAlpha = g_AnimationSnapshot.menuAlpha;
			progress = g_AnimationSnapshot.progress;
			hoverAlpha = g_AnimationSnapshot.hoverAlpha;
		}
		currentMenuAlpha = menuAlpha; currentHoverAlphas = hoverAlpha;
		if (uiHost) {
			uiHost->UpdateAnimationProgress(progress);
		}
	}

	void ApplyTitleBarUpdate() {
		CmdUpdateTitleBar arg{};
		{
			std::lock_guard<std::mutex> lock(g_titleBarSnapshot.mutex);
			arg = g_titleBarSnapshot.command;
		}
		cachedWindowTitle = arg.title.data();
		cachedButtonBounds = arg.buttonRect;
		// 创建并缓存 D2D Bitmap，避免每帧重复创建引发性能灾难
		if (arg.hIcon && d2dContext) {
			cachedIconBitmap = CreateBitmapFromHicon(d2dContext.Get(), arg.hIcon, arg.iconSizePx);
			cachedIconSizePx = arg.iconSizePx;
		}
	}

	// 层：交换链层的绘制。原来 RunLoop 里的 Clear + 背景 + OnRender 原样搬来。
	void DrawCanvas(ID2D1DeviceContext* context, const D2D1_RECT_F& bounds) {
		if (!context) return;
		d2dContext = context;
		float logicalW = bounds.right; float logicalH = bounds.bottom;
		float captionHeightLogical = g_CaptionHeight.load() / g_dpiScale;
		float panelLogicalW = (float)GetPanelWidth() / g_dpiScale;
		D2D1_RECT_F contentRect = D2D1::RectF(panelLogicalW, captionHeightLogical, logicalW, logicalH);
		d2dContext->FillRectangle(contentRect, brushBackground.Get());
		OnRender(logicalW, logicalH, captionHeightLogical, panelLogicalW);
	}

	// 层：标题栏+菜单栏层的绘制。原来 titleSurface 的 BeginDraw/EndDraw 由层做。
	void DrawTitle(ID2D1DeviceContext* context, const D2D1_RECT_F& bounds) {
		if (!context) return;
		d2dContext = context;
		float logicalW = bounds.right;
		float captionHeightLogical = g_CaptionHeight.load() / g_dpiScale;
		OnRenderTitleLayer(logicalW, captionHeightLogical);
	}

	void OnRender(float logicalW, float logicalH, float captionHeightLogical, float panelLogicalW) {
		// grid
		if (showGrid) {
			for (float x = panelLogicalW; x < logicalW; x += 40.0f)
				d2dContext->DrawLine(D2D1::Point2F(x, captionHeightLogical), D2D1::Point2F(x, logicalH), brushGrid.Get());
			for (float y = captionHeightLogical; y < logicalH; y += 40.0f)
				d2dContext->DrawLine(D2D1::Point2F(panelLogicalW, y), D2D1::Point2F(logicalW, y), brushGrid.Get());
		}

		for (const auto& hit : hitMarks) {
			d2dContext->DrawLine(D2D1::Point2F(hit.x - 6, hit.y - 6), D2D1::Point2F(hit.x + 6, hit.y + 6), brushHit.Get(), 3.0f);
			d2dContext->DrawLine(D2D1::Point2F(hit.x - 6, hit.y + 6), D2D1::Point2F(hit.x + 6, hit.y - 6), brushHit.Get(), 3.0f);
		}

		POINT pt; GetCursorPos(&pt); ScreenToClient(g_hCanvas, &pt);
		if (g_bMouseInCanvas.load(std::memory_order_relaxed) && pt.x > (int)(200 * g_dpiScale) && pt.y > g_CaptionHeight.load() && !g_ImGuiWantCaptureMouse.load(std::memory_order_relaxed)) {
			float fx = (float)pt.x / g_dpiScale, fy = (float)pt.y / g_dpiScale;
			if (aimStyle == 0) {
				d2dContext->DrawLine(D2D1::Point2F(fx - aimRadius - 7, fy), D2D1::Point2F(fx + aimRadius + 7, fy), brushAim.Get(), 2.0f);
				d2dContext->DrawLine(D2D1::Point2F(fx, fy - aimRadius - 7), D2D1::Point2F(fx, fy + aimRadius + 7), brushAim.Get(), 2.0f);
				d2dContext->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(fx, fy), aimRadius, aimRadius), brushAim.Get(), 2.0f);
			}
			else if (aimStyle == 1) {
				d2dContext->FillEllipse(D2D1::Ellipse(D2D1::Point2F(fx, fy), aimRadius * 0.3f, aimRadius * 0.3f), brushAim.Get());
			}
			else if (aimStyle == 2) {
				d2dContext->DrawLine(D2D1::Point2F(fx, fy - aimRadius), D2D1::Point2F(fx - aimRadius, fy + aimRadius), brushAim.Get(), 2.0f);
				d2dContext->DrawLine(D2D1::Point2F(fx - aimRadius, fy + aimRadius), D2D1::Point2F(fx + aimRadius, fy + aimRadius), brushAim.Get(), 2.0f);
				d2dContext->DrawLine(D2D1::Point2F(fx + aimRadius, fy + aimRadius), D2D1::Point2F(fx, fy - aimRadius), brushAim.Get(), 2.0f);
				d2dContext->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(fx, fy), 2.0f, 2.0f), brushAim.Get(), 2.0f);
			}
		}
	}

	void OnRenderTitleLayer(float logicalW, float captionHeightLogical) {
		drawTitleAndCaptionButtons(1.0f - currentMenuAlpha, captionHeightLogical, logicalW);
		int pressedIdx = g_PressedMenuIndexForRender.load(std::memory_order_acquire);
		if (currentMenuAlpha > 0.01f) {
			float startX = GetMenuStartLogicalX();
			for (int i = 0; i < g_MenuCount; ++i) {
				float itemWidth = g_MenuItems[i].width;
				float hAlpha = currentHoverAlphas[i];
				bool isPressed = (i == pressedIdx);

				if (hAlpha > 0.01f || isPressed) {
					float bgAlpha = isPressed ? 1.f : hAlpha;
					brushPaint->SetColor(D2D1::ColorF(0.f, 0.f, 0.f, 0.1f * currentMenuAlpha * bgAlpha));
					d2dContext->FillRectangle(D2D1::RectF(startX, 0, startX + itemWidth, captionHeightLogical), brushPaint.Get());
				}

				brushMenuText->SetOpacity(currentMenuAlpha);
				d2dContext->DrawTextW(g_MenuItems[i].text, static_cast<UINT32>(wcslen(g_MenuItems[i].text)), menuFormat.Get(),
					D2D1::RectF(startX + g_MenuPadding / 2.0f, 0.0f, startX + itemWidth, captionHeightLogical), brushMenuText.Get());
				startX += itemWidth;
			}
		}
	}

private:
	void drawTitleAndCaptionButtons(float titleAlpha, float captionHeightLogical, float logicalW) {

		if (titleAlpha <= 0.01f) return;

		UINT dpi = GetDpiForWindow(g_hMainWindow);
		int iconSizePx = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
		float iconSizeLogical = (float)iconSizePx / g_dpiScale;
		float startX = GetMenuStartLogicalX();
		float iconTop = (captionHeightLogical - iconSizeLogical) * 0.5f;

		// 1. 直接使用缓存好的 Bitmap 绘制图标
		if (cachedIconBitmap) {
			d2dContext->DrawBitmap(cachedIconBitmap.Get(), D2D1::RectF(startX, iconTop, startX + iconSizeLogical, iconTop + iconSizeLogical), titleAlpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
		}

		// 2. 直接使用缓存好的边界和标题绘制文字
		float textRight = logicalW;
		if (!IsRectEmpty(&cachedButtonBounds)) {
			textRight = min(textRight, (float)cachedButtonBounds.left / g_dpiScale - kCaptionLogicalInset);
		}

		brushTitleText->SetOpacity(titleAlpha);
		float textLeft = startX + iconSizeLogical + kCaptionTextGap;
		if (textRight > textLeft && !cachedWindowTitle.empty()) {
			d2dContext->DrawTextW(cachedWindowTitle.c_str(), static_cast<UINT32>(cachedWindowTitle.length()), titleFormat.Get(), D2D1::RectF(textLeft, 0.0f, textRight, captionHeightLogical), brushTitleText.Get());
		}
	}

// 数据成员（基线的绘制状态；设备/表面成员已随 RenderThreadScope 删除）
public:
	ComPtr<ID2D1DeviceContext> d2dContext;
	ComPtr<IDWriteFactory> dwriteFactory;
	ComPtr<IDWriteTextFormat> titleFormat, menuFormat;
	ComPtr<ID2D1SolidColorBrush> brushGrid, brushAim, brushHit, brushMenuText, brushBackground, brushPaint, brushTitleText;
	fusion::ui::UiHost* uiHost = nullptr;

	bool showGrid = true; float aimRadius = 18.0f; int aimStyle = 0;
	std::vector<D2D1_POINT_2F> hitMarks;
	float currentMenuAlpha = 0.0f; std::array<float, 4> currentHoverAlphas = { 0 };
	std::wstring cachedWindowTitle;
	RECT cachedButtonBounds{ 0, 0, 0, 0 };
	ComPtr<ID2D1Bitmap1> cachedIconBitmap;
	int cachedIconSizePx = 0;
};

FusionRenderer g_Renderer;

void HandleDemoCommand(const uiwin::FrameCommand& command);

void PushTitleBarInfoToGPU(HWND hwnd) {
	CmdUpdateTitleBar cmd{};

	// 获取图标
	cmd.hIcon = (HICON)SendMessageW(hwnd, WM_GETICON, ICON_SMALL, 0);
	if (!cmd.hIcon) cmd.hIcon = (HICON)GetClassLongPtrW(hwnd, GCLP_HICONSM);
	if (!cmd.hIcon) cmd.hIcon = LoadIconW(nullptr, IDI_APPLICATION);

	// 获取文字
	cmd.title.fill(0);
	GetWindowTextW(hwnd, cmd.title.data(), 255);

	// 获取热区
	DwmGetWindowAttribute(hwnd, DWMWA_CAPTION_BUTTON_BOUNDS, &cmd.buttonRect, sizeof(cmd.buttonRect));

	// 获取 DPI 图标尺寸
	cmd.iconSizePx = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForWindow(hwnd));

	// 层：原来 push(CmdUpdateTitleBar{...})；现在写跨线程快照并唤醒渲染线程。
	{
		std::lock_guard<std::mutex> lock(g_titleBarSnapshot.mutex);
		g_titleBarSnapshot.command = cmd;
	}
	PostDemoCommand(WM_APP_DEMO_UPDATE_TITLEBAR);
}

// =========================================================
// UI 线程：原生 Win32 右键菜单生成器
// =========================================================
LRESULT CALLBACK MenuMsgFilterHook(int code, WPARAM wParam, LPARAM lParam) {
	if (code == MSGF_MENU) {
		MSG* msg = (MSG*)lParam;
		if (msg->message == WM_MOUSEMOVE) {
			POINT pt = msg->pt;
			ScreenToClient(g_hMainWindow, &pt);
			if (IsInMenuBarBand(pt)) {
				int hoverIdx = GetMenuIndexFromLogicalX((float)pt.x / g_dpiScale);
				if (hoverIdx != -1 && hoverIdx != g_PressedMenuIndexForRender.load()) {
					g_NextMenuIndex.store(hoverIdx);
					PostMessageW(g_hMainWindow, WM_CANCELMODE, 0, 0);
				}
			}
		}
		/*else if (msg->message == WM_LBUTTONDOWN || msg->message == WM_LBUTTONUP) {
			POINT pt = msg->pt;
			ScreenToClient(g_hMainWindow, &pt);
			if (IsInMenuBarBand(pt)) {
				const int clickedIndex = GetMenuIndexFromLogicalX((float)pt.x / g_dpiScale);
				if (clickedIndex != -1) {
					const int activeIndex = g_PressedMenuIndexForRender.load(std::memory_order_acquire);
					g_NextMenuIndex.store(clickedIndex == activeIndex ? kCloseMenuRequest : clickedIndex);
					PostMessageW(g_hMainWindow, WM_CANCELMODE, 0, 0);
					return 1;
				}
			}
		}*/

		else if (msg->message == WM_LBUTTONDOWN) {
			POINT pt = msg->pt;
			ScreenToClient(g_hMainWindow, &pt);
			if (IsInMenuBarBand(pt)) {
				const int clickedIndex = GetMenuIndexFromLogicalX((float)pt.x / g_dpiScale);
				if (clickedIndex != -1) {
					const int activeIndex = g_PressedMenuIndexForRender.load(std::memory_order_acquire);
					g_NextMenuIndex.store(clickedIndex == activeIndex ? kCloseMenuRequest : clickedIndex);
					PostMessageW(g_hMainWindow, WM_CANCELMODE, 0, 0);
					return 1;
				}
			}
		}
		else if (msg->message == WM_LBUTTONUP) {
			POINT pt = msg->pt;
			ScreenToClient(g_hMainWindow, &pt);
			if (IsInMenuBarBand(pt)) {
				return 1; // 拦截松开事件：防止按住拖动到其他菜单项后松手时发生误关
			}
		}
	}
	return CallNextHookEx(NULL, code, wParam, lParam);
}

void ShowCustomWin32Menu(HWND hwnd, int selectedIndex) {
	int currentIndex = selectedIndex;

	while (currentIndex >= 0 && currentIndex < g_MenuCount) {
		g_NextMenuIndex.store(-1);
		g_PressedMenuIndexForRender.store(currentIndex, std::memory_order_release);

		HMENU hMenu = CreatePopupMenu();
		if (currentIndex == 0) {
			AppendMenuW(hMenu, MF_STRING, 3001, L"新建画布 (New)\tCtrl+N");
			HMENU hRecent = CreatePopupMenu();
			AppendMenuW(hRecent, MF_STRING, 3002, L"项目: 赛博空间");
			AppendMenuW(hRecent, MF_STRING, 3003, L"项目: 极简打靶场");
			AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hRecent, L"打开近期 (Open Recent) ►");
			AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
			AppendMenuW(hMenu, MF_STRING, 2002, L"退出 (Exit)\tAlt+F4");
		}
		else if (currentIndex == 1) {
			AppendMenuW(hMenu, MF_STRING, 2001, L"撤销弹孔 (Undo)\tCtrl+Z");
			AppendMenuW(hMenu, MF_STRING, 3004, L"清空所有 (Clear All)\tC");
		}
		else if (currentIndex == 2) {
			AppendMenuW(hMenu, MF_STRING | MF_CHECKED, 3005, L"显示网格 (Show Grid)");
			AppendMenuW(hMenu, MF_STRING, 3006, L"性能监控面板 (Perf Overlay)");
		}
		else if (currentIndex == 3) {
			AppendMenuW(hMenu, MF_STRING, 3007, L"关于 D2D 引擎 (About)...");
		}

		float popupX = GetMenuStartLogicalX();
		for (int i = 0; i < currentIndex; ++i) popupX += g_MenuItems[i].width;

		POINT pt = { (int)(popupX * g_dpiScale), g_CaptionHeight.load() };
		ClientToScreen(hwnd, &pt);
		g_IsMenuPopupActive.store(true, std::memory_order_relaxed);
		if (!g_MenuVisibleState) { g_MenuVisibleState = true; PlayAnimation(g_VarMenuAlpha, 1.0, 0.2); }
		RequestRedraw();
		SetForegroundWindow(hwnd);
		HHOOK hHook = SetWindowsHookExW(WH_MSGFILTER, MenuMsgFilterHook, NULL, GetCurrentThreadId());
		UINT command = TrackPopupMenu(hMenu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_LEFTBUTTON | TPM_RETURNCMD, pt.x, pt.y, 0, g_hMainWindow, NULL);
		UnhookWindowsHookEx(hHook);
		if (command != 0) {
			SendMessageW(g_hMainWindow, WM_COMMAND, MAKEWPARAM(command, 0), 0);
		}
		DestroyMenu(hMenu);

		currentIndex = g_NextMenuIndex.load();
		if (currentIndex == kCloseMenuRequest) {
			break;
		}
	}

	g_PressedMenuIndexForRender.store(-1, std::memory_order_release);
	g_IsMenuPopupActive.store(false, std::memory_order_relaxed);
	UpdateTitleMenuVisibilityFromCursor(hwnd);
	RequestRedraw();

	if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) {
		POINT pt;
		GetCursorPos(&pt);
		ScreenToClient(hwnd, &pt);
		if (IsInCustomCaptionBand(pt)) {
			SetCapture(hwnd);
			g_CaptionPressPoint = pt;
			g_IsCaptionPressActive = true;
			g_IsCaptionDragStarted = false;
			g_PressedMenuIndex = -1; // 设置为-1，确保本次鼠标松开时不会再次打开菜单
		}
	}
}

// =========================================================
// UI 线程：顶层 Panel (完全自适应 DPI)
// =========================================================
LRESULT CALLBACK PanelWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
	switch (msg) {
	case WM_CREATE: {
		int y = GetPanelContentTop();
		HWND hBtns[10];
		hBtns[0] = CreateWindowW(L"STATIC", L"全栈 C++ 降维控件秀", WS_CHILD | WS_VISIBLE, S(15), y, S(170), S(20), hwnd, NULL, NULL, NULL); y += S(25);
		hBtns[1] = CreateWindowW(L"BUTTON", L"科技绿 (Green)", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | WS_GROUP, S(15), y, S(170), S(20), hwnd, (HMENU)101, NULL, NULL); y += S(22);
		hBtns[2] = CreateWindowW(L"BUTTON", L"火红 (Red)", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON, S(15), y, S(170), S(20), hwnd, (HMENU)102, NULL, NULL); y += S(22);
		hBtns[3] = CreateWindowW(L"BUTTON", L"深蓝 (Blue)", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON, S(15), y, S(170), S(20), hwnd, (HMENU)103, NULL, NULL); y += S(25);
		CheckRadioButton(hwnd, 101, 103, 101);

		hBtns[4] = CreateWindowW(L"STATIC", L"准星样式:", WS_CHILD | WS_VISIBLE, S(15), y, S(170), S(15), hwnd, NULL, NULL, NULL); y += S(20);
		HWND hCombo = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, S(15), y, S(170), S(200), hwnd, (HMENU)106, NULL, NULL); y += S(30);
		SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)L"0 - 赛博十字圈"); SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)L"1 - 极简圆点"); SendMessage(hCombo, CB_ADDSTRING, 0, (LPARAM)L"2 - 战术三角");
		SendMessage(hCombo, CB_SETCURSEL, 0, 0);

		hBtns[5] = CreateWindowW(L"STATIC", L"准星半径 (Radius):", WS_CHILD | WS_VISIBLE, S(15), y, S(170), S(15), hwnd, NULL, NULL, NULL); y += S(20);
		HWND hSlider = CreateWindowW(TRACKBAR_CLASSW, NULL, WS_CHILD | WS_VISIBLE | TBS_AUTOTICKS, S(5), y, S(190), S(30), hwnd, (HMENU)105, NULL, NULL); y += S(35);
		SendMessage(hSlider, TBM_SETRANGE, TRUE, MAKELPARAM(5, 80)); SendMessage(hSlider, TBM_SETPOS, TRUE, 18);

		hBtns[6] = CreateWindowW(L"BUTTON", L"显示背景网格", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, S(15), y, S(170), S(20), hwnd, (HMENU)104, NULL, NULL); y += S(25);
		CheckDlgButton(hwnd, 104, BST_CHECKED);

		hBtns[7] = CreateWindowW(L"BUTTON", L"清理弹孔 (或按C键)", WS_CHILD | WS_VISIBLE, S(15), y, S(170), S(30), hwnd, (HMENU)107, NULL, NULL); y += S(40);

		hBtns[8] = CreateWindowW(L"STATIC", L"UIAnimation 硬件加速:", WS_CHILD | WS_VISIBLE, S(15), y, S(170), S(15), hwnd, NULL, NULL, NULL); y += S(20);
		hBtns[9] = CreateWindowW(PROGRESS_CLASSW, NULL, WS_CHILD | WS_VISIBLE | PBS_SMOOTH, S(15), y, S(170), S(20), hwnd, (HMENU)108, NULL, NULL);

		UpdateGlobalFont();
		for (auto h : hBtns) SendMessage(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
		SendMessage(hCombo, WM_SETFONT, (WPARAM)g_hFont, TRUE);
		SendMessage(hSlider, WM_SETFONT, (WPARAM)g_hFont, TRUE);

		InitUIAnimation();
		StartProgressPingPongAnimation();
		return 0;
	}

	case WM_UPDATE_PROGRESS: {
		SendDlgItemMessage(hwnd, 108, PBM_SETPOS, (int)(double)wParam, 0); return 0;
	}

	case WM_COMMAND: {
		int id = LOWORD(wParam); int notify = HIWORD(wParam);
		// 层：原来 push(CmdChangeColor/CmdSetGrid/CmdResetCanvas/CmdSetAimStyle)，
		// 现在走层命令队列；处理代码在 HandleDemoCommand 里保持基线原样。
		if (id == 101) PostDemoCommand(WM_APP_DEMO_CHANGE_COLOR, 0);
		if (id == 102) PostDemoCommand(WM_APP_DEMO_CHANGE_COLOR, 1);
		if (id == 103) PostDemoCommand(WM_APP_DEMO_CHANGE_COLOR, 2);
		if (id == 104) PostDemoCommand(WM_APP_DEMO_SET_GRID, IsDlgButtonChecked(hwnd, 104) == BST_CHECKED ? 1 : 0);
		if (id == 107) { PostDemoCommand(WM_APP_DEMO_RESET_CANVAS); SetFocus(g_hCanvas); }
		if (id == 106 && notify == CBN_SELCHANGE) { PostDemoCommand(WM_APP_DEMO_SET_AIM_STYLE, (WPARAM)(int)SendDlgItemMessage(hwnd, 106, CB_GETCURSEL, 0, 0)); SetFocus(g_hCanvas); }
		RequestRedraw(); return 0;
	}
	case WM_HSCROLL: {
		if ((HWND)lParam == GetDlgItem(hwnd, 105)) { PostDemoCommand(WM_APP_DEMO_SET_AIM_RADIUS, PackFloat((float)SendMessage((HWND)lParam, TBM_GETPOS, 0, 0))); RequestRedraw(); }
		return 0;
	}
	case WM_NCHITTEST: {
		POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		ScreenToClient(hwnd, &pt);
		if (pt.y <= g_CaptionHeight.load()) return HTTRANSPARENT;
		break;
	}
	case WM_ERASEBKGND: { HDC hdc = (HDC)wParam; RECT rc; GetClientRect(hwnd, &rc); FillRect(hdc, &rc, (HBRUSH)(COLOR_WINDOW)); return 1; }
	case WM_SETCURSOR: { SetCursor(LoadCursor(NULL, IDC_ARROW)); return TRUE; }
	}
	return DefWindowProc(hwnd, msg, wParam, lParam);
}

// =========================================================
// UI 线程：主窗口回调 (接管 DWM 逻辑)
// =========================================================
// 临时取证探针：只写日志，不改任何窗口行为。
// R16：日志一律走 utils::console 的异步队列（新版 console.hpp 为 MPMC 实现）。
// =========================================================
std::ostream* CaptionProbeStream() {
	static std::ofstream stream = [] {
		const wchar_t* path = _wgetenv(L"FUSION_CAPTION_PROBE");
		if (!path || !*path) {
			return std::ofstream{};
		}
		return std::ofstream(path, std::ios::binary | std::ios::out | std::ios::app);
	}();
	return stream.is_open() ? &stream : nullptr;
}

bool DemoWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& result) {
	static auto init = 0;
	switch (msg) {

	case WM_CREATE: {
		g_dpiScale = GetDpiForWindow(hwnd) / 96.0f;
		g_CaptionHeight.store(compute_standard_caption_height_for_window(hwnd), std::memory_order_relaxed);
		SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
			SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED);
		//SetWindowLongPtr(hwnd, GWL_EXSTYLE, GetWindowLongPtr(hwnd, GWL_EXSTYLE) | WS_EX_TRANSPARENT);
		ExtendFrameIntoClient(hwnd);
		PushTitleBarInfoToGPU(hwnd); // [新增]
		g_MainWindowImeContext = nullptr;
		PAINTSTRUCT ps;
		HDC hdc = BeginPaint(hwnd, &ps);

		RECT rcClient;
		GetClientRect(hwnd, &rcClient);
		result = 0; return true;
	}
	case WM_APP_SET_TEXTINPUT_IME: {
		const bool focusedTextInput = wParam != 0;
		g_TextInputImeFocused = focusedTextInput;
		AppendImeTrace(std::format("WM_APP_SET_TEXTINPUT_IME focused={}", focusedTextInput ? 1 : 0));
		if (focusedTextInput) {
			ImmAssociateContextEx(hwnd, nullptr, IACE_DEFAULT);
			SyncSystemImeCaretFromSharedState(hwnd);
			if (tsf::TextService::Instance().ThreadMgr() && tsf::TextService::Instance().DocMgr()) {
				tsf::TextService::Instance().Focus();
			}
			// 关键修复：主动告知 TSF 选区和布局已全部就绪，微软拼音首键立即接管！
			fusion::platform::NotifyTextServiceSelectionChanged();
			fusion::platform::NotifyTextServiceLayoutChanged();
		}
		else {
			if (HIMC himc = ImmGetContext(hwnd)) {
				ImmNotifyIME(himc, NI_CLOSECANDIDATE, 0, 0);
				ImmReleaseContext(hwnd, himc);
			}
			DestroySystemImeCaret();
			if (tsf::TextService::Instance().ThreadMgr()) tsf::TextService::Instance().Blur();
		}
		result = 0; return true;
	}
	case WM_APP_SYNC_TEXTINPUT_CARET:
		SyncSystemImeCaretFromSharedState(hwnd);
		result = 0; return true;
	case WM_SETFOCUS:
		if (g_TextInputImeFocused && tsf::TextService::Instance().ThreadMgr() && tsf::TextService::Instance().DocMgr()) {
			tsf::TextService::Instance().Focus();
			SyncSystemImeCaretFromSharedState(hwnd);
		}
		result = 0; return true;
	case WM_KILLFOCUS:
		DestroySystemImeCaret();
		if (tsf::TextService::Instance().ThreadMgr()) {
			tsf::TextService::Instance().Blur();
		}
		result = 0; return true;
	case WM_IME_SETCONTEXT:
		// 保留系统 IME 组合窗和候选窗 UI，避免自绘输入框把微软拼音候选列表抑制掉。
		AppendImeTrace(std::format("WM_IME_SETCONTEXT wp={} lp=0x{:X}", static_cast<unsigned long long>(wParam), static_cast<unsigned long long>(lParam)));
		lParam &= ~ISC_SHOWUICOMPOSITIONWINDOW;
		lParam |= ISC_SHOWUIALLCANDIDATEWINDOW;
		//lParam |= ISC_SHOWUICOMPOSITIONWINDOW | ISC_SHOWUIALLCANDIDATEWINDOW;
		result = DefWindowProc(hwnd, msg, wParam, lParam); return true;
	case WM_ERASEBKGND: {
		result = 1; return true;
	}
	case WM_ACTIVATE: {
		ExtendFrameIntoClient(hwnd);
		result = 0; return true;
	}
	case WM_NCLBUTTONDOWN:
	case WM_NCLBUTTONUP: {
		// 只取证：记录系统是否真的把 NC 点击送到窗口过程；返回 false 交给平台/系统。
		if (std::ostream* stream = CaptionProbeStream()) {
			utils::console(*stream, "ncbutton msg=0x{:X} wparam={} pt=({},{})\n",
				static_cast<unsigned>(msg), static_cast<unsigned long long>(wParam),
				GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
		}
		return false;
	}
	case WM_CLOSE: {
		if (std::ostream* stream = CaptionProbeStream()) {
			utils::console(*stream, "wmclose wparam={}\n",
				static_cast<unsigned long long>(wParam));
		}
		return false;
	}
	case WM_NCCALCSIZE: {
		if (wParam == TRUE) {
			NCCALCSIZE_PARAMS* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
			//if (IsZoomed(hwnd))
			{
				UINT dpi = GetDpiForWindow(hwnd);
				int frameX = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
				int frameY = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
				params->rgrc[0].left += frameX;
				params->rgrc[0].right -= frameX;
				//params->rgrc[0].top += frameY;
				params->rgrc[0].bottom -= frameY;

			}

			// [新增] 计算新的客户区宽高
			int newWidth = params->rgrc[0].right - params->rgrc[0].left;
			int newHeight = params->rgrc[0].bottom - params->rgrc[0].top;

			// 层：ResizeBuffers/Present 由 platform/ui_window.hpp 的渲染线程做，
			// 但必须像基线那样等它把新尺寸的第一帧 Present 完成再返回，否则
			// 窗口已经变大、新帧还没上屏，中间会露出重定向表面 = 缩放闪烁。
			static int s_lastWidth = 0, s_lastHeight = 0;
			if (newWidth > 0 && newHeight > 0 && (newWidth != s_lastWidth || newHeight != s_lastHeight)) {
				s_lastWidth = newWidth;
				s_lastHeight = newHeight;

				PushTitleBarInfoToGPU(hwnd);
				// 防闪靠"新表面画完才 Commit"（ResizeSwapChain → BuildLayers(state,false)）。
				// 这里只等到**至多一帧**：既保证常见情况下新帧已上屏，又不会像基线那样
				// 用 1500ms 超时把 ResizeBuffers + 重建表面的成本整段压到 UI 线程上
				// （那正是"拖动时偶尔卡一下"的来源）。
				const LONG resizeSignal = uiwin::UiWindowLoop::Instance().CaptureResizeSignal();
				uiwin::FrameCommand resizeCommand;
				resizeCommand.kind = uiwin::FrameCommand::Kind::Resize;
				resizeCommand.width = newWidth;
				resizeCommand.height = newHeight;
				uiwin::UiWindowLoop::Instance().PostCommand(std::move(resizeCommand));
				if (uiwin::UiWindowLoop::Instance().Running()) {
					uiwin::UiWindowLoop::Instance().WaitResizeDone(resizeSignal, 16);
				}
			}

			result = 0;
			return true;
		}
		return false;
	}

	case WM_NCHITTEST: {
		LRESULT hit;
		if (DwmDefWindowProc(hwnd, msg, wParam, lParam, &hit)) {
			if (std::ostream* stream = CaptionProbeStream()) {
				utils::console(*stream, "dwm hit={} pt=({},{})\n",
					static_cast<long long>(hit), GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
			}
			result = hit; return true;
		}

		RECT windowRect{};
		GetWindowRect(hwnd, &windowRect);
		POINT screenPt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		if (!IsZoomed(hwnd))
		{
			const int resizeBorder = GetSystemMetricsForDpi(SM_CXSIZEFRAME, GetDpiForWindow(hwnd)) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, GetDpiForWindow(hwnd));

			if (screenPt.y < windowRect.top + resizeBorder && screenPt.x < windowRect.left + resizeBorder) { result = HTTOPLEFT; return true; }
			if (screenPt.y < windowRect.top + resizeBorder && screenPt.x >= windowRect.right - resizeBorder) { result = HTTOPRIGHT; return true; }
			if (screenPt.y >= windowRect.bottom - resizeBorder && screenPt.x < windowRect.left + resizeBorder) { result = HTBOTTOMLEFT; return true; }
			if (screenPt.y >= windowRect.bottom - resizeBorder && screenPt.x >= windowRect.right - resizeBorder) { result = HTBOTTOMRIGHT; return true; }
			if (screenPt.y < windowRect.top + resizeBorder) { result = HTTOP; return true; }
			if (screenPt.y >= windowRect.bottom - resizeBorder) { result = HTBOTTOM; return true; }
			if (screenPt.x < windowRect.left + resizeBorder) { result = HTLEFT; return true; }
			if (screenPt.x >= windowRect.right - resizeBorder) { result = HTRIGHT; return true; }
		}

		POINT clientPt = screenPt;
		ScreenToClient(hwnd, &clientPt);
		RECT buttonRect = GetCaptionButtonBounds(hwnd);
		if (!IsRectEmpty(&buttonRect) && PtInRect(&buttonRect, clientPt)) {
			int buttonWidth = max((buttonRect.right - buttonRect.left) / 3, 1);
			int buttonIndex = min(2, max(0, (clientPt.x - buttonRect.left) / buttonWidth));
			LRESULT buttonHit = buttonIndex == 0 ? HTMINBUTTON : (buttonIndex == 1 ? HTMAXBUTTON : HTCLOSE);
			if (std::ostream* stream = CaptionProbeStream()) {
				utils::console(*stream, "nchittest idx={} hit={} pt=({},{})\n",
					buttonIndex, static_cast<long long>(buttonHit), screenPt.x, screenPt.y);
			}
			result = buttonHit; return true;
		}
		if (IsInMenuBarBand(clientPt)) {
			result = HTCLIENT; return true;
		}
		if (IsInDraggableCaptionBand(clientPt)) {
			result = HTCAPTION; return true;
		}
		result = HTCLIENT; return true;
	}

	case WM_DPICHANGED: {
		g_dpiScale = HIWORD(wParam) / 96.0f;
		g_CaptionHeight.store(compute_standard_caption_height_for_window(hwnd), std::memory_order_relaxed);
		UpdateGlobalFont(); // 刷新字体大小
		PushTitleBarInfoToGPU(hwnd); // [新增]
		RECT* const prcNewWindow = (RECT*)lParam;
		SetWindowPos(hwnd, NULL, prcNewWindow->left, prcNewWindow->top, prcNewWindow->right - prcNewWindow->left, prcNewWindow->bottom - prcNewWindow->top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
		ExtendFrameIntoClient(hwnd);
		result = 0; return true;
	}
	case WM_COMMAND: {
		if (LOWORD(wParam) == 3004 || LOWORD(wParam) == 2001) { PostDemoCommand(WM_APP_DEMO_RESET_CANVAS); RequestRedraw(); }
		if (LOWORD(wParam) == 2002) { DestroyWindow(hwnd); }
		result = 0; return true;
	}
	case WM_MOUSEMOVE: {
		if (!g_bMouseInCanvas.load(std::memory_order_relaxed)) {
			TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 }; TrackMouseEvent(&tme);
			g_bMouseInCanvas.store(true, std::memory_order_relaxed);
		}

		int y = GET_Y_LPARAM(lParam); int x = GET_X_LPARAM(lParam); POINT pt = { x, y };
		bool shouldShowMenu = g_IsMenuPopupActive.load() || IsInCustomCaptionBand(pt);
		if (shouldShowMenu != g_MenuVisibleState) {
			g_MenuVisibleState = shouldShowMenu;
			PlayAnimation(g_VarMenuAlpha, shouldShowMenu ? 1.0 : 0.0, 0.2);
		}
		int hoverIdx = (shouldShowMenu && IsInMenuBarBand(pt)) ? GetMenuIndexFromLogicalX((float)x / g_dpiScale) : -1;
		if (hoverIdx != g_HoveredMenuIndex) {
			if (g_HoveredMenuIndex != -1) PlayAnimation(g_VarHoverAlpha[g_HoveredMenuIndex], 0.0, 0.15);
			if (hoverIdx != -1) PlayAnimation(g_VarHoverAlpha[hoverIdx], 1.0, 0.15);
			g_HoveredMenuIndex = hoverIdx;
		}

		if (g_IsCaptionPressActive && (wParam & MK_LBUTTON) && IsInCustomCaptionBand(g_CaptionPressPoint)) {
			int dragX = GetSystemMetrics(SM_CXDRAG);
			int dragY = GetSystemMetrics(SM_CYDRAG);
			if (abs(x - g_CaptionPressPoint.x) >= dragX || abs(y - g_CaptionPressPoint.y) >= dragY) {
				g_IsCaptionDragStarted = true;
				g_IsCaptionPressActive = false;
				g_PressedMenuIndex = -1;
				ReleaseCapture();
				if (g_MenuVisibleState) {
					g_MenuVisibleState = false;
					PlayAnimation(g_VarMenuAlpha, 0.0, 0.2);
				}
				POINT screenPt = pt; ClientToScreen(hwnd, &screenPt);
				SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(screenPt.x, screenPt.y)); result = 0; return true;
			}
		}

		uint64_t packed = ((uint64_t)y << 32) | (uint64_t)(uint32_t)x;
		g_LastMousePosPacked.store(packed, std::memory_order_relaxed);
		PostWin32Message(hwnd, msg, wParam, lParam);
		RequestRedraw();
		result = 0; return true;
	}
	case WM_MOUSELEAVE: {
		POINT currMousePt;
		GetCursorPos(&currMousePt);          // 获取鼠标屏幕坐标
		ScreenToClient(hwnd, &currMousePt);  // 转为窗口客户区坐标
		g_bMouseInCanvas.store(false, std::memory_order_relaxed);
		if (!IsInMenuBarBand(currMousePt) && g_MenuVisibleState && !g_IsMenuPopupActive.load()) {
			g_MenuVisibleState = false;
			g_PressedMenuIndexForRender.store(-1, std::memory_order_release);
			PlayAnimation(g_VarMenuAlpha, 0.0, 0.2);
		}
		if (g_HoveredMenuIndex != -1) {
			PlayAnimation(g_VarHoverAlpha[g_HoveredMenuIndex], 0.0, 0.15);
			g_HoveredMenuIndex = -1;
		}
		RequestRedraw(); result = 0; return true;
	}
	case WM_LBUTTONDOWN: {
		int y = GET_Y_LPARAM(lParam); int x = GET_X_LPARAM(lParam);
		POINT pt = { x, y };
		PostWin32Message(hwnd, msg, wParam, lParam);
		SetFocus(hwnd);
		if (IsInCustomCaptionBand(pt)) {
			SetCapture(hwnd);
			g_CaptionPressPoint = pt;
			g_IsCaptionPressActive = true;
			g_IsCaptionDragStarted = false;
			g_PressedMenuIndex = IsInMenuBarBand(pt) ? GetMenuIndexFromLogicalX((float)x / g_dpiScale) : -1;
			RequestRedraw();
			result = 0; return true;
		}
		if (x > GetPanelWidth() && !g_ImGuiWantCaptureMouse.load(std::memory_order_relaxed)) {
			if (y > g_CaptionHeight.load()) {
				PostDemoCommand(WM_APP_DEMO_ADD_HITMARK, PackFloat((float)x / g_dpiScale), (LPARAM)PackFloat((float)y / g_dpiScale));
			}
		}
		RequestRedraw();
		result = 0; return true;
	}
	case WM_LBUTTONUP: {
		int y = GET_Y_LPARAM(lParam); int x = GET_X_LPARAM(lParam);
		POINT pt = { x, y };
		PostWin32Message(hwnd, msg, wParam, lParam);
		if (GetCapture() == hwnd) {
			ReleaseCapture();
		}
		if (g_IsCaptionPressActive && !g_IsCaptionDragStarted) {
			int releasedMenuIndex = IsInMenuBarBand(pt) ? GetMenuIndexFromLogicalX((float)x / g_dpiScale) : -1;
			if (g_PressedMenuIndex != -1 && g_PressedMenuIndex == releasedMenuIndex) {
				g_IsCaptionPressActive = false;
				g_PressedMenuIndex = -1;
				g_PressedMenuIndexForRender.store(releasedMenuIndex, std::memory_order_release);
				ShowCustomWin32Menu(hwnd, releasedMenuIndex);
				result = 0; return true;
			}
		}
		g_IsCaptionPressActive = false;
		g_IsCaptionDragStarted = false;
		g_PressedMenuIndex = -1;
		result = 0; return true;
	}
	case WM_RBUTTONDOWN:
	case WM_RBUTTONUP:
	case WM_MOUSEWHEEL:
	case WM_CHAR: {
		if (g_TextInputImeFocused) {
			AppendImeTrace(std::format("WM_CHAR ch=0x{:X}", static_cast<unsigned>(wParam)));
		}
		PostWin32Message(hwnd, msg, wParam, lParam);
		RequestRedraw();
		result = 0; return true;
	}
	case WM_IME_NOTIFY:
	case WM_IME_STARTCOMPOSITION:
	case WM_IME_COMPOSITION:
	case WM_IME_ENDCOMPOSITION: {
		AppendImeTrace(std::format("IME-msg msg=0x{:X} wp=0x{:X} lp=0x{:X}", static_cast<unsigned>(msg), static_cast<unsigned long long>(wParam), static_cast<unsigned long long>(lParam)));
		PostWin32Message(hwnd, msg, wParam, lParam);
		RequestRedraw();
		result = DefWindowProcW(hwnd, msg, wParam, lParam); return true;
	}
	case WM_APP_SYNC_TEXTSTORE_STATE: {
		PostWin32Message(hwnd, msg, wParam, lParam);
		RequestRedraw();
		result = 0; return true;
	}
	case WM_KEYUP:
	case WM_SYSKEYUP: {
		if (wParam == VK_CONTROL) {
			g_InjectedCtrlDown.store(false, std::memory_order_relaxed);
			if (g_TextInputImeFocused) {
				result = DefWindowProcW(hwnd, msg, wParam, lParam); return true;
			}
			result = 0; return true;
		}
		if (wParam == VK_SHIFT) {
			g_InjectedShiftDown.store(false, std::memory_order_relaxed);
			if (g_TextInputImeFocused) {
				result = DefWindowProcW(hwnd, msg, wParam, lParam); return true;
			}
			result = 0; return true;
		}
		if (wParam == VK_MENU) {
			g_InjectedAltDown.store(false, std::memory_order_relaxed);
			if (g_TextInputImeFocused) {
				result = DefWindowProcW(hwnd, msg, wParam, lParam); return true;
			}
			result = 0; return true;
		}
		return false;
	}
	case WM_SYSKEYDOWN: {
		if (wParam == VK_MENU) {
			g_InjectedAltDown.store(true, std::memory_order_relaxed);
			if (g_TextInputImeFocused) {
				result = DefWindowProcW(hwnd, msg, wParam, lParam); return true;
			}
			result = 0; return true;
		}
		if (wParam == 'F') { ShowCustomWin32Menu(hwnd, 0); result = 0; return true; }
		if (wParam == 'E') { ShowCustomWin32Menu(hwnd, 1); result = 0; return true; }
		if (wParam == 'V') { ShowCustomWin32Menu(hwnd, 2); result = 0; return true; }
		if (wParam == 'H') { ShowCustomWin32Menu(hwnd, 3); result = 0; return true; }
		return false;
	}
	case WM_APP + 0x51: {
		// 测试专用：模拟一次 TSF 合成（逐段拼音 → 上屏）。没有输入法的机器上，
		// 只有靠它才能覆盖「合成只留一条撤销记录」。仅在设置 FUSION_UI_TEST_DUMP 时可用。
		wchar_t probePath[MAX_PATH] = {};
		if (GetEnvironmentVariableW(L"FUSION_UI_TEST_DUMP", probePath, MAX_PATH) == 0) {
			result = 0; return true;
		}
		if (tsf::TextService::Instance().Store()) {
			tsf::TextService::Instance().Store()->SimulateComposition();
		}
		result = 0; return true;
	}
	case WM_APP_SELFTEST_TSF_COMPOSITION: {
		// 测试专用：核对合成状态机。和 0x51 一样，只有设置了探针环境变量才可用。
		wchar_t probePath[MAX_PATH] = {};
		if (GetEnvironmentVariableW(L"FUSION_UI_TEST_DUMP", probePath, MAX_PATH) == 0) {
			result = 0; return true;
		}
		if (tsf::TextService::Instance().Store()) {
			tsf::TextService::Instance().Store()->SelftestCompositionState();
		}
		result = 0; return true;
	}
	case WM_KEYDOWN: {
		if (wParam == VK_CONTROL) {
			g_InjectedCtrlDown.store(true, std::memory_order_relaxed);
			if (g_TextInputImeFocused) {
				result = DefWindowProcW(hwnd, msg, wParam, lParam); return true;
			}
			result = 0; return true;
		}
		if (wParam == VK_SHIFT) {
			g_InjectedShiftDown.store(true, std::memory_order_relaxed);
			if (g_TextInputImeFocused) {
				result = DefWindowProcW(hwnd, msg, wParam, lParam); return true;
			}
			result = 0; return true;
		}
		if (wParam == VK_MENU) {
			g_InjectedAltDown.store(true, std::memory_order_relaxed);
			if (g_TextInputImeFocused) {
				result = DefWindowProcW(hwnd, msg, wParam, lParam); return true;
			}
			result = 0; return true;
		}
		const bool ctrlDown = ((GetKeyState(VK_CONTROL) & 0x8000) != 0) || g_InjectedCtrlDown.load(std::memory_order_relaxed);
		const bool shiftDown = ((GetKeyState(VK_SHIFT) & 0x8000) != 0) || g_InjectedShiftDown.load(std::memory_order_relaxed);
		const bool altDown = ((GetKeyState(VK_MENU) & 0x8000) != 0) || g_InjectedAltDown.load(std::memory_order_relaxed);
		if (g_TextInputImeFocused) {
			AppendImeTrace(std::format("WM_KEYDOWN vk=0x{:X} ctrl={} shift={} alt={}", static_cast<unsigned>(wParam), ctrlDown ? 1 : 0, shiftDown ? 1 : 0, altDown ? 1 : 0));
		}
		if (g_TextInputImeFocused && ctrlDown && !shiftDown && !altDown && wParam == VK_SPACE) {
			result = DefWindowProcW(hwnd, msg, wParam, lParam); return true;
		}
		if ((wParam == 'C' || wParam == 'c') && !ctrlDown) { PostDemoCommand(WM_APP_DEMO_RESET_CANVAS); RequestRedraw(); result = 0; return true; }
		PostDemoCommand(WM_APP_DEMO_KEYDOWN, wParam, (ctrlDown ? 1 : 0) | (shiftDown ? 2 : 0) | (altDown ? 4 : 0));
		RequestRedraw();
		if (g_TextInputImeFocused) {
			result = DefWindowProcW(hwnd, msg, wParam, lParam); return true;
		}
		result = 0; return true;
	}
	case WM_APP_REFRESH_CAPTION_FRAME: {
		// 新尺寸的首帧已经上屏，这时清零 + 重设扩展帧，DWM 才会按新几何重算。
		ResetAndExtendFrameIntoClient(hwnd);
		result = 0;
		return true;
	}
	case WM_SIZE: {
		int width = max(LOWORD(lParam), 1); int height = max(HIWORD(lParam), 1);
		ExtendFrameIntoClient(hwnd);
		// 缩放（尤其拖顶边）后 DWM 会沿用旧玻璃区域，caption 三键整块消失。
		// 在 WM_SIZE 里立刻改边距没用——此时新尺寸的首帧还没 Present。
		// 挂起一次标志，等 onAfterPresent（新帧已上屏）再让 DWM 重算。
		g_captionFrameRefreshPending.store(true, std::memory_order_relaxed);
		if (g_hPanel) {
			int panelW = min(GetPanelWidth(), width);
			SetWindowPos(g_hPanel, HWND_TOP, 0, 0, panelW, height, SWP_SHOWWINDOW);
		}
		// 层：交回层的 WM_SIZE（它会发 Resize 命令），不要在这里吃掉。
		return false;
	}
	case WM_SETCURSOR: {
		if (LOWORD(lParam) == HTCLIENT) {
			POINT pt; GetCursorPos(&pt); ScreenToClient(hwnd, &pt);
			const RECT uiRect{
				g_UiVisualLeft.load(std::memory_order_relaxed),
				g_UiVisualTop.load(std::memory_order_relaxed),
				g_UiVisualRight.load(std::memory_order_relaxed),
				g_UiVisualBottom.load(std::memory_order_relaxed)
			};
			if (PtInRect(&uiRect, pt)) {
				switch (static_cast<UiCursorState>(g_UiCursorState.load(std::memory_order_relaxed))) {
				case UiCursorState::Hand:
					SetCursor(LoadCursor(NULL, IDC_HAND));
					result = TRUE; return true;
				case UiCursorState::IBeam:
					SetCursor(LoadCursor(NULL, IDC_IBEAM));
					result = TRUE; return true;
				case UiCursorState::Arrow:
				default:
					SetCursor(LoadCursor(NULL, IDC_ARROW));
					result = TRUE; return true;
				}
			}
			if (pt.x > GetPanelWidth() && pt.y > g_CaptionHeight.load() && !g_ImGuiWantCaptureMouse.load(std::memory_order_relaxed)) {
				SetCursor(NULL); result = TRUE; return true;
			}
			SetCursor(LoadCursor(NULL, IDC_ARROW)); result = TRUE; return true;
		}
		return false;
	}
	case WM_DESTROY: {
		if (std::ostream* stream = CaptionProbeStream()) {
			utils::console(*stream, "demo destroy enter\n");
		}
		g_TextInputImeFocused = false;
		DestroySystemImeCaret();
		g_MainWindowImeContext = nullptr;
		ShutDownTextService();
		if (std::ostream* stream = CaptionProbeStream()) {
			utils::console(*stream, "demo destroy after tsf\n");
		}
		// 层：原来的 CmdExit / g_isRunning / PostQuitMessage 由 RunUiWindow 的
		// WM_DESTROY 分支（Quit + join + PostQuitMessage）承担。
		return false;
	}
	case WM_PAINT: {
		// 兼容性关键，不是随手刷黑：左侧是经典 Win32 子控件，必须保留重定向
		// 表面；顶层又用 DWM 扩展帧自绘 caption。DWM 的最小化/最大化/关闭三键
		// 是透明合成，caption 带下面必须有一层不透明黑底才可见。这里只刷首帧是
		// 故意的——这块底是静态的，上面的 DComp 内容在 caption 带是透明的。
		// 但窗口类不能带 CS_HREDRAW/CS_VREDRAW，平台 WM_PAINT 也不能把这块
		// 标脏后只 ValidateRect 不重绘，否则 resize 后三键会整块消失。
		// 详见 docs/PERF_PITFALLS.md 第十八条；移植视角的完整说明（三条腿为什么
		// 缺一不可、基线对应哪几行）见 docs/PORTING.md 第 11 节。
		static bool s_isFirstPaint = true;
		if (s_isFirstPaint) {
			PAINTSTRUCT ps;
			HDC hdc = BeginPaint(hwnd, &ps);
			RECT rcClient;
			GetClientRect(hwnd, &rcClient);

			// 1. 刷顶部黑区（给 DWM 解锁透明按钮）
			RECT rcCaption = rcClient;
			rcCaption.bottom = g_CaptionHeight.load(std::memory_order_relaxed);
			FillRect(hdc, &rcCaption, (HBRUSH)GetStockObject(BLACK_BRUSH));

			// 标记已完成，以后系统再发 WM_PAINT，直接空过！
			s_isFirstPaint = false;
			EndPaint(hwnd, &ps);
		}
		// 层：交给层做 ValidateRect + RequestRedraw。
		return false;
	}
	}
	return false;
}

// =========================================================
// 9. 层：命令处理（基线 HandleCommand 的 if constexpr 分支原样搬到这里）
// =========================================================
void HandleDemoCommand(const uiwin::FrameCommand& command) {
	if (command.kind != uiwin::FrameCommand::Kind::Win32Message) {
		return;
	}
	if (command.msg == WM_APP_DEMO_WIN32) {
		const UINT msg = static_cast<UINT>(command.width);
		// 同步消息即将被消费，先放开去重标志，避免本轮处理期间产生的新通知被吞掉。
		if (msg == WM_APP_SYNC_TEXTSTORE_STATE && tsf::TextService::Instance().Store()) {
			tsf::TextService::Instance().Store()->MarkSyncConsumed();
		}
		if (g_guiBridge) {
			g_guiBridge->HandleWin32Message(command.hwnd, msg, command.wParam, command.lParam);
		}
		if (g_Renderer.uiHost) {
			g_Renderer.uiHost->HandleWin32Message(command.hwnd, msg, command.wParam, command.lParam);
		}
		return;
	}

	switch (command.msg) {
	case WM_APP_DEMO_CHANGE_COLOR: {
		const int index = static_cast<int>(command.wParam);
		if (index == 0) g_Renderer.brushAim->SetColor(D2D1::ColorF(0.0f, 1.0f, 0.5f));
		else if (index == 1) g_Renderer.brushAim->SetColor(D2D1::ColorF(1.0f, 0.2f, 0.2f));
		else if (index == 2) g_Renderer.brushAim->SetColor(D2D1::ColorF(0.2f, 0.5f, 1.0f));
		break;
	}
	case WM_APP_DEMO_SET_GRID:
		g_Renderer.showGrid = command.wParam != 0;
		break;
	case WM_APP_DEMO_SET_AIM_RADIUS:
		g_Renderer.aimRadius = UnpackFloat(command.wParam);
		break;
	case WM_APP_DEMO_SET_AIM_STYLE:
		g_Renderer.aimStyle = static_cast<int>(command.wParam);
		break;
	case WM_APP_DEMO_ADD_HITMARK:
		g_Renderer.hitMarks.push_back({ UnpackFloat(command.wParam), UnpackFloat(static_cast<WPARAM>(command.lParam)) });
		break;
	case WM_APP_DEMO_RESET_CANVAS:
		g_Renderer.hitMarks.clear();
		break;
	case WM_APP_DEMO_KEYDOWN: {
		const WPARAM key = command.wParam;
		const bool ctrl = (command.lParam & 1) != 0;
		const bool shift = (command.lParam & 2) != 0;
		const bool alt = (command.lParam & 4) != 0;
		const bool consumedByUi = g_Renderer.uiHost && g_Renderer.uiHost->HandleKeyDown(key, fusion::ui::KeyModifiers{ ctrl, shift, alt });
		if (consumedByUi) {
			return;
		}
		if ((key == 'C' || key == 'c') && !ctrl) g_Renderer.hitMarks.clear();
		if (key == VK_SPACE) {
			POINT pt; GetCursorPos(&pt); ScreenToClient(g_hCanvas, &pt);
			if (pt.x > (int)(200 * g_dpiScale)) g_Renderer.hitMarks.push_back({ (float)pt.x / g_dpiScale, (float)pt.y / g_dpiScale });
		}
		break;
	}
	case WM_APP_DEMO_UPDATE_ANIM:
		g_Renderer.ApplyAnimation();
		break;
	case WM_APP_DEMO_UPDATE_TITLEBAR:
		g_Renderer.ApplyTitleBarUpdate();
		break;
	default:
		return;
	}
	RequestRedraw();
}

// =========================================================
// 10. 层：R15 统计出口（demo_r15_stats.ps1 读这一行）
// =========================================================
std::ostream* DemoStatsStream() {
	static std::ofstream stream = [] {
		const char* path = std::getenv("FUSION_DEMO_STATS_LOG");
		if (!path) {
			return std::ofstream{};
		}
		return std::ofstream(path, std::ios::binary | std::ios::trunc);
	}();
	return stream.is_open() ? &stream : nullptr;
}

void LogFrameDrawStats() {
	auto& state = uiwin::detail::State();
	if (!state.host) {
		return;
	}
	const auto& host = *state.host;
	RECT client{};
	GetClientRect(state.hwnd, &client);
	const UINT dpi = GetDpiForWindow(state.hwnd);
	const int clientWidth = static_cast<int>(client.right - client.left);
	const int clientHeight = static_cast<int>(client.bottom - client.top);
	const utils::log_format line =
		"demo: draw firstMs={:.2f} firstCpuMs={:.2f} peakCpuMs={:.2f} wallPeakMs={:.2f} lastCpuMs={:.2f} budgetMs={:.2f} over={} lastOverMs={:.2f} overFrame={} dpi={} client={}x{}\n";
	const double budget = fusion::ui::UiHost::kFrameDrawBudgetMs;
	utils::console(line,
		host.FirstFrameDrawMs(), host.FirstFrameCpuMs(), host.MaxFrameDrawMs(), host.MaxFrameWallMs(),
		host.LastFrameCpuMs(), budget, host.OverBudgetFrameCount(), host.LastOverBudgetMs(),
		host.LastOverBudgetFrameIndex(), dpi, clientWidth, clientHeight);
	if (std::ostream* stream = DemoStatsStream()) {
		utils::console(*stream, line,
			host.FirstFrameDrawMs(), host.FirstFrameCpuMs(), host.MaxFrameDrawMs(), host.MaxFrameWallMs(),
			host.LastFrameCpuMs(), budget, host.OverBudgetFrameCount(), host.LastOverBudgetMs(),
			host.LastOverBudgetFrameIndex(), dpi, clientWidth, clientHeight);
	}
}

// =========================================================
// 11. 组装层的 hooks：三层绘制 + 窗口过程 + 业务命令
// =========================================================
uiwin::UiWindowHooks BuildHooks() {
	uiwin::UiWindowHooks hooks;

	hooks.buildHost = [](fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks) -> std::unique_ptr<fusion::ui::UiHost> {
		(void)callbacks;
		// 层：基线 InitializeThread 的亲和性/AVRT 在层起的渲染线程里执行。
		InitializeRenderThread();
		g_Renderer.Initialize(graphics.d2dContext.Get(), graphics.dwriteFactory.Get());

		g_guiBridge = std::make_unique<ImGuiBridgeImpl>();
		g_guiBridge->Init(g_hCanvas, nullptr, nullptr);

		auto uiHost = std::make_unique<fusion::ui::DefaultUiHost>(graphics, g_Renderer.CreateUiCallbacks());
		// TSF 的插入符位置接到本宿主实例上：多窗口时不再共用一份全局状态。
		g_pUiHost = uiHost.get();
		g_Renderer.uiHost = uiHost.get();
		fusion::platform::AttachTextServiceHost(uiHost.get());
		if (uiHost) {
			uiHost->SetTextInputFocusChangedCallback([](ui_detail::TextInput* ti) {
				if (tsf::TextService::Instance().Store()) {
					tsf::TextService::Instance().Store()->BindTextInput(ti);
				}
			});
		}
		utils::console("ui host created\n");
		return uiHost;
	};

	hooks.onCreated = [](HWND hwnd) {
		// 层：基线 main() 里 g_hMainWindow = CreateWindow(...); g_hCanvas = g_hMainWindow;
		// 不再建画布子窗口。
		g_hMainWindow = hwnd;
		g_hCanvas = hwnd;

		// 基线窗口是 960x600 物理像素（逻辑值按系统 DPI 预乘）；层按客户区建窗，
		// 这里把外框尺寸恢复成基线值。
		HDC screenDC = GetDC(NULL);
		const int sysDpi = GetDeviceCaps(screenDC, LOGPIXELSX);
		ReleaseDC(NULL, screenDC);
		const int initW = 960 * sysDpi / 96;
		const int initH = 600 * sysDpi / 96;
		SetWindowPos(hwnd, NULL, 0, 0, initW, initH, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);

		RECT client{};
		GetClientRect(hwnd, &client);
		const int initialPanelWidth = min(GetPanelWidth(), static_cast<int>((std::max)(client.right, 1L)));
		const int initialPanelHeight = static_cast<int>((std::max)(client.bottom, 1L));
		// 层：左侧原生控件面板，唯一的子窗口；WS_CLIPCHILDREN 由层加。
		g_hPanel = CreateWindowExW(0, L"PanelClass", NULL,
			WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
			0, 0, initialPanelWidth, initialPanelHeight,
			hwnd, NULL, GetModuleHandleW(nullptr), NULL);

		// WM_CREATE 里调过一次，但那时 g_hMainWindow 还没赋值、caption bounds 也
		// 还没稳定；这里在基线全局就位、窗口尺寸恢复成 960x600 后再补一次，
		// 保证标题栏文字/图标/三键边界用的是最终窗口几何。
		PushTitleBarInfoToGPU(hwnd);
	};

	hooks.windowProc = [](HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT& result) -> bool {
		return DemoWindowProc(hwnd, msg, wParam, lParam, result);
	};

	// DComp 目标就是顶层窗口（基线 g_hCanvas == g_hMainWindow）。
	hooks.compositionTarget = [](HWND) -> HWND { return nullptr; };

	hooks.hostViewport = []() -> D2D1_RECT_F {
		auto& state = uiwin::detail::State();
		RECT client{};
		GetClientRect(state.hwnd, &client);
		const float scale = g_dpiScale > 0.0f ? g_dpiScale : (state.dpiScale > 0.0f ? state.dpiScale : 1.0f);
		const float logicalWidth = static_cast<float>((std::max)(client.right, 1L)) / scale;
		const float logicalHeight = static_cast<float>((std::max)(client.bottom, 1L)) / scale;
		const float panelLogicalW = static_cast<float>(GetPanelWidth()) / scale;
		const float captionHeightLogical = static_cast<float>(g_CaptionHeight.load(std::memory_order_relaxed)) / scale;
		return D2D1::RectF(panelLogicalW, captionHeightLogical, logicalWidth, logicalHeight);
	};

	hooks.onCommand = [](const uiwin::FrameCommand& command) { HandleDemoCommand(command); };

	hooks.onAfterPresent = [] {
		if (g_captionFrameRefreshPending.exchange(false, std::memory_order_relaxed)) {
			PostMessageW(uiwin::detail::State().hwnd, WM_APP_REFRESH_CAPTION_FRAME, 0, 0);
		}
		auto& state = uiwin::detail::State();
		if (!state.host) {
			return;
		}
		const auto uiBounds = state.host->VisibleUiBounds();
		g_UiVisualLeft.store(static_cast<int>(uiBounds.left * g_dpiScale), std::memory_order_relaxed);
		g_UiVisualTop.store(static_cast<int>(uiBounds.top * g_dpiScale), std::memory_order_relaxed);
		g_UiVisualRight.store(static_cast<int>(uiBounds.right * g_dpiScale), std::memory_order_relaxed);
		g_UiVisualBottom.store(static_cast<int>(uiBounds.bottom * g_dpiScale), std::memory_order_relaxed);
		switch (state.host->CurrentCursor()) {
		case fusion::ui::CursorKind::Hand:
			g_UiCursorState.store(static_cast<int>(UiCursorState::Hand), std::memory_order_relaxed);
			break;
		case fusion::ui::CursorKind::IBeam:
			g_UiCursorState.store(static_cast<int>(UiCursorState::IBeam), std::memory_order_relaxed);
			break;
		case fusion::ui::CursorKind::Arrow:
			g_UiCursorState.store(static_cast<int>(UiCursorState::Arrow), std::memory_order_relaxed);
			break;
		default:
			g_UiCursorState.store(static_cast<int>(UiCursorState::CanvasHidden), std::memory_order_relaxed);
			break;
		}
	};

	hooks.onShutdown = [] {
		LogFrameDrawStats();
		if (g_avrtHandle) {
			AvRevertMmThreadCharacteristics(g_avrtHandle);
			g_avrtHandle = nullptr;
		}
		if (g_guiBridge) {
			g_guiBridge->Shutdown();
			g_guiBridge.reset();
		}
		g_Renderer.cachedIconBitmap.Reset();
	};

	return hooks;
}

// 主程序入口
int main() {

#define USE_CONSOLE
#ifdef USE_CONSOLE
	struct Console_Res {
		FILE* stream;

		Console_Res() {
			AllocConsole();
			// 控制台只收日志，不该让人看见任何动作。
			// SW_MINIMIZE / SW_SHOWMINNOACTIVE 都是"先显示再收起"，会看到窗口一闪一收；
			// 这里用 SetWindowPlacement 把状态直接置为"最小化且不激活"，不触发显示动画。
			// 需要看控制台时设 FUSION_CONSOLE=1。
			wchar_t visibleFlag[8] = {};
			const DWORD flagLen = GetEnvironmentVariableW(L"FUSION_CONSOLE", visibleFlag, 8);
			const bool keepConsoleVisible = flagLen > 0 && (visibleFlag[0] == L'1' || visibleFlag[0] == L'y' || visibleFlag[0] == L'Y');
			if (!keepConsoleVisible) {
				if (HWND consoleWindow = GetConsoleWindow()) {
					// 静默最小化：SetWindowPlacement 只写窗口位置状态，不走 ShowWindow 的
					// "显示 -> 播最小化动画 -> 收起" 那一套，所以看不到动作，窗口也仍在任务栏可找。
					WINDOWPLACEMENT placement{};
					placement.length = sizeof(WINDOWPLACEMENT);
					if (GetWindowPlacement(consoleWindow, &placement)) {
						placement.showCmd = SW_SHOWMINNOACTIVE;
						SetWindowPlacement(consoleWindow, &placement);
					}
				}
			}
			freopen_s(&stream, "CONOUT$", "w+t", stdout);
			freopen_s(&stream, "CONIN$", "r+t", stdin);
		}

		~Console_Res() {
			FreeConsole();
			// 走异步队列：这是进程退出路径，同步写 stdout 会阻塞收尾。
			utils::console("cancel console\n");
		}
	} console_res;
#endif
	utils::set_log_color_cout("");
	utils::set_log_color_cerr("");
	utils::set_log_source_location(true);


	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	INITCOMMONCONTROLSEX icex = { sizeof(INITCOMMONCONTROLSEX), ICC_WIN95_CLASSES | ICC_STANDARD_CLASSES }; InitCommonControlsEx(&icex);

	// 【首次初始化排版】：先算出物理文字宽度
	CalculateMenuWidths();

	HINSTANCE hInstance = GetModuleHandle(NULL);
	WNDCLASSW wcPanel = { 0 }; wcPanel.lpfnWndProc = PanelWndProc; wcPanel.hInstance = hInstance; wcPanel.hbrBackground = NULL; wcPanel.lpszClassName = L"PanelClass"; RegisterClassW(&wcPanel);

	uiwin::UiWindowConfig config;
	config.title = L"Modern C++20 Win32 究极大满贯";
	config.className = L"MainClass";
	config.logicalWidth = 960;
	config.logicalHeight = 600;
	config.resizable = true;
	config.startMaximized = false;
	config.customCaption = false;
	config.clearColor = D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f);
	// 层：demo 里放原生 Win32 子控件，必须保留 DWM 重定向位图。
	config.noRedirectionBitmap = false;
	// 层：TSF/IME 由 demo 按基线自己管，见本文件 WM_APP_SET_TEXTINPUT_IME /
	// WM_SETFOCUS / WM_KILLFOCUS / WM_DESTROY 与 InitUIAnimation 里的 InitTextService。
	config.manageTextService = false;

	// 层：三层结构与基线 DComp 视觉树一一对应（自底向上）。
	uiwin::UiWindowLayer canvasLayer;
	canvasLayer.surface = uiwin::UiWindowLayer::Surface::SwapChain;
	canvasLayer.role = uiwin::UiWindowLayer::Role::App;
	canvasLayer.draw = [](ID2D1DeviceContext* context, const D2D1_RECT_F& bounds) {
		g_Renderer.DrawCanvas(context, bounds);
	};
	config.layers.push_back(canvasLayer);

	uiwin::UiWindowLayer titleLayer;
	titleLayer.surface = uiwin::UiWindowLayer::Surface::Composition;
	titleLayer.role = uiwin::UiWindowLayer::Role::App;
	titleLayer.draw = [](ID2D1DeviceContext* context, const D2D1_RECT_F& bounds) {
		g_Renderer.DrawTitle(context, bounds);
	};
	config.layers.push_back(titleLayer);

	uiwin::UiWindowLayer hostLayer;
	hostLayer.surface = uiwin::UiWindowLayer::Surface::Composition;
	hostLayer.role = uiwin::UiWindowLayer::Role::Host;
	// 宿主层的裁剪框必须是整个 UI 视口，而不是卡片并集：
	// 诊断浮层贴在右上角（视口顶部），用卡片并集裁剪会把浮层整块裁掉；
	// gallery 的裁剪框和视口本来就是一个矩形，所以那边一直正常。
	hostLayer.hostBounds = []() -> D2D1_RECT_F {
		auto& state = uiwin::detail::State();
		RECT client{};
		GetClientRect(state.hwnd, &client);
		const float scale = g_dpiScale > 0.0f ? g_dpiScale : (state.dpiScale > 0.0f ? state.dpiScale : 1.0f);
		const float logicalWidth = static_cast<float>((std::max)(client.right, 1L)) / scale;
		const float logicalHeight = static_cast<float>((std::max)(client.bottom, 1L)) / scale;
		const float panelLogicalW = static_cast<float>(GetPanelWidth()) / scale;
		const float captionHeightLogical = static_cast<float>(g_CaptionHeight.load(std::memory_order_relaxed)) / scale;
		if (logicalWidth <= panelLogicalW || logicalHeight <= captionHeightLogical) {
			return D2D1::RectF();
		}
		return D2D1::RectF(panelLogicalW, captionHeightLogical, logicalWidth, logicalHeight);
	};
	config.layers.push_back(hostLayer);

	// v2 第 3 步：窗口创建/消息循环/生命周期交给 ui::App 门面；config 与
	// BuildHooks() 原样下传（三层绘制、原生面板、TSF 托管开关都不变）。
	ui::App app(config, BuildHooks());
	const int code = app.Run();
	if (g_hFont) DeleteObject(g_hFont);
	return code;
}
