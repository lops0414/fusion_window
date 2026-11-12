#pragma once

// 控件画廊的数据表（v2 第 2 步）：17 页的页头文案 + 每页控件的工厂。
//
// 页面顺序、页头文案、每行控件的 id / 高度 / 可聚焦标记都与 v1 的
// gallery_scene.hpp 逐字一致；gallery_scene 只负责把行按序放进右侧卡片。
//
// 一页 = 多个独立的控件行（每行一个场景组件）。PageSpec 放页级数据 + 首行：
//   id / label / description  页面身份与页头文案
//   height / focusable        该页首行控件的高度 / 可聚焦
//   make                      建首行并返回；其余行经 CatalogDeps::AddRow 按显示顺序登记
// 首行的"页内短 id"（tabs/combo/r1…）由工厂写进 CatalogDeps::firstRowId：它是
// FUSION_ANIM_PROBE 的寻址键，必须与 v1 逐字一致（页内 id 不允许因为搬家而变）。

#include <cstddef>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "ui/native_ui.hpp"
#include "ui/widgets.hpp"
#include "ui/components/tree_view_facade.hpp"
#include "ui/components/virtual_list_view.hpp"

namespace gallery {
	namespace catalog {

		using Component = fusion::ui::UIComponent;
		using ComponentPtr = std::unique_ptr<Component>;

		// 页面构建需要的外部依赖（6a-7：17 页全部走 facade，detail 依赖已清空）。
		// facade 自带字体/工厂/颜色（WidgetContext），这里只剩"交互记录 / 动画时钟 /
		// 切页回调"这类页面工厂真正要用的东西。
		struct CatalogDeps {
			using Note = std::function<void(std::wstring_view)>;

			// 页面里除首行之外的控件行。工厂按显示顺序 AddRow，
			// 宿主先把 make() 返回的首行 AddPage 掉，再按 rows 的顺序追加——
			// 页内行序与 v1 的 AddPage 调用顺序逐字一致。
			struct Row {
				const wchar_t* id;
				float height;
				bool focusable;
				ComponentPtr component;
			};

			// Note()：控件回调里记录"最近一次交互"。回调会按值拷进控件，
			// 控件活得比 CatalogDeps 久，所以不能按引用捕获 deps。
			Note note;
			// ProgressBar 的时钟；静态进度条传 nullptr。
			fusion::ui::UIAnimation* progressAnimation = nullptr;
			// 页面切换回调（导航用）；页面工厂本身不消费，留给 App 层/后续步骤。
			std::function<void(int)> switchPage;
			// make() 建出的首行的页内短 id（见文件头）。
			const wchar_t* firstRowId = nullptr;
			// 除首行之外的行，由 AddRow 登记。
			std::vector<Row> rows;

			void AddRow(const wchar_t* id, float height, bool focusable, ComponentPtr component) {
				rows.push_back(Row{ id, height, focusable, std::move(component) });
			}

			// ---- M2-b：facade 构造 ----
			// 页面里能用 facade 表达的控件一律走 ui::Xxx(Options{...})；控件本体
			// （facade 对象）由页面登记的 facades 持有，组件所有权经 AddRow 交给宿主。
			ui::detail::WidgetContext widgetContext;
			std::vector<std::unique_ptr<ui::WidgetFacade>> facades;

			// 建一个 facade 控件并返回引用（R29：属性/事件都写在返回的引用上）。
			// 用法：auto& btn = deps.Add<ui::Button>({ .text = L"Primary", .primary = true });
			template <class T>
			T& Add(typename T::Options options) {
				static_assert(std::is_base_of_v<ui::WidgetFacade, T>,
					"CatalogDeps::Add<T> 的 T 必须是 ui::WidgetFacade 的派生类");
				auto facade = std::make_unique<T>(widgetContext, std::move(options));
				T& handle = *facade;
				facades.push_back(std::move(facade));
				return handle;
			}

			// facade 版 AddRow：第一次登记时把底层组件交给宿主（ReleaseComponent 只允许一次）。
			void AddRow(const wchar_t* id, float height, bool focusable, ui::WidgetFacade& widget) {
				rows.push_back(Row{ id, height, focusable, widget.ReleaseComponent() });
			}
		};

		// 17 页的工厂。函数名按页面分类命名，顺序与 Pages() 一致；
		// 每个函数只建自己的行，不碰场景（AddPage/AddSceneComponent 由宿主负责）。
		namespace detail {
			inline ComponentPtr MakeHome(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"t";
				auto& text = deps.Add<ui::TextBlock>({ .text = L"TextBlock：分段样式、对齐、自动换行。", .fontSize = 13.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
				deps.AddRow(L"badge", 26.0f, false, deps.Add<ui::Badge>({ .text = L"New" }));
				deps.AddRow(L"sep1", 26.0f, false, deps.Add<ui::Separator>({ .label = L"基础控件" }));
				{
					auto& primary = deps.Add<ui::Button>({ .text = L"Primary", .primary = true });
					primary.OnClick([note]() { note(L"primary clicked"); });
					deps.AddRow(L"btn1", 44.0f, true, primary);
				}
				{
					auto& secondary = deps.Add<ui::Button>({ .text = L"Secondary" });
					secondary.OnClick([note]() { note(L"secondary clicked"); });
					deps.AddRow(L"btn2", 44.0f, true, secondary);
				}
				{
					auto& toggle = deps.Add<ui::ToggleButton>({ .text = L"ToggleButton", .pressed = false });
					toggle.OnInput([note](bool v) { note(v ? L"toggle on" : L"toggle off"); });
					deps.AddRow(L"toggle", 40.0f, true, toggle);
				}
				{
					auto& imageButton = deps.Add<ui::ImageButton>({ .text = L"ImageButton" });
					imageButton.OnClick([note]() { note(L"image button clicked"); });
					deps.AddRow(L"ib", 44.0f, true, imageButton);
				}
				{
					auto& checkbox = deps.Add<ui::Checkbox>({ .text = L"Checkbox", .checked = true });
					checkbox.OnChanged([note](bool v) { note(v ? L"checkbox on" : L"checkbox off"); });
					deps.AddRow(L"cb", 34.0f, true, checkbox);
				}
				auto shared = std::make_shared<fusion::ui::Property<int>>(0);
				{
					auto& radioA = deps.Add<ui::RadioButton>({ .text = L"RadioButton A", .value = 0, .group = shared });
					radioA.OnInput([note](int) { note(L"radio A"); });
					deps.AddRow(L"r0", 34.0f, true, radioA);
				}
				{
					auto& radioB = deps.Add<ui::RadioButton>({ .text = L"RadioButton B", .value = 1, .group = shared });
					radioB.OnInput([note](int) { note(L"radio B"); });
					deps.AddRow(L"r1", 34.0f, true, radioB);
				}
				{
					auto& toggleSwitch = deps.Add<ui::Switch>({ .text = L"Switch", .checked = true });
					toggleSwitch.OnChanged([note](bool v) { note(v ? L"switch on" : L"switch off"); });
					deps.AddRow(L"switch", 34.0f, true, toggleSwitch);
				}
				{
					auto& slider = deps.Add<ui::Slider>({ .label = L"Slider", .value = 0.4f });
					slider.OnInput([note](float) { note(L"slider"); });
					deps.AddRow(L"slider", 52.0f, true, slider);
				}
				{
					auto& knob = deps.Add<ui::Knob>({ .label = L"Knob", .value = 0.5f });
					knob.OnInput([note](float) { note(L"knob"); });
					deps.AddRow(L"knob", 92.0f, true, knob);
				}
				{
					auto& progressStatic = deps.Add<ui::ProgressBar>({ .label = L"ProgressBar（静态 42%）" });
					progressStatic.value = 0.42f;
					deps.AddRow(L"progress_static", 50.0f, false, progressStatic);
				}
				// 6a-6b：ProgressBar facade 接外部 UIAnimation（host 的进度时钟）。
				deps.AddRow(L"progress", 50.0f, false, deps.Add<ui::ProgressBar>({ .label = L"ProgressBar（动态动画）", .animation = deps.progressAnimation }));
				deps.AddRow(L"spinner", 36.0f, false, deps.Add<ui::Spinner>({}));
				deps.AddRow(L"sep2", 26.0f, false, deps.Add<ui::Separator>({ .label = L"输入与集合" }));
				{
					auto& input = deps.Add<ui::TextInput>({ .label = L"TextInput", .placeholder = L"单行输入…", .text = L"Hello Fusion", .multiline = false });
					input.OnTextChanged([note](const fusion::ui::TextChange&) { note(L"text input"); });
					deps.AddRow(L"input", 60.0f, true, input);
				}
				{
					auto& memo = deps.Add<ui::TextInput>({ .label = L"多行 TextInput", .placeholder = L"支持换行…", .text = L"第一行\n第二行", .multiline = true });
					memo.OnTextChanged([note](const fusion::ui::TextChange&) { note(L"memo"); });
					deps.AddRow(L"memo", 132.0f, true, memo);
				}
				{
					auto& combo = deps.Add<ui::ComboBox>({ .items = { L"ComboBox 一", L"ComboBox 二", L"ComboBox 三" } });
					combo.OnInput([note](std::wstring_view) { note(L"combo"); });
					deps.AddRow(L"combo", 42.0f, true, combo);
				}
				{
					auto& list = deps.Add<ui::ListBox>({ .items = { L"ListBox / Alpha", L"ListBox / Beta", L"ListBox / Gamma" } });
					list.OnSelectionChanged([note](std::wstring_view) { note(L"listbox"); });
					deps.AddRow(L"list", 112.0f, true, list);
				}
				deps.AddRow(L"chips", 68.0f, false, deps.Add<ui::ChipStrip>({ .label = L"ChipStrip", .items = { L"C++20", L"Direct2D", L"Win32", L"TSF" } }));
				{
					auto& tabs = deps.Add<ui::Tabs>({ .items = { L"Tabs A", L"Tabs B", L"Tabs C" }, .selected = 0 });
					tabs.OnInput([note](int) { note(L"tab changed"); });
					deps.AddRow(L"tabs", 42.0f, true, tabs);
				}
				deps.AddRow(L"table", 128.0f, false, deps.Add<ui::Table>({ .headers = { L"控件", L"类型", L"状态" }, .rows = { { L"Button", L"按下", L"就绪" }, { L"Switch", L"开关", L"开" }, { L"Tabs", L"切换", L"选中" } } }));
				deps.AddRow(L"avatar", 40.0f, false, deps.Add<ui::Avatar>({ .initials = L"FU" }));
				deps.AddRow(L"image", 100.0f, false, deps.Add<ui::ImageFrame>({}));
				deps.AddRow(L"note", 88.0f, true, deps.Add<ui::ExpandableNote>({ .title = L"ExpandableNote", .body = L"可折叠说明：点标题展开/收起正文，适合放补充信息。", .boldTitle = false }));
				return text.ReleaseComponent();
			}

			inline ComponentPtr MakeDesignGuidance(CatalogDeps& deps) {
				deps.firstRowId = L"t1";
				auto& first = deps.Add<ui::TextBlock>({ .text = L"TextBlock：正文样式，自动换行。", .fontSize = 13.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
				deps.AddRow(L"t2", 32.0f, false, deps.Add<ui::TextBlock>({ .text = L"粗体 / 斜体 / 下划线由 styledRanges 逐段控制。", .fontSize = 13.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP }));
				deps.AddRow(L"badge", 26.0f, false, deps.Add<ui::Badge>({ .text = L"Badge" }));
				deps.AddRow(L"sep", 26.0f, false, deps.Add<ui::Separator>({ .label = L"Separator" }));
				deps.AddRow(L"avatar", 40.0f, false, deps.Add<ui::Avatar>({ .initials = L"UI" }));
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeAccessibility(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"cb";
				auto& first = deps.Add<ui::Checkbox>({ .text = L"Checkbox：开关型状态", .checked = true });
				first.OnChanged([note](bool) { note(L"checkbox"); });
				auto shared = std::make_shared<fusion::ui::Property<int>>(0);
				{
					auto& radioA = deps.Add<ui::RadioButton>({ .text = L"RadioButton A", .value = 0, .group = shared });
					radioA.OnInput([note](int) { note(L"radio A"); });
					deps.AddRow(L"r0", 34.0f, true, radioA);
				}
				{
					auto& radioB = deps.Add<ui::RadioButton>({ .text = L"RadioButton B", .value = 1, .group = shared });
					radioB.OnInput([note](int) { note(L"radio B"); });
					deps.AddRow(L"r1", 34.0f, true, radioB);
				}
				{
					auto& toggleSwitch = deps.Add<ui::Switch>({ .text = L"Switch：空格键也能切", .checked = true });
					toggleSwitch.OnChanged([note](bool) { note(L"switch"); });
					deps.AddRow(L"sw", 34.0f, true, toggleSwitch);
				}
				{
					auto& toggle = deps.Add<ui::ToggleButton>({ .text = L"ToggleButton", .pressed = false });
					toggle.OnInput([note](bool) { note(L"toggle"); });
					deps.AddRow(L"tg", 40.0f, true, toggle);
				}
				deps.AddRow(L"sp", 36.0f, false, deps.Add<ui::Spinner>({}));
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeAllSamples(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"list";
				auto& first = deps.Add<ui::ListBox>({ .items = { L"基础输入", L"集合", L"日期时间", L"对话框", L"布局", L"媒体", L"动效", L"导航", L"滚动", L"状态", L"样式", L"系统" } });
				first.OnSelectionChanged([note](std::wstring_view) { note(L"sample list"); });
				deps.AddRow(L"chips", 68.0f, false, deps.Add<ui::ChipStrip>({ .label = L"分类", .items = { L"输入", L"集合", L"反馈", L"布局", L"媒体" } }));
				{
					auto& tabs = deps.Add<ui::Tabs>({ .items = { L"全部", L"最近", L"收藏" }, .selected = 0 });
					tabs.OnInput([note](int) { note(L"tab"); });
					deps.AddRow(L"tabs", 42.0f, true, tabs);
				}
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeBasicInput(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"b1";
				auto& first = deps.Add<ui::Button>({ .text = L"Primary", .primary = true });
				first.OnClick([note]() { note(L"primary"); });
				{
					auto& secondary = deps.Add<ui::Button>({ .text = L"Secondary" });
					secondary.OnClick([note]() { note(L"secondary"); });
					deps.AddRow(L"b2", 44.0f, true, secondary);
				}
				{
					auto& imageButton = deps.Add<ui::ImageButton>({ .text = L"ImageButton" });
					imageButton.OnClick([note]() { note(L"image button"); });
					deps.AddRow(L"ib", 44.0f, true, imageButton);
				}
				{
					auto& checkbox = deps.Add<ui::Checkbox>({ .text = L"Checkbox", .checked = true });
					checkbox.OnChanged([note](bool) { note(L"checkbox"); });
					deps.AddRow(L"cb", 34.0f, true, checkbox);
				}
				{
					auto& toggleSwitch = deps.Add<ui::Switch>({ .text = L"Switch", .checked = false });
					toggleSwitch.OnChanged([note](bool) { note(L"switch"); });
					deps.AddRow(L"sw", 34.0f, true, toggleSwitch);
				}
				{
					auto& slider = deps.Add<ui::Slider>({ .label = L"Slider", .value = 0.35f });
					slider.OnInput([note](float) { note(L"slider"); });
					deps.AddRow(L"sl", 52.0f, true, slider);
				}
				{
					auto& input = deps.Add<ui::TextInput>({ .label = L"TextInput", .placeholder = L"在这里输入…", .text = L"Hello Fusion", .multiline = false });
					input.OnTextChanged([note](const fusion::ui::TextChange&) { note(L"input"); });
					deps.AddRow(L"ti", 60.0f, true, input);
				}
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeCollections(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"list";
				auto& first = deps.Add<ui::ListBox>({ .items = { L"Alpha", L"Beta", L"Gamma", L"Delta" } });
				first.OnSelectionChanged([note](std::wstring_view) { note(L"listbox"); });
				{
					auto& combo = deps.Add<ui::ComboBox>({ .items = { L"选项一", L"选项二", L"选项三" } });
					combo.OnInput([note](std::wstring_view) { note(L"combo"); });
					deps.AddRow(L"combo", 42.0f, true, combo);
				}
				deps.AddRow(L"chips", 68.0f, false, deps.Add<ui::ChipStrip>({ .label = L"ChipStrip", .items = { L"C++20", L"Direct2D", L"Win32", L"TSF" } }));
				{
					auto& tabs = deps.Add<ui::Tabs>({ .items = { L"列表", L"下拉", L"表格" }, .selected = 0 });
					tabs.OnInput([note](int) { note(L"tab"); });
					deps.AddRow(L"tabs", 42.0f, true, tabs);
				}
				// Table facade 固定 bodyFontSize（13pt），基线是 caption 11.5pt，保留旧实现。
				deps.AddRow(L"table", 120.0f, false, deps.Add<ui::Table>({ .headers = {L"名称", L"数量"}, .rows = {{L"ListBox", L"1"}, {L"Tabs", L"3"}, {L"Table", L"3"}} }));
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeDateTime(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"sl";
				auto& first = deps.Add<ui::Slider>({ .label = L"日期范围", .value = 0.5f });
				first.OnInput([note](float) { note(L"slider"); });
				{
					auto& knob = deps.Add<ui::Knob>({ .label = L"时间刻度", .value = 0.5f });
					knob.OnInput([note](float) { note(L"knob"); });
					deps.AddRow(L"knob", 92.0f, true, knob);
				}
				{
					auto& combo = deps.Add<ui::ComboBox>({ .items = { L"今天", L"本周", L"本月" } });
					combo.OnInput([note](std::wstring_view) { note(L"combo"); });
					deps.AddRow(L"combo", 42.0f, true, combo);
				}
				{
					auto& toggleSwitch = deps.Add<ui::Switch>({ .text = L"启用提醒", .checked = true });
					toggleSwitch.OnChanged([note](bool) { note(L"switch"); });
					deps.AddRow(L"sw", 34.0f, true, toggleSwitch);
				}
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeDialogs(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"b1";
				auto& first = deps.Add<ui::Button>({ .text = L"打开对话框", .primary = true });
				first.OnClick([note]() { note(L"dialog"); });
				{
					auto& toggle = deps.Add<ui::ToggleButton>({ .text = L"固定浮出层", .pressed = false });
					toggle.OnInput([note](bool) { note(L"toggle"); });
					deps.AddRow(L"tg", 40.0f, true, toggle);
				}
				deps.AddRow(L"note", 88.0f, true, deps.Add<ui::ExpandableNote>({ .title = L"浮出层说明", .body = L"浮出层用于承载临时操作；关闭后焦点回到触发按钮。", .boldTitle = false }));
				// Badge facade 固定 SEMI_BOLD，基线是 NORMAL 11.5pt，保留旧实现。
				deps.AddRow(L"badge", 26.0f, false, deps.Add<ui::Badge>({ .text = L"Modal" }));
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeLayout(CatalogDeps& deps) {
				deps.firstRowId = L"sep";
				auto& first = deps.Add<ui::Separator>({ .label = L"分组" });
				deps.AddRow(L"note", 88.0f, true, deps.Add<ui::ExpandableNote>({ .title = L"布局说明", .body = L"VerticalStackLayout 按控件高度堆叠，间距 20。", .boldTitle = false }));
				deps.AddRow(L"t", 34.0f, false, deps.Add<ui::TextBlock>({ .text = L"内容区宽度自适应，卡片内部有 24 的内边距；卡片本身是 ScrollArea。", .fontSize = 13.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP }));
				deps.AddRow(L"image", 100.0f, false, deps.Add<ui::ImageFrame>({}));
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeMedia(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"image";
				auto& first = deps.Add<ui::ImageFrame>({});
				{
					auto& imageButton = deps.Add<ui::ImageButton>({ .text = L"播放" });
					imageButton.OnClick([note]() { note(L"play"); });
					deps.AddRow(L"ib", 44.0f, true, imageButton);
				}
				// Avatar facade 固定 SEMI_BOLD，基线 NORMAL 13pt，保留旧实现。
				deps.AddRow(L"avatar", 40.0f, false, deps.Add<ui::Avatar>({ .initials = L"ME" }));
				deps.AddRow(L"sp", 36.0f, false, deps.Add<ui::Spinner>({}));
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeMenus(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"list";
				auto& first = deps.Add<ui::ListBox>({ .items = { L"文件", L"编辑", L"视图", L"帮助" } });
				first.OnSelectionChanged([note](std::wstring_view) { note(L"menu"); });
				deps.AddRow(L"sep", 22.0f, false, deps.Add<ui::Separator>({ .label = L"" }));
				{
					auto& secondary = deps.Add<ui::Button>({ .text = L"命令" });
					secondary.OnClick([note]() { note(L"command"); });
					deps.AddRow(L"b1", 44.0f, true, secondary);
				}
				deps.AddRow(L"chips", 68.0f, false, deps.Add<ui::ChipStrip>({ .label = L"工具栏", .items = { L"新建", L"打开", L"保存" } }));
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeMotion(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"sp";
				auto& first = deps.Add<ui::Spinner>({});
				// 动态进度条要外部 UIAnimation 时钟（facade 的 Options 还没有这个能力），保留旧实现。
				deps.AddRow(L"pb", 50.0f, false, deps.Add<ui::ProgressBar>({ .label = L"动画进度（动态）", .animation = deps.progressAnimation }));
				{
					auto& progressStatic = deps.Add<ui::ProgressBar>({ .label = L"静态进度 65%" });
					progressStatic.value = 0.65f;
					deps.AddRow(L"pb_static", 50.0f, false, progressStatic);
				}
				{
					auto& toggleSwitch = deps.Add<ui::Switch>({ .text = L"启用动效", .checked = true });
					toggleSwitch.OnChanged([note](bool) { note(L"switch"); });
					deps.AddRow(L"sw", 34.0f, true, toggleSwitch);
				}
				{
					auto& knob = deps.Add<ui::Knob>({ .label = L"动效强度", .value = 0.5f });
					knob.OnInput([note](float) { note(L"knob"); });
					deps.AddRow(L"knob", 92.0f, true, knob);
				}
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeNavigation(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"tabs";
				auto& first = deps.Add<ui::Tabs>({ .items = { L"首页", L"设置", L"关于" }, .selected = 0 });
				first.OnInput([note](int) { note(L"tab"); });
				{
					auto& list = deps.Add<ui::ListBox>({ .items = { L"Home", L"Settings", L"About" } });
					list.OnSelectionChanged([note](std::wstring_view) { note(L"nav"); });
					deps.AddRow(L"list", 108.0f, true, list);
				}
				{
					auto& secondary = deps.Add<ui::Button>({ .text = L"返回上一页" });
					secondary.OnClick([note]() { note(L"back"); });
					deps.AddRow(L"b1", 44.0f, true, secondary);
				}
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeScrolling(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"note";
				auto& first = deps.Add<ui::ExpandableNote>({ .title = L"滚动说明", .body = L"ScrollArea 负责裁剪与滚动条；内容高度由布局给出。", .boldTitle = false });
				{
					auto& memo = deps.Add<ui::TextInput>({ .label = L"多行输入", .placeholder = L"支持换行与内部滚动…", .text = L"第一行\n第二行\n第三行", .multiline = true });
					memo.OnTextChanged([note](const fusion::ui::TextChange&) { note(L"memo"); });
					deps.AddRow(L"memo", 132.0f, true, memo);
				}
				{
					auto& list = deps.Add<ui::ListBox>({ .items = { L"第一项", L"第二项", L"第三项", L"第四项", L"第五项" } });
					list.OnSelectionChanged([note](std::wstring_view) { note(L"listbox"); });
					deps.AddRow(L"list", 160.0f, true, list);
				}
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeStatus(CatalogDeps& deps) {
				deps.firstRowId = L"badge";
				// Badge / Avatar / 动态 ProgressBar 的 facade 缺能力（字重 / 外部动画时钟），保留旧实现。
				auto& first = deps.Add<ui::Badge>({ .text = L"Ready" });
				deps.AddRow(L"pb", 50.0f, false, deps.Add<ui::ProgressBar>({ .label = L"处理中（动态）", .animation = deps.progressAnimation }));
				deps.AddRow(L"sp", 36.0f, false, deps.Add<ui::Spinner>({}));
				deps.AddRow(L"avatar", 40.0f, false, deps.Add<ui::Avatar>({ .initials = L"OK" }));
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeStyles(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"t";
				// TextBlock facade 固定 WRAP，文字基线比基线低 1–2px，保留旧实现。
				auto& first = deps.Add<ui::TextBlock>({ .text = L"标题样式：Segoe UI Semibold 24。", .fontSize = 13.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
				{
					auto& primary = deps.Add<ui::Button>({ .text = L"Primary", .primary = true });
					primary.OnClick([note]() { note(L"primary"); });
					deps.AddRow(L"b1", 44.0f, true, primary);
				}
				{
					auto& toggle = deps.Add<ui::ToggleButton>({ .text = L"ToggleButton", .pressed = false });
					toggle.OnInput([note](bool) { note(L"toggle"); });
					deps.AddRow(L"tg", 40.0f, true, toggle);
				}
				{
					auto& toggleSwitch = deps.Add<ui::Switch>({ .text = L"Switch", .checked = true });
					toggleSwitch.OnChanged([note](bool) { note(L"switch"); });
					deps.AddRow(L"sw", 34.0f, true, toggleSwitch);
				}
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeSystem(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"sl";
				auto& first = deps.Add<ui::Slider>({ .label = L"Slider", .value = 0.35f });
				first.OnInput([note](float) { note(L"slider"); });
				{
					auto& knob = deps.Add<ui::Knob>({ .label = L"Knob", .value = 0.5f });
					knob.OnInput([note](float) { note(L"knob"); });
					deps.AddRow(L"knob", 92.0f, true, knob);
				}
				{
					auto& toggleSwitch = deps.Add<ui::Switch>({ .text = L"Switch", .checked = false });
					toggleSwitch.OnChanged([note](bool) { note(L"switch"); });
					deps.AddRow(L"sw", 34.0f, true, toggleSwitch);
				}
				{
					auto& checkbox = deps.Add<ui::Checkbox>({ .text = L"Checkbox", .checked = true });
					checkbox.OnChanged([note](bool) { note(L"checkbox"); });
					deps.AddRow(L"cb", 34.0f, true, checkbox);
				}
				// Table facade 固定 bodyFontSize（13pt），基线 caption 11.5pt，保留旧实现。
				deps.AddRow(L"table", 100.0f, false, deps.Add<ui::Table>({ .headers = {L"系统项", L"值"}, .rows = {{L"DPI", L"192"}, {L"主题", L"Light"}} }));
				return first.ReleaseComponent();
			}

			// R17.2 / R21 阶段 2：1 万节点 TreeView（10 层展开、三态复选、全键盘）。
			inline ComponentPtr MakeTreeViewPage(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"tree";
				auto& tree = deps.Add<ui::TreeView>(ui::TreeView::Options{
					.tree = { .rowHeight = 28.0f, .indent = 16.0f, .checkable = true, .multiSelect = true },
					.preferredHeight = 280.0f });
				int nextId = 0;
				for (int root = 0; root < 10; ++root) {
					const std::wstring rootId = L"g" + std::to_wstring(nextId++);
					tree.AddNode(L"", ui::TreeNode{ .id = rootId, .text = L"根 " + rootId, .hasChildren = true });
					for (int l1 = 0; l1 < 10; ++l1) {
						const std::wstring l1Id = L"g" + std::to_wstring(nextId++);
						tree.AddNode(rootId, ui::TreeNode{ .id = l1Id, .text = L"分组 " + l1Id, .hasChildren = true });
						for (int l2 = 0; l2 < 10; ++l2) {
							const std::wstring l2Id = L"g" + std::to_wstring(nextId++);
							tree.AddNode(l1Id, ui::TreeNode{ .id = l2Id, .text = L"节点 " + l2Id, .hasChildren = true });
							for (int l3 = 0; l3 < 10; ++l3) {
								const std::wstring l3Id = L"g" + std::to_wstring(nextId++);
								tree.AddNode(l2Id, ui::TreeNode{ .id = l3Id, .text = L"叶子 " + l3Id, .hasChildren = false });
							}
						}
					}
				}
				tree.selectedId = L"g1";
				tree.OnSelectionChanged([note](std::wstring_view id) { note(L"tree " + std::wstring(id)); });
				{
					auto& expandAll = deps.Add<ui::Button>({ .text = L"展开 10 层（11110 节点）" });
					expandAll.OnClick([&tree]() { tree.expandAll(); });
					deps.AddRow(L"tree-expand", 40.0f, true, expandAll);
				}
				{
					auto& collapseAll = deps.Add<ui::Button>({ .text = L"折叠全部" });
					collapseAll.OnClick([&tree]() { tree.collapseAll(); });
					deps.AddRow(L"tree-collapse", 40.0f, true, collapseAll);
				}
				deps.AddRow(L"tree-status", 26.0f, false,
					deps.Add<ui::TextBlock>({ .text = L"TreeView：10000+ 节点虚拟化；↑↓←→ / Enter / Space / Home / End 全键盘。", .fontSize = 12.0f }));
				return tree.ReleaseComponent();
			}

			// R21 阶段 2：VirtualScrollView（ScrollView::Virtualize 落点）。
			inline ComponentPtr MakeVirtualListsPage(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"vlist";
				auto& list = deps.Add<ui::VirtualScrollView>(ui::VirtualListView::Options{
					.list = { .rowHeight = 28.0f, .showScrollbar = true, .preferredHeight = 360.0f } });
				list.Virtualize(10000, [](size_t row) {
					return L"Row " + std::to_wstring(row) + L"  ·  10k 模式";
				});
				list.selectedId = L"row:0";
				list.OnSelectionChanged([note](std::wstring_view id) { note(L"vlist " + std::wstring(id)); });
				auto* listPtr = &list;
				auto& status = deps.Add<ui::TextBlock>({ .text = L"VirtualScrollView：10000 行（生成式，不逐行存储）", .fontSize = 12.0f });
				auto* statusPtr = &status;
				auto updateStatus = [listPtr, statusPtr]() {
					const auto metrics = listPtr->MetricsNow();
					statusPtr->text = L"VirtualScrollView：" + std::to_wstring(metrics.rows) + L" 行 / 可见 "
						+ std::to_wstring(metrics.visible) + L" / 池 " + std::to_wstring(metrics.poolSize)
						+ L" / extent " + std::to_wstring(static_cast<long long>(metrics.contentExtent));
				};
				{
					auto& rows10k = deps.Add<ui::Button>({ .text = L"10 000 行" });
					rows10k.OnClick([listPtr, updateStatus]() {
						listPtr->Virtualize(10000, [](size_t row) { return L"Row " + std::to_wstring(row) + L"  ·  10k 模式"; });
						updateStatus();
					});
					deps.AddRow(L"vlist-10k", 40.0f, true, rows10k);
				}
				{
					auto& rows1m = deps.Add<ui::Button>({ .text = L"1 000 000 行" });
					rows1m.OnClick([listPtr, updateStatus]() {
						listPtr->Virtualize(1000000, [](size_t row) { return L"Row " + std::to_wstring(row) + L"  ·  1M 模式"; });
						updateStatus();
					});
					deps.AddRow(L"vlist-1m", 40.0f, true, rows1m);
				}
				{
					auto& more = deps.Add<ui::Button>({ .text = L"懒加载占位（loading + N more）" });
					more.OnClick([listPtr, updateStatus]() {
						const bool loading = !listPtr->Loading();
						listPtr->SetLoading(loading);
						listPtr->SetMoreCount(loading ? 500 : 0);
						updateStatus();
					});
					deps.AddRow(L"vlist-more", 40.0f, true, more);
				}
				for (int i = 0; i < 5; ++i) {
					deps.AddRow((L"vlist-note" + std::to_wstring(i)).c_str(), 44.0f, false,
						deps.Add<ui::TextBlock>({ .text = L"虚拟滚动说明：行控件复用池 = 可见行 + overscan 4；滚动帧只 re-bind，不新建/销毁；"
            L"100 万行与 1 万行的帧成本相同（与总行数无关）。", .fontSize = 12.0f }));
				}
				deps.AddRow(L"vlist-status", 26.0f, false, status);
				return list.ReleaseComponent();
			}
		} // namespace detail

		// 一页的数据。顺序 = 导航顺序 = 右侧卡片的页序。
		// height / focusable 是该页首行控件的高度 / 可聚焦（其余行在工厂里逐行登记）。
		struct PageSpec {
			const wchar_t* id;
			const wchar_t* label;
			const wchar_t* description;
			float height;
			bool focusable;
			ComponentPtr (*make)(CatalogDeps&);
		};

		// 与 WinUI Gallery 的 17 个分类一一对应（文案与 v1 逐字一致）。
		inline const PageSpec kPages[] = {
			{ L"home", L"Home", L"全部控件总览：文本、按钮、输入、集合、反馈、排版、媒体。", 34.0f, false, &detail::MakeHome },
			{ L"design-guidance", L"Design guidance", L"文本与排版：TextBlock / Badge / Separator / Avatar。", 34.0f, false, &detail::MakeDesignGuidance },
			{ L"accessibility", L"Accessibility", L"键盘可达：Checkbox / RadioButton / Switch / ToggleButton。", 34.0f, true, &detail::MakeAccessibility },
			{ L"all-samples", L"All samples", L"全部分类：一页看完控件家族的分布。", 340.0f, true, &detail::MakeAllSamples },
			{ L"basic-input", L"Basic input", L"基础输入：Button / ImageButton / Checkbox / Switch / Slider / TextInput。", 44.0f, true, &detail::MakeBasicInput },
			{ L"collections", L"Collections", L"集合控件：ListBox / ComboBox / ChipStrip / Tabs / Table。", 140.0f, true, &detail::MakeCollections },
			{ L"date-time", L"Date & time", L"值选择：Slider / Knob / ComboBox / Switch。", 52.0f, true, &detail::MakeDateTime },
			{ L"dialogs-flyouts", L"Dialogs & flyouts", L"对话框与浮出层：Button / ToggleButton / ExpandableNote。", 44.0f, true, &detail::MakeDialogs },
			{ L"layout", L"Layout", L"布局：Separator / ExpandableNote / TextBlock / ImageFrame。", 26.0f, false, &detail::MakeLayout },
			{ L"media", L"Media", L"媒体：ImageFrame / ImageButton / Avatar / Spinner。", 110.0f, false, &detail::MakeMedia },
			{ L"menus-toolbars", L"Menus & toolbars", L"菜单工具栏：ListBox / Button / Separator / ChipStrip。", 140.0f, true, &detail::MakeMenus },
			{ L"motion", L"Motion", L"动效：Spinner / ProgressBar / Switch / Knob。", 36.0f, false, &detail::MakeMotion },
			{ L"navigation", L"Navigation", L"导航：Tabs / ListBox / Button。", 42.0f, true, &detail::MakeNavigation },
			{ L"scrolling", L"Scrolling", L"滚动：ExpandableNote / TextInput 多行 / ListBox。", 88.0f, true, &detail::MakeScrolling },
			{ L"status-info", L"Status & info", L"状态与信息：Badge / ProgressBar / Spinner / Avatar。", 26.0f, false, &detail::MakeStatus },
			{ L"styles", L"Styles", L"样式：TextBlock / Button / ToggleButton / Switch。", 34.0f, false, &detail::MakeStyles },
			{ L"system", L"System", L"系统：Slider / Knob / Switch / Checkbox。", 52.0f, true, &detail::MakeSystem },
			{ L"tree-view", L"Tree view", L"树：1 万节点虚拟化、10 层展开、单选/多选、三态复选、全键盘。", 280.0f, true, &detail::MakeTreeViewPage },
			{ L"virtual-lists", L"Virtual lists", L"虚拟滚动容器：10k/1M 行切换、loading 骨架、+N more 尾行、滚动条。", 360.0f, true, &detail::MakeVirtualListsPage },
		};

		inline const PageSpec* Pages() {
			return kPages;
		}

		inline size_t PageCount() {
			return std::size(kPages);
		}

		// 每页底部的代码提示（只用于展示，与 v1 的 CodeForPage 逐字一致）。
		inline const wchar_t* Code(size_t page) {
			switch (page) {
			case 0: return L"全部控件：TextBlock / Badge / Separator / Button / ToggleButton / ImageButton / Checkbox / RadioButton / Switch / Slider / Knob / ProgressBar / Spinner / TextInput / ComboBox / ListBox / ChipStrip / Tabs / Table / Avatar / ImageFrame / ExpandableNote";
			case 1: return L"TextBlock(text, factory, format, color); Badge(text, factory, format, accent, textColor); Separator(factory, format, outline, muted, label)";
			case 2: return L"Checkbox(...) / RadioButton(..., sharedValue, ownValue, onChanged) / Switch(...) / ToggleButton(...)";
			case 3: return L"ListBox 一行 = 一个分类；点分类切换到对应页面。";
			case 4: return L"Button(text, factory, format, accent, alt, outline, textColor, onClick, primary)";
			case 5: return L"ListBox(items, ...) / Tabs(items, ...) / Table(headers, rows, ...)";
			case 6: return L"Slider(label, ...) / Knob(label, ...) / ComboBox(items, ...)";
			case 7: return L"ToggleButton(text, ..., onChanged) / ExpandableNote(title, body, ...)";
			case 8: return L"Separator(factory, format, outline, muted, L\"分组\") / ExpandableNote(...)";
			case 9: return L"ImageFrame(outline, accent, surface) / Avatar(initials, ...)";
			case 10: return L"ListBox(items, ...) / Separator(...) / ChipStrip(...)";
			case 11: return L"Spinner(d2dFactory, accent, track, stroke) / ProgressBar(label, ...)";
			case 12: return L"Tabs(items, ..., onChanged)";
			case 13: return L"TextInput(..., multiline=true)";
			case 14: return L"Badge(text, ...) / Spinner(...) / Avatar(...)";
			case 15: return L"ToggleButton(...) / Switch(...)";
			case 16: return L"Slider(...) / Knob(...) / Switch(...)";
			case 17: return L"ui::TreeView tree = Add<TreeView>({ .tree = { .rowHeight = 28, .checkable = true } }); tree.AddNode(parent, {id, text}); tree.expandAll();";
			case 18: return L"ui::VirtualScrollView v = Add<VirtualScrollView>({}); v.Virtualize(1000000, [](size_t i){ return L\"Row \" + std::to_wstring(i); }); v.SetLoading(true); v.SetMoreCount(500);";
			default: return L"";
			}
		}

	} // namespace catalog
} // namespace gallery