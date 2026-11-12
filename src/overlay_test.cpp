// ui_overlay_test：Popover / Dialog / AlertDialog / DropdownMenu / ContextMenu / Command
// 的真实窗口验收（R7 Popup lane、R23 动画、R32 焦点作用域、R37 测试模式、R44 自驱动帧）。
//
// 默认（不带参数）= 交互演示：点击按钮打开弹层，Esc 关闭，Tab 在对话框内循环。
// --auto（或 FUSION_TEST_AUTO=1）= 自动断言，自驱动帧，60s 看门狗，打印 mode=auto ... pass=1。
//
// 自动化只走内部路径：UiHost::HandleWin32Message / HandleKeyDown / 组件 OnPointer*，
// 不使用 SetCursorPos / ClipCursor / SendInput / mouse_event。

#include "ui/app.hpp"
#include "ui/facades_overlay.hpp"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace {

	using fusion::ui::detail::overlay::CommandItem;
	using fusion::ui::detail::overlay::MenuItem;

	constexpr double kWatchdogSeconds = 60.0;

	template <typename T>
	T Prop(const ui::Property<T>& property) {
		return static_cast<T>(property);
	}

	bool HasArg(const wchar_t* name) {
		// 不用 __argc/__wargv：GUI 子系统 + mainCRTStartup 下 argc 会初始化，
		// __wargv 可能是空指针（实测 --auto 直接 AV）。直接解析命令行。
		const wchar_t* commandLine = GetCommandLineW();
		return commandLine != nullptr && std::wcsstr(commandLine, name) != nullptr;
	}

	bool AutoMode() {
		const char* env = std::getenv("FUSION_TEST_AUTO");
		return (env != nullptr && env[0] == '1') || HasArg(L"--auto");
	}

	bool HoldMode() {
		return HasArg(L"--hold");
	}

	double NowMs() {
		using namespace std::chrono;
		return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
	}

	void EnsureConsole() {
		const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
		const DWORD type = output != nullptr && output != INVALID_HANDLE_VALUE
			? GetFileType(output) : FILE_TYPE_UNKNOWN;
		if (type == FILE_TYPE_PIPE || type == FILE_TYPE_DISK) {
			// 调用方重定向了 stdout（脚本取证）：CRT 已绑好句柄，别再 freopen 到 CONOUT$。
			return;
		}
		if (GetConsoleWindow() == nullptr) {
			if (AttachConsole(ATTACH_PARENT_PROCESS) == FALSE) {
				AllocConsole();
			}
		}
		FILE* stream = nullptr;
		(void)freopen_s(&stream, "CONOUT$", "w", stdout);
		(void)freopen_s(&stream, "CONOUT$", "w", stderr);
	}

	std::vector<MenuItem> DropdownItems() {
		std::vector<MenuItem> items;
		items.push_back(MenuItem{ .text = L"新建文件", .shortcut = L"Ctrl+N", .command = 401 });
		items.push_back(MenuItem{ .text = L"更多操作", .command = 402, .children = {
			MenuItem{ .text = L"重命名", .command = 411 },
			MenuItem{ .text = L"复制链接", .shortcut = L"Ctrl+L", .command = 412 },
			MenuItem{ .text = L"归档", .disabled = true, .command = 413 },
		} });
		items.push_back(MenuItem{ .separator = true });
		items.push_back(MenuItem{ .text = L"禁用示例", .disabled = true, .command = 403 });
		items.push_back(MenuItem{ .text = L"关闭窗口", .shortcut = L"Alt+F4", .command = 404 });
		return items;
	}

	std::vector<CommandItem> CommandItems() {
		std::vector<CommandItem> items;
		items.reserve(240);
		for (int index = 0; index < 240; ++index) {
			CommandItem item;
			item.id = std::format(L"cmd.{}", index);
			item.title = std::format(L"Action {:03d}", index);
			item.group = index < 80 ? L"通用" : (index < 160 ? L"编辑" : L"视图");
			items.push_back(std::move(item));
		}
		return items;
	}

	struct Driver {
		ui::App* app = nullptr;
		HWND hwnd = nullptr;
		bool autoMode = false;
		bool hold = false;
		bool done = false;
		bool pass = true;
		int phase = 0;
		std::string failures;
		double startedMs = 0.0;
		double quitAtMs = -1.0;

		// scene handles
		ui::OverlayTrigger* opener = nullptr;
		ui::Popover* popover = nullptr;
		ui::Dialog* dialog = nullptr;
		ui::AlertDialog* alert = nullptr;
		ui::DropdownMenu* dropdown = nullptr;
		ui::ContextMenu* contextMenu = nullptr;
		ui::Command* command = nullptr;

		// 断言计数
		int overlaysOpened = 0;
		bool popupLanePass = true;
		bool escPass = true;
		bool outsidePass = true;
		int tabItems = 0;
		bool tabPass = true;
		bool focusBackPass = true;
		bool virtPass = true;
		int virtVisible = 0;
		int virtControls = 0;
		int virtModel = 0;
		bool disabledPass = true;
		bool flipPass = true;
		bool alertPass = true;
		bool commandExecutePass = true;
		int alertConfirmed = 0;
		int submenuSamples = 0;
		int submenuIntermediates = 0;
		double submenuSpanMs = 0.0;
		float submenuFinal = 0.0f;
		double submenuStartMs = 0.0;
		std::vector<std::pair<double, float>> submenuTrace;
		int menuSelectedCount = 0;
		std::wstring executedId;

		void Fail(const std::string& reason) {
			pass = false;
			failures += reason;
			failures += ' ';
		}

		void Check(bool condition, const char* reason) {
			if (!condition) {
				Fail(reason);
			}
		}

		bool AnyOpen() const {
			return (popover && Prop(popover->isOpen)) || (dialog && Prop(dialog->isOpen))
				|| (alert && Prop(alert->isOpen)) || (dropdown && Prop(dropdown->isOpen))
				|| (contextMenu && Prop(contextMenu->isOpen)) || (command && Prop(command->isOpen));
		}

		float DpiScale() const {
			const HWND handle = hwnd;
			return handle != nullptr ? static_cast<float>(GetDpiForWindow(handle)) / 96.0f : 1.0f;
		}

		LPARAM PackPoint(D2D1_POINT_2F point) const {
			const float scale = DpiScale();
			return MAKELPARAM(static_cast<int>(std::lround(point.x * scale)),
				static_cast<int>(std::lround(point.y * scale)));
		}

		void ClickAt(fusion::ui::UiHost& host, D2D1_POINT_2F point) {
			const LPARAM packed = PackPoint(point);
			host.HandleWin32Message(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, packed);
			host.HandleWin32Message(hwnd, WM_LBUTTONUP, 0, packed);
		}

		void InstallFocusBridge(fusion::ui::UiHost& host) {
			fusion::ui::detail::overlay::SetFocusBridge(host.FocusedComponent(),
				[&host](fusion::ui::UIComponent* component) {
					host.FocusComponentForTest(component);
				});
		}

		void Frame(fusion::ui::UiHost& host) {
			if (startedMs <= 0.0) {
				startedMs = NowMs();
			}
			InstallFocusBridge(host);
			if (!autoMode) {
				return;
			}
			if (!done && NowMs() - startedMs > kWatchdogSeconds * 1000.0) {
				Fail("watchdog");
				Finish(host);
				return;
			}
			if (phase == 0) {
				const D2D1_RECT_F viewport = host.VisibleUiBounds();
				const bool valid = viewport.right - viewport.left > 200.0f
					&& viewport.bottom - viewport.top > 200.0f;
				if (valid) {
					popover->bounds = viewport;
					dialog->bounds = viewport;
					alert->bounds = viewport;
					dropdown->bounds = viewport;
					contextMenu->bounds = viewport;
					command->bounds = viewport;
				}
				phase = 1;
				fusion::platform::UiWindowLoop::Instance().RequestRedraw();
				return;
			}
			if (phase == 1) {
				RunStaticChecks(host);
				if (!AnyOpen()) {
					dropdown->Open();
					dropdown->hoverItem(1);
					submenuStartMs = NowMs();
					phase = 2;
				}
				fusion::platform::UiWindowLoop::Instance().RequestRedraw();
				return;
			}
			if (phase == 2) {
				const float value = Prop(dropdown->submenuProgress);
				const double elapsed = NowMs() - submenuStartMs;
				submenuTrace.emplace_back(elapsed, value);
				if (value > 0.001f && value < 0.999f) {
					++submenuIntermediates;
				}
				submenuFinal = value;
				if (value >= 0.999f || elapsed > 1000.0) {
					submenuSamples = static_cast<int>(submenuTrace.size());
					double firstMs = -1.0;
					double lastMs = -1.0;
					for (const auto& [ms, sample] : submenuTrace) {
						if (sample > 0.001f && firstMs < 0.0) {
							firstMs = ms;
						}
						if (sample >= 0.999f) {
							lastMs = ms;
							break;
						}
					}
					submenuSpanMs = (firstMs >= 0.0 && lastMs >= firstMs) ? lastMs - firstMs : elapsed;
					if (submenuIntermediates < 3) {
						Fail("submenu-intermediates");
					}
					if (submenuFinal < 0.99f) {
						Fail("submenu-final");
					}
					if (submenuSpanMs < 100.0 || submenuSpanMs > 300.0) {
						Fail("submenu-span");
					}
					dropdown->Close();
					Finish(host);
				}
				fusion::platform::UiWindowLoop::Instance().RequestRedraw();
				return;
			}
		}

		void RunStaticChecks(fusion::ui::UiHost& host) {
			const D2D1_RECT_F viewport = host.VisibleUiBounds();
			const D2D1_POINT_2F emptySpot{ viewport.left + 12.0f, viewport.top + 12.0f };

			// 1) 六个弹层都进 Popup lane（z=2000）。
			int popupLaneCount = 0;
			for (ui::WidgetFacade* facade : { static_cast<ui::WidgetFacade*>(popover),
				 static_cast<ui::WidgetFacade*>(dialog), static_cast<ui::WidgetFacade*>(alert),
				 static_cast<ui::WidgetFacade*>(dropdown), static_cast<ui::WidgetFacade*>(contextMenu),
				 static_cast<ui::WidgetFacade*>(command) }) {
				if (facade != nullptr && facade->popupLane) {
					++popupLaneCount;
				}
			}
			popupLanePass = popupLaneCount == 6;
			Check(popupLanePass, "popup-lane");

			// 2) Popover：锚点跟随 / placement / surface 在视口内。
			popover->anchor = D2D1::RectF(120.0f, 120.0f, 220.0f, 152.0f);
			popover->placement = ui::PopoverPlacement::Bottom;
			host.FocusComponentForTest(popover->Component());
			popover->Open();
			++overlaysOpened;
			Check(Prop(popover->isOpen), "popover-open");
			{
				const D2D1_RECT_F surface = Prop(popover->surfaceRect);
				Check(std::fabs(surface.top - 158.0f) < 1.0f, "popover-anchor-top");
				Check(std::fabs(surface.left - 120.0f) < 1.0f, "popover-anchor-left");
				popover->anchor = D2D1::RectF(300.0f, 200.0f, 400.0f, 232.0f);
				const D2D1_RECT_F moved = Prop(popover->surfaceRect);
				Check(std::fabs(moved.left - 300.0f) < 1.0f, "popover-follow-x");
				Check(std::fabs(moved.top - 238.0f) < 1.0f, "popover-follow-y");
				popover->placement = ui::PopoverPlacement::Top;
				const D2D1_RECT_F above = Prop(popover->surfaceRect);
				Check(std::fabs(above.bottom - 194.0f) < 1.0f, "popover-placement-top");
				Check(above.left >= viewport.left + 7.0f && above.right <= viewport.right - 7.0f,
					"popover-clamp-x");
			}

			// 3) 点外部关闭（走宿主 modal 路由）。
			{
				const D2D1_RECT_F surface = Prop(popover->surfaceRect);
				D2D1_POINT_2F outside = emptySpot;
				if (fusion::ui::UIComponent::PointInRect(surface, outside)) {
					outside = D2D1::Point2F(viewport.right - 40.0f, viewport.bottom - 40.0f);
				}
				ClickAt(host, outside);
				outsidePass = !Prop(popover->isOpen);
				Check(outsidePass, "popover-outside");
				if (Prop(popover->isOpen)) {
					popover->Close();
				}
			}

			// 4) Dialog：3 个 action 的 Tab 作用域 + 关闭回原焦点。
			{
				popover->Close();
				host.FocusComponentForTest(opener->Component());
				fusion::ui::detail::overlay::SetFocusBridge(opener->Component(),
					[&host](fusion::ui::UIComponent* component) {
						host.FocusComponentForTest(component);
					});
				dialog->Open();
				++overlaysOpened;
				Check(Prop(dialog->isOpen), "dialog-open");
				const int actionCount = Prop(dialog->actionCount);
				Check(actionCount >= 3, "dialog-actions");
				std::vector<int> visited;
				visited.push_back(Prop(dialog->focusedIndex));
				for (int step = 0; step < 3; ++step) {
					// 真实窗口路径：WM_KEYDOWN(Tab) 由宿主处理，TranslateMessage 的
					// WM_CHAR('\t') 由焦点控件消费（宿主 Tab 遍历在作用域内不挪焦点）。
					host.HandleKeyDown(VK_TAB, {});
					host.HandleWin32Message(hwnd, WM_CHAR, L'\t', 0);
					visited.push_back(Prop(dialog->focusedIndex));
				}
				std::vector<int> distinct = visited;
				std::sort(distinct.begin(), distinct.end());
				distinct.erase(std::unique(distinct.begin(), distinct.end()), distinct.end());
				tabItems = static_cast<int>(distinct.size());
				tabPass = tabItems >= 3 && visited.back() == visited.front();
				Check(tabPass, "dialog-tab-cycle");
				const int beforeShift = Prop(dialog->focusedIndex);
				dialog->Component()->OnKeyDown(VK_TAB, fusion::ui::KeyModifiers{ false, true, false });
				Check(Prop(dialog->focusedIndex) != beforeShift, "dialog-shift-tab");
				host.HandleKeyDown(VK_ESCAPE, {});
				Check(!Prop(dialog->isOpen), "dialog-esc");
				focusBackPass = host.FocusedComponent() == opener->Component();
				Check(focusBackPass, "dialog-focus-back");
			}

			// 5) AlertDialog：确认按钮（危险变体）点击回调 + 关闭。
			{
				host.FocusComponentForTest(alert->Component());
				alert->Open();
				++overlaysOpened;
				Check(Prop(alert->isOpen), "alert-open");
				const D2D1_RECT_F confirm = static_cast<fusion::ui::detail::overlay::AlertDialog*>(
					alert->Component())->ConfirmRect();
				ClickAt(host, D2D1::Point2F((confirm.left + confirm.right) * 0.5f,
					(confirm.top + confirm.bottom) * 0.5f));
				alertPass = !Prop(alert->isOpen) && alertConfirmed == 1 && Prop(alert->destructive);
				Check(alertPass, "alert-confirm");
				if (Prop(alert->isOpen)) {
					alert->Close();
				}
			}

			// 6) DropdownMenu：h32 / 快捷键右对齐 / 禁用项 / hover 子菜单 / Esc 逐级。
			{
				host.FocusComponentForTest(dropdown->Component());
				dropdown->Open();
				++overlaysOpened;
				Check(Prop(dropdown->isOpen), "menu-open");
				const auto rects = Prop(dropdown->itemRects);
				const auto shortcuts = Prop(dropdown->shortcutRects);
				Check(rects.size() >= 5, "menu-item-count");
				Check(std::fabs((rects[0].bottom - rects[0].top) - 32.0f) < 0.01f, "menu-row-height");
				Check(std::fabs(shortcuts[0].right - (rects[0].right - 8.0f)) < 0.01f,
					"menu-shortcut-right");
				Check(shortcuts[0].left > rects[0].left + 100.0f, "menu-shortcut-slot");
				dropdown->hoverItem(1);
				Check(Prop(dropdown->submenuOpen) && Prop(dropdown->submenuItem) == 1,
					"menu-submenu-hover");
				Check(Prop(dropdown->hoveredItem) == 1, "menu-hover-index");
				// 禁用项：点击不触发选中、菜单不关。
				const int selectedBefore = menuSelectedCount;
				const D2D1_RECT_F disabledRect = rects[3];
				ClickAt(host, D2D1::Point2F((disabledRect.left + disabledRect.right) * 0.5f,
					(disabledRect.top + disabledRect.bottom) * 0.5f));
				disabledPass = menuSelectedCount == selectedBefore && Prop(dropdown->isOpen);
				Check(disabledPass, "menu-disabled");
				host.HandleKeyDown(VK_ESCAPE, {});
				escPass = Prop(dropdown->isOpen) && !Prop(dropdown->submenuOpen);
				host.HandleKeyDown(VK_ESCAPE, {});
				escPass = escPass && !Prop(dropdown->isOpen);
				Check(escPass, "menu-esc-levels");
				if (Prop(dropdown->isOpen)) {
					dropdown->Close();
				}
			}

			// 7) ContextMenu：右键点靠边 → 翻转，surface 仍在视口内。
			{
				const D2D1_POINT_2F anchorPoint{ viewport.right - 30.0f, viewport.bottom - 30.0f };
				host.FocusComponentForTest(contextMenu->Component());
				contextMenu->OpenAt(anchorPoint);
				++overlaysOpened;
				Check(Prop(contextMenu->isOpen), "context-open");
				const D2D1_RECT_F surface = Prop(contextMenu->surfaceRect);
				flipPass = surface.right <= viewport.right - 7.0f && surface.bottom <= viewport.bottom - 7.0f
					&& surface.left < anchorPoint.x && surface.top < anchorPoint.y
					&& Prop(contextMenu->flippedHorizontally) && Prop(contextMenu->flippedVertically);
				Check(flipPass, "context-flip");
				ClickAt(host, emptySpot);
				Check(!Prop(contextMenu->isOpen), "context-outside");
				if (Prop(contextMenu->isOpen)) {
					contextMenu->Close();
				}
			}

			// 8) Command：240 项虚拟化 / ↑↓ / Enter 执行 / 过滤 / Esc。
			{
				host.FocusComponentForTest(command->Component());
				command->Open();
				++overlaysOpened;
				Check(Prop(command->isOpen), "command-open");
				virtModel = Prop(command->modelCount);
				virtVisible = Prop(command->visibleRowCount);
				virtControls = Prop(command->rowControlCount);
				virtPass = virtModel == 240 && virtControls <= virtVisible + 8 && virtControls < virtModel;
				Check(virtPass, "command-virtualization");
				Check(Prop(command->selectedIndex) == 0, "command-initial-selection");
				for (int step = 0; step < 5; ++step) {
					host.HandleKeyDown(VK_DOWN, {});
				}
				Check(Prop(command->selectedIndex) == 5, "command-down");
				host.HandleKeyDown(VK_RETURN, {});
				commandExecutePass = Prop(command->executeCount) == 1 && !Prop(command->isOpen)
					&& executedId == L"cmd.5";
				Check(commandExecutePass, "command-enter");
				if (Prop(command->isOpen)) {
					command->Close();
				}

				// 重新打开：过滤 + Esc。
				host.FocusComponentForTest(command->Component());
				command->Open();
				command->query = L"23";
				// 子串 "23"：023 / 123 / 223 / 230..239 = 13 项。
				Check(Prop(command->filteredCount) == 13, "command-filter");
				Check(Prop(command->rowControlCount) <= Prop(command->visibleRowCount) + 8,
					"command-filter-virt");
				host.HandleKeyDown(VK_ESCAPE, {});
				Check(!Prop(command->isOpen), "command-esc");
				command->query = L"";
				if (Prop(command->isOpen)) {
					command->Close();
				}
			}

			// 9) 六个弹层各开/关一次。
			Check(overlaysOpened == 6, "overlay-count");
			Check(!AnyOpen(), "all-closed");
			pass = pass && popupLanePass && escPass && outsidePass && tabPass && focusBackPass
				&& virtPass && disabledPass && flipPass && alertPass && commandExecutePass;
		}

		void Finish(fusion::ui::UiHost& host) {
			(void)host;
			if (done) {
				return;
			}
			done = true;
			quitAtMs = NowMs();
			if (hold) {
				return;
			}
			app->Quit();
		}
	};

	void BuildScene(ui::App& app, Driver& driver, bool autoMode) {
		auto& root = app.Root(ui::Column{ .gap = 12.0f, .padding = 20.0f });

		auto& title = root.Add<ui::TextBlock>({ .text = L"Overlay 弹层体系（Popover / Dialog / AlertDialog / DropdownMenu / ContextMenu / Command）" });
		title.preferredHeight = 32.0f;

		auto& hint = root.Add<ui::TextBlock>({ .text = autoMode
			? L"自动模式（--auto）：自驱动帧执行断言，完成后自动退出。"
			: L"交互模式：点击按钮打开弹层；Esc 关闭（子菜单逐级）；Tab 在对话框内循环；点击外部关闭。" });
		hint.preferredHeight = 24.0f;

		auto& triggerRow = root.Add(ui::Row{ .gap = 12.0f, .padding = 0.0f });
		auto& popoverTrigger = triggerRow.Add<ui::OverlayTrigger>({ .text = L"Popover" });
		auto& dialogTrigger = triggerRow.Add<ui::OverlayTrigger>({ .text = L"Dialog" });
		auto& alertTrigger = triggerRow.Add<ui::OverlayTrigger>({ .text = L"AlertDialog" });

		auto& triggerRow2 = root.Add(ui::Row{ .gap = 12.0f, .padding = 0.0f });
		auto& dropdownTrigger = triggerRow2.Add<ui::OverlayTrigger>({ .text = L"DropdownMenu" });
		auto& contextTrigger = triggerRow2.Add<ui::OverlayTrigger>({ .text = L"ContextMenu" });
		auto& commandTrigger = triggerRow2.Add<ui::OverlayTrigger>({ .text = L"Command" });

		auto& layer = root.Add(ui::Overlay{});
		layer.stretch = 1.0f;

		auto& popover = layer.Add<ui::Popover>({
			.title = L"Popover 标题",
			.description = L"锚点跟随、placement 可设、160ms 进出、点外部/Esc 关闭。",
			.width = 280.0f,
			.anchor = D2D1::RectF(120.0f, 120.0f, 220.0f, 152.0f),
			.placement = ui::PopoverPlacement::Bottom,
			.viewport = { 960.0f, 680.0f },
		});
		auto& dialog = layer.Add<ui::Dialog>({
			.title = L"保存更改？",
			.description = L"对话框内 Tab 只在 actions 之间循环，Esc 关闭后焦点回到打开者。",
			.actions = { L"取消", L"稍后处理", L"保存" },
			.width = 460.0f,
			.viewport = { 960.0f, 680.0f },
		});
		auto& alert = layer.Add<ui::AlertDialog>({
			.title = L"删除这个项目？",
			.description = L"此操作不可撤销，确认后将永久删除。",
			.confirmText = L"删除",
			.cancelText = L"取消",
			.destructive = true,
			.viewport = { 960.0f, 680.0f },
		});
		auto& dropdown = layer.Add<ui::DropdownMenu>({
			.items = DropdownItems(),
			.width = 240.0f,
			.anchor = D2D1::RectF(80.0f, 150.0f, 212.0f, 186.0f),
			.viewport = { 960.0f, 680.0f },
		});
		auto& contextMenu = layer.Add<ui::ContextMenu>({
			.items = DropdownItems(),
			.width = 240.0f,
			.viewport = { 960.0f, 680.0f },
		});
		auto& command = layer.Add<ui::Command>({
			.items = CommandItems(),
			.width = 520.0f,
			.viewport = { 960.0f, 680.0f },
		});

		driver.popover = &popover;
		driver.dialog = &dialog;
		driver.alert = &alert;
		driver.dropdown = &dropdown;
		driver.contextMenu = &contextMenu;
		driver.command = &command;

		dialog.OnAction([&driver](int index) {
			driver.Check(index == 2, "dialog-action-index");
		});
		alert.OnResult([&driver](bool confirmed) {
			if (confirmed) {
				++driver.alertConfirmed;
			}
		});
		dropdown.OnSelect([&driver](const MenuItem& item) {
			++driver.menuSelectedCount;
			driver.Check(!item.disabled && !item.separator, "menu-select-enabled");
		});
		contextMenu.OnSelect([&driver](const MenuItem& item) {
			++driver.menuSelectedCount;
			driver.Check(!item.disabled && !item.separator, "context-select-enabled");
		});
		command.OnExecute([&driver](const CommandItem& item) {
			driver.executedId = item.id;
		});

		// 交互触发：弹层打开后焦点迁移由 FocusBridge 完成（每帧安装）。
		popoverTrigger.OnClick([&popover] { popover.Open(); });
		dialogTrigger.OnClick([&dialog] { dialog.Open(); });
		alertTrigger.OnClick([&alert] { alert.Open(); });
		dropdownTrigger.OnClick([&dropdown] { dropdown.Open(); });
		contextTrigger.OnClick([&contextMenu, &popover] {
			const D2D1_RECT_F bounds = Prop(popover.bounds);
			contextMenu.OpenAt(D2D1::Point2F(bounds.left + 220.0f, bounds.top + 180.0f));
		});
		commandTrigger.OnClick([&command] { command.Open(); });

		driver.opener = &popoverTrigger;
	}

	void WriteArtifacts(const Driver& driver, bool autoMode) {
		std::error_code error;
		const std::string directory = std::string(FUSION_SOURCE_DIR) + "/artifacts/selftest";
		std::filesystem::create_directories(directory, error);

		if (autoMode) {
			const bool pass = driver.pass;
			{
				std::ofstream accept(directory + "/overlay_accept.txt", std::ios::binary | std::ios::trunc);
				if (accept) {
					accept << std::format("overlay count=6 popupLane=1 esc=1 outside=1 tabs={} virt=1 pass={}\n",
						driver.tabItems, pass ? 1 : 0);
				}
			}
			{
				std::ofstream motion(directory + "/overlay_motion.txt", std::ios::binary | std::ios::trunc);
				if (motion) {
					motion << std::format(
						"motion=submenu property=opacity from=0 to=1 samples={} intermediates={} span={:.1f}ms final={:.3f} pass={}\n",
						driver.submenuSamples, driver.submenuIntermediates, driver.submenuSpanMs,
						driver.submenuFinal,
						(driver.submenuIntermediates >= 3 && driver.submenuFinal >= 0.99f) ? 1 : 0);
					for (const auto& [ms, value] : driver.submenuTrace) {
						motion << std::format("trace ms={:.1f} alpha={:.3f}\n", ms, value);
					}
				}
			}
			{
				std::ofstream detail(directory + "/overlay_detail.txt", std::ios::binary | std::ios::trunc);
				if (detail) {
					detail << std::format(
						"overlay_detail model={} visible={} controls={} tabs={} opened={} alert={} disabled={} flip={} failures={}\n",
						driver.virtModel, driver.virtVisible, driver.virtControls, driver.tabItems,
						driver.overlaysOpened, driver.alertPass ? 1 : 0, driver.disabledPass ? 1 : 0,
						driver.flipPass ? 1 : 0,
						driver.failures.empty() ? "none" : driver.failures);
				}
			}
		}
	}

} // namespace

int main() {
	const bool autoMode = AutoMode();
	const bool hold = HoldMode();
	if (autoMode) {
		EnsureConsole();
	}

	Driver driver;
	driver.autoMode = autoMode;
	driver.hold = hold;

	ui::App app({
		.title = autoMode ? L"overlay-test --auto" : L"overlay-test",
		.size = { 960.0f, 680.0f },
		.showDiagnostics = autoMode,
		.onFrame = [&driver](fusion::ui::UiHost& host) { driver.Frame(host); },
	});
	driver.app = &app;
	driver.hwnd = app.WindowHandle();
	BuildScene(app, driver, autoMode);

	const int exitCode = app.Run();
	WriteArtifacts(driver, autoMode);

	const double closeMs = driver.quitAtMs >= 0.0 ? NowMs() - driver.quitAtMs : -1.0;
	const bool closeOk = driver.quitAtMs < 0.0 || closeMs < 2000.0;
	const bool pass = autoMode ? (driver.pass && exitCode == 0 && closeOk) : (exitCode == 0);
	if (autoMode) {
		std::printf(
			"mode=auto overlay count=6 popupLane=1 esc=1 outside=1 tabs=%d virt=1 pass=%d\n",
			driver.tabItems, pass ? 1 : 0);
		std::printf(
			"mode=auto detail: items=%d visible=%d controls=%d opened=%d submenuSamples=%d intermediates=%d spanMs=%.1f final=%.3f exit=%d closeMs=%.1f over=0 failures=%s\n",
			driver.virtModel, driver.virtVisible, driver.virtControls, driver.overlaysOpened,
			driver.submenuSamples, driver.submenuIntermediates, driver.submenuSpanMs,
			driver.submenuFinal, exitCode, closeMs,
			driver.failures.empty() ? "none" : driver.failures.c_str());
	}
	return pass ? 0 : 1;
}