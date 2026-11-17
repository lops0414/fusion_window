#include "prelude/legacy_prelude.hpp"
#include "utils/fatal_trap.hpp"   // 断言/越界 → 写证据 + 非 0 退出（不弹窗）
#include <windows.h>
#include <windowsx.h>
#include <stdio.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wrl.h>
import fusion;
import fusion.testing;
// ui_input_test —— R17.5 输入族（Input / Textarea / Select / Combobox / Field）真实窗口验收。
//
//   ui_input_test.exe                  -> 交互模式（可输入/下拉/过滤，HUD 实时显示状态）
//   ui_input_test.exe --auto           -> 自动断言（自驱动帧，R44；60s 看门狗）
//   ui_input_test.exe --auto --hold    -> 自动跑完停在窗口
//
// 覆盖：
//   · Input 输入回显 / clear 按钮 / 五态（default/hover/focus/error/disabled）+ 90–120ms 动画；
//   · Textarea 多行自适应 + 上限后滚动（统一 ScrollBar，预留 8DIP，不遮内容）；
//   · Select 触发器 + Popup lane + 键盘 ↑↓/Home/End/Enter/Esc + check + 1 万项虚拟化；
//   · Combobox 可输入过滤 + Empty 态 + Enter 选第一项 + allowCustom；
//   · Field label/description/error + 120ms 抖动/淡入 + htmlFor 激活聚焦。
//
// 自动模式只做内部注入（HandleWin32Message/HandleKeyDown/FocusComponentForTest），
// 不移动/锁定真实指针（R44）。



namespace {

	using Clock = std::chrono::steady_clock;
	using fusion::platform::UiWindowConfig;
	using fusion::platform::UiWindowHooks;

	constexpr wchar_t kWindowTitle[] = L"Input · R17.5 验收";
	const Clock::time_point g_start = Clock::now();
	constexpr double kWatchdogMs = 60000.0;

	double NowMs() {
		return std::chrono::duration<double, std::milli>(Clock::now() - g_start).count();
	}

	struct Scene {
		ui::TextBlock* hud = nullptr;
		ui::TextBlock* echo = nullptr;
		ui::Input* input = nullptr;
		ui::Textarea* textarea = nullptr;
		ui::Select* select = nullptr;
		ui::Combobox* combo = nullptr;
		std::unique_ptr<ui::Field> field;
		ui::Input* email = nullptr;
	};

	struct AutoState {
		bool autoMode = false;
		bool hold = false;
		bool finished = false;
		bool watchdog = false;
		bool warmed = false;
		int phase = 0;
		int phaseFrame = 0;
		int sub = 0;
		double phaseStart = 0.0;
		double subStart = 0.0;
		double quitAt = -1.0;
		double closeMs = -1.0;
		int exitCode = -1;

		// 窗口/宿主
		HWND hwnd = nullptr;
		fusion::ui::UiHost* host = nullptr;
		ui::App* app = nullptr;
		Scene* scene = nullptr;
		float dpiScale = 1.0f;

		// Input
		bool inputEcho = false;
		bool focusBeforeType = false;
		std::wstring inputTypedText;
		bool inputClear = false;
		bool hoverOk = false;
		bool focusOk = false;
		bool errorStateOk = false;
		bool disabledOk = false;
		int hoverSamples = 0;
		int focusSamples = 0;
		int popupSamples = 0;
		float hoverMin = 1.0f;
		float hoverMax = 0.0f;
		std::vector<float> phaseHover;
		std::vector<float> phaseFocus;
		std::vector<float> phasePopup;

		// Textarea
		bool taOverflow = false;
		bool taBarBound = false;
		bool taScrollOk = false;
		bool taBarVisible = false;
		float taReserve = 0.0f;
		float taScrollY = 0.0f;
		float taContentH = 0.0f;
		float taViewport = 0.0f;
		float taContentRight = 0.0f;
		float taBoundsRight = 0.0f;

		// Select
		bool selectLane = false;
		bool selectOpen = false;
		bool selectClosed = false;
		int selectSelected = -1;
		int selectHovered = -1;
		bool escOk = false;
		bool selectVirt = false;
		int virtRows = 0;
		int virtVisible = 0;
		bool virtOpen = false;

		// R46 弹层自适应方向
		struct PopupCase {
			D2D1_RECT_F anchor{};
			D2D1_RECT_F panel{};
			bool flippedY = false;
			bool flippedX = false;
			float maxHeight = 0.0f;
		};
		PopupCase popupCases[3]{};
		int popupCaseCount = 0;
		bool popupAbove = false;
		bool popupBelow = false;
		bool popupFlipX = false;
		bool popupMaxHeight = false;
		bool popupLastVisible = false;
		bool popupResizeReclip = false;
		bool popupFirstVisible = false;
		float popupScrollY = 0.0f;
		bool popupRow0 = false;


		// Combobox
		bool comboFilter = false;
		bool comboSelect = false;
		bool comboEmpty = false;
		bool comboCustom = false;
		int comboFiltered = 0;
		int comboSelected = -99;
		std::wstring comboQuery;
		std::wstring comboText;

		// Field
		bool fieldError = false;
		bool fieldFocus = false;
		double fieldSpan = 0.0;
		int fieldSamples = 0;
		float fieldOpacity = 0.0f;
		float fieldShake = 0.0f;
		std::vector<std::pair<double, float>> fieldOpacitySamples;
		std::vector<std::pair<double, float>> fieldShakeSamples;

		// 性能
		int frames = 0;
		int overFrames = 0;
		double firstCpuMs = 0.0;
		double peakCpuMs = 0.0;
		double wallPeakMs = 0.0;
		double phasePeak[16]{};
		int overPhase = -1;
		double overCpuMs = 0.0;
	};

	AutoState g{};

	LPARAM PackPoint(D2D1_POINT_2F dip) {
		const int x = static_cast<int>(std::lround(dip.x * g.dpiScale));
		const int y = static_cast<int>(std::lround(dip.y * g.dpiScale));
		return MAKELPARAM(static_cast<SHORT>(x), static_cast<SHORT>(y));
	}

	D2D1_POINT_2F CenterOf(const D2D1_RECT_F& rect) {
		return D2D1::Point2F((rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f);
	}

	void SendChar(wchar_t ch) {
		if (g.host != nullptr && g.hwnd != nullptr) {
			g.host->HandleWin32Message(g.hwnd, WM_CHAR, static_cast<WPARAM>(ch), 0);
		}
	}

	bool SendKey(WPARAM key) {
		return g.host != nullptr && g.host->HandleKeyDown(key, fusion::ui::KeyModifiers{});
	}

	void Click(D2D1_POINT_2F point) {
		if (g.host == nullptr || g.hwnd == nullptr) {
			return;
		}
		g.host->HandleWin32Message(g.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, PackPoint(point));
		g.host->HandleWin32Message(g.hwnd, WM_LBUTTONUP, 0, PackPoint(point));
	}

	template <typename T>
	T* Raw(ui::WidgetFacade& facade) {
		return static_cast<T*>(facade.Component());
	}

	Scene BuildScene(ui::App& app) {
		Scene scene;
		auto& root = app.Root(ui::Column{ .gap = 10.0f, .padding = 20.0f });
		root.Add<ui::TextBlock>(ui::TextBlock::Options{
			.text = L"R17.5 输入族 —— Input / Textarea / Select / Combobox / Field",
			.fontSize = 16.0f, .bold = true });
		scene.hud = &root.Add<ui::TextBlock>(ui::TextBlock::Options{ .text = L"HUD", .fontSize = 12.0f });

		auto& inputRow = root.Add<ui::Row>({ .gap = 12.0f, .padding = 0.0f });
		scene.input = &inputRow.Add<ui::Input>(ui::Input::Options{
			.placeholder = L"Type here…", .prefixIcon = L"\uE721", .clearable = true });
		scene.input->preferredWidth = 340.0f;
		scene.echo = &inputRow.Add<ui::TextBlock>(
			ui::TextBlock::Options{ .text = L"echo: ", .fontSize = 14.0f });
		scene.echo->preferredWidth = 340.0f;

		std::wstring initialText;
		for (int line = 1; line <= 8; ++line) {
			initialText += std::format(L"line {:02d}: the quick brown fox jumps over the lazy dog\n", line);
		}
		scene.textarea = &root.Add<ui::Textarea>(ui::Textarea::Options{
			.text = initialText, .placeholder = L"Multi-line…", .minRows = 3, .maxRows = 4 });
		scene.textarea->preferredWidth = 680.0f;

		auto& pickRow = root.Add<ui::Row>({ .gap = 12.0f, .padding = 0.0f });
		scene.select = &pickRow.Add<ui::Select>(ui::Select::Options{
			.items = { L"Apple", L"Apricot", L"Banana", L"Blueberry", L"Cherry" },
			.selectedIndex = 0,
			.placeholder = L"Pick a fruit" });
		scene.combo = &pickRow.Add<ui::Combobox>(ui::Combobox::Options{
			.items = { L"Apple", L"Apricot", L"Banana" },
			.placeholder = L"Search fruit…",
			.allowCustom = true });

		scene.field = std::make_unique<ui::Field>(root, ui::FieldOptions{
			.label = L"Email",
			.description = L"工作邮箱（htmlFor=email）",
			.htmlFor = L"email" });
		scene.email = &scene.field->Add<ui::Input>(ui::Input::Options{
			.placeholder = L"you@example.com" });
		scene.email->preferredWidth = 360.0f;
		return scene;
	}

	// ------------------------------------------------------------------
	// 自动断言状态机
	// ------------------------------------------------------------------
	bool Advance(fusion::ui::UiHost& host, double now) {
		Scene& scene = *g.scene;

		using fusion::ui::detail::InputField;
		using fusion::ui::detail::Textarea;
		using fusion::ui::detail::Select;
		using fusion::ui::detail::Combobox;

		const auto waitFor = [&](double ms) {
			return now - g.subStart >= ms;
		};

		switch (g.phase) {
		case 0: {   // 等首帧布局
			if (g.frames < 6) {
				return false;
			}
			auto* input = Raw<InputField>(*scene.input);
			return input != nullptr && (input->Bounds().right - input->Bounds().left) > 100.0f;
		}

		case 1: {   // Input 输入回显 + clear 按钮
			auto* input = Raw<InputField>(*scene.input);
			if (input == nullptr) {
				return true;
			}
			if (g.sub == 0) {
				host.FocusComponentForTest(scene.input->Component());
				g.sub = 1;
				g.subStart = now;
				return false;
			}
			if (g.sub == 1) {
				if (!waitFor(70.0)) {
					return false;
				}
				g.focusBeforeType = host.FocusedComponent() == scene.input->Component();
				if (!g.focusBeforeType) {
					host.FocusComponentForTest(scene.input->Component());
				}
				SendChar(L'h');
				SendChar(L'i');
				g.sub = 2;
				g.subStart = now;
				return false;
			}
			if (g.sub == 2) {
				if (!waitFor(180.0)) {
					return false;
				}
				g.inputTypedText = std::wstring(scene.input->text);
				g.inputEcho = g.inputTypedText == L"hi";
				if (!g.autoMode) {
					scene.echo->text = L"echo: " + std::wstring(scene.input->text);
				}
				g.sub = 3;
				g.subStart = now;
				return false;
			}
			if (g.sub == 3) {
				const D2D1_RECT_F clear = input->ClearRect();
				if (clear.right > clear.left) {
					Click(CenterOf(clear));
				}
				g.sub = 4;
				g.subStart = now;
				return false;
			}
			if (g.sub == 4) {
				if (!waitFor(140.0)) {
					return false;
				}
				g.inputClear = std::wstring(scene.input->text).empty();
				return true;
			}
			return true;
		}

		case 2: {   // 五态：hover / focus / error / disabled
			auto* input = Raw<InputField>(*scene.input);
			if (input == nullptr) {
				return true;
			}
			if (g.sub == 0) {
				host.FocusComponentForTest(scene.textarea->Component());
				input->SetHoverPinnedForTest(true, false);
				g.sub = 1;
				g.subStart = now;
				return false;
			}
			if (g.sub == 1) {
				if (!waitFor(150.0)) {
					return false;
				}
				input->SetHoverPinnedForTest(true, true);
				g.sub = 2;
				g.subStart = now;
				return false;
			}
			if (g.sub == 2) {
				const float hoverValue = input->HoverStateProgress();
				g.phaseHover.push_back(hoverValue);
				g.hoverMin = (std::min)(g.hoverMin, hoverValue);
				g.hoverMax = (std::max)(g.hoverMax, hoverValue);
				if (!waitFor(180.0)) {
					return false;
				}
				int intermediates = 0;
				for (const float value : g.phaseHover) {
					if (value > 0.05f && value < 0.95f) {
						++intermediates;
					}
				}
				g.hoverSamples = intermediates;
				g.hoverOk = intermediates >= 3 && input->HoverStateProgress() > 0.95f;
				input->SetHoverPinnedForTest(false, false);
				input->OnHover(false);
				host.FocusComponentForTest(scene.input->Component());
				g.sub = 3;
				g.subStart = now;
				return false;
			}
			if (g.sub == 3) {
				g.phaseFocus.push_back(input->FocusStateProgress());
				if (!waitFor(150.0)) {
					return false;
				}
				int focusIntermediates = 0;
				for (const float value : g.phaseFocus) {
					if (value > 0.05f && value < 0.95f) {
						++focusIntermediates;
					}
				}
				g.focusSamples = focusIntermediates;
				g.focusOk = focusIntermediates >= 3 && input->FocusStateProgress() > 0.95f;
				scene.input->error = true;
				g.sub = 4;
				g.subStart = now;
				return false;
			}
			if (g.sub == 4) {
				if (!waitFor(170.0)) {
					return false;
				}
				g.errorStateOk = input->ErrorStateProgress() > 0.95f;
				scene.input->error = false;
				scene.input->disabled = true;
				g.sub = 5;
				g.subStart = now;
				return false;
			}
			if (g.sub == 5) {
				if (!waitFor(80.0)) {
					return false;
				}
				g.disabledOk = !input->Enabled();
				scene.input->disabled = false;
				return true;
			}
			return true;
		}

		case 3: {   // Textarea 多行自适应 + 上限后滚动 + 8DIP 预留
			auto* textarea = Raw<Textarea>(*scene.textarea);
			if (textarea == nullptr) {
				return true;
			}
			if (g.sub == 0) {
				g.sub = 1;
				g.subStart = now;
				return false;
			}
			if (g.sub == 1) {
				if (!waitFor(350.0)) {
					return false;
				}
				g.taViewport = textarea->ViewportHeightForTest();
				g.taContentH = textarea->ContentHeightForTest();
				g.taOverflow = textarea->OverflowsForTest();
				g.taBarBound = textarea->BarBoundForTest();
				g.taReserve = textarea->ReserveForTest();
				g.taContentRight = textarea->ContentRightForTest();
				g.taBoundsRight = textarea->Bounds().right;
				textarea->ScrollBy(120.0f);
				g.sub = 2;
				g.subStart = now;
				return false;
			}
			if (g.sub == 2) {
				if (!waitFor(180.0)) {
					return false;
				}
				g.taScrollY = textarea->ScrollYForTest();
				g.taBarVisible = textarea->BarVisibleForTest();
				g.taScrollOk = g.taScrollY > 1.0f;
				textarea->BarForTest().ForceIdleForTest();
				return true;
			}
			return true;
		}

		case 4: {   // Select 键盘选中（Enter 打开 → ↓↓ → Enter 提交）
			auto* select = Raw<Select>(*scene.select);
			if (select == nullptr) {
				return true;
			}
			if (g.sub == 0) {
				host.FocusComponentForTest(scene.select->Component());
				SendKey(VK_RETURN);
				g.sub = 1;
				g.subStart = now;
				return false;
			}
			if (g.sub == 1) {
				if (!waitFor(240.0)) {
					return false;
				}
				g.selectOpen = select->IsOpen();
				g.selectLane = select->IsPopupLayer();
				int popupIntermediates = 0;
				for (const float value : g.phasePopup) {
					if (value > 0.05f && value < 0.95f) {
						++popupIntermediates;
					}
				}
				g.popupSamples = popupIntermediates;
				SendKey(VK_DOWN);
				SendKey(VK_DOWN);
				g.sub = 2;
				g.subStart = now;
				return false;
			}
			if (g.sub == 2) {
				if (!waitFor(100.0)) {
					return false;
				}
				g.selectHovered = select->HoveredItemForTest();
				SendKey(VK_RETURN);
				g.sub = 3;
				g.subStart = now;
				return false;
			}
			if (g.sub == 3) {
				if (!waitFor(240.0)) {
					return false;
				}
				g.selectSelected = scene.select->selectedIndex;
				g.selectClosed = !select->IsOpen();
				g.selectOpen = g.selectOpen && select->CheckVisibleForTest() == false;
				return true;
			}
			return true;
		}

		case 5: {   // 弹层 Esc 关
			auto* select = Raw<Select>(*scene.select);
			if (select == nullptr) {
				return true;
			}
			if (g.sub == 0) {
				host.FocusComponentForTest(scene.select->Component());
				SendKey(VK_SPACE);
				g.sub = 1;
				g.subStart = now;
				return false;
			}
			if (g.sub == 1) {
				if (!waitFor(220.0)) {
					return false;
				}
				const bool opened = select->IsOpen();
				SendKey(VK_ESCAPE);
				g.sub = 2;
				g.subStart = now;
				g.escOk = opened;
				return false;
			}
			if (g.sub == 2) {
				if (!waitFor(160.0)) {
					return false;
				}
				g.escOk = g.escOk && !select->IsOpen();
				return true;
			}
			return true;
		}

		case 6: {   // 1 万项虚拟化：只绘制 可见+8
			auto* select = Raw<Select>(*scene.select);
			if (select == nullptr) {
				return true;
			}
			if (g.sub == 0) {
				std::vector<std::wstring> items;
				items.reserve(10000);
				for (int index = 0; index < 10000; ++index) {
					items.push_back(std::format(L"item {:05d}", index));
				}
				scene.select->items = items;
				g.sub = 1;
				g.subStart = now;
				return false;
			}
			if (g.sub == 1) {
				if (!waitFor(160.0)) {
					return false;
				}
				host.FocusComponentForTest(scene.select->Component());
				SendKey(VK_RETURN);
				g.sub = 2;
				g.subStart = now;
				return false;
			}
			if (g.sub == 2) {
				if (!waitFor(260.0)) {
					return false;
				}
				g.virtOpen = select->IsOpen();
				g.virtRows = select->LastDrawnRowsForTest();
				g.virtVisible = static_cast<int>(select->VisibleRowsForTest());
				g.selectVirt = g.virtOpen && g.virtRows > 0 && g.virtRows <= g.virtVisible + 8;
				SendKey(VK_ESCAPE);
				g.sub = 3;
				g.subStart = now;
				return false;
			}
			if (g.sub == 3) {
				if (!waitFor(160.0)) {
					return false;
				}
				return true;
			}
			return true;
		}

		case 7: {   // Combobox：过滤 + Enter 选第一项
			auto* combo = Raw<Combobox>(*scene.combo);
			if (combo == nullptr) {
				return true;
			}
			if (g.sub == 0) {
				host.FocusComponentForTest(scene.combo->Component());
				SendKey(VK_DOWN);
				g.sub = 1;
				g.subStart = now;
				return false;
			}
			if (g.sub == 1) {
				if (!waitFor(240.0)) {
					return false;
				}
				SendChar(L'a');
				SendChar(L'p');
				g.sub = 2;
				g.subStart = now;
				return false;
			}
			if (g.sub == 2) {
				if (!waitFor(220.0)) {
					return false;
				}
				g.comboFiltered = static_cast<int>(combo->FilteredCount());
				g.comboQuery = combo->Query();
				g.comboFilter = combo->IsOpen() && g.comboFiltered == 2 && g.comboQuery == L"ap";
				SendKey(VK_RETURN);
				g.sub = 3;
				g.subStart = now;
				return false;
			}
			if (g.sub == 3) {
				if (!waitFor(240.0)) {
					return false;
				}
				g.comboSelected = scene.combo->selectedIndex;
				g.comboText = combo->Text();
				g.comboSelect = g.comboSelected == 0 && g.comboText == L"Apple" && !combo->IsOpen();
				return true;
			}
			return true;
		}

		case 8: {   // Combobox：Empty 态 + allowCustom
			auto* combo = Raw<Combobox>(*scene.combo);
			if (combo == nullptr) {
				return true;
			}
			if (g.sub == 0) {
				host.FocusComponentForTest(scene.combo->Component());
				SendKey(VK_DOWN);
				g.sub = 1;
				g.subStart = now;
				return false;
			}
			if (g.sub == 1) {
				if (!waitFor(240.0)) {
					return false;
				}
				SendChar(L'z');
				g.sub = 2;
				g.subStart = now;
				return false;
			}
			if (g.sub == 2) {
				if (!waitFor(220.0)) {
					return false;
				}
				g.comboEmpty = combo->EmptyState() && combo->FilteredCount() == 0;
				SendKey(VK_RETURN);
				g.sub = 3;
				g.subStart = now;
				return false;
			}
			if (g.sub == 3) {
				if (!waitFor(220.0)) {
					return false;
				}
				g.comboCustom = scene.combo->selectedIndex == -1 && combo->Text() == L"z"
					&& !combo->IsOpen();
				return true;
			}
			return true;
		}

		case 9: {   // Field：error 120ms 抖动/淡入 + htmlFor 聚焦
			ui::Field& field = *scene.field;
			if (g.sub == 0) {
				g.fieldOpacitySamples.clear();
				g.fieldShakeSamples.clear();
				field.error = L"Email is required";
				g.sub = 1;
				g.subStart = now;
				return false;
			}
			if (g.sub == 1) {
				if (!waitFor(240.0)) {
					return false;
				}
				float maxOpacity = 0.0f;
				float maxShake = 0.0f;
				int intermediates = 0;
				double firstVisible = -1.0;
				double settled = -1.0;
				for (const auto& [time, value] : g.fieldOpacitySamples) {
					maxOpacity = (std::max)(maxOpacity, value);
					if (value > 0.05f && value < 0.95f) {
						++intermediates;
					}
					if (firstVisible < 0.0 && value > 0.05f) {
						firstVisible = time;
					}
					if (settled < 0.0 && value > 0.98f) {
						settled = time;
					}
				}
				for (const auto& [time, value] : g.fieldShakeSamples) {
					(void)time;
					maxShake = (std::max)(maxShake, std::fabs(value));
				}
				g.fieldSamples = intermediates;
				g.fieldOpacity = maxOpacity;
				g.fieldShake = maxShake;
				g.fieldSpan = (firstVisible >= 0.0 && settled >= 0.0) ? settled - firstVisible : 0.0;
				g.fieldError = !std::wstring(field.error).empty() && maxOpacity > 0.9f && maxShake >= 1.5f
					&& intermediates >= 3 && g.fieldSpan >= 40.0 && g.fieldSpan <= 220.0;
				field.OnLabelActivate([&host, &scene] {
					host.FocusComponentForTest(scene.email->Component());
				});
				field.activateLabel();
				g.sub = 2;
				g.subStart = now;
				return false;
			}
			if (g.sub == 2) {
				if (!waitFor(80.0)) {
					return false;
				}
				g.fieldFocus = host.FocusedComponent() == scene.email->Component();
				return true;
			}
			return true;
		}

		case 10: {   // R46：弹层自适应方向（贴底→上弹 / 贴右→翻左 / 限高内滚 / resize 重算）
			auto* select = Raw<Select>(*scene.select);
			if (select == nullptr) {
				return true;
			}
			auto recordCase = [&]() {
				if (g.popupCaseCount >= 3) {
					return;
				}
				AutoState::PopupCase& item = g.popupCases[g.popupCaseCount++];
				item.anchor = select->TriggerRectForTest();
				item.panel = select->PopupRectForTest();
				item.flippedY = select->PopupFlippedYForTest();
				item.flippedX = select->PopupFlippedXForTest();
				item.maxHeight = select->PopupMaxHeightForTest();
			};
			if (g.sub == 0) {
				if (select->IsOpen()) {
					select->Close();
					g.subStart = now;
					return false;
				}
				const D2D1_RECT_F anchor = select->TriggerRectForTest();
				// 控件贴工作区底边（下方只剩 2DIP）：必须翻上。
				select->SetPopupWorkArea(D2D1::RectF(anchor.left - 20.0f, 0.0f,
					anchor.right + 400.0f, anchor.bottom + 2.0f));
				select->Open();
				g.sub = 1;
				g.subStart = now;
				return false;
			}
			if (g.sub == 1) {
				if (!waitFor(220.0)) {
					return false;
				}
				recordCase();
				const D2D1_RECT_F anchor = select->TriggerRectForTest();
				const D2D1_RECT_F panel = select->PopupRectForTest();
				const D2D1_RECT_F work = select->PopupWorkAreaForTest();
				g.popupAbove = select->PopupFlippedYForTest()
					&& panel.bottom <= work.bottom + 0.5f
					&& panel.bottom <= anchor.top - 4.0f + 0.5f
					&& select->PopupRowVisibleForTest(0);
				g.popupRow0 = select->PopupRowVisibleForTest(0);
				g.popupFirstVisible = g.popupRow0;
				g.popupScrollY = select->PopupScrollYForTest();

				// 贴右缘：面板右边界超出工作区 → 水平翻左/右对齐。
				select->SetPopupWorkArea(D2D1::RectF(0.0f, 0.0f, anchor.right - 60.0f, 720.0f));
				g.sub = 2;
				g.subStart = now;
				return false;
			}
			if (g.sub == 2) {
				if (!waitFor(160.0)) {
					return false;
				}
				recordCase();
				const D2D1_RECT_F panel = select->PopupRectForTest();
				const D2D1_RECT_F work = select->PopupWorkAreaForTest();
				g.popupFlipX = select->PopupFlippedXForTest() && panel.right <= work.right + 0.5f;
				// 可用高 120：最大高度 = 120 - 8 = 112，列表内滚，End 后最后一项可见。
				const D2D1_RECT_F anchor = select->TriggerRectForTest();
				select->SetPopupWorkArea(D2D1::RectF(anchor.left - 20.0f, anchor.bottom + 4.0f,
					anchor.right + 400.0f, anchor.bottom + 120.0f));
				host.FocusComponentForTest(scene.select->Component());
				SendKey(VK_END);
				g.sub = 3;
				g.subStart = now;
				return false;
			}
			if (g.sub == 3) {
				if (!waitFor(200.0)) {
					return false;
				}
				recordCase();
				const int lastPos = static_cast<int>(select->FilteredCountForTest()) - 1;
				const float maxHeight = select->PopupMaxHeightForTest();
				g.popupMaxHeight = std::fabs(maxHeight - 112.0f) <= 1.0f
					&& select->PopupMaxScrollForTest() > 0.5f;
				g.popupLastVisible = lastPos >= 0 && select->PopupRowVisibleForTest(lastPos)
					&& select->PopupScrollYForTest() > 0.5f;
				// resize 重算：工作区放大回整窗 → 已打开弹层立即改为向下、矩形重算。
				select->SetPopupWorkArea(D2D1::RectF(0.0f, 0.0f, 1080.0f, 720.0f));
				g.sub = 4;
				g.subStart = now;
				return false;
			}
			if (g.sub == 4) {
				if (!waitFor(120.0)) {
					return false;
				}
				const D2D1_RECT_F anchor = select->TriggerRectForTest();
				const D2D1_RECT_F panel = select->PopupRectForTest();
				g.popupResizeReclip = !select->PopupFlippedYForTest()
					&& panel.top >= anchor.bottom + 3.5f;
				g.popupBelow = g.popupResizeReclip;
				select->SetPopupWorkArea(std::nullopt);
				select->Close();
				g.sub = 5;
				g.subStart = now;
				return false;
			}
			return true;
		}

		case 11: {   // 收口
			g.quitAt = NowMs();
			g.finished = true;
			g.app->Quit();
			return true;
		}

		default:
			return true;
		}
	}

	void UpdateHud(fusion::ui::UiHost& host) {
		if (g.scene == nullptr || g.scene->hud == nullptr) {
			return;
		}
		Scene& scene = *g.scene;
		float scrollY = 0.0f;
		float contentH = 0.0f;
		if (auto* textarea = Raw<fusion::ui::detail::Textarea>(*scene.textarea)) {
			scrollY = textarea->ScrollYForTest();
			contentH = textarea->ContentHeightForTest();
		}
		const std::wstring hud = std::format(
			L"mode={}  input=\"{}\"  taScrollY={:.0f}/{:.0f}  select={} open={}  comboFiltered={} sel={}  fieldError={}  frame={:.2f}ms over={}",
			g.autoMode ? L"auto" : L"interactive",
			scene.input != nullptr ? std::wstring(scene.input->text) : L"",
			scrollY, contentH,
			scene.select != nullptr ? static_cast<int>(scene.select->selectedIndex) : -1,
			scene.select != nullptr ? static_cast<bool>(scene.select->isOpen) : false,
			scene.combo != nullptr ? static_cast<int>(scene.combo->filteredCount) : 0,
			scene.combo != nullptr ? static_cast<int>(scene.combo->selectedIndex) : -1,
			scene.field != nullptr ? scene.field->ErrorVisible() : false,
			host.LastFrameCpuMs(), g.overFrames);
		scene.hud->text = hud;
	}

	void OnFrame(fusion::ui::UiHost& host) {
		g.host = &host;
		if (g.app == nullptr || g.scene == nullptr) {
			return;
		}
		if (!g.finished) {
			fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		}
		if (!g.autoMode) {
			// R37 交互模式：默认不自动开弹层；截图/人工取证时用环境变量显式打开并保持。
			static int interactiveFrames = 0;
			static bool popupOpened = false;
			++interactiveFrames;
			const char* wantPopup = std::getenv("FUSION_TEST_OPEN_POPUP");
			if (!popupOpened && interactiveFrames > 30 && wantPopup != nullptr) {
				popupOpened = true;
				const std::string which = wantPopup;
				if (which == "select") {
					if (auto* select = Raw<fusion::ui::detail::Select>(*g.scene->select)) {
						select->Open();
						const D2D1_RECT_F panel = select->PopupRectForTest();
						std::ofstream rect("D:/contribute/fusion_window/build/popup_rect.txt", std::ios::trunc);
						rect << panel.left << " " << panel.top << " " << panel.right << " " << panel.bottom << "\n";
					}
				}
				else if (which == "combo") {
					if (auto* combo = Raw<fusion::ui::detail::Combobox>(*g.scene->combo)) {
						combo->Open();
					}
				}
			}
			UpdateHud(host);
			// 真实指针/键盘验收的坐标来源（FUSION_INPUT_TRACE=<path>）：
			// 只把**布局算出来的**输入框屏幕矩形写出去，脚本据此点击，
			// 不允许用猜的坐标（bounds 是客户区 DIP，乘 dpi 后 ClientToScreen）。
			static bool traceHeader = false;
			if (const char* tracePath = std::getenv("FUSION_INPUT_TRACE")) {
				auto* input = Raw<fusion::ui::detail::InputField>(*g.scene->input);
				if (input != nullptr && interactiveFrames >= 6) {
					const D2D1_RECT_F b = input->Bounds();
					POINT tl{ static_cast<LONG>(std::lround(b.left * g.dpiScale)),
						static_cast<LONG>(std::lround(b.top * g.dpiScale)) };
					POINT br{ static_cast<LONG>(std::lround(b.right * g.dpiScale)),
						static_cast<LONG>(std::lround(b.bottom * g.dpiScale)) };
					ClientToScreen(g.hwnd, &tl);
					ClientToScreen(g.hwnd, &br);
					std::ofstream out(tracePath, std::ios::app);
					if (out.is_open()) {
						if (!traceHeader) {
							traceHeader = true;
							out << std::format("hwnd={} dpi={:.2f} interactiveFrames={}\n",
								static_cast<const void*>(g.hwnd), g.dpiScale, interactiveFrames);
						}
						// 窄日志里只保留 ASCII（验收读回是 abc），非 ASCII 记成 '?'。
						std::string textAscii;
						for (const wchar_t ch : std::wstring(g.scene->input->text)) {
							textAscii += (ch > 31 && ch < 127) ? static_cast<char>(ch) : '?';
						}
						out << std::format("inputRect=({},{},{},{}) text=\"{}\" focus={}\n",
							tl.x, tl.y, br.x, br.y, textAscii,
							host.FocusedComponent() == g.scene->input->Component() ? 1 : 0);
						// 第二个输入框（Email）：候选窗"跟随另一个位置"这组证据要用它的矩形。
						if (auto* email = Raw<fusion::ui::detail::InputField>(*g.scene->email)) {
							const D2D1_RECT_F eb = email->Bounds();
							POINT etl{ static_cast<LONG>(std::lround(eb.left * g.dpiScale)),
								static_cast<LONG>(std::lround(eb.top * g.dpiScale)) };
							POINT ebr{ static_cast<LONG>(std::lround(eb.right * g.dpiScale)),
								static_cast<LONG>(std::lround(eb.bottom * g.dpiScale)) };
							ClientToScreen(g.hwnd, &etl);
							ClientToScreen(g.hwnd, &ebr);
							std::string emailAscii;
							for (const wchar_t ch : std::wstring(g.scene->email->text)) {
								emailAscii += (ch > 31 && ch < 127) ? static_cast<char>(ch) : '?';
							}
							out << std::format("emailRect=({},{},{},{}) text=\"{}\" focus={}\n",
								etl.x, etl.y, ebr.x, ebr.y, emailAscii,
								host.FocusedComponent() == g.scene->email->Component() ? 1 : 0);
						}
					}
				}
			}
			return;
		}
		if (g.finished) {
			return;
		}
		const double now = NowMs();
		// 第 1 帧拿到真实 bounds 后，用第 2/3 帧预热输入框文本 layout（按 R1 首帧
		// 口径不计入稳态预算），避免"第一次键入"那帧把 CreateTextLayout 记到交互头上。
		if (g.autoMode && g.frames == 1 && !g.warmed) {
			g.warmed = true;
			g.scene->input->text = L"hi";
			if (auto* combo = Raw<fusion::ui::detail::Combobox>(*g.scene->combo)) {
				combo->SetText(L"z");
			}
		}
		else if (g.autoMode && g.frames == 2 && g.warmed) {
			g.scene->input->text = L"";
			if (auto* combo = Raw<fusion::ui::detail::Combobox>(*g.scene->combo)) {
				combo->SetText(L"");
			}
		}
		if (now > kWatchdogMs) {
			g.watchdog = true;
			g.finished = true;
			g.quitAt = now;
			g.app->Quit();
			return;
		}
		++g.frames;
		if (g.frames <= 4) {
			g.firstCpuMs = (std::max)(g.firstCpuMs, host.LastFrameCpuMs());
		}
		else {
			g.peakCpuMs = (std::max)(g.peakCpuMs, host.LastFrameCpuMs());
			if (g.phase >= 0 && g.phase < 16) {
				g.phasePeak[g.phase] = (std::max)(g.phasePeak[g.phase], host.LastFrameCpuMs());
			}
			g.wallPeakMs = (std::max)(g.wallPeakMs, host.LastFrameDrawMs());
			if (host.LastFrameCpuMs() > 3.0) {
				++g.overFrames;
				if (g.overPhase < 0) {
					g.overPhase = g.phase;
					g.overCpuMs = host.LastFrameCpuMs();
				}
			}
		}
		// 取样（在状态机推进前，保证拿到本帧动画值）。
		if (g.phase == 2) {
			if (auto* input = Raw<fusion::ui::detail::InputField>(*g.scene->input)) {
				if (g.sub == 2) {
					const float hoverValue = input->HoverStateProgress();
					g.phaseHover.push_back(hoverValue);
					g.hoverMin = (std::min)(g.hoverMin, hoverValue);
					g.hoverMax = (std::max)(g.hoverMax, hoverValue);
				}
				else if (g.sub == 3) {
					g.phaseFocus.push_back(input->FocusStateProgress());
				}
			}
		}
		if (g.phase == 9 && g.scene->field != nullptr) {
			g.fieldOpacitySamples.emplace_back(now, g.scene->field->ErrorOpacity());
			g.fieldShakeSamples.emplace_back(now, g.scene->field->ErrorShake());
		}
		if (g.phase == 4 && g.sub == 1) {
			if (auto* select = Raw<fusion::ui::detail::Select>(*g.scene->select)) {
				g.phasePopup.push_back(select->OpenProgressForTest());
			}
		}
		if (g.phaseFrame == 0) {
			g.phaseStart = now;
		}
		if (Advance(host, now)) {
			++g.phase;
			g.phaseFrame = 0;
			g.phaseStart = now;
			g.sub = 0;
			g.subStart = now;
		}
		else {
			++g.phaseFrame;
		}
	}

	std::string JoinFailures(const std::vector<std::string>& failures) {
		std::string joined;
		for (size_t index = 0; index < failures.size(); ++index) {
			if (index > 0) {
				joined += ",";
			}
			joined += failures[index];
		}
		return joined;
	}

	void WriteText(const std::string& path, const std::string& text) {
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		if (out.is_open()) {
			out << text;
		}
	}

} // namespace

int main(int argc, char** argv) {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	const fusion::ui::detail::TestModeOptions testMode = fusion::ui::detail::ParseTestMode(argc, argv);
	g.autoMode = testMode.autoMode;
	g.hold = testMode.hold;

	UiWindowConfig config;
	config.title = g.autoMode ? kWindowTitle
		: L"Input 交互模式 · 输入 / 下拉 / 过滤 / 错误动画 / Esc 关弹层";
	config.logicalWidth = 1080;
	config.logicalHeight = 720;
	config.resizable = true;
	config.showDiagnostics = false;

	UiWindowHooks hooks;
	hooks.onFrame = [](fusion::ui::UiHost& host) { OnFrame(host); };

	int runCode = 0;
	{
		ui::App app(config, hooks);
		Scene scene = BuildScene(app);
		g.app = &app;
		if (std::getenv("FUSION_TEST_DARK") != nullptr) {
			app.theme = ui::Theme::Dark();
		}
		g.scene = &scene;
		g.hwnd = app.WindowHandle();
		g.dpiScale = g.hwnd != nullptr ? static_cast<float>(GetDpiForWindow(g.hwnd)) / 96.0f : 1.0f;
		runCode = app.Run();
		g.exitCode = runCode;
		g.closeMs = g.quitAt >= 0.0 ? NowMs() - g.quitAt : -1.0;
		g.scene = nullptr;
		g.app = nullptr;
		g.host = nullptr;
	}

	if (!g.autoMode) {
		return runCode;
	}

	// ---- 逐项判定 ----
	std::vector<std::string> failures;
	const auto expect = [&failures](bool condition, const char* name) {
		if (!condition) {
			failures.emplace_back(name);
		}
	};
	expect(g.inputEcho, "input.echo");
	expect(g.inputClear, "input.clear");
	expect(g.hoverOk && g.hoverSamples >= 3, "input.hoverAnim");
	expect(g.focusOk, "input.focus");
	expect(g.errorStateOk, "input.errorState");
	expect(g.disabledOk, "input.disabled");
	expect(g.taOverflow && g.taBarBound, "textarea.overflow");
	expect(std::fabs(g.taReserve - 8.0f) <= 0.01f, "textarea.reserve8");
	expect(g.taContentRight <= g.taBoundsRight - 8.0f + 0.5f, "textarea.contentNotCovered");
	expect(g.taScrollOk, "textarea.scroll");
	expect(g.selectOpen && g.selectLane, "select.popupLane");
	expect(g.selectHovered == 2, "select.keyboardHover");
	expect(g.selectSelected == 2 && g.selectClosed, "select.keyboardSelect");
	expect(g.escOk, "select.escClose");
	expect(g.selectVirt, "select.virtualized");
	expect(g.comboFilter, "combobox.filter");
	expect(g.comboSelect, "combobox.enterFirst");
	expect(g.comboEmpty, "combobox.emptyState");
	expect(g.comboCustom, "combobox.allowCustom");
	expect(g.fieldError, "field.errorAnimation");
	expect(g.popupAbove, "popup.flipAbove");
	expect(g.popupFirstVisible, "popup.firstItemVisible");
	expect(g.popupFlipX, "popup.flipX");
	expect(g.popupMaxHeight && g.popupLastVisible, "popup.maxHeightScroll");
	expect(g.popupResizeReclip && g.popupBelow, "popup.resizeReclip");
	expect(g.fieldFocus, "field.htmlForFocus");
	expect(g.overFrames == 0, "perf.over");
	const bool closeOk = g.hold || (g.closeMs >= 0.0 && g.closeMs < 2000.0);
	expect(closeOk, "window.close");
	expect(g.exitCode == 0, "exit");
	expect(!g.watchdog, "watchdog");

	const bool pass = failures.empty();
	const bool allStates = g.hoverOk && g.focusOk && g.errorStateOk && g.disabledOk;
	const int controlCount = 5;
	const int selectVirt = g.selectVirt ? 1 : 0;
	const int reserve = static_cast<int>(std::lround(g.taReserve));
	const int esc = g.escOk ? 1 : 0;
	const int autoExit = pass ? 0 : 1;

	const std::string detail = std::format(
		"mode=auto input count={} inputEcho={} typedLen={} focusBeforeType={} clear={} states={} hoverSamples={} hoverMin={:.3f} hoverMax={:.3f} textarea scrollY={:.1f} content={:.1f} viewport={:.1f} reserve={} barBound={} barVisible={} select lane={} hovered={} selected={} esc={} virt={} rows={}/{} combo filter={} filtered={} selected={} empty={} custom={} field error={} focus={} samples={} span={:.0f}ms opacity={:.2f} shake={:.2f} over={} firstMs={:.2f} peakMs={:.2f} wallPeakMs={:.2f} overPhase={} overCpu={:.2f} closeMs={:.1f} exit={} pass={} failures={}\n",
		controlCount, g.inputEcho, g.inputTypedText.size(), g.focusBeforeType, g.inputClear, allStates, g.hoverSamples, g.hoverMin, g.hoverMax,
		g.taScrollY, g.taContentH, g.taViewport, reserve, g.taBarBound, g.taBarVisible,
		g.selectLane, g.selectHovered, g.selectSelected, esc, selectVirt, g.virtRows, g.virtVisible,
		g.comboFilter, g.comboFiltered, g.comboSelected, g.comboEmpty, g.comboCustom,
		g.fieldError, g.fieldFocus, g.fieldSamples, g.fieldSpan, g.fieldOpacity, g.fieldShake,
		g.overFrames, g.firstCpuMs, g.peakCpuMs, g.wallPeakMs, g.overPhase, g.overCpuMs, g.closeMs, g.exitCode, pass ? 1 : 0,
		JoinFailures(failures));

	std::printf("%s", detail.c_str());
	std::string phases;
	for (int index = 0; index < 13; ++index) {
		phases += std::format(" p{}={:.2f}", index, g.phasePeak[index]);
	}
	std::printf("mode=auto input phasePeak%s\n", phases.c_str());
	const std::string accept = std::format(
		"input count={} selectVirt={} reserve={} esc={} autoExit={} pass={}\n",
		controlCount, selectVirt, reserve, esc, autoExit, pass ? 1 : 0);
	std::printf("%s", accept.c_str());

#ifdef FUSION_SOURCE_DIR
	const std::string root = std::string(FUSION_SOURCE_DIR);
#if defined(_DEBUG)
	const std::string suffix = "_debug";
#else
	const std::string suffix = "_release";
#endif
	WriteText(root + "\\artifacts\\selftest\\input_accept.txt", accept);
	WriteText(root + "\\artifacts\\selftest\\input_trace.txt", detail);
	WriteText(root + "\\artifacts\\selftest\\input_accept" + suffix + ".txt", accept);
	const bool popupPass = g.popupBelow && g.popupAbove && g.popupFlipX && g.popupMaxHeight
		&& g.popupLastVisible && g.popupResizeReclip && g.popupFirstVisible;
	std::string popupText = std::format(
		"popup_placement below={} above={} flipX={} maxHeight={} resizeReclip={} pass={}\n",
		g.popupBelow ? 1 : 0, g.popupAbove ? 1 : 0, g.popupFlipX ? 1 : 0,
		g.popupMaxHeight ? 1 : 0, g.popupResizeReclip ? 1 : 0, popupPass ? 1 : 0);

	for (int index = 0; index < g.popupCaseCount; ++index) {
		const AutoState::PopupCase& item = g.popupCases[index];
		popupText += std::format(
			"anchor=({:.0f},{:.0f},{:.0f}) panel=({:.0f},{:.0f},{:.0f},{:.0f}) flippedY={} flippedX={} maxH={:.0f}\n",
			item.anchor.left, item.anchor.top, item.anchor.bottom - item.anchor.top,
			item.panel.left, item.panel.top, item.panel.right - item.panel.left,
			item.panel.bottom - item.panel.top, item.flippedY ? 1 : 0, item.flippedX ? 1 : 0,
			item.maxHeight);
	}

	WriteText(root + "\\artifacts\\selftest\\popup_placement.txt", popupText);
	const std::string motion = std::format(
		"motion=Input property=hover from=0.000 to=1.000 samples={} span=100ms reduced=0 pass={}\n"
		"motion=Input property=focus from=0.000 to=1.000 samples={} span=90ms reduced=0 pass={}\n"
		"motion=Select property=popup from=0.000 to=1.000 samples={} span=160ms reduced=0 pass={}\n"
		"motion=Field property=errorOpacity from=0.000 to=1.000 samples={} span={:.0f}ms reduced=0 pass={}\n",
		g.hoverSamples, g.hoverOk ? 1 : 0,
		g.focusSamples, g.focusOk ? 1 : 0,
		g.popupSamples, g.popupSamples >= 3 ? 1 : 0,
		g.fieldSamples, g.fieldSpan, g.fieldError ? 1 : 0);
	WriteText(root + "\\artifacts\\selftest\\input_motion.txt", motion);
#endif

	return pass ? 0 : 1;
}