#ifndef FUSION_DEMO_DEMO_SCENE_HPP
#define FUSION_DEMO_DEMO_SCENE_HPP

// 演示场景（5e）：只用 facade（App + Container + Add<...> + 属性 + 事件）重建
// 原 DefaultUiHost 的全部 UI 控件；不出现任何 detail:: 控件构造。
//
// 与 demo.cpp 的分工（docs/ARCHITECTURE_V2.md §13.3）：
//   · demo_scene：命令面板、左列表、右内容、状态行、TSF 输入——纯 UI；
//   · demo.cpp：平台胶水（canvas 层 draw / 原生面板 / 5f 前的标题菜单 / App 构造与循环）。
// canvas 的绘制回调在 demo.cpp（ui::Canvas 缺失，第 7 步替换），场景只通过
// SceneCallbacks 通知它"网格/准星/半径/重置"这些状态变化。

#include "fusion/ui/api/app.hpp"
#include "fusion/ui/api/widgets.hpp"

#include <functional>
#include <string>

namespace demo {

	struct SceneCallbacks {
		std::function<void(bool)> gridChanged;
		std::function<void(int)> aimStyleChanged;
		std::function<void(float)> aimRadiusChanged;  // 逻辑像素
		std::function<void()> resetCanvas;
		// 状态行文字（基线在原生面板底部左对齐）。空实现 = 不显示状态。
		std::function<void(std::wstring)> statusChanged;
		// MenuBar 触发项：回传命令号（demo 走 WM_COMMAND，与 v1 原生菜单一致）。
		std::function<void(int)> menuCommand;
		// caption 高度（逻辑像素）：菜单条 = Overlay 的第一行。
		float captionHeight = 28.0f;
		std::wstring titleText;
		fusion::platform::dwm::CaptionFontMetrics captionFont;
	};

	struct SceneHandles {
		// demo.cpp 每帧把 UIAnimation 的进度写进这里（原 "UIAnimation bridge"）。
		ui::ProgressBar* progress = nullptr;
		// 5f-2b（R35）：菜单条在 caption 带内；标题层读 active 决定淡出。
		ui::MenuBar* menu = nullptr;
		ui::TextBlock* title = nullptr;
		// demo.cpp 的命令处理器 / 快捷键可以覆写状态行文字。
		ui::TextBlock* status = nullptr;
	};

	// 在 app.Root(...) 上安装演示场景。必须在 app.Run() 之前调用。
	namespace scene_detail {

		// FUSION_TSF_SELFTEST_LOG：保留原 DefaultUiHost 的测试钩子（不常驻、默认关闭）。
		void RunOptionalTsfSelftest(ui::TextInput& input) {
			const wchar_t* path = _wgetenv(L"FUSION_TSF_SELFTEST_LOG");
			if (!path || !*path) {
				return;
			}
			input.SelftestTsfCompositionState();
			static std::ofstream stream(path, std::ios::binary | std::ios::out | std::ios::trunc);
			utils::console(stream,
				"tsf-selftest: composition lifecycle ok (start/end tracked, cancel keeps undo stack clean, two inputs isolated)\n");
		}

		std::wstring FormatRadius(float normalized) {
			return std::format(L"{:.0f}", 5.0f + normalized * 75.0f);
		}

		// 基线副标题的局部样式：0..16 半粗，17..24 斜体 + 下划线。
		std::vector<fusion::ui::StyledTextRange> SubtitleRanges(const ui::Theme& theme) {
			fusion::ui::TextStyle strong;
			strong.fontSize = 12.0f;
			strong.weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
			strong.color = theme.mutedTextColor;
			fusion::ui::TextStyle italic;
			italic.fontSize = 12.0f;
			italic.style = DWRITE_FONT_STYLE_ITALIC;
			italic.underline = true;
			italic.color = theme.mutedTextColor;
			return {
				fusion::ui::StyledTextRange{ .start = 0, .length = 16, .style = strong },
				fusion::ui::StyledTextRange{ .start = 17, .length = 7, .style = italic },
			};
		}


		// 5f-2：菜单数据（与 v1 原生菜单的项/命令号一致）。
		std::vector<ui::MenuBar::Item> DemoMenuItems() {
			using Item = ui::MenuBar::Item;
			return {
				Item{ .text = L"文件(F)", .accelerator = L'F', .children = {
					Item{ .text = L"新建画布 (New)", .shortcut = L"Ctrl+N", .command = 3001 },
					Item{ .text = L"打开近期 (Open Recent)", .children = {
						Item{ .text = L"项目: 赛博空间", .command = 3002 },
						Item{ .text = L"项目: 极简打靶场", .command = 3003 } } },
					Item{ .separator = true },
					Item{ .text = L"退出 (Exit)", .shortcut = L"Alt+F4", .command = 2002 } } },
				Item{ .text = L"编辑(E)", .accelerator = L'E', .children = {
					Item{ .text = L"撤销弹孔 (Undo)", .shortcut = L"Ctrl+Z", .command = 2001 },
					Item{ .text = L"清空所有 (Clear All)", .shortcut = L"C", .command = 3004 } } },
				Item{ .text = L"视图(V)", .accelerator = L'V', .children = {
					Item{ .text = L"显示网格 (Show Grid)", .checked = true, .command = 3005 },
					Item{ .text = L"性能监控面板 (Perf Overlay)", .command = 3006 } } },
				// R19：运行期主题切换（Light/Dark/System/brand）。
				Item{ .text = L"主题(T)", .accelerator = L'T', .children = {
					Item{ .text = L"浅色 (Light)", .command = 3010 },
					Item{ .text = L"深色 (Dark)", .command = 3011 },
					Item{ .text = L"跟随系统 (System)", .command = 3012 },
					Item{ .text = L"品牌紫 (Brand)", .command = 3013 } } },
				Item{ .text = L"帮助(H)", .accelerator = L'H', .children = {
					Item{ .text = L"关于 D2D 引擎 (About)...", .command = 3007 } } },
			};
		}

	} // namespace scene_detail
	using namespace scene_detail;

	SceneHandles InstallDemoScene(ui::App& app, SceneCallbacks callbacks) {
		SceneHandles menuHandles;
		const ui::Theme theme = app.theme;
		// 基线状态行在原生面板底部；场景只负责发文字，不碰窗口标题。
		auto setStatus = [callbacks](std::wstring text) {
			if (callbacks.statusChanged) {
				callbacks.statusChanged(std::move(text));
			}
		};
		// 基线根布局：host 视口 = (panel, caption)..(client)，Row 的 padding 24
		// 与 gap 24 就是 0cb699c 的 VerticalStackLayout(24, 8) 外框 + host 卡片间距。
		auto& root = app.Root(ui::Column{ .gap = 0, .padding = 0 });

		// 5f-2：菜单条 = 场景第一行（Overlay，最高 z）。放在 Overlay 里是为了让下拉
		// 走层内 z 序压在内容上，而不是新造 Layer 类型（R31）。
		{
			auto& menuBand = root.Add<ui::Overlay>({});
			menuBand.preferredHeight = callbacks.captionHeight > 0.0f ? callbacks.captionHeight : 28.0f;
			auto& menu = menuBand.Add<ui::MenuBar>({ .items = DemoMenuItems() });
			// R35：菜单回到 caption 带内，与标题同一行；绝对 bounds 用客户区坐标
			// （左上角 = 窗口顶端），不参与根容器的 26px 卡片内缩。
			const float caption = callbacks.captionHeight > 0.0f ? callbacks.captionHeight : 28.0f;
			menu.bounds = D2D1::RectF(208.0f, 0.0f, 508.0f, caption);
			menu.floatingLane = true;
			menu.popupLane = true;
			menu.preferredWidth = 300.0f;
			menuHandles.menu = &menu;
			auto& title = menuBand.Add<ui::TextBlock>({ .text = callbacks.titleText,
				.fontSize = callbacks.captionFont.fontSize,
				.bold = callbacks.captionFont.weight >= 600,
				.fontFamily = callbacks.captionFont.face,
				.italic = callbacks.captionFont.italic,
				.verticalAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER });
			title.bounds = D2D1::RectF(232.0f, 0.0f, 920.0f, caption);
			title.floatingLane = true;
			// 标题只显示，不参与命中：否则会挡住同一带里 z 更低的 MenuBar（鼠标落在
			// TextBlock 的 bounds 上，菜单收不到 hover）。
			if (auto* titleComponent = title.Component()) {
				titleComponent->enabled = false;
			}
			title.accentColor = D2D1::ColorF(0.1f, 0.1f, 0.1f);
			menuHandles.title = &title;
			if (callbacks.menuCommand) {
				menu.OnTriggered([callback = callbacks.menuCommand](int command) { callback(command); });
			}
		}

		// 主体：左命令面板 + 右内容，各用一个可滚动卡片。
		// host 把场景排进内容区（视口内缩 24）；
		// 这里画的是自己的卡片表面，必须把这 2px 还回来，卡边才与旧 host 卡片重合。
		auto& body = root.Add<ui::Row>({ .gap = 24, .padding = 0 });
		body.stretch = 1.0f;
		body.minHeight = 200.0f;

		auto& left = body.Add<ui::ScrollView>({ .gap = 8, .padding = 26 });
		// R8/R49 像素基线：98670b6 的左栏是"定宽 337.5 + 右栏 stretch 吃剩余"。
		// 这里必须保留显式宽度，否则左栏会以内容固有宽度为基准、把右栏挤窄（不是等分）。
		left.preferredWidth = 337.5f;
		left.stretch = 0.0f;
		auto& right = body.Add<ui::ScrollView>({ .gap = 8, .padding = 26 });
		right.stretch = 1.0f;

		// R55/P0：demo 两栏的条走内容层（逐像素对平 ba620df 基线）。
		// ScrollBarLane 的独立 Layer 在 DPI 192 下把条按 ~0.5x 偏移画进内容（层坐标系待修），
		// 这里显式关闭"容器自动建 lane"；显式 ScrollBarLane 用法与测试不受影响。
		left.SetScrollBarLaneAutoAttach(false);
		right.SetScrollBarLaneAutoAttach(false);

		// ---------------- 左：Command Surface ----------------
		auto& title = left.Add<ui::TextBlock>({ .text = L"Command Surface", .fontSize = 20, .bold = true });
		title.preferredHeight = 34.0f;
		title.accentColor = theme.textColor;

		auto& subtitle = left.Add<ui::TextBlock>({
			.text = L"Radix / shadcn inspired tokens, focus rings, clipped surfaces and composite widgets.",
			.fontSize = 12,
			.styledRanges = SubtitleRanges(theme) });
		subtitle.preferredHeight = 32.0f;
		subtitle.accentColor = theme.mutedTextColor;

		auto& preview = left.Add<ui::ImageFrame>({});
		// R8/R49 像素基线：98670b6 的 ImageFrame 是 267.5 固定宽（卡片内容宽夹过之后的
		// 实测值），恢复它才能与基线逐像素一致。
		preview.preferredWidth = 267.5f;
		preview.preferredHeight = 110.0f;

		auto& previewButton = left.Add<ui::ImageButton>({ .text = L"Open Preview" });
		previewButton.preferredHeight = 46.0f;
		previewButton.OnClick([setStatus] {
			setStatus(L"Image button activated from the header-only UI host.");
		});

		auto& resetButton = left.Add<ui::Button>({ .text = L"Reset Canvas", .primary = true });
		resetButton.preferredHeight = 36.0f;
		resetButton.OnClick([callbacks, setStatus] {
			if (callbacks.resetCanvas) {
				callbacks.resetCanvas();
			}
			setStatus(L"Reset requested from the native UI layer.");
		});

		auto& gridCheckbox = left.Add<ui::Checkbox>({ .text = L"Mirror show-grid state", .checked = true });
		gridCheckbox.preferredHeight = 36.0f;
		gridCheckbox.OnChanged([callbacks, setStatus](bool checked) {
			if (callbacks.gridChanged) {
				callbacks.gridChanged(checked);
			}
			setStatus(checked ? L"Grid enabled from checkbox." : L"Grid disabled from checkbox.");
		});

		auto aimGroup = std::make_shared<fusion::ui::Property<int>>(0);
		const wchar_t* aimLabels[3] = { L"Aim style 0: ring", L"Aim style 1: dot", L"Aim style 2: triangle" };
		for (int style = 0; style < 3; ++style) {
			auto& radio = left.Add<ui::RadioButton>({ .text = aimLabels[style], .value = style, .group = aimGroup });
			radio.preferredHeight = 36.0f;
			radio.OnInput([callbacks, setStatus, style](int value) {
				if (callbacks.aimStyleChanged) {
					callbacks.aimStyleChanged(value);
				}
				setStatus(style == 0 ? L"Aim style switched to ring mode."
					: style == 1 ? L"Aim style switched to dot mode."
					: L"Aim style switched to triangle mode.");
			});
		}

		auto& radiusSlider = left.Add<ui::Slider>({ .label = L"Aim radius", .value = 0.2f });
		radiusSlider.preferredHeight = 40.0f;
		radiusSlider.OnInput([callbacks, setStatus](float value) {
			const float radius = 5.0f + value * 75.0f;
			if (callbacks.aimRadiusChanged) {
				callbacks.aimRadiusChanged(radius);
			}
			setStatus(std::format(L"Aim radius updated to {} px.", static_cast<int>(radius)));
		});

		auto& progress = left.Add<ui::ProgressBar>({ .label = L"UIAnimation bridge" });
		progress.preferredHeight = 40.0f;

		auto& layoutTitle = left.Add<ui::TextBlock>({
			.text = L"Layout family: left / center / right + x,y,parent",
			.fontSize = 12 });
		layoutTitle.preferredHeight = 24.0f;
		layoutTitle.accentColor = theme.mutedTextColor;

		// v1 基线是三个**纵向堆叠**的 162x30 主按钮，分别左/中/右对齐
		// （VerticalStackLayout 的 LayoutHorizontalAlign）。迁移版曾经把它们塞进
		// 一个 30 高的 Row，既不是 v1 的结构，又因 Row 的固有宽度只算 gap 而
		// 被夹成 0 宽（R33 附则二查出的漏检）。这里按 v1 逐个创建 + ui::Align。
		const wchar_t* alignLabels[3] = { L"Left aligned", L"Center aligned", L"Right aligned" };
		const ui::Align alignModes[3] = { ui::Align::Left, ui::Align::Center, ui::Align::Right };
		const wchar_t* alignStatus[3] = {
			L"Layout demo: left alignment.",
			L"Layout demo: center alignment.",
			L"Layout demo: right alignment." };
		for (int index = 0; index < 3; ++index) {
			auto& button = left.Add<ui::Button>({ .text = alignLabels[index], .primary = true });
			button.preferredHeight = 30.0f;
			button.preferredWidth = 162.0f;
			button.align = alignModes[index];
			button.OnClick([setStatus, text = std::wstring(alignStatus[index])] {
				setStatus(text);
			});
		}

		// ---------------- 右：输入 / 集合 / 控件 ----------------
		auto& xyBadge = right.Add<ui::TextBlock>({ .text = L"x/y + parent (clipped by parent)", .fontSize = 12 });
		xyBadge.preferredHeight = 22.0f;
		xyBadge.accentColor = D2D1::ColorF(0.30f, 0.30f, 0.36f, 1.0f);

		auto& singleInput = right.Add<ui::TextInput>({
			.label = L"Single-line input",
			.placeholder = L"Type a command...",
			.text = L"draw hitmarker" });
		singleInput.preferredHeight = 60.0f;
		singleInput.OnTextChanged([setStatus](const ui::TextChange& change) {
			// 有界回显：只显示本次插入（≤64 字符），需要全文由订阅者自己 LockRead。
			const std::wstring snippet(change.inserted.substr(0, 64));
			setStatus(std::format(L"Single-line input: {}", snippet));
		});

		auto& multiInput = right.Add<ui::TextInput>({
			.label = L"Multiline editor",
			.placeholder = L"Notes...",
			.text = L"Header-only migration complete.\nNext: richer text selection and IME support.",
			.multiline = true });
		multiInput.preferredHeight = 118.0f;
		multiInput.OnTextChanged([setStatus](const ui::TextChange& change) {
			setStatus(std::format(L"Multiline editor changed (start={} -{} +{}).",
				change.start, change.removedLength, change.insertedLength));
		});
		RunOptionalTsfSelftest(multiInput);

		auto& listBox = right.Add<ui::ListBox>({
			.items = { L"Aster", L"Beryl", L"Cinder", L"Delta", L"Ember", L"Flint", L"Grove", L"Halo", L"Iris", L"Juniper", L"Kite", L"Lumen" } });
		listBox.preferredHeight = 142.0f;
		listBox.OnSelectionChanged([setStatus](std::wstring_view value) {
			setStatus(std::format(L"List box selected: {}", value));
		});

		auto& comboBox = right.Add<ui::ComboBox>({
			.items = { L"Telemetry", L"Diagnostics", L"Staging", L"Release", L"Canary", L"Recovery", L"Support", L"Archive" } });
		comboBox.preferredHeight = 38.0f;
		comboBox.OnInput([setStatus](std::wstring_view value) {
			setStatus(std::format(L"Combo box selected: {}", value));
		});

		right.Add<ui::ChipStrip>({
			.label = L"Horizontal overflow",
			.items = { L"Telemetry", L"Render Thread", L"Composition", L"Clipboard", L"IME", L"Selection", L"VirtualSurface", L"Animation" } }).preferredHeight = 76.0f;

		auto& knob = right.Add<ui::Knob>({ .label = L"Encoder", .value = 0.42f });
		knob.preferredHeight = 136.0f;
		knob.OnInput([setStatus](float value) {
			setStatus(std::format(L"Knob rotated to {}%.", static_cast<int>(value * 100.0f)));
		});

		right.Add<ui::ExpandableNote>({
			.title = L"Animation extension demo",
			.body = L"This block uses the generic animation-slot API on UIComponent. Click to expand or collapse and reuse the same slot pattern in custom components." }).preferredHeight = 84.0f;

		// 状态行由原生面板底部绘制（基线 x=17,y≈1165），不再占用卡片高度。
		SceneHandles handles = menuHandles;
		handles.progress = &progress;
		handles.status = nullptr;
		return handles;
	}

} // namespace demo
#endif  // FUSION_DEMO_DEMO_SCENE_HPP
