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
// 第 5c 步布局复现：Row + ScrollView + Spacer 摆出「顶条 + 左列表 + 右内容」。
// 判据（docs/ARCHITECTURE_V2.md §13.1）：嵌套容器归 facade 树，host 只认根容器。
//   · 顶条 = Row{...}：标题 stretch=1 吃掉剩余宽度，两个按钮固定 96，中间 Spacer 占位；
//   · 主体 = Row{...}：stretch=1 吃掉剩余高度，左 ScrollView(stretch 1) + 右 ScrollView(stretch 2)；
//   · 两个 ScrollView 的内容都超过视口 → 滚轮可滚，内容被裁到各自视口里。



int main() {
	ui::App app({ .title = L"layout repro", .size = { 960, 640 } });
	auto& root = app.Root(ui::Column{ .gap = 12, .padding = 16 });

	// ---- 顶条 ----
	auto& top = root.Add<ui::Row>({ .gap = 12 });
	top.preferredHeight = 48.0f;
	auto& title = top.Add<ui::TextBlock>({ .text = L"顶条 · Row 布局", .bold = true });
	title.stretch = 1.0f;
	top.Add<ui::Spacer>({ .width = 8.0f });
	auto& refresh = top.Add<ui::Button>({ .text = L"刷新" });
	refresh.preferredWidth = 96.0f;
	auto& run = top.Add<ui::Button>({ .text = L"运行", .primary = true });
	run.preferredWidth = 96.0f;

	// ---- 主体：左列表 + 右内容 ----
	auto& body = root.Add<ui::Row>({ .gap = 16 });
	body.stretch = 1.0f;
	body.minHeight = 200.0f;

	auto& left = body.Add<ui::ScrollView>({ .gap = 6 });
	left.stretch = 1.0f;
	left.minWidth = 200.0f;
	left.maxWidth = 320.0f;
	for (int index = 0; index < 24; ++index) {
		left.Add<ui::TextBlock>({ .text = std::format(L"列表项 {:02d}", index) });
	}

	auto& right = body.Add<ui::ScrollView>({ .gap = 10 });
	right.stretch = 2.0f;
	right.minWidth = 240.0f;
	right.Add<ui::TextBlock>({ .text = L"右内容", .bold = true });
	right.Add<ui::TextInput>({ .placeholder = L"输入…" });
	// Spinner 之后仍要有控件（5c 的工厂修复回归点）。
	right.Add<ui::Spinner>({});
	right.Add<ui::TextBlock>({ .text = L"Spinner 之后仍然可见" });
	for (int index = 0; index < 12; ++index) {
		right.Add<ui::TextBlock>({ .text = std::format(L"右内容行 {:02d}", index) });
	}

	// ---- Overlay：层内绝对定位 + BringToFront ----
	// 两个按钮故意重叠；BringToFront(under) 之后 under 的 z 更高，盖住上层。
	auto& overlay = root.Add<ui::Overlay>({});
	overlay.preferredHeight = 1.0f;
	auto& under = overlay.Add<ui::Button>({ .text = L"Overlay 下层" });
	under.bounds = D2D1::RectF(560.0f, 470.0f, 760.0f, 516.0f);
	auto& above = overlay.Add<ui::Button>({ .text = L"Overlay 上层", .primary = true });
	above.bounds = D2D1::RectF(640.0f, 440.0f, 840.0f, 486.0f);
	overlay.BringToFront(under);

	// 取证开关：不依赖鼠标也能验证"scrollOffset 属性 -> 下一帧重排"。
	if (std::getenv("FUSION_LAYOUT_AUTOSCROLL")) {
		std::thread([&left] {
			// 测试等待，不是动画：900ms 后模拟一次滚轮 autoscroll，验证
			// scrollOffset 属性写入 -> 下一帧重排（没有 ui::animate 语义）。
			std::this_thread::sleep_for(std::chrono::milliseconds(900));
			left.scrollOffset = 160.0f;
		}).detach();
	}

	app.Run();
	return 0;
}