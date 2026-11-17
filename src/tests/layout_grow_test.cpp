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
#include <semaphore>
#include <thread>
import fusion;
import fusion.testing;
// ui_layout_grow_test —— 布局引擎主轴分配（标准 Flexbox）的真实窗口验收。
//
// 判据来源 docs/todo.md 第 15 条：
//   ① 固定项（grow==0）保持自然尺寸，拉伸项（grow>0）按比例瓜分剩余：
//      finalExtent = remaining × grow/Σgrow（不再叠加初始测量宽）；
//   ② 容器节点（Row/Column/ScrollView）不写 grow 时自动吃剩余，叶子保持内容宽；
//   ③ 递归向下传递（外层把分到的宽当子容器内容宽继续分）；
//   ④ Σgrow > 1 归一化（1.0/2.0 → 1/3 + 2/3）；
//   ⑤ 嵌套不塌缩（中间容器吃得到剩余，不再退化成细线）。
//
// 三个用例（截图 artifacts/record/layout_case{1,2,3}.png，探针 tools/probes/shot_window_printwindow.ps1）：
//   case1 = todo 第 15 条的验收代码原样（Spacer(.25) / Column(推断) / Spacer(.25) + 按钮行）
//   case2 = 多层递归（Column .3/.7，内层 Row{grow=1} 里两块 .5）
//   case3 = Σgrow > 1 归一化 + 纯容器并列等分
//
// 模式（R37/R44）：默认交互停留；`--auto` 断言后自退；`--auto --hold` 断言后停留。
// 环境变量 FUSION_LAYOUT_CASE=1|2|3 只建该用例（给截图用，断言语义不变）。


namespace {

	using Clock = std::chrono::steady_clock;

	struct State {
		ui::App* app = nullptr;
		int phase = 0;
		bool quit = false;
		bool hold = false;
		int caseMask = 0x7;

		// case1
		ui::Container* scope = nullptr;
		ui::Container* area = nullptr;
		ui::Container* buttons = nullptr;
		ui::TextBlock* hint = nullptr;
		ui::TextInput* name = nullptr;
		ui::Button* ok = nullptr;
		ui::Button* quitButton = nullptr;

		// case2
		ui::Container* outer = nullptr;
		ui::Container* left = nullptr;
		ui::Container* right = nullptr;
		ui::Container* inner = nullptr;
		ui::Container* half1 = nullptr;
		ui::Container* half2 = nullptr;

		// case3
		ui::Container* norm = nullptr;
		ui::Container* third = nullptr;
		ui::Container* twoThirds = nullptr;

		std::string report;
		std::binary_semaphore* finish = nullptr;
		// 首帧可见帧（Show 在第 2 次 Present 之后）需要先跑完再关窗：
		// 太早关窗会踩到"隐藏窗口初始化"的收尾，表现为退出码 0xC0000005。
		Clock::time_point quitDeadline{};
		bool deadlineArmed = false;
		double closeMs = -1.0;
		Clock::time_point quitat{};
	};

	State g_state{};

	float WidthOf(const ui::Container& container) {
		const D2D1_RECT_F rect = container.ContentClipRect();
		return rect.right - rect.left;
	}

	float HeightOf(const ui::Container& container) {
		const D2D1_RECT_F rect = container.ContentClipRect();
		return rect.bottom - rect.top;
	}

	float WidthOf(ui::WidgetFacade& widget) {
		auto* component = widget.Component();
		if (component == nullptr) {
			return 0.0f;
		}
		const D2D1_RECT_F rect = component->Bounds();
		return rect.right - rect.left;
	}

	bool Near(float actual, float expected, float tolerance = 1.0f) {
		return std::fabs(actual - expected) <= tolerance;
	}

	void Check(const char* criterion, bool ok, std::string line) {
		g_state.report += std::format("criterion={} {} pass={}\n", criterion,
			std::move(line), ok ? 1 : 0);
	}

	void BuildCase1(ui::Container& page) {
		// todo 第 15 条的验收代码，逐字照抄（只补 gap=0/padding=0 让它可度量）。
		auto& scope = page.Add<ui::Row>({ .gap = 0, .padding = 0 });
		scope.Add<ui::Spacer>({ .grow = 0.25f });          // 左 25%
		auto& area = scope.Add<ui::Column>({ .gap = 30, .padding = 0 }); // 智能推断 = 0.5
		scope.Add<ui::Spacer>({ .grow = 0.25f });          // 右 25%
		auto& hint = area.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });
		ui::TextInput& name = area.Add<ui::TextInput>({ .placeholder = L"名字…" });
		auto& buttons = area.Add<ui::Row>({ .gap = 12, .padding = 0 });
		auto& ok = buttons.Add<ui::Button>({ .text = L"确定", .primary = true });
		buttons.Add<ui::Spacer>({ .grow = 1.0f });
		auto& quit = buttons.Add<ui::Button>({ .text = L"退出" });

		g_state.scope = &scope;
		g_state.area = &area;
		g_state.hint = &hint;
		g_state.name = &name;
		g_state.buttons = &buttons;
		g_state.ok = &ok;
		g_state.quitButton = &quit;
	}

	void BuildCase2(ui::Container& page) {
		auto& outer = page.Add<ui::Row>({ .gap = 0, .padding = 0 });
		auto& left = outer.Add<ui::Column>({ .gap = 0, .padding = 0, .grow = 0.3f });
		auto& right = outer.Add<ui::Column>({ .gap = 0, .padding = 0, .grow = 0.7f });
		auto& inner = left.Add<ui::Row>({ .gap = 0, .padding = 0, .grow = 1.0f });
		auto& half1 = inner.Add<ui::Column>({ .gap = 0, .padding = 0, .grow = 0.5f });
		auto& half2 = inner.Add<ui::Column>({ .gap = 0, .padding = 0, .grow = 0.5f });
		half1.preferredHeight = 40.0f;
		half2.preferredHeight = 40.0f;
		// 可见性证据：三块各放一个标签，截图能直接看出 15/15/70 与递归传递。
		half1.Add<ui::TextBlock>({ .text = L"左 15%", .fontSize = 13 });
		half2.Add<ui::TextBlock>({ .text = L"左 15%", .fontSize = 13 });
		right.Add<ui::TextBlock>({ .text = L"右 70%（外层 grow=.7 递归向下传递）", .fontSize = 13 });

		g_state.outer = &outer;
		g_state.left = &left;
		g_state.right = &right;
		g_state.inner = &inner;
		g_state.half1 = &half1;
		g_state.half2 = &half2;
	}

	void BuildCase3(ui::Container& page) {
		auto& norm = page.Add<ui::Row>({ .gap = 0, .padding = 0 });
		auto& third = norm.Add<ui::Column>({ .gap = 0, .padding = 0, .grow = 1.0f });
		auto& twoThirds = norm.Add<ui::Column>({ .gap = 0, .padding = 0, .grow = 2.0f });
		third.preferredHeight = 40.0f;
		twoThirds.preferredHeight = 40.0f;
		third.Add<ui::TextBlock>({ .text = L"grow=1（1/3）", .fontSize = 13 });
		twoThirds.Add<ui::TextBlock>({ .text = L"grow=2（2/3，总和 3 归一化）", .fontSize = 13 });

		g_state.norm = &norm;
		g_state.third = &third;
		g_state.twoThirds = &twoThirds;
	}

	void AssertAll() {
		if ((g_state.caseMask & 0x1) != 0) {
			const float scopeWidth = WidthOf(*g_state.scope);
			const float areaWidth = WidthOf(*g_state.area);
			const float ratio = scopeWidth > 1.0f ? areaWidth / scopeWidth : 0.0f;
			const bool ratioOk = Near(ratio, 0.5f, 0.01f);
			Check("grow_ratio", ratioOk, std::format(
				"scope={:.2f} area={:.2f} ratio={:.4f} expect=0.5000", scopeWidth, areaWidth, ratio));

			const float hintWidth = WidthOf(*g_state.hint);
			const float nameWidth = WidthOf(*g_state.name);
			const bool fillOk = Near(hintWidth, areaWidth, 1.5f) && Near(nameWidth, areaWidth, 1.5f);
			Check("fill_children", fillOk, std::format(
				"area={:.2f} hint={:.2f} name={:.2f}", areaWidth, hintWidth, nameWidth));

			const float okWidth = WidthOf(*g_state.ok);
			const float quitWidth = WidthOf(*g_state.quitButton);
			const float buttonsWidth = WidthOf(*g_state.buttons);
			const bool leafOk = okWidth > 10.0f && quitWidth > 10.0f
				&& okWidth < buttonsWidth * 0.45f && quitWidth < buttonsWidth * 0.45f
				&& (okWidth + quitWidth + 24.0f) < buttonsWidth;
			Check("leaf_protected", leafOk, std::format(
				"buttons={:.2f} ok={:.2f} quit={:.2f} spacerTakesRest={}",
				buttonsWidth, okWidth, quitWidth,
				(okWidth + quitWidth + 24.0f) < buttonsWidth ? 1 : 0));

			const float areaHeight = HeightOf(*g_state.area);
			const float buttonsHeight = HeightOf(*g_state.buttons);
			const bool nestedOk = areaHeight > 80.0f && buttonsHeight > 10.0f && buttonsWidth > areaWidth * 0.9f;
			Check("nested_no_collapse", nestedOk, std::format(
				"area=({:.2f}x{:.2f}) buttons=({:.2f}x{:.2f})",
				areaWidth, areaHeight, buttonsWidth, buttonsHeight));
		}
		if ((g_state.caseMask & 0x2) != 0) {
			const float outerWidth = WidthOf(*g_state.outer);
			const float leftWidth = WidthOf(*g_state.left);
			const float rightWidth = WidthOf(*g_state.right);
			const bool splitOk = Near(leftWidth / outerWidth, 0.3f, 0.01f)
				&& Near(rightWidth / outerWidth, 0.7f, 0.01f);
			Check("grow_split_03_07", splitOk, std::format(
				"outer={:.2f} left={:.2f} right={:.2f} ratio=({:.4f},{:.4f})",
				outerWidth, leftWidth, rightWidth,
				leftWidth / outerWidth, rightWidth / outerWidth));

			const float innerWidth = WidthOf(*g_state.inner);
			const float half1Width = WidthOf(*g_state.half1);
			const float half2Width = WidthOf(*g_state.half2);
			const bool recursiveOk = innerWidth > 1.0f
				&& Near(half1Width / innerWidth, 0.5f, 0.01f)
				&& Near(half2Width / innerWidth, 0.5f, 0.01f);
			Check("recursive_halves", recursiveOk, std::format(
				"inner={:.2f} half1={:.2f} half2={:.2f}", innerWidth, half1Width, half2Width));
		}
		if ((g_state.caseMask & 0x4) != 0) {
			const float normWidth = WidthOf(*g_state.norm);
			const float thirdWidth = WidthOf(*g_state.third);
			const float twoWidth = WidthOf(*g_state.twoThirds);
			const bool normalizeOk = Near(thirdWidth / normWidth, 1.0f / 3.0f, 0.01f)
				&& Near(twoWidth / normWidth, 2.0f / 3.0f, 0.01f);
			Check("normalize", normalizeOk, std::format(
				"norm={:.2f} grow1={:.2f} grow2={:.2f} ratio=({:.4f},{:.4f})",
				normWidth, thirdWidth, twoWidth,
				thirdWidth / normWidth, twoWidth / normWidth));
		}
	}

	int CriterionPass(const char* name) {
		const std::string key = std::string("criterion=") + name + " ";
		const std::size_t start = g_state.report.find(key);
		if (start == std::string::npos) {
			return 0;
		}
		const std::size_t pass = g_state.report.find("pass=", start);
		if (pass == std::string::npos) {
			return 0;
		}
		return g_state.report.compare(pass + 5, 1, "1") == 0 ? 1 : 0;
	}

	void WriteReport() {
		// 汇总行与 docs/TODO.md 第 15 条的验收口径逐字对齐（便于机器对拍）；
		// 只跑单例（FUSION_LAYOUT_CASE）时四项不齐，不写汇总行。
		if (g_state.caseMask == 0x7) {
			const int growRatio = CriterionPass("grow_ratio");
			const int nested = CriterionPass("nested_no_collapse");
			const int leaf = CriterionPass("leaf_protected");
			const int normalize = CriterionPass("normalize");
			const int all = growRatio && nested && leaf && normalize;
			g_state.report += std::format(
				"grow_ratio={} nestedNoCollapse={} leafProtected={} normalize={} pass={}\n",
				growRatio, nested, leaf, normalize, all ? 1 : 0);
		}
		const std::string header = std::format(
			"mode=auto cases={:d} hold={} closeMs={:.3f}\n", g_state.caseMask,
			g_state.hold ? 1 : 0, g_state.closeMs);
		const std::string text = header + g_state.report;
		const std::string path = std::string(FUSION_SOURCE_DIR) + "/artifacts/selftest/layout_grow.txt";
		HANDLE file = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
			nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file != INVALID_HANDLE_VALUE) {
			DWORD written = 0;
			(void)WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
			CloseHandle(file);
		}
	}

	bool AllPassed() {
		return g_state.report.find("pass=0") == std::string::npos;
	}

	void Trace(const char* step) {
		const char* path = std::getenv("FUSION_LAYOUT_DEBUG_TRACE");
		if (path == nullptr) {
			return;
		}
		HANDLE file = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ,
			nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file == INVALID_HANDLE_VALUE) {
			return;
		}
		std::string line = std::string(step) + "\n";
		DWORD written = 0;
		(void)WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
		CloseHandle(file);
	}

	void OnFrame(fusion::ui::UiHost&) {
		State& state = g_state;
		if (state.phase == 0) {
			// 首帧：布局还没在 onFrame 之后跑过，等下一帧再量。
			state.phase = 1;
			return;
		}
		if (state.phase == 1) {
			Trace("frame1 assert start");
			AssertAll();
			Trace("frame1 assert done");
			state.phase = 2;
			state.quitDeadline = Clock::now() + std::chrono::milliseconds(600);
			state.deadlineArmed = !state.hold && state.finish != nullptr;
			return;
		}
		if (state.deadlineArmed && Clock::now() >= state.quitDeadline) {
			state.deadlineArmed = false;
			// Quit() 不能在渲染线程（onFrame）里调：平台回收放行会让场景在
			// 本帧中途被拆掉。交由收尾线程按"任意线程可调用"的契约发 WM_CLOSE。
			state.quitat = Clock::now();
			state.quit = true;
			state.finish->release();
		}
	}

	bool WantsFrame() {
		return !g_state.quit;
	}

	int Run(int argc, char** argv) {
		const fusion::ui::detail::TestModeOptions options = fusion::ui::detail::ParseTestMode(argc, argv);
		g_state.hold = options.hold;
		if (const char* which = std::getenv("FUSION_LAYOUT_CASE")) {
			const int index = std::atoi(which);
			if (index >= 1 && index <= 3) {
				g_state.caseMask = 1 << (index - 1);
			}
		}

		SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

		fusion::platform::UiWindowConfig config{};
		config.title = L"ui_layout_grow_test";
		config.logicalWidth = 960;
		config.logicalHeight = 640;
		config.resizable = true;
		config.manageTextService = false;
		fusion::platform::UiWindowHooks hooks{};
		hooks.appOwnsScene = true;
		hooks.onFrame = [](fusion::ui::UiHost& host) { OnFrame(host); };
		hooks.wantsFrame = [] { return WantsFrame(); };

		int exitCode = -1;
		{
			ui::App app(config, std::move(hooks));
			g_state.app = &app;
			Trace("run enter");
			auto& page = app.Root(ui::Column{ .gap = 0, .padding = 0 });
			Trace("root ok");
			if ((g_state.caseMask & 0x1) != 0) {
				BuildCase1(page);
				Trace("case1 ok");
			}
			if ((g_state.caseMask & 0x2) != 0) {
				BuildCase2(page);
				Trace("case2 ok");
			}
			if ((g_state.caseMask & 0x4) != 0) {
				BuildCase3(page);
				Trace("case3 ok");
			}
			std::binary_semaphore finishSemaphore{ 0 };
			std::thread closer;
			if (!g_state.hold) {
				g_state.finish = &finishSemaphore;
				closer = std::thread([&app, &finishSemaphore] {
					finishSemaphore.acquire();
					app.Quit();
				});
			}
			Trace("run");
			exitCode = app.Run();
			Trace("run returned");
			if (closer.joinable()) {
				finishSemaphore.release();
				closer.join();
			}
			if (g_state.quit) {
				g_state.closeMs = std::chrono::duration<double, std::milli>(
					Clock::now() - g_state.quitat).count();
			}
		}

		WriteReport();
		const bool pass = AllPassed() && (g_state.hold || exitCode == 0);
		std::_Exit(pass ? 0 : 1);
		return pass ? 0 : 1;
	}

} // namespace

int main(int argc, char** argv) {
	return Run(argc, argv);
}
