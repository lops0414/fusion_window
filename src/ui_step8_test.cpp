// v2 第 8 步验收窗口：8a 拖拽事件 / 8b SizeHint / 8c 富文本 run 命中 / 8d Overlay z-order。
//
// 证据由 tools/probes/step8_probe.ps1 用真实窗口消息驱动产生：
//   · 8a：左键拖 A 并移出控件（必须继续收到 OnDrag）、Esc 取消、右键第二指针；
//   · 8b：点击按钮把 TextBlock 从 1 行切到 10 行，日志给出两侧 PreferredHeight；
//   · 8c：点击带 link 的 styledRange → OnLinkClicked + 命中点标记；
//   · 8d：两个重叠按钮，BringToFront(under) 之后点击命中的是 under。
// 日志（FUSION_STEP8_TRACE）是判定依据；截图由探针同一次运行抓取。

#include "ui/app.hpp"
#include "ui/widgets.hpp"

#include "utils/console.hpp"

#include <cstdlib>
#include <format>
#include <fstream>
#include <string>
#include <vector>

namespace {

	std::ofstream* TraceStream() {
		static std::ofstream stream = [] {
			std::ofstream file;
			if (const char* path = std::getenv("FUSION_STEP8_TRACE")) {
				file.open(path, std::ios::binary | std::ios::trunc);
			}
			return file;
		}();
		return stream.is_open() ? &stream : nullptr;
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
		if (std::ofstream* stream = TraceStream()) {
			utils::console(*stream, fmt, std::forward<decltype(args)>(args)...);
		}
	}

} // namespace

int main() {
	ui::App app({ .title = L"v2 step8: drag / sizehint / rich text / overlay z", .size = { 1000, 720 } });
	auto& root = app.Root(ui::Column{ .gap = 8, .padding = 8 });

	ui::TextBlock& status = root.Add<ui::TextBlock>({ .text = L"step8: 等待输入", .fontSize = 13, .bold = true });
	status.preferredHeight = 26.0f;

	auto& body = root.Add(ui::Row{ .gap = 16 });
	body.stretch = 1.0f;

	// ---------------- 左列：8a 拖拽 + 8b SizeHint ----------------
	auto& left = body.Add(ui::Column{ .gap = 10, .padding = 0 });
	left.preferredWidth = 460.0f;

	left.Add<ui::TextBlock>({ .text = L"8a 拖拽：按住卡片拖动；Esc 取消；右键 = 第二指针", .fontSize = 13, .bold = true })
		.preferredHeight = 24.0f;

	auto& dragOverlay = left.Add(ui::Overlay{});
	dragOverlay.preferredHeight = 190.0f;

	// 两个矩形故意重叠：A 后加 = z 更高。拖 A 时指针会掠过 B，但事件必须继续给 A。
	auto& cardB = dragOverlay.Add<ui::Button>({ .text = L"Card B（在下面）" });
	const D2D1_RECT_F cardBStart = D2D1::RectF(130.0f, 120.0f, 350.0f, 200.0f);
	cardB.bounds = cardBStart;

	auto& cardA = dragOverlay.Add<ui::Button>({ .text = L"Card A（被拖）", .primary = true });
	const D2D1_RECT_F cardAStart = D2D1::RectF(30.0f, 80.0f, 250.0f, 160.0f);
	cardA.bounds = cardAStart;

	float aX = cardAStart.left;
	float aY = cardAStart.top;
	float bX = cardBStart.left;
	float bY = cardBStart.top;

	cardA.OnDragStart([&status](const ui::DragEvent& event) {
		Log("drag: A:start pointer={} client=({:.1f},{:.1f}) start=({:.1f},{:.1f}) offset=({:.1f},{:.1f}) button={}\n",
			event.pointerId, event.clientX, event.clientY, event.startX, event.startY, event.offsetX, event.offsetY, event.button);
		status.text = std::format(L"8a A:start pointer={} total=({:.1f},{:.1f})", event.pointerId, event.totalX, event.totalY);
		return true;
	});
	cardA.OnDrag([&cardA, &aX, &aY, &status, cardAStart](const ui::DragEvent& event) {
		aX += event.deltaX;
		aY += event.deltaY;
		const D2D1_RECT_F moved = D2D1::RectF(aX, aY, aX + cardAStart.right - cardAStart.left, aY + cardAStart.bottom - cardAStart.top);
		cardA.bounds = moved;
		Log("drag: A:drag pointer={} delta=({:.1f},{:.1f}) total=({:.1f},{:.1f}) client=({:.1f},{:.1f}) bounds=({:.1f},{:.1f},{:.1f},{:.1f})\n",
			event.pointerId, event.deltaX, event.deltaY, event.totalX, event.totalY,
			event.clientX, event.clientY, moved.left, moved.top, moved.right, moved.bottom);
		status.text = std::format(L"8a A:drag total=({:.1f},{:.1f})", event.totalX, event.totalY);
		return true;
	});
	cardA.OnDragEnd([&status](const ui::DragEvent& event) {
		Log("drag: A:end pointer={} cancelled={} captureLost={} total=({:.1f},{:.1f})\n",
			event.pointerId, event.cancelled ? 1 : 0, event.captureLost ? 1 : 0, event.totalX, event.totalY);
		status.text = std::format(L"8a A:end cancelled={}", event.cancelled ? 1 : 0);
	});

	cardB.OnDragStart([](const ui::DragEvent& event) {
		Log("drag: B:start pointer={} client=({:.1f},{:.1f}) start=({:.1f},{:.1f})\n",
			event.pointerId, event.clientX, event.clientY, event.startX, event.startY);
		return true;
	});
	cardB.OnDrag([&cardB, &bX, &bY, cardBStart](const ui::DragEvent& event) {
		bX += event.deltaX;
		bY += event.deltaY;
		cardB.bounds = D2D1::RectF(bX, bY, bX + cardBStart.right - cardBStart.left, bY + cardBStart.bottom - cardBStart.top);
		Log("drag: B:drag pointer={} delta=({:.1f},{:.1f}) total=({:.1f},{:.1f})\n",
			event.pointerId, event.deltaX, event.deltaY, event.totalX, event.totalY);
		return true;
	});
	cardB.OnDragEnd([](const ui::DragEvent& event) {
		Log("drag: B:end pointer={} cancelled={} captureLost={} total=({:.1f},{:.1f})\n",
			event.pointerId, event.cancelled ? 1 : 0, event.captureLost ? 1 : 0, event.totalX, event.totalY);
	});

	left.Add<ui::TextBlock>({ .text = L"8b SizeHint：不设高度，由内容算（1 行 vs 10 行）", .fontSize = 13, .bold = true })
		.preferredHeight = 24.0f;

	std::wstring oneLine = L"SizeHint：内容只有 1 行。";
	std::wstring tenLines;
	for (int line = 1; line <= 10; ++line) {
		tenLines += std::format(L"SizeHint 第 {} 行内容\n", line);
	}
	if (!tenLines.empty()) {
		tenLines.pop_back();
	}

	// 故意不写 preferredHeight：高度必须由 ContentHeight() 算出来（8b）。
	auto& sized = left.Add<ui::TextBlock>({ .text = oneLine, .fontSize = 14 });
	bool tenLineMode = false;

	// 按钮放在固定绝对坐标的 Overlay 里：内容变高时按钮位置不变，
	// 探针才能用固定逻辑坐标点击（不依赖内容排版结果）。
	auto& sizeControls = left.Add(ui::Overlay{});
	sizeControls.preferredHeight = 100.0f;

	auto& toggle = sizeControls.Add<ui::Button>({ .text = L"切换 1 行 / 10 行" });
	toggle.bounds = D2D1::RectF(20.0f, 560.0f, 250.0f, 596.0f);
	toggle.OnClick([&] {
		tenLineMode = !tenLineMode;
		sized.text = tenLineMode ? tenLines : oneLine;
		Log("sizehint: toggle mode={}\n", tenLineMode ? "10line" : "1line");
		status.text = tenLineMode ? L"8b 已切到 10 行" : L"8b 已切到 1 行";
	});

	auto& measure = sizeControls.Add<ui::Button>({ .text = L"记录当前高度" });
	measure.bounds = D2D1::RectF(270.0f, 560.0f, 460.0f, 596.0f);
	measure.OnClick([&] {
		// 此时 WidgetCell 已在帧首提交，读到的是新内容排版后的高度。
		const float measured = sized.ContentHeight(460.0f);
		Log("sizehint: mode=measure lines={} h={:.2f} preferred={:.2f}\n",
			tenLineMode ? 10 : 1, measured, sized.PreferredHeight(460.0f));
		status.text = std::format(L"8b {} 行 h={:.2f}px", tenLineMode ? 10 : 1, measured);
	});

	// 启动时先记一次 1 行的高度（探针解析用）。
	status.text = std::format(L"8b 1 行 h={:.2f}px", sized.ContentHeight(460.0f));
	Log("sizehint: mode=1line lines=1 h={:.2f} preferred={:.2f}\n",
		sized.ContentHeight(460.0f), sized.PreferredHeight(460.0f));

	// 8a 双指针：C/D 是**专用**目标（固定绝对坐标、不被其它用例拖动），
// 这样"左键 A + 右键 B 各自独立"不依赖前面拖拽留下的位置。
auto& twoPointerOverlay = left.Add(ui::Overlay{});
twoPointerOverlay.preferredHeight = 60.0f;
auto& cardC = twoPointerOverlay.Add<ui::Button>({ .text = L"Card C（右指针）" });
cardC.bounds = D2D1::RectF(20.0f, 640.0f, 140.0f, 680.0f);
auto& cardD = twoPointerOverlay.Add<ui::Button>({ .text = L"Card D（左指针）" });
cardD.bounds = D2D1::RectF(160.0f, 640.0f, 280.0f, 680.0f);
float cX = 20.0f;
float cY = 640.0f;
float dX = 160.0f;
float dY = 640.0f;

cardC.OnDragStart([](const ui::DragEvent& event) {
	Log("drag: C:start pointer={} start=({:.1f},{:.1f}) button={}\n",
		event.pointerId, event.startX, event.startY, event.button);
	return true;
});
cardC.OnDrag([&cardC, &cX, &cY](const ui::DragEvent& event) {
	cX += event.deltaX;
	cY += event.deltaY;
	cardC.bounds = D2D1::RectF(cX, cY, cX + 120.0f, cY + 40.0f);
	Log("drag: C:drag pointer={} delta=({:.1f},{:.1f}) total=({:.1f},{:.1f})\n",
		event.pointerId, event.deltaX, event.deltaY, event.totalX, event.totalY);
	return true;
});
cardC.OnDragEnd([](const ui::DragEvent& event) {
	Log("drag: C:end pointer={} cancelled={} captureLost={}\n",
		event.pointerId, event.cancelled ? 1 : 0, event.captureLost ? 1 : 0);
});

cardD.OnDragStart([](const ui::DragEvent& event) {
	Log("drag: D:start pointer={} start=({:.1f},{:.1f}) button={}\n",
		event.pointerId, event.startX, event.startY, event.button);
	return true;
});
cardD.OnDrag([&cardD, &dX, &dY](const ui::DragEvent& event) {
	dX += event.deltaX;
	dY += event.deltaY;
	cardD.bounds = D2D1::RectF(dX, dY, dX + 120.0f, dY + 40.0f);
	Log("drag: D:drag pointer={} delta=({:.1f},{:.1f}) total=({:.1f},{:.1f})\n",
		event.pointerId, event.deltaX, event.deltaY, event.totalX, event.totalY);
	return true;
});
cardD.OnDragEnd([](const ui::DragEvent& event) {
	Log("drag: D:end pointer={} cancelled={} captureLost={}\n",
		event.pointerId, event.cancelled ? 1 : 0, event.captureLost ? 1 : 0);
});

// 8b 的另外两种内容高度：ImageFrame 按比例、TextInput 多行按行数。
auto& image = twoPointerOverlay.Add<ui::ImageFrame>({ .contentWidth = 4.0f, .contentHeight = 3.0f });
image.preferredWidth = 200.0f;
image.bounds = D2D1::RectF(480.0f, 620.0f, 680.0f, 720.0f);
Log("sizehint: image ratio=4:3 width=200 h={:.2f}\n", image.ContentHeight(460.0f));

auto& multiInput = twoPointerOverlay.Add<ui::TextInput>({ .text = tenLines, .multiline = true });
multiInput.bounds = D2D1::RectF(300.0f, 620.0f, 460.0f, 700.0f);
Log("sizehint: textinput multiline lines=10 h={:.2f}\n", multiInput.ContentHeight(300.0f));

// ---------------- 右列：8c 富文本 + 8d Overlay z ----------------
	auto& right = body.Add(ui::Column{ .gap = 10, .padding = 0 });
	right.stretch = 1.0f;

	right.Add<ui::TextBlock>({ .text = L"8c 富文本 run 命中：点击蓝色链接文字", .fontSize = 13, .bold = true })
		.preferredHeight = 24.0f;

	fusion::ui::TextStyle linkStyle;
	linkStyle.color = D2D1::ColorF(0.10f, 0.42f, 0.90f, 1.0f);
	linkStyle.underline = true;
	linkStyle.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;

	auto& link = right.Add<ui::TextBlock>({
		.text = L"阅读文档获取更多信息",
		.fontSize = 15,
		.styledRanges = {
			fusion::ui::StyledTextRange{ .start = 0, .length = 4, .style = linkStyle, .link = L"doc://guide" },
		},
	});
	link.preferredHeight = 40.0f;

	auto& markerOverlay = right.Add(ui::Overlay{});
	markerOverlay.preferredHeight = 1.0f;
	auto& marker = markerOverlay.Add<ui::TextBlock>({ .text = L"◆", .fontSize = 12, .bold = true });
	marker.accentColor = D2D1::ColorF(0.90f, 0.15f, 0.20f, 1.0f);
	marker.bounds = D2D1::RectF(0.0f, 0.0f, 1.0f, 1.0f);

	link.OnLinkClicked([&status, &marker, &link](const std::wstring& target, std::size_t charOffset) {
		Log("hit: link={} charOffset={}\n", Narrow(target), charOffset);
		status.text = std::format(L"8c 点击 link={} offset={}", target, charOffset);
		const D2D1_RECT_F rect = link.RunRect(0);
		Log("hit: run=0 rect=({:.1f},{:.1f},{:.1f},{:.1f})\n", rect.left, rect.top, rect.right, rect.bottom);
		marker.bounds = D2D1::RectF(rect.left - 2.0f, rect.top - 16.0f, rect.left + 14.0f, rect.bottom - 2.0f);
	});

	right.Add<ui::TextBlock>({ .text = L"8d Overlay z-order：两个重叠按钮", .fontSize = 13, .bold = true })
		.preferredHeight = 24.0f;

	auto& zOverlay = right.Add(ui::Overlay{});
	zOverlay.preferredHeight = 300.0f;

	auto& under = zOverlay.Add<ui::Button>({ .text = L"under（下层）" });
	under.bounds = D2D1::RectF(520.0f, 340.0f, 700.0f, 396.0f);
	auto& above = zOverlay.Add<ui::Button>({ .text = L"above（上层）", .primary = true });
	above.bounds = D2D1::RectF(600.0f, 320.0f, 780.0f, 376.0f);

	under.OnClick([&status] {
		Log("click: id=under\n");
		status.text = L"8d 命中 id=under";
	});
	above.OnClick([&status] {
		Log("click: id=above\n");
		status.text = L"8d 命中 id=above";
	});

	auto& bring = right.Add<ui::Button>({ .text = L"BringToFront(under) / SendToBack(above)" });
	bring.preferredHeight = 36.0f;
	bring.OnClick([&] {
		const ui::WidgetFacade* hitBefore = zOverlay.HitTest(D2D1::Point2F(650.0f, 358.0f));
		zOverlay.BringToFront(under);
		Log("z: bring under (hitBefore={} expected=above)\n", hitBefore == &under ? "under" : (hitBefore == &above ? "above" : "null"));
		status.text = L"8d BringToFront(under)";
	});

	auto& sendBack = right.Add<ui::Button>({ .text = L"SendToBack(above) 复原" });
	sendBack.preferredHeight = 36.0f;
	sendBack.OnClick([&] {
		zOverlay.SendToBack(above);
		Log("z: send above to back\n");
		status.text = L"8d SendToBack(above)";
	});

	auto& hint = right.Add<ui::TextBlock>({ .text = L"命中口径：层内 vector 末尾 = 最高 z（与宿主 Pick 一致）。", .fontSize = 12 });
	hint.preferredHeight = 20.0f;

	Log("step8: ready\n");
	app.Run();
	return 0;
}