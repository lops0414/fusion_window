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
#include <cwctype>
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

		// ------------------------------------------------------------------
		// R45：左栏分类树模型（9 分类 / 53 叶子）
		// ------------------------------------------------------------------
		// 分类 id 与叶子 id 都会写进 HKCU\Software\FusionWindow\Gallery，
		// 必须稳定、ASCII、不含空格（注册表值用 ';' 分隔）。
		struct CategorySpec {
			const wchar_t* id;
			const wchar_t* name;
			const wchar_t* icon;      // Segoe Fluent Icons / MDL2 字形
			int firstLeaf;            // kLeaves 下标
			int leafCount;
		};

		struct LeafSpec {
			const wchar_t* id;        // 页面 id == 叶子 id（验收按此对应）
			const wchar_t* name;      // 行文本 / 页标题
			const wchar_t* badge;     // New / Updated / Planned / 空
			const wchar_t* description;
			float height;             // 首行控件高度
			bool focusable;           // 首行可聚焦
			ComponentPtr (*make)(CatalogDeps&);   // nullptr = 未实现 → planned 占位页
			const wchar_t* code;      // 页底代码提示
		};

		inline const CategorySpec kCategories[] = {
			{ L"cat.basics", L"基础 / 反馈", L"\uE80F", 0, 15 },
			{ L"cat.selection", L"选择 / 表单", L"\uE713", 15, 11 },
			{ L"cat.text", L"文本", L"\uE70F", 26, 2 },
			{ L"cat.container", L"容器 / 布局", L"\uE7C3", 28, 6 },
			{ L"cat.list", L"列表 / 表格", L"\uE8FD", 34, 5 },
			{ L"cat.picker", L"选择器 / 日期", L"\uE787", 39, 3 },
			{ L"cat.navigation", L"导航", L"\uE72A", 42, 4 },
			{ L"cat.media", L"媒体", L"\uE722", 46, 1 },
			{ L"cat.overlay", L"弹层", L"\uE8A5", 47, 6 },
		};

		inline const LeafSpec kLeaves[] = {
			// 1. 基础 / 反馈（15）
			{ L"button", L"Button", L"", L"按钮：主/次按钮、图像按钮与输入组合。", 44.0f, true, &detail::MakeBasicInput,
				L"auto& b = deps.Add<ui::Button>({ .text = L\"Primary\", .primary = true }); b.OnClick(...);" },
			{ L"toggle-button", L"ToggleButton", L"", L"可切换按下状态的按钮。", 34.0f, false, &detail::MakeStyles,
				L"ui::ToggleButton t({ .text = L\"Toggle\", .pressed = false }); t.OnInput(...);" },
			{ L"image-button", L"ImageButton", L"", L"带图标的操作按钮。", 110.0f, false, &detail::MakeMedia,
				L"ui::ImageButton ib({ .text = L\"播放\" }); ib.OnClick(...);" },
			{ L"caption-button", L"CaptionButton", L"Planned", L"标题栏三键（最小化/最大化/关闭）。", 26.0f, false, nullptr, L"" },
			{ L"badge", L"Badge", L"Updated", L"状态徽章：Ready / Modal / New。", 26.0f, false, &detail::MakeStatus,
				L"deps.Add<ui::Badge>({ .text = L\"Ready\" });" },
			{ L"avatar", L"Avatar", L"", L"头像：缩写文本占位。", 110.0f, false, &detail::MakeMedia,
				L"deps.Add<ui::Avatar>({ .initials = L\"FU\" });" },
			{ L"progress-bar", L"ProgressBar", L"", L"进度条：静态与动画两种。", 36.0f, false, &detail::MakeMotion,
				L"ui::ProgressBar pb({ .label = L\"Progress\" }); pb.value = 0.42f;" },
			{ L"spinner", L"Spinner", L"", L"加载指示器。", 36.0f, false, &detail::MakeMotion,
				L"deps.Add<ui::Spinner>({});" },
			{ L"label", L"Label", L"", L"表单标签与说明文字。", 34.0f, false, &detail::MakeDesignGuidance,
				L"ui::TextBlock label({ .text = L\"Label\" });" },
			{ L"kbd", L"Kbd", L"Planned", L"键盘按键提示。", 26.0f, false, nullptr, L"" },
			{ L"skeleton", L"Skeleton", L"Planned", L"骨架屏占位。", 26.0f, false, nullptr, L"" },
			{ L"alert", L"Alert", L"Planned", L"警告条：四语义。", 26.0f, false, nullptr, L"" },
			{ L"toast", L"Toast", L"Planned", L"轻提示 Toast。", 26.0f, false, nullptr, L"" },
			{ L"tooltip", L"Tooltip", L"Planned", L"悬浮提示 Tooltip。", 26.0f, false, nullptr, L"" },
			{ L"empty", L"Empty", L"Planned", L"空状态占位。", 26.0f, false, nullptr, L"" },
			// 2. 选择 / 表单（11）
			{ L"checkbox", L"Checkbox", L"", L"复选：开关型状态。", 34.0f, true, &detail::MakeAccessibility,
				L"ui::Checkbox cb({ .text = L\"Checkbox\", .checked = true }); cb.OnChanged(...);" },
			{ L"radio-button", L"RadioButton", L"", L"单选组：共享选中值。", 34.0f, true, &detail::MakeAccessibility,
				L"ui::RadioButton rb({ .text = L\"A\", .value = 0, .group = shared });" },
			{ L"switch-toggle", L"SwitchToggle", L"", L"开关：空格键也能切。", 44.0f, true, &detail::MakeBasicInput,
				L"ui::Switch sw({ .text = L\"Switch\", .checked = true }); sw.OnChanged(...);" },
			{ L"slider", L"Slider", L"", L"滑块：0..1 连续值。", 52.0f, true, &detail::MakeDateTime,
				L"ui::Slider s({ .label = L\"Slider\", .value = 0.4f }); s.OnInput(...);" },
			{ L"knob", L"Knob", L"", L"旋钮：拖拽调值。", 52.0f, true, &detail::MakeDateTime,
				L"ui::Knob k({ .label = L\"Knob\", .value = 0.5f }); k.OnInput(...);" },
			{ L"color-picker", L"ColorPicker", L"Planned", L"颜色选择：SV 面板 + 色相 + hex。", 26.0f, false, nullptr, L"" },
			{ L"input", L"Input", L"", L"单行输入框。", 44.0f, true, &detail::MakeBasicInput,
				L"ui::TextInput in({ .label = L\"Input\", .placeholder = L\"…\" });" },
			{ L"textarea", L"Textarea", L"", L"多行输入。", 88.0f, true, &detail::MakeScrolling,
				L"ui::TextInput memo({ .multiline = true });" },
			{ L"select", L"Select", L"", L"下拉选择。", 140.0f, true, &detail::MakeCollections,
				L"ui::ComboBox sel({ .items = { L\"A\", L\"B\" } });" },
			{ L"combobox", L"Combobox", L"", L"可输入的下拉框。", 140.0f, true, &detail::MakeCollections,
				L"ui::ComboBox combo({ .items = { L\"一\", L\"二\", L\"三\" } });" },
			{ L"field", L"Field", L"Planned", L"表单字段组合。", 26.0f, false, nullptr, L"" },
			// 3. 文本（2）
			{ L"text-block", L"TextBlock", L"", L"文本块：样式/对齐/换行。", 34.0f, false, &detail::MakeDesignGuidance,
				L"ui::TextBlock t({ .text = L\"TextBlock\" });" },
			{ L"text-input", L"TextInput", L"", L"文本输入：单行/多行。", 88.0f, true, &detail::MakeScrolling,
				L"ui::TextInput in({ .label = L\"TextInput\" });" },
			// 4. 容器 / 布局（6）
			{ L"card", L"Card", L"Planned", L"卡片容器：五槽位。", 26.0f, false, nullptr, L"" },
			{ L"expandable-note", L"ExpandableNote", L"", L"可折叠说明。", 44.0f, true, &detail::MakeDialogs,
				L"ui::ExpandableNote n({ .title = L\"…\", .body = L\"…\" });" },
			{ L"scroll-area", L"ScrollArea", L"", L"滚动容器：裁剪与滚动条。", 26.0f, false, &detail::MakeLayout,
				L"ui::ScrollArea area({ .x = 0, .y = 0, .width = 320, .height = 180 });" },
			{ L"scroll-bar", L"ScrollBar", L"Planned", L"统一滚动条（8DIP 预留，R24/R43）。", 26.0f, false, nullptr, L"" },
			{ L"split-view", L"SplitView", L"Planned", L"可拖拽分栏。", 26.0f, false, nullptr, L"" },
			{ L"separator", L"Separator", L"", L"分组分隔线。", 34.0f, false, &detail::MakeDesignGuidance,
				L"deps.Add<ui::Separator>({ .label = L\"分组\" });" },
			// 5. 列表 / 表格（5）
			{ L"list-box", L"ListBox", L"", L"列表：单选与滚动。", 140.0f, true, &detail::MakeCollections,
				L"ui::ListBox list({ .items = { L\"Alpha\", L\"Beta\" } });" },
			{ L"table", L"Table", L"", L"表格：表头 + 行。", 140.0f, true, &detail::MakeCollections,
				L"ui::Table t({ .headers = { L\"名称\" }, .rows = { { L\"值\" } } });" },
			{ L"tree-view", L"TreeView", L"New", L"树：1 万节点虚拟化、10 层展开、全键盘。", 280.0f, true, &detail::MakeTreeViewPage,
				L"auto& tree = deps.Add<ui::TreeView>({ .tree = { .rowHeight = 40.0f } }); tree.AddNode(...);" },
			{ L"virtual-list-view", L"VirtualListView", L"New", L"虚拟滚动：10k/1M 行切换。", 360.0f, true, &detail::MakeVirtualListsPage,
				L"ui::VirtualScrollView v({}); v.Virtualize(1000000, [](size_t i) { return RowText(i); });" },
			{ L"chip-strip", L"ChipStrip", L"", L"胶囊标签条。", 340.0f, true, &detail::MakeAllSamples,
				L"ui::ChipStrip c({ .items = { L\"C++20\", L\"D2D\" } });" },
			// 6. 选择器 / 日期（3）
			{ L"date-picker", L"DatePicker", L"Planned", L"日期选择器。", 26.0f, false, nullptr, L"" },
			{ L"spin-button", L"SpinButton", L"Planned", L"数字步进器。", 26.0f, false, nullptr, L"" },
			{ L"calendar", L"Calendar", L"Planned", L"日历。", 26.0f, false, nullptr, L"" },
			// 7. 导航（4）
			{ L"tabs", L"Tabs", L"Updated", L"标签页。", 42.0f, true, &detail::MakeNavigation,
				L"ui::Tabs tabs({ .items = { L\"A\", L\"B\" } });" },
			{ L"menu-bar", L"MenuBar", L"Planned", L"菜单栏。", 26.0f, false, nullptr, L"" },
			{ L"pagination", L"Pagination", L"Planned", L"分页。", 26.0f, false, nullptr, L"" },
			{ L"breadcrumb", L"Breadcrumb", L"Planned", L"面包屑。", 26.0f, false, nullptr, L"" },
			// 8. 媒体（1）
			{ L"image-frame", L"ImageFrame", L"", L"图片框。", 110.0f, false, &detail::MakeMedia,
				L"deps.Add<ui::ImageFrame>({});" },
			// 9. 弹层（6）
			{ L"popover", L"Popover", L"", L"浮出层。", 44.0f, true, &detail::MakeDialogs,
				L"ui::Popover p(...); p.Open();" },
			{ L"dialog", L"Dialog", L"", L"对话框。", 44.0f, true, &detail::MakeDialogs,
				L"ui::Dialog d(...); d.Open();" },
			{ L"alert-dialog", L"AlertDialog", L"Planned", L"确认对话框。", 26.0f, false, nullptr, L"" },
			{ L"dropdown-menu", L"DropdownMenu", L"", L"下拉菜单。", 140.0f, true, &detail::MakeMenus,
				L"ui::DropdownMenu m(...); m.Open();" },
			{ L"context-menu", L"ContextMenu", L"", L"右键菜单。", 140.0f, true, &detail::MakeMenus,
				L"ui::ContextMenu m(...); m.Open();" },
			{ L"command", L"Command", L"", L"命令面板。", 140.0f, true, &detail::MakeMenus,
				L"ui::Command c(...); c.Open();" },
		};

		inline constexpr size_t kCategoryCount = std::size(kCategories);
		inline constexpr size_t kLeafCount = std::size(kLeaves);

		// ------------------------------------------------------------------
		// R45 v2：左栏搜索框 / 主题 Select 的纯数据（不含任何控件状态）
		// ------------------------------------------------------------------
		inline constexpr wchar_t kNavSearchPlaceholder[] = L"Type here...";
		// Segoe Fluent Icons / MDL2 的放大镜（Search）；ui::Input 的 prefixIcon 用它。
		inline constexpr wchar_t kNavSearchIcon[] = L"\uE721";
		// 无匹配时的 Empty 行（树里唯一一行；不是叶子，点击无动作）。
		inline constexpr wchar_t kNavEmptyRowId[] = L"gallery.empty";
		inline constexpr wchar_t kNavEmptyText[] = L"没有匹配的控件";
		// 主题下拉的选项（顺序 == themeCommand 的 which：0 Light / 1 Dark / 2 System / 3 Brand）。
		inline constexpr const wchar_t* kThemeLabels[] = { L"Light", L"Dark", L"System", L"Brand" };
		inline constexpr size_t kThemeOptionCount = std::size(kThemeLabels);

		// 大小写不敏感的"叶子名称包含 query"。空 query = 全部命中。
		inline bool LeafNameMatches(const LeafSpec& leaf, std::wstring_view query) {
			if (query.empty()) {
				return true;
			}
			const std::wstring_view name = leaf.name != nullptr ? std::wstring_view(leaf.name) : std::wstring_view{};
			if (query.size() > name.size()) {
				return false;
			}
			for (size_t start = 0; start + query.size() <= name.size(); ++start) {
				size_t offset = 0;
				for (; offset < query.size(); ++offset) {
					const wchar_t lhs = static_cast<wchar_t>(std::towlower(name[start + offset]));
					const wchar_t rhs = static_cast<wchar_t>(std::towlower(query[offset]));
					if (lhs != rhs) {
						break;
					}
				}
				if (offset == query.size()) {
					return true;
				}
			}
			return false;
		}

		inline int MatchedLeafCount(std::wstring_view query) {
			int matched = 0;
			for (const LeafSpec& leaf : kLeaves) {
				if (LeafNameMatches(leaf, query)) {
					++matched;
				}
			}
			return matched;
		}

		inline int CategoryIndex(std::wstring_view id) {
			for (size_t index = 0; index < kCategoryCount; ++index) {
				if (id == kCategories[index].id) {
					return static_cast<int>(index);
				}
			}
			return -1;
		}

		inline const CategorySpec* CategoryAt(int index) {
			return index >= 0 && static_cast<size_t>(index) < kCategoryCount ? &kCategories[index] : nullptr;
		}

		inline int LeafIndex(std::wstring_view id) {
			for (size_t index = 0; index < kLeafCount; ++index) {
				if (id == kLeaves[index].id) {
					return static_cast<int>(index);
				}
			}
			return -1;
		}

		inline const LeafSpec* LeafAt(int index) {
			return index >= 0 && static_cast<size_t>(index) < kLeafCount ? &kLeaves[index] : nullptr;
		}

		inline int LeafCategoryIndex(int leaf) {
			for (size_t index = 0; index < kCategoryCount; ++index) {
				const CategorySpec& category = kCategories[index];
				if (leaf >= category.firstLeaf && leaf < category.firstLeaf + category.leafCount) {
					return static_cast<int>(index);
				}
			}
			return -1;
		}

		inline const wchar_t* LeafBadge(std::wstring_view id) {
			const int index = LeafIndex(id);
			return index < 0 ? L"" : kLeaves[index].badge;
		}

		// 一页的数据。顺序 = 导航顺序 = 右侧卡片的页序。
		// 一页 = 一个叶子控件（未实现的叶子 make == nullptr，场景渲染 planned 占位页）。
		// height / focusable 是该页首行控件的高度 / 可聚焦（其余行在工厂里逐行登记）。
		struct PageSpec {
			const wchar_t* id;
			const wchar_t* label;
			const wchar_t* description;
			float height;
			bool focusable;
			ComponentPtr (*make)(CatalogDeps&);
			const wchar_t* code;
		};

		// R45：页面表由 53 个叶子生成（页号 == 叶子下标，page id == 叶子 id）。
		// 未实现的叶子 make == nullptr，场景渲染统一的 planned 占位页。
		inline const PageSpec* Pages() {
			static const std::vector<PageSpec> pages = [] {
				std::vector<PageSpec> out;
				out.reserve(kLeafCount);
				for (const LeafSpec& leaf : kLeaves) {
					out.push_back(PageSpec{
						leaf.id, leaf.name, leaf.description, leaf.height, leaf.focusable, leaf.make, leaf.code });
				}
				return out;
			}();
			return pages.data();
		}

		inline size_t PageCount() {
			return kLeafCount;
		}

		// 每页底部的代码提示（只用于展示）。
		inline const wchar_t* Code(size_t page) {
			return page < kLeafCount ? kLeaves[page].code : L"";
		}

	} // namespace catalog
} // namespace gallery