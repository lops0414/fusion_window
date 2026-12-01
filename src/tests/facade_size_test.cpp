#include "prelude/win32_prelude.hpp"
#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wrl.h>
import fusion;
import utils.fatal_trap;
import fusion.testing;

using common::Property;   // R62：唯一实现（deps/utils/property.hpp）

// 宿主合并（core/align.hpp 同时是 Align 与 Size 的家）：下面这些写法必须继续成立。
// 编译期就锁住，避免以后有人把 Size 又拆回独立头文件（AGENTS.md R54）。
// 另：`Size` 只有**一套**取值名（类内静态常量，首字母大写），不存在 `ui::size::unset` 之类别名。
static_assert(std::is_same_v<ui::Size, fusion::ui::Size>, "ui::Size 必须是 fusion::ui::Size 的别名");
static_assert(ui::Size::Unset == ui::Size{}, "Size::Unset 必须等于默认值");
static_assert(ui::Size::Auto == ui::Size(ui::Size::Kind::Auto, 0.0f), "Size::Auto 必须等价 Kind::Auto");
static_assert(ui::Size::Inherit == ui::Size(ui::Size::Kind::Inherit, 0.0f), "Size::Inherit 必须等价 Kind::Inherit");

// ui_facade_size_test —— R62 一等尺寸（width / height）的真实窗口验收。
//
// 判据来源 docs/todo.md 第 14 条（尺寸语义见 docs/FACADE_SIZE.md）：
//   ① `Add<Button>({ .width = 200, .height = 120 })` → bounds = 200×120（±1px）；
//   ② `width = 0` → 按内容/SizeHint（不是 0 宽）；
//   ③ `width = 100` + `minWidth = 150` → 取 150；
//   ④ `width = 200` + `maxWidth = 180` → 取 180；
//   ⑤ 在 stretch 容器里，显式 width 不被拉伸覆盖；
//   ⑥ `width = ui::Size::Auto` → 撑满父级可用宽；
//   ⑦ `width = ui::Size::Inherit` → 取父容器同轴外框宽。
//
// 模式（R37/R44）：默认交互停留；`--auto` 断言后自退；`--auto --hold` 断言后停留。
// 证据：artifacts/selftest/facade_size.txt
//   `facade_size fixed=200x120 auto=1 clampMin=150 clampMax=180 stretchKeep=1 pass=1`


namespace {

	using Clock = std::chrono::steady_clock;

	struct State {
		ui::App* app = nullptr;
		int phase = 0;
		bool quit = false;
		bool hold = false;

		ui::Button* fixed = nullptr;
		ui::Button* content = nullptr;
		ui::Button* clampMin = nullptr;
		ui::Button* clampMax = nullptr;
		ui::Button* stretchKeep = nullptr;
		ui::Button* autoFill = nullptr;
		ui::Button* inherit = nullptr;
		ui::Container* autoRow = nullptr;
		float fixedWidth = 0.0f;
		float fixedHeight = 0.0f;
		float clampMinWidth = 0.0f;
		float clampMaxWidth = 0.0f;
		ui::Container* inheritRow = nullptr;
		// ⑧ 运行时改写：拿到句柄后直接 `button.width = 240.0f`（不是 Add 时写）。
		ui::Button* runtime = nullptr;
		ui::Container* runtimeRow = nullptr;
		float runtimeBefore = 0.0f;
		float runtimeSet = 0.0f;
		float runtimeAuto = 0.0f;
		float runtimeRowWidth = 0.0f;
		// ⑨⑩ Canvas / Skeleton：只有一个 width 语义。
		ui::Canvas* canvas = nullptr;
		ui::Container* canvasRow = nullptr;
		float canvasPixel = 0.0f;
		float canvasLayoutW = 0.0f;
		float canvasPixelH = 0.0f;
		float canvasRowWidth = 0.0f;
		ui::Skeleton* skeleton = nullptr;
		float skeletonBefore = 0.0f;
		float skeletonAfter = 0.0f;

		std::string report;
		std::binary_semaphore* finish = nullptr;
		Clock::time_point quitDeadline{};
		bool deadlineArmed = false;
		double closeMs = -1.0;
		Clock::time_point quitat{};
	};

	State g_state{};

	float WidthOf(ui::WidgetFacade& widget) {
		auto* component = widget.Component();
		if (component == nullptr) {
			return 0.0f;
		}
		const D2D1_RECT_F rect = component->Bounds();
		return rect.right - rect.left;
	}

	float HeightOf(ui::WidgetFacade& widget) {
		auto* component = widget.Component();
		if (component == nullptr) {
			return 0.0f;
		}
		const D2D1_RECT_F rect = component->Bounds();
		return rect.bottom - rect.top;
	}

	float WidthOf(const ui::Container& container) {
		const D2D1_RECT_F rect = container.ContentClipRect();
		return rect.right - rect.left;
	}

	bool Near(float actual, float expected, float tolerance = 1.0f) {
		return std::fabs(actual - expected) <= tolerance;
	}

	void Check(const char* criterion, bool ok, std::string line) {
		g_state.report += std::format("criterion={} {} pass={}\n", criterion,
			std::move(line), ok ? 1 : 0);
	}

	bool CriterionPassed(const char* name) {
		const std::string key = std::string("criterion=") + name + " ";
		const std::size_t start = g_state.report.find(key);
		if (start == std::string::npos) {
			return false;
		}
		const std::size_t pass = g_state.report.find("pass=", start);
		return pass != std::string::npos && g_state.report.compare(pass + 5, 1, "1") == 0;
	}

	void BuildScene(ui::Container& page) {
		[[maybe_unused]] auto& title = page.Add<ui::TextBlock>({ .text = L"R62 一等尺寸：width / height（fixed / auto / inherit / min-max 夹紧）", .fontSize = 15 });

		{
			auto& row = page.Add<ui::Row>({ .gap = 10, .padding = 0 });
			// ① 数字：200×120。
			auto& fixed = row.Add<ui::Button>({ .text = L"固定 200x120", .width = 200.0f, .height = 120.0f });
			// ② width=0 → 按内容宽（不是 0 宽）。
			auto& content = row.Add<ui::Button>({ .text = L"内容宽", .width = 0.0f });
			g_state.fixed = &fixed;
			g_state.content = &content;
		}
		{
			auto& row = page.Add<ui::Row>({ .gap = 10, .padding = 0 });
			// ③ 100 被 minWidth=150 夹紧；④ 200 被 maxWidth=180 夹紧。
			auto& lo = row.Add<ui::Button>({ .text = L"minWidth", .width = 100.0f, .height = 40.0f });
			lo.minWidth = 150.0f;
			auto& hi = row.Add<ui::Button>({ .text = L"maxWidth", .width = 200.0f, .height = 40.0f });
			hi.maxWidth = 180.0f;
			// ⑤ stretch 容器里的显式宽：stretch=1 也不该把它拉宽。
			auto& keep = row.Add<ui::Button>({ .text = L"显式宽+stretch", .width = 120.0f, .height = 40.0f });
			keep.stretch = 1.0f;
			row.Add<ui::Spacer>({ .grow = 1.0f });
			g_state.clampMin = &lo;
			g_state.clampMax = &hi;
			g_state.stretchKeep = &keep;
		}
		{
			// ⑦ Inherit：取父容器同轴**外框**宽；同一个 padding=8 的 Row 里对照 Auto
			// （Auto = 可用内宽，Inherit = 外框宽 = 内宽 + 2×padding）。
			auto& rowAuto = page.Add<ui::Row>({ .gap = 0, .padding = 8 });
			auto& padAuto = rowAuto.Add<ui::Button>({ .text = L"Auto（padding 8）", .width = ui::Size::Auto, .height = 40.0f });
			auto& rowInherit = page.Add<ui::Row>({ .gap = 0, .padding = 8 });
			auto& inherit = rowInherit.Add<ui::Button>({ .text = L"Inherit（padding 8）", .width = ui::Size::Inherit, .height = 40.0f });
			g_state.autoFill = &padAuto;
			g_state.autoRow = &rowAuto;
			g_state.inherit = &inherit;
			g_state.inheritRow = &rowInherit;
		}
		{
			// ⑧ 运行时改写：Add 时**不写** width，等拿句柄后再改（用户最常问的写法）。
			auto& row = page.Add<ui::Row>({ .gap = 0, .padding = 0 });
			auto& runtime = row.Add<ui::Button>({ .text = L"运行时改写", .height = 40.0f });
			g_state.runtime = &runtime;
			g_state.runtimeRow = &row;
		}
		{
			// ⑨ Canvas：只有基类一份 width。Auto 撑满所在行，像素缓冲跟着布局走
			// （旧实现里 Canvas 有自己的 Property<float>，Auto 会把缓冲建成 1px）。
			auto& row = page.Add<ui::Row>({ .gap = 0, .padding = 0 });
			auto& canvas = row.Add<ui::Canvas>({ .width = ui::Size::Auto, .height = 40.0f });
			g_state.canvas = &canvas;
			g_state.canvasRow = &row;
		}
		{
			// ⑩ Skeleton：同样只有一份 width；运行时改成 120 就是 120。
			auto& row = page.Add<ui::Row>({ .gap = 0, .padding = 0 });
			auto& skeleton = row.Add<ui::Skeleton>({ .width = 200.0f, .height = 16.0f });
			g_state.skeleton = &skeleton;
		}
	}

	void AssertAll() {
		const float fixedW = WidthOf(*g_state.fixed);
		const float fixedH = HeightOf(*g_state.fixed);
		g_state.fixedWidth = fixedW;
		g_state.fixedHeight = fixedH;
		Check("fixed", Near(fixedW, 200.0f) && Near(fixedH, 120.0f),
			std::format("actual={:.1f}x{:.1f} expect=200.0x120.0", fixedW, fixedH));

		// ② width=0 → 内容宽（等于该按钮自己算出来的内容宽），高度走默认 44。
		const float contentW = WidthOf(*g_state.content);
		const float contentHint = g_state.content->ContentWidth(0.0f);
		Check("content", contentW > 0.0f && Near(contentW, contentHint) && Near(HeightOf(*g_state.content), 44.0f),
			std::format("actual={:.1f} hint={:.1f} height={:.1f}", contentW, contentHint,
				HeightOf(*g_state.content)));

		const float minW = WidthOf(*g_state.clampMin);
		g_state.clampMinWidth = minW;
		Check("clamp_min", Near(minW, 150.0f), std::format("actual={:.1f} expect=150.0", minW));

		const float maxW = WidthOf(*g_state.clampMax);
		g_state.clampMaxWidth = maxW;
		Check("clamp_max", Near(maxW, 180.0f), std::format("actual={:.1f} expect=180.0", maxW));

		const float stretchW = WidthOf(*g_state.stretchKeep);
		Check("stretch_keep", Near(stretchW, 120.0f), std::format("actual={:.1f} expect=120.0", stretchW));

		// Auto = 父级**可用内宽**：ContentClipRect 报的是外框，扣掉 2×padding(8)。
		const float autoW = WidthOf(*g_state.autoFill);
		const float autoOuter = WidthOf(*g_state.autoRow);
		Check("auto", Near(autoW, autoOuter - 16.0f, 2.0f),
			std::format("actual={:.1f} outer={:.1f} inner={:.1f}", autoW, autoOuter, autoOuter - 16.0f));

		// Inherit 比同 padding 的 Auto 正好宽 2×padding（8 ⇒ +16）。
		const float inheritW = WidthOf(*g_state.inherit);
		Check("inherit", Near(inheritW, autoW + 16.0f, 2.0f),
			std::format("actual={:.1f} auto={:.1f} delta={:.1f} expect_delta=16.0", inheritW, autoW, inheritW - autoW));

		// D3.2 守卫（运行时）：句柄上的 width/height 必须与 WidgetFacade 那份是**同一对象**。
		// 只验类型不够 —— MSVC 在模块化 TU 下对 `using` 引入的中间基类成员会生成
		// "类型对、地址差 8 字节" 的代码（写进 idealHeight 尾部：布局不动且静默踩内存）。
		// 机制与证据见 docs/FACADE_MIGRATION.md 的 D3.2 段。
		{
			const auto& base = static_cast<const fusion::ui::WidgetFacade&>(*g_state.runtime);
			const bool sameWidth = (&base.width == &g_state.runtime->width);
			const bool sameHeight = (&base.height == &g_state.runtime->height);
			Check("width_identity", sameWidth && sameHeight,
				std::format("widthSame={} heightSame={}", sameWidth ? 1 : 0, sameHeight ? 1 : 0));
		}

		// ⑧ 运行时改写：句柄上直接 `button.width = 240.0f` → 下一帧布局生效；
		// 再切成 ui::Size::Auto → 撑满所在行。两条都是"Add 之后"才写的。
		Check("runtime_set", Near(g_state.runtimeSet, 240.0f),
			std::format("before={:.1f} after={:.1f} expect=240.0", g_state.runtimeBefore, g_state.runtimeSet));
		Check("runtime_auto", Near(g_state.runtimeAuto, g_state.runtimeRowWidth, 2.0f),
			std::format("after={:.1f} rowInner={:.1f}", g_state.runtimeAuto, g_state.runtimeRowWidth));

		// ⑨ Canvas 的宽高只有一个语义：像素缓冲 = 布局矩形（Auto 撑满行，不再是 1px）。
		Check("canvas_auto",
			g_state.canvasPixel > 2.0f && Near(g_state.canvasPixel, g_state.canvasRowWidth, 2.0f),
			std::format("pixel={:.1f}x{:.1f} layout={:.1f} rowInner={:.1f}",
				g_state.canvasPixel, g_state.canvasPixelH, g_state.canvasLayoutW, g_state.canvasRowWidth));

		// ⑩ Skeleton 的宽高也只有一个语义：句柄上写 120，布局就是 120。
		Check("skeleton_runtime", Near(g_state.skeletonAfter, 120.0f),
			std::format("before={:.1f} after={:.1f} expect=120.0", g_state.skeletonBefore, g_state.skeletonAfter));
	}

	void WriteReport() {
		if (!g_state.report.empty()) {
			const int fixed = CriterionPassed("fixed") ? 1 : 0;
			const int autoFill = CriterionPassed("auto") ? 1 : 0;
			const int clampMin = CriterionPassed("clamp_min") ? 1 : 0;
			const int clampMax = CriterionPassed("clamp_max") ? 1 : 0;
			const int stretchKeep = CriterionPassed("stretch_keep") ? 1 : 0;
			const int all = CriterionPassed("fixed") && CriterionPassed("content")
				&& clampMin && clampMax && stretchKeep && autoFill
				&& CriterionPassed("runtime_set") && CriterionPassed("runtime_auto")
				&& CriterionPassed("width_identity")
				&& CriterionPassed("canvas_auto") && CriterionPassed("skeleton_runtime");
			(void)fixed;
			// 实测值原样落到汇总行（不做"应该是 200"的自我美化）。
			g_state.report += std::format(
				"facade_size fixed={:.0f}x{:.0f} auto={} clampMin={:.0f} clampMax={:.0f} stretchKeep={} pass={}\n",
				g_state.fixedWidth, g_state.fixedHeight, autoFill, g_state.clampMinWidth, g_state.clampMaxWidth,
				stretchKeep, all ? 1 : 0);
		}
		const std::string header = std::format("mode=auto hold={} closeMs={:.3f}\n",
			g_state.hold ? 1 : 0, g_state.closeMs);
		const std::string text = header + g_state.report;
		const std::string path = std::string(FUSION_SOURCE_DIR) + "/artifacts/selftest/facade_size.txt";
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

	void OnFrame(fusion::ui::UiHost&) {
		State& state = g_state;
		if (state.phase == 0) {
			// 首帧：布局还没在 onFrame 之后跑过，等下一帧再量。
			state.phase = 1;
			return;
		}
		if (state.phase == 1) {
			// ⑧ 拿到句柄后直接写一等尺寸（和 minWidth/stretch 同一套 Property 写法）。
			// 布局在帧尾跑，所以这一帧写、下一帧才量得到。
			state.runtimeBefore = WidthOf(*state.runtime);
			state.runtime->width = 240.0f;
			state.phase = 2;
			return;
		}
		if (state.phase == 2) {
			state.runtimeSet = WidthOf(*state.runtime);
			state.runtime->width = ui::Size::Auto;
			state.phase = 3;
			return;
		}
		if (state.phase == 3) {
			state.runtimeAuto = WidthOf(*state.runtime);
			state.runtimeRowWidth = WidthOf(*state.runtimeRow);
			// ⑩ Skeleton 句柄上只有一个 width：运行时直接改写。
			state.skeletonBefore = WidthOf(*state.skeleton);
			state.skeleton->width = 120.0f;
			state.phase = 4;
			return;
		}
		if (state.phase == 4) {
			state.canvasPixel = state.canvas->PixelWidth();
			state.canvasLayoutW = WidthOf(*state.canvas);
			state.canvasPixelH = state.canvas->PixelHeight();
			state.canvasRowWidth = WidthOf(*state.canvasRow);
			state.skeletonAfter = WidthOf(*state.skeleton);
			AssertAll();
			state.phase = 5;
			state.quitDeadline = Clock::now() + std::chrono::milliseconds(600);
			state.deadlineArmed = !state.hold && state.finish != nullptr;
			return;
		}
		if (state.deadlineArmed && Clock::now() >= state.quitDeadline) {
			state.deadlineArmed = false;
			// Quit() 不能在渲染线程（onFrame）里调：交给收尾线程按"任意线程可调用"的契约发 WM_CLOSE。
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

		SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

		fusion::platform::UiWindowConfig config{};
		config.title = L"ui_facade_size_test";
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
			auto& page = app.Root(ui::Column{ .gap = 12, .padding = 20 });
			BuildScene(page);

			std::binary_semaphore finishSemaphore{ 0 };
			std::thread closer;
			if (!g_state.hold) {
				g_state.finish = &finishSemaphore;
				closer = std::thread([&app, &finishSemaphore] {
					finishSemaphore.acquire();
					app.Quit();
				});
			}
			exitCode = app.Run();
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
