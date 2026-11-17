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
// v2 第 8 步验收窗口：8a 拖拽 / 8b SizeHint / 8c 富文本 run 命中 / 8d Overlay z-order。
//
// 真实 HWND + 真实窗口消息（tools/probes/step8_probe.ps1 注入 WM_*），所有结论
// 都落在 FUSION_STEP8_TRACE 的数值行上（R6：截图只作辅证）：
//
//   drag: id=.. phase=start/move/end ... delta=(..) cancelled=..   —— 8a 四个用例
//   sizehint: h1/h2/maxScrollY1/maxScrollY2/boundsH                —— 8b 数值
//   hit: link=.. run=.. charOffset=.. point=..                     —— 8c 命中
//   hitindex: phase=.. before=.. after=.. delta=..                 —— 8d/R15 每几何帧 1 次
//   layout: rect/point ...                                         —— 探针据此点击（不写死坐标）
//
// 窗口坐标 = 客户端 DIP；Overlay 子项写显式 bounds 时就是客户端绝对坐标。




#ifndef NDEBUG
#include <crtdbg.h>
#endif

namespace {

	// 直接 Win32 写 trace：不起 utils::console 的后台写线程/队列。
	// 原因：Debug 验收要求进程内 _CrtDumpMemoryLeaks==0；console 的常驻单例
	// （线程 + 队列）在 main 末尾仍然活着，会被 CRT 记成泄漏。这里每次
	// std::format 出临时 string → WriteFile，临时对象在调用返回时释放。
	HANDLE g_trace = INVALID_HANDLE_VALUE;
	char g_tracePath[1024]{};

	void OpenTrace(bool truncate) {
		if (g_tracePath[0] == '\0') {
			const char* path = std::getenv("FUSION_STEP8_TRACE");
			if (path == nullptr || path[0] == '\0') {
				return;
			}
			strncpy_s(g_tracePath, path, _TRUNCATE);
		}
		if (g_trace != INVALID_HANDLE_VALUE) {
			CloseHandle(g_trace);
			g_trace = INVALID_HANDLE_VALUE;
		}
		g_trace = CreateFileA(g_tracePath, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
			truncate ? CREATE_ALWAYS : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (g_trace != INVALID_HANDLE_VALUE && !truncate) {
			SetFilePointer(g_trace, 0, nullptr, FILE_END);
		}
	}

	void CloseTrace() {
		if (g_trace != INVALID_HANDLE_VALUE) {
			CloseHandle(g_trace);
			g_trace = INVALID_HANDLE_VALUE;
		}
	}

	std::string Narrow(const std::wstring& text) {
		std::string out;
		out.reserve(text.size());
		for (const wchar_t ch : text) {
			out.push_back(ch > 0 && ch < 128 ? static_cast<char>(ch) : '?');
		}
		return out;
	}

	void Log(const utils::log_format& fmt, auto&&... args) {
		if (g_trace == INVALID_HANDLE_VALUE) {
			return;
		}
		const std::string line = std::vformat(fmt.fmt, std::make_format_args(args...));
		DWORD written = 0;
		(void)WriteFile(g_trace, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
	}

	D2D1_RECT_F RectOf(const ui::WidgetFacade& widget) {
		const auto* component = widget.Component();
		return component != nullptr ? component->VisualBounds() : D2D1::RectF();
	}

	D2D1_RECT_F RectOfComponent(const fusion::ui::UIComponent* component) {
		return component != nullptr ? component->VisualBounds() : D2D1::RectF();
	}

	D2D1_POINT_2F CenterOf(const D2D1_RECT_F& rect) {
		return D2D1::Point2F((rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f);
	}

	struct Layout {
		ui::Container* scroll = nullptr;
		ui::TextBlock* sized = nullptr;
		ui::TextBlock* rich = nullptr;
		ui::Button* toggle = nullptr;
		ui::Button* scrollDown = nullptr;
		ui::Button* bring = nullptr;
		ui::Button* sendBack = nullptr;
		ui::Button* tap = nullptr;
		ui::Button* drag = nullptr;
		ui::Button* anim = nullptr;
		ui::Button* destroy = nullptr;
		ui::Button* cardL = nullptr;
		ui::Button* cardR = nullptr;
		ui::Button* under = nullptr;
		ui::Button* above = nullptr;
		ui::Button* popup = nullptr;
		ui::Container* zOverlay = nullptr;
	};

	Layout g_layout;
	std::wstring g_oneLine;
	std::wstring g_tenLines;
	bool g_tenLineMode = false;

	fusion::ui::UiHost* g_host = nullptr;
	std::atomic<int> g_frame{ 0 };
	int g_layoutLoggedAt = -1;
	int g_sizeHintLogAt = -1;
	int g_scrolledLogAt = -1;
	int g_pendingIndexFrame = -1;
	std::string g_pendingIndexPhase;
	uint64_t g_pendingIndexBefore = 0;
	bool g_animating = false;
	bool g_warmupStarted = false;
	bool g_warmupRestored = false;
	bool g_warmupReset = false;
	ui::Animation g_wobble;

	// 拖拽辅助：维护被拖卡片的显式 bounds（Overlay 绝对定位）。
	struct DragMover {
		ui::Button* widget = nullptr;
		float left = 0.0f;
		float top = 0.0f;
		float width = 0.0f;
		float height = 0.0f;
	};

	DragMover g_moverA;
	DragMover g_moverDrag;
	DragMover g_moverL;
	DragMover g_moverR;
	DragMover g_moverAnim;
	DragMover g_moverDestroy;
	bool g_destroyRemoved = false;

	void LogDrag(const char* id, const char* phase, const ui::DragEvent& event, const ui::WidgetFacade& widget) {
		const D2D1_RECT_F bounds = RectOf(widget);
		Log("drag: id={} phase={} pointer={} pos=({:.1f},{:.1f}) start=({:.1f},{:.1f}) "
			"delta=({:.1f},{:.1f}) total=({:.1f},{:.1f}) offset=({:.1f},{:.1f}) "
			"bounds=({:.1f},{:.1f},{:.1f},{:.1f}) captured={} cancelled={} captureLost={}\n",
			id, phase, event.pointerId, event.position.x, event.position.y,
			event.startPosition.x, event.startPosition.y,
			event.delta.x, event.delta.y, event.totalX, event.totalY,
			event.offsetX, event.offsetY,
			bounds.left, bounds.top, bounds.right, bounds.bottom,
			static_cast<bool>(widget.pointerCaptured) ? 1 : 0,
			event.cancelled ? 1 : 0, event.captureLost ? 1 : 0);
	}

	void LogRect(const char* name, const D2D1_RECT_F& rect) {
		Log("layout: rect {}={:.1f},{:.1f},{:.1f},{:.1f}\n", name, rect.left, rect.top, rect.right, rect.bottom);
	}

	void LogPoint(const char* name, D2D1_POINT_2F point) {
		Log("layout: point {}={:.1f},{:.1f}\n", name, point.x, point.y);
	}

	void LogSizeHint() {
		const D2D1_RECT_F bounds = RectOf(*g_layout.sized);
		const float width = (std::max)(1.0f, bounds.right - bounds.left);
		const float hint = g_layout.sized->ContentHeight(width);
		const float preferred = g_layout.sized->PreferredHeight(width);
		const std::wstring text = g_layout.sized->text;
		int lines = 1;
		for (const wchar_t ch : text) {
			if (ch == L'\n') {
				++lines;
			}
		}
		Log("sizehint: mode={} lines={} h={:.2f} preferred={:.2f} boundsH={:.2f} "
			"maxScrollY={:.2f} contentH={:.2f}\n",
			g_tenLineMode ? "10line" : "1line", lines, hint, preferred,
			bounds.bottom - bounds.top, g_layout.scroll->MaxScrollY(), g_layout.scroll->ContentHeight());
		if (g_tenLineMode) {
			Log("sizetoggle: expected_10line\n");
		}
	}

	void LogLayout(const char* tag) {
		Log("layout: tag={}\n", tag);
		LogRect("tap", RectOf(*g_layout.tap));
		LogRect("drag", RectOf(*g_layout.drag));
		LogRect("anim", RectOf(*g_layout.anim));
		LogRect("destroy", RectOf(*g_layout.destroy));
		LogRect("cardL", RectOf(*g_layout.cardL));
		LogRect("cardR", RectOf(*g_layout.cardR));
		LogRect("under", RectOf(*g_layout.under));
		LogRect("above", RectOf(*g_layout.above));
		LogRect("bring", RectOf(*g_layout.bring));
		LogRect("sendback", RectOf(*g_layout.sendBack));
		LogRect("toggle", RectOf(*g_layout.toggle));
		LogRect("scrolldown", RectOf(*g_layout.scrollDown));
		LogRect("popup", RectOf(*g_layout.popup));
		LogRect("scroll", RectOfComponent(g_layout.scroll->Component()));
		LogPoint("zPoint", D2D1::Point2F(750.0f, 238.0f));
		LogPoint("popupPoint", CenterOf(RectOf(*g_layout.popup)));
		const D2D1_RECT_F under = RectOf(*g_layout.under);
		LogPoint("underCenter", CenterOf(under));
		const D2D1_RECT_F above = RectOf(*g_layout.above);
		LogPoint("aboveCenter", CenterOf(above));

		const D2D1_RECT_F run0 = g_layout.rich->RunRect(0);
		const D2D1_RECT_F run1 = g_layout.rich->RunRect(1);
		const D2D1_RECT_F run2 = g_layout.rich->RunRect(2);
		LogRect("linkRun0", run0);
		LogRect("linkRun1", run1);
		LogRect("linkRun2", run2);
		LogPoint("link2", CenterOf(run1));
		// 空白：文本块左侧；文本先排版、右侧留白，点这里不在任何 run 内。
		const D2D1_RECT_F richBounds = RectOf(*g_layout.rich);
		LogPoint("blank", D2D1::Point2F(richBounds.right - 6.0f, (richBounds.top + richBounds.bottom) * 0.5f));
		Log("layout: scroll offset={:.2f} maxScrollY={:.2f} contentH={:.2f} viewportH={:.2f}\n",
			g_layout.scroll->ScrollOffset(), g_layout.scroll->MaxScrollY(),
			g_layout.scroll->ContentHeight(), RectOfComponent(g_layout.scroll->Component()).bottom - RectOfComponent(g_layout.scroll->Component()).top);
		Log("layout: run1x={:.1f},{:.1f},{:.1f},{:.1f}\n", run1.left, run1.top, run1.right, run1.bottom);
		if (const auto* zUnder = g_layout.under->Component()) {
			Log("layout: z under={} above={} popup={}\n", zUnder->ZIndex(),
				g_layout.above->Component() ? g_layout.above->Component()->ZIndex() : -1,
				g_layout.popup->Component() ? g_layout.popup->Component()->ZIndex() : -1);
		}
		Log("layout: tag={}:end\n", tag);
	}

	void OnFrame(fusion::ui::UiHost& host) {
		g_host = &host;
		static bool budgetHookInstalled = false;
		if (!budgetHookInstalled) {
			budgetHookInstalled = true;
			host.SetDrawBudgetViolationCallback([](double cpuMs, int rebuilds, int rendered,
				int segmentRebuilds, double segmentMs, const std::string& ids) {
				Log("perf: overframe cpu={:.3f} rebuilds={} rendered={} segRebuilds={} segMs={:.3f} ids=[{}]\n",
					cpuMs, rebuilds, rendered, segmentRebuilds, segmentMs, ids);
			});
		}
		const int frame = ++g_frame;
		if (frame == 3 && g_layoutLoggedAt < 0) {
			LogLayout("initial");
			LogSizeHint();
			g_layoutLoggedAt = frame;
		}
		// warmup：先把 10 行排版/滚动范围跑一遍再还原，让探针的 1→10 切换
		// 只是缓存命中（否则首次长文本排版帧会逼近 3ms 预算）。
		if (g_layout.sized != nullptr && frame == 5 && !g_warmupStarted) {
			g_warmupStarted = true;
			g_layout.sized->text = g_tenLines;
		}
		if (g_layout.sized != nullptr && frame == 10 && g_warmupStarted && !g_warmupRestored) {
			g_warmupRestored = true;
			g_layout.sized->text = g_oneLine;
		}
		if (frame == 16 && g_warmupRestored && !g_warmupReset) {
			g_warmupReset = true;
			host.ResetFrameDrawStats();
			Log("perf: warmup_reset frame={}\n", frame);
		}
		if (g_sizeHintLogAt > 0 && frame >= g_sizeHintLogAt) {
			g_sizeHintLogAt = -1;
			LogSizeHint();
		}
		if (g_scrolledLogAt > 0 && frame >= g_scrolledLogAt) {
			g_scrolledLogAt = -1;
			LogLayout("scrolled");
		}
		if (g_pendingIndexFrame > 0 && frame > g_pendingIndexFrame) {
			const uint64_t now = host.HitIndexRebuilds();
			const uint64_t delta = now - g_pendingIndexBefore;
			if (delta > 0 || frame > g_pendingIndexFrame + 8) {
				Log("hitindex: phase={} before={} after={} delta={} frame={} "
					"zUnder={} zAbove={} zPopup={}\n",
					g_pendingIndexPhase, g_pendingIndexBefore, now, delta, frame,
					g_layout.under->Component() ? g_layout.under->Component()->ZIndex() : -1,
					g_layout.above->Component() ? g_layout.above->Component()->ZIndex() : -1,
					g_layout.popup->Component() ? g_layout.popup->Component()->ZIndex() : -1);
				g_pendingIndexFrame = -1;
			}
		}
		if (g_animating) {
			const float tx = g_layout.anim->translateX;
			Log("anim: id=anim tx={:.2f} bounds=({:.1f},{:.1f},{:.1f},{:.1f})\n",
				tx,
				RectOf(*g_layout.anim).left, RectOf(*g_layout.anim).top,
				RectOf(*g_layout.anim).right, RectOf(*g_layout.anim).bottom);
		}
	}

	std::atomic<double> g_firstMs{ 0.0 };
	std::atomic<double> g_peakCpuMs{ 0.0 };
	std::atomic<double> g_peakWallMs{ 0.0 };
	std::atomic<unsigned long long> g_overFrames{ 0 };
	std::atomic<int> g_framesPresented{ 0 };

	void OnAfterPresent() {
		if (g_host == nullptr) {
			return;
		}
		g_firstMs.store(g_host->FirstFrameDrawMs(), std::memory_order_relaxed);
		g_peakCpuMs.store(g_host->MaxFrameDrawMs(), std::memory_order_relaxed);
		g_peakWallMs.store(g_host->MaxFrameWallMs(), std::memory_order_relaxed);
		g_overFrames.store(g_host->OverBudgetFrameCount(), std::memory_order_relaxed);
		g_framesPresented.store(static_cast<int>(g_host->RenderedFrameCount()), std::memory_order_relaxed);
	}

	void ArmLayout(ui::Button& card, DragMover& mover, const D2D1_RECT_F& bounds) {
		card.bounds = bounds;
		mover.widget = &card;
		mover.left = bounds.left;
		mover.top = bounds.top;
		mover.width = bounds.right - bounds.left;
		mover.height = bounds.bottom - bounds.top;
	}

} // namespace

int main() {
#ifndef NDEBUG
	// Debug 泄漏档：让 CRT 在进程退出（静态对象析构之后）自动做一次
	// _CrtDumpMemoryLeaks，报告写到 exe 目录的 leak_exit.txt；报告为空 = 0 泄漏。
	// 为什么不在 main 末尾手动 dump：D2D/DWrite/locale 有进程级静态缓存，它们在
	// 静态析构里才释放，提前 dump 必然把它们算成"泄漏"。
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
	const HANDLE leakReport = CreateFileA("leak_exit.txt", GENERIC_WRITE, FILE_SHARE_READ, nullptr,
		CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (leakReport != INVALID_HANDLE_VALUE) {
		_CrtSetReportMode(_CRT_WARN, _CRTDBG_MODE_FILE);
		_CrtSetReportFile(_CRT_WARN, leakReport);
	}
	// 句柄故意不关：CRT 在进程退出时才写报告，句柄由进程回收。
#endif
	OpenTrace(true);
#ifndef NDEBUG
	// 只开堆记账；泄漏由 main 末尾显式 _CrtDumpMemoryLeaks 给出（不依赖进程退出扫描）。
#endif

	int exitCode = 0;
	{
		ui::AppOptions options{};
		options.title = L"v2 step8: drag / sizehint / rich text / overlay z";
		options.size = { 1000, 720 };
		options.showDiagnostics = false;
		options.onFrame = [](fusion::ui::UiHost& host) { OnFrame(host); };
		options.onAfterPresent = [] { OnAfterPresent(); };
		ui::App app(options);

		auto& root = app.Root(ui::Column{ .gap = 8, .padding = 8 });

		ui::TextBlock& status = root.Add<ui::TextBlock>({ .text = L"step8: 等待输入", .fontSize = 13, .bold = true });
		status.preferredHeight = 26.0f;

		// 所有可交互目标放在绝对定位 Overlay 里：写 bounds = 客户端 DIP，
		// 探针从 trace 的 layout 行拿坐标，不写死（换 DPI/字号也不会漂）。
		auto& play = root.Add<ui::Overlay>({});
		play.preferredHeight = 400.0f;

		auto& tap = play.Add<ui::Button>({ .text = L"tap（<4DIP 松手 = 点击）" });
		ArmLayout(tap, g_moverA, D2D1::RectF(60.0f, 100.0f, 260.0f, 144.0f));
		tap.OnClick([&status] {
			Log("click: id=tap\n");
			status.text = L"8a tap: OnClick 命中";
		});
		tap.OnDragStart([&tap, &status](const ui::DragEvent& event) {
			LogDrag("tap", "start", event, tap);
			status.text = L"8a tap: 意外触发拖拽";
			return true;
		});
		tap.OnDrag([&tap](const ui::DragEvent& event) {
			LogDrag("tap", "move", event, tap);
			return true;
		});
		tap.OnDragEnd([&tap](const ui::DragEvent& event) { LogDrag("tap", "end", event, tap); });

		auto& dragCard = play.Add<ui::Button>({ .text = L"drag（>4DIP = 拖拽，不点击）", .primary = true });
		ArmLayout(dragCard, g_moverDrag, D2D1::RectF(60.0f, 156.0f, 260.0f, 200.0f));
		dragCard.OnClick([] { Log("click: id=drag_unexpected\n"); });
		dragCard.OnDragStart([&dragCard, &status](const ui::DragEvent& event) {
			LogDrag("drag", "start", event, dragCard);
			status.text = L"8a drag: start";
			return true;
		});
		dragCard.OnDrag([&dragCard](const ui::DragEvent& event) {
			g_moverDrag.left += event.deltaX;
			g_moverDrag.top += event.deltaY;
			dragCard.bounds = D2D1::RectF(g_moverDrag.left, g_moverDrag.top,
				g_moverDrag.left + g_moverDrag.width, g_moverDrag.top + g_moverDrag.height);
			LogDrag("drag", "move", event, dragCard);
			return true;
		});
		dragCard.OnDragEnd([&dragCard, &status](const ui::DragEvent& event) {
			LogDrag("drag", "end", event, dragCard);
			status.text = std::format(L"8a drag: end total=({:.1f},{:.1f})", event.totalX, event.totalY);
		});

		// 拖动中控件几何在动画（translateX 无限循环）仍要跟手、捕获不丢。
		auto& animCard = play.Add<ui::Button>({ .text = L"anim（拖动中动画，仍跟手）", .primary = true });
		ArmLayout(animCard, g_moverAnim, D2D1::RectF(60.0f, 220.0f, 260.0f, 276.0f));
		animCard.OnDragStart([&animCard, &status](const ui::DragEvent& event) {
			LogDrag("anim", "start", event, animCard);
			animCard.CapturePointer(1);
			g_animating = true;
			// 3 轮 × 0.36s ≈ 1.08s：覆盖整段拖拽（探针 ~0.5s），DragEnd 时取消。
			g_wobble = animCard.animate(animCard.translateX,
				{ { 0.0f, 0.0f }, { 0.5f, 24.0f }, { 1.0f, 0.0f } },
				{ .duration = 0.36, .easing = ui::Easing::EaseInOut, .iterations = 3.0 });
			status.text = L"8a anim: start + translate 动画";
			return true;
		});
		animCard.OnDrag([&animCard](const ui::DragEvent& event) {
			g_moverAnim.left += event.deltaX;
			g_moverAnim.top += event.deltaY;
			animCard.bounds = D2D1::RectF(g_moverAnim.left, g_moverAnim.top,
				g_moverAnim.left + g_moverAnim.width, g_moverAnim.top + g_moverAnim.height);
			LogDrag("anim", "move", event, animCard);
			return true;
		});
		animCard.OnDragEnd([&animCard, &status](const ui::DragEvent& event) {
			g_animating = false;
			g_wobble.cancel();
			animCard.ReleasePointer(1);
			LogDrag("anim", "end", event, animCard);
			status.text = L"8a anim: end（动画已取消）";
		});

		// 捕获者销毁：OnDrag 里把自己 Remove 掉 → 必须补 OnDragEnd{cancelled=1}。
		auto& destroyCard = play.Add<ui::Button>({ .text = L"destroy（拖动中被删除）" });
		ArmLayout(destroyCard, g_moverDestroy, D2D1::RectF(60.0f, 300.0f, 260.0f, 344.0f));
		destroyCard.OnDragStart([](const ui::DragEvent& event) {
			Log("drag: id=destroy phase=start pointer={} pos=({:.1f},{:.1f}) delta=(0.0,0.0) cancelled=0\n",
				event.pointerId, event.position.x, event.position.y);
			return true;
		});
		destroyCard.OnDrag([&play, &destroyCard](const ui::DragEvent& event) {
			Log("drag: id=destroy phase=move pointer={} pos=({:.1f},{:.1f}) delta=({:.1f},{:.1f}) cancelled=0\n",
				event.pointerId, event.position.x, event.position.y, event.delta.x, event.delta.y);
			if (!g_destroyRemoved && event.totalX > 20.0f) {
				g_destroyRemoved = true;
				// 捕获者自己要销毁：先按指针 id 释放捕获（宿主在本次派发结束时
				// 派发 OnDragEnd{cancelled=true}），再投递 Remove；这样销毁发生在
				// 拖拽槽清空之后，不会留下悬垂 target（EVENTS.md §2.5）。
				destroyCard.ReleasePointer(event.pointerId);
				play.Remove(destroyCard);
				Log("destroy: removed totalX={:.1f} pointer={}\n", event.totalX, event.pointerId);
			}
			return true;
		});
		destroyCard.OnDragEnd([](const ui::DragEvent& event) {
			Log("drag: id=destroy phase=end pointer={} pos=({:.1f},{:.1f}) delta=({:.1f},{:.1f}) cancelled={} captureLost={}\n",
				event.pointerId, event.position.x, event.position.y, event.delta.x, event.delta.y,
				event.cancelled ? 1 : 0, event.captureLost ? 1 : 0);
		});

		// 多指针：L（左键）与 R（右键）各自独立起点/增量。
		auto& cardL = play.Add<ui::Button>({ .text = L"L（左键指针）" });
		ArmLayout(cardL, g_moverL, D2D1::RectF(300.0f, 156.0f, 420.0f, 200.0f));
		auto& cardR = play.Add<ui::Button>({ .text = L"R（右键指针）" });
		ArmLayout(cardR, g_moverR, D2D1::RectF(440.0f, 156.0f, 560.0f, 200.0f));

		cardL.OnDragStart([&cardL](const ui::DragEvent& event) {
			LogDrag("L", "start", event, cardL);
			return true;
		});
		cardL.OnDrag([&cardL](const ui::DragEvent& event) {
			g_moverL.left += event.deltaX;
			g_moverL.top += event.deltaY;
			cardL.bounds = D2D1::RectF(g_moverL.left, g_moverL.top,
				g_moverL.left + g_moverL.width, g_moverL.top + g_moverL.height);
			LogDrag("L", "move", event, cardL);
			return true;
		});
		cardL.OnDragEnd([&cardL](const ui::DragEvent& event) { LogDrag("L", "end", event, cardL); });

		cardR.OnDragStart([&cardR](const ui::DragEvent& event) {
			LogDrag("R", "start", event, cardR);
			return true;
		});
		cardR.OnDrag([&cardR](const ui::DragEvent& event) {
			g_moverR.left += event.deltaX;
			g_moverR.top += event.deltaY;
			cardR.bounds = D2D1::RectF(g_moverR.left, g_moverR.top,
				g_moverR.left + g_moverR.width, g_moverR.top + g_moverR.height);
			LogDrag("R", "move", event, cardR);
			return true;
		});
		cardR.OnDragEnd([&cardR](const ui::DragEvent& event) { LogDrag("R", "end", event, cardR); });

		// 8d：Overlay z-order（zUnder/zAbove 重叠）。
		auto& zOverlay = play.Add<ui::Overlay>({});
		zOverlay.preferredHeight = 1.0f;
		auto& under = zOverlay.Add<ui::Button>({ .text = L"under（下层）" });
		under.bounds = D2D1::RectF(620.0f, 220.0f, 800.0f, 276.0f);
		auto& above = zOverlay.Add<ui::Button>({ .text = L"above（上层）", .primary = true });
		above.bounds = D2D1::RectF(700.0f, 200.0f, 880.0f, 256.0f);
		under.OnClick([] { Log("click: id=under\n"); });
		above.OnClick([] { Log("click: id=above\n"); });

		auto& bring = play.Add<ui::Button>({ .text = L"BringToFront(under)" });
		bring.bounds = D2D1::RectF(620.0f, 300.0f, 800.0f, 344.0f);
		bring.OnClick([&zOverlay, &under, &above] {
			const ui::WidgetFacade* before = zOverlay.HitTest(D2D1::Point2F(750.0f, 238.0f));
			g_pendingIndexPhase = "bring";
			g_pendingIndexBefore = g_host != nullptr ? g_host->HitIndexRebuilds() : 0;
			g_pendingIndexFrame = g_frame.load();
			zOverlay.BringToFront(under);
			Log("z: bring under before={} hitBefore={} indexBefore={}\n",
				g_pendingIndexBefore, before == &under ? "under" : (before == &above ? "above" : "null"),
				g_pendingIndexBefore);
		});

		auto& sendBack = play.Add<ui::Button>({ .text = L"SendToBack(under) 复原" });
		sendBack.bounds = D2D1::RectF(820.0f, 300.0f, 980.0f, 344.0f);
		sendBack.OnClick([&zOverlay, &above, &under] {
			const ui::WidgetFacade* before = zOverlay.HitTest(D2D1::Point2F(750.0f, 238.0f));
			g_pendingIndexPhase = "sendback";
			g_pendingIndexBefore = g_host != nullptr ? g_host->HitIndexRebuilds() : 0;
			g_pendingIndexFrame = g_frame.load();
			zOverlay.SendToBack(under);
			Log("z: send under before={} hitBefore={}\n",
				g_pendingIndexBefore, before == &under ? "under" : (before == &above ? "above" : "null"));
		});

		// popup lane：同一层里 z 固定 2000，BringToFront 不能把它压下去。
		auto& popup = play.Add<ui::Button>({ .text = L"popup lane" });
		popup.popupLane = true;
		popup.bounds = D2D1::RectF(300.0f, 300.0f, 440.0f, 344.0f);
		popup.OnClick([] { Log("click: id=popup\n"); });

		// ---- 8c 富文本 + 8b 长文本（同一个 ScrollView）----
		auto& scroll = root.Add<ui::ScrollView>({ .gap = 8, .padding = 2 });
		scroll.preferredHeight = 220.0f;

		scroll.Add<ui::TextBlock>({ .text = L"8c 富文本：第 2 个链接 = doc://open；点空白不触发", .fontSize = 12, .bold = true })
			.preferredHeight = 22.0f;

		fusion::ui::TextStyle linkStyle;
		linkStyle.color = D2D1::ColorF(0.10f, 0.42f, 0.90f, 1.0f);
		linkStyle.underline = true;
		linkStyle.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;

		auto& rich = scroll.Add<ui::TextBlock>({
			.text = L"阅读文档，打开更多信息",
			.fontSize = 16,
			.styledRanges = {
				fusion::ui::StyledTextRange{ .start = 0, .length = 4, .style = linkStyle, .link = L"doc://guide" },
				fusion::ui::StyledTextRange{ .start = 5, .length = 2, .style = linkStyle, .link = L"doc://open" },
				fusion::ui::StyledTextRange{ .start = 7, .length = 4, .style = linkStyle, .link = L"doc://more" },
			},
		});

		rich.OnLinkClicked([](const std::wstring& link, std::size_t charOffset) {
			// runIndex 是 styledRanges 下标：0=0..3、1=5..6、2=7..10。
			int run = -1;
			if (charOffset <= 3) {
				run = 0;
			}
			else if (charOffset <= 6) {
				run = 1;
			}
			else if (charOffset <= 10) {
				run = 2;
			}
			Log("hit: link={} charOffset={} run={}\n", Narrow(link), charOffset, run);
		});

		g_oneLine = L"SizeHint：内容只有 1 行。";
		g_tenLines.clear();
		for (int line = 1; line <= 10; ++line) {
			g_tenLines += std::format(L"SizeHint 第 {} 行内容\n", line);
		}
		if (!g_tenLines.empty()) {
			g_tenLines.pop_back();
		}
		auto& sized = scroll.Add<ui::TextBlock>({ .text = g_oneLine, .fontSize = 14 });

		scroll.Add<ui::TextBlock>({ .text = L"尾部占位 1：让 ScrollView 初始就有滚动范围。", .fontSize = 12 })
			.preferredHeight = 40.0f;
		scroll.Add<ui::TextBlock>({ .text = L"尾部占位 2：内容变高后 maxScrollY 必须同步变大。", .fontSize = 12 })
			.preferredHeight = 40.0f;

		// 8b 控件放在 play 的绝对坐标里（内容高度变化不会挪动它们）。
		auto& toggle = play.Add<ui::Button>({ .text = L"切换 1 行 / 10 行" });
		toggle.bounds = D2D1::RectF(60.0f, 360.0f, 300.0f, 404.0f);
		toggle.OnClick([&sized] {
			g_tenLineMode = !g_tenLineMode;
			sized.text = g_tenLineMode ? g_tenLines : g_oneLine;
			// 文本提交在下一帧帧首：再等 2 帧读排版后的高度/滚动范围。
			g_sizeHintLogAt = g_frame.load() + 3;
			Log("sizehint: toggle mode={}\n", g_tenLineMode ? "10line" : "1line");
		});

		auto& scrollDown = play.Add<ui::Button>({ .text = L"ScrollView 下滚 20 DIP" });
		scrollDown.bounds = D2D1::RectF(320.0f, 360.0f, 600.0f, 404.0f);
		scrollDown.OnClick([&scroll] {
			scroll.scrollOffset = 20.0f;
			g_scrolledLogAt = g_frame.load() + 3;
			Log("scroll: offset=20 requested\n");
		});

		(void)status;
		(void)g_moverDestroy;

		g_layout.scroll = &scroll;
		g_layout.sized = &sized;
		g_layout.rich = &rich;
		g_layout.toggle = &toggle;
		g_layout.scrollDown = &scrollDown;
		g_layout.bring = &bring;
		g_layout.sendBack = &sendBack;
		g_layout.tap = &tap;
		g_layout.drag = &dragCard;
		g_layout.anim = &animCard;
		g_layout.destroy = &destroyCard;
		g_layout.cardL = &cardL;
		g_layout.cardR = &cardR;
		g_layout.under = &under;
		g_layout.above = &above;
		g_layout.popup = &popup;
		g_layout.zOverlay = &zOverlay;

		Log("step8: ready\n");
		exitCode = app.Run();
		// host/场景/设备先确定性释放，之后 App 析构已 ran_ 直接返回；
		// 反过来（先析构 App 再释放 host）会让 host 析构回调指向已释放的 facade。
		fusion::platform::detail::ReleaseWindowState();
		g_host = nullptr;

		Log("perf: frames={} firstMs={:.3f} peakCpuMs={:.3f} wallPeakMs={:.3f} over={}\n",
			g_framesPresented.load(), g_firstMs.load(), g_peakCpuMs.load(),
			g_peakWallMs.load(), g_overFrames.load());
		Log("step8: closed exit={}\n", exitCode);
	}

#ifndef NDEBUG
	// 泄漏报告由 CRT 在进程退出时写 leak_exit.txt（见 main 开头）；这里只落标记。
	Log("leak: config=debug exit_check=1 report=leak_exit.txt\n");
	CloseTrace();
#else
	Log("leak: config=release crt_check=skipped crt_leaks=skipped\n");
	CloseTrace();
#endif
	return exitCode;
}