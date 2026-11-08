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
#include <utility>
#include <vector>

#include "ui/native_ui.hpp"

namespace gallery {
	namespace catalog {

		namespace gd = fusion::ui::detail;
		using Component = fusion::ui::UIComponent;
		using ComponentPtr = std::unique_ptr<Component>;

		// 页面构建需要的外部依赖：COM 工厂 / 文本格式 / 颜色一律按引用收，
		// 不拷贝引用计数（控件构造函数自己按值拷一次，和 v1 的调用方式一致）。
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

			Microsoft::WRL::ComPtr<IDWriteFactory>& dwriteFactory;
			Microsoft::WRL::ComPtr<ID2D1Factory1>& d2dFactory;
			Microsoft::WRL::ComPtr<IDWriteTextFormat>& titleFormat;
			Microsoft::WRL::ComPtr<IDWriteTextFormat>& bodyFormat;
			Microsoft::WRL::ComPtr<IDWriteTextFormat>& captionFormat;
			Microsoft::WRL::ComPtr<IDWriteTextFormat>& fieldFormat;
			const D2D1_COLOR_F& surfaceColor;
			const D2D1_COLOR_F& surfaceAltColor;
			const D2D1_COLOR_F& outlineColor;
			const D2D1_COLOR_F& accentColor;
			const D2D1_COLOR_F& accentSoftColor;
			const D2D1_COLOR_F& textColor;
			const D2D1_COLOR_F& mutedTextColor;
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
		};

		// 17 页的工厂。函数名按页面分类命名，顺序与 Pages() 一致；
		// 每个函数只建自己的行，不碰场景（AddPage/AddSceneComponent 由宿主负责）。
		namespace detail {
			inline ComponentPtr MakeHome(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"t";
				auto first = std::make_unique<gd::TextBlock>(L"TextBlock：分段样式、对齐、自动换行。", deps.dwriteFactory, deps.bodyFormat, deps.textColor);
				deps.AddRow(L"badge", 26.0f, false, std::make_unique<gd::Badge>(L"New", deps.dwriteFactory, deps.captionFormat, deps.accentColor, deps.textColor));
				deps.AddRow(L"sep1", 26.0f, false, std::make_unique<gd::Separator>(deps.dwriteFactory, deps.captionFormat, deps.outlineColor, deps.mutedTextColor, L"基础控件"));
				deps.AddRow(L"btn1", 44.0f, true, std::make_unique<gd::Button>(L"Primary", deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.surfaceAltColor, deps.outlineColor, deps.surfaceColor, [note]() { note(L"primary clicked"); }, true));
				deps.AddRow(L"btn2", 44.0f, true, std::make_unique<gd::Button>(L"Secondary", deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.surfaceAltColor, deps.outlineColor, deps.textColor, [note]() { note(L"secondary clicked"); }, false));
				deps.AddRow(L"toggle", 40.0f, true, std::make_unique<gd::ToggleButton>(L"ToggleButton", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, false, [note](bool v) { note(v ? L"toggle on" : L"toggle off"); }));
				deps.AddRow(L"ib", 44.0f, true, std::make_unique<gd::ImageButton>(L"ImageButton", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, [note]() { note(L"image button clicked"); }));
				deps.AddRow(L"cb", 34.0f, true, std::make_unique<gd::Checkbox>(L"Checkbox", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, true, [note](bool v) { note(v ? L"checkbox on" : L"checkbox off"); }));
				auto shared = std::make_shared<fusion::ui::Property<int>>(0);
				deps.AddRow(L"r0", 34.0f, true, std::make_unique<gd::RadioButton>(L"RadioButton A", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, shared, 0, [note](int) { note(L"radio A"); }));
				deps.AddRow(L"r1", 34.0f, true, std::make_unique<gd::RadioButton>(L"RadioButton B", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, shared, 1, [note](int) { note(L"radio B"); }));
				deps.AddRow(L"switch", 34.0f, true, std::make_unique<gd::Switch>(L"Switch", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, true, [note](bool v) { note(v ? L"switch on" : L"switch off"); }));
				deps.AddRow(L"slider", 52.0f, true, std::make_unique<gd::Slider>(L"Slider", deps.dwriteFactory, deps.captionFormat, deps.surfaceAltColor, deps.accentColor, deps.textColor, deps.outlineColor, 0.4f, [note](float) { note(L"slider"); }));
				deps.AddRow(L"knob", 92.0f, true, std::make_unique<gd::Knob>(L"Knob", deps.dwriteFactory, deps.captionFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, 0.5f, [note](float) { note(L"knob"); }));
				{
					auto staticBar = std::make_unique<gd::ProgressBar>(L"ProgressBar（静态 42%）", deps.dwriteFactory, deps.captionFormat, deps.surfaceAltColor, deps.accentColor, deps.textColor, nullptr);
					staticBar->SetValue(0.42f);
					deps.AddRow(L"progress_static", 50.0f, false, std::move(staticBar));
				}
				deps.AddRow(L"progress", 50.0f, false, std::make_unique<gd::ProgressBar>(L"ProgressBar（动态动画）", deps.dwriteFactory, deps.captionFormat, deps.surfaceAltColor, deps.accentColor, deps.textColor, deps.progressAnimation));
				deps.AddRow(L"spinner", 36.0f, false, std::make_unique<gd::Spinner>(deps.d2dFactory, deps.accentColor, deps.outlineColor));
				deps.AddRow(L"sep2", 26.0f, false, std::make_unique<gd::Separator>(deps.dwriteFactory, deps.captionFormat, deps.outlineColor, deps.mutedTextColor, L"输入与集合"));
				deps.AddRow(L"input", 60.0f, true, std::make_unique<gd::TextInput>(L"TextInput", L"单行输入…", L"Hello Fusion", deps.dwriteFactory, deps.fieldFormat, deps.surfaceColor, deps.outlineColor, deps.textColor, deps.mutedTextColor, deps.accentColor, false, [note](std::wstring_view) { note(L"text input"); }));
				deps.AddRow(L"memo", 132.0f, true, std::make_unique<gd::TextInput>(L"多行 TextInput", L"支持换行…", L"第一行\n第二行", deps.dwriteFactory, deps.fieldFormat, deps.surfaceColor, deps.outlineColor, deps.textColor, deps.mutedTextColor, deps.accentColor, true, [note](std::wstring_view) { note(L"memo"); }));
				deps.AddRow(L"combo", 42.0f, true, std::make_unique<gd::ComboBox>(std::vector<std::wstring>{L"ComboBox 一", L"ComboBox 二", L"ComboBox 三"}, deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, [note](std::wstring_view) { note(L"combo"); }));
				deps.AddRow(L"list", 112.0f, true, std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"ListBox / Alpha", L"ListBox / Beta", L"ListBox / Gamma"}, deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, [note](std::wstring_view) { note(L"listbox"); }));
				deps.AddRow(L"chips", 68.0f, false, std::make_unique<gd::ChipStrip>(L"ChipStrip", deps.dwriteFactory, deps.bodyFormat, deps.captionFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, std::vector<std::wstring>{L"C++20", L"Direct2D", L"Win32", L"TSF"}));
				deps.AddRow(L"tabs", 42.0f, true, std::make_unique<gd::Tabs>(std::vector<std::wstring>{L"Tabs A", L"Tabs B", L"Tabs C"}, deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.outlineColor, deps.textColor, deps.mutedTextColor, 0, [note](int) { note(L"tab changed"); }));
				deps.AddRow(L"table", 128.0f, false, std::make_unique<gd::Table>(std::vector<std::wstring>{L"控件", L"类型", L"状态"}, std::vector<std::vector<std::wstring>>{{L"Button", L"按下", L"就绪"}, {L"Switch", L"开关", L"开"}, {L"Tabs", L"切换", L"选中"}}, deps.dwriteFactory, deps.captionFormat, deps.surfaceColor, deps.outlineColor, deps.textColor, deps.mutedTextColor));
				deps.AddRow(L"avatar", 40.0f, false, std::make_unique<gd::Avatar>(L"FU", deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.surfaceColor, deps.textColor));
				deps.AddRow(L"image", 100.0f, false, std::make_unique<gd::ImageFrame>(deps.outlineColor, deps.accentColor, deps.surfaceAltColor));
				deps.AddRow(L"note", 88.0f, true, std::make_unique<gd::ExpandableNote>(L"ExpandableNote", L"可折叠说明：点标题展开/收起正文，适合放补充信息。", deps.dwriteFactory, deps.bodyFormat, deps.captionFormat, deps.surfaceAltColor, deps.outlineColor, deps.textColor, deps.mutedTextColor));
				return first;
			}

			inline ComponentPtr MakeDesignGuidance(CatalogDeps& deps) {
				deps.firstRowId = L"t1";
				auto first = std::make_unique<gd::TextBlock>(L"TextBlock：正文样式，自动换行。", deps.dwriteFactory, deps.bodyFormat, deps.textColor);
				deps.AddRow(L"t2", 32.0f, false, std::make_unique<gd::TextBlock>(L"粗体 / 斜体 / 下划线由 styledRanges 逐段控制。", deps.dwriteFactory, deps.bodyFormat, deps.textColor));
				deps.AddRow(L"badge", 26.0f, false, std::make_unique<gd::Badge>(L"Badge", deps.dwriteFactory, deps.captionFormat, deps.accentColor, deps.textColor));
				deps.AddRow(L"sep", 26.0f, false, std::make_unique<gd::Separator>(deps.dwriteFactory, deps.captionFormat, deps.outlineColor, deps.mutedTextColor, L"Separator"));
				deps.AddRow(L"avatar", 40.0f, false, std::make_unique<gd::Avatar>(L"UI", deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.surfaceColor, deps.textColor));
				return first;
			}

			inline ComponentPtr MakeAccessibility(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"cb";
				auto first = std::make_unique<gd::Checkbox>(L"Checkbox：开关型状态", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, true, [note](bool) { note(L"checkbox"); });
				auto shared = std::make_shared<fusion::ui::Property<int>>(0);
				deps.AddRow(L"r0", 34.0f, true, std::make_unique<gd::RadioButton>(L"RadioButton A", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, shared, 0, [note](int) { note(L"radio A"); }));
				deps.AddRow(L"r1", 34.0f, true, std::make_unique<gd::RadioButton>(L"RadioButton B", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, shared, 1, [note](int) { note(L"radio B"); }));
				deps.AddRow(L"sw", 34.0f, true, std::make_unique<gd::Switch>(L"Switch：空格键也能切", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, true, [note](bool) { note(L"switch"); }));
				deps.AddRow(L"tg", 40.0f, true, std::make_unique<gd::ToggleButton>(L"ToggleButton", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, false, [note](bool) { note(L"toggle"); }));
				deps.AddRow(L"sp", 36.0f, false, std::make_unique<gd::Spinner>(deps.d2dFactory, deps.accentColor, deps.outlineColor));
				return first;
			}

			inline ComponentPtr MakeAllSamples(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"list";
				auto first = std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"基础输入", L"集合", L"日期时间", L"对话框", L"布局", L"媒体", L"动效", L"导航", L"滚动", L"状态", L"样式", L"系统"}, deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, [note](std::wstring_view) { note(L"sample list"); });
				deps.AddRow(L"chips", 68.0f, false, std::make_unique<gd::ChipStrip>(L"分类", deps.dwriteFactory, deps.bodyFormat, deps.captionFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, std::vector<std::wstring>{L"输入", L"集合", L"反馈", L"布局", L"媒体"}));
				deps.AddRow(L"tabs", 42.0f, true, std::make_unique<gd::Tabs>(std::vector<std::wstring>{L"全部", L"最近", L"收藏"}, deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.outlineColor, deps.textColor, deps.mutedTextColor, 0, [note](int) { note(L"tab"); }));
				return first;
			}

			inline ComponentPtr MakeBasicInput(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"b1";
				auto first = std::make_unique<gd::Button>(L"Primary", deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.surfaceAltColor, deps.outlineColor, deps.surfaceColor, [note]() { note(L"primary"); }, true);
				deps.AddRow(L"b2", 44.0f, true, std::make_unique<gd::Button>(L"Secondary", deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.surfaceAltColor, deps.outlineColor, deps.textColor, [note]() { note(L"secondary"); }, false));
				deps.AddRow(L"ib", 44.0f, true, std::make_unique<gd::ImageButton>(L"ImageButton", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, [note]() { note(L"image button"); }));
				deps.AddRow(L"cb", 34.0f, true, std::make_unique<gd::Checkbox>(L"Checkbox", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, true, [note](bool) { note(L"checkbox"); }));
				deps.AddRow(L"sw", 34.0f, true, std::make_unique<gd::Switch>(L"Switch", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, false, [note](bool) { note(L"switch"); }));
				deps.AddRow(L"sl", 52.0f, true, std::make_unique<gd::Slider>(L"Slider", deps.dwriteFactory, deps.captionFormat, deps.surfaceAltColor, deps.accentColor, deps.textColor, deps.outlineColor, 0.35f, [note](float) { note(L"slider"); }));
				deps.AddRow(L"ti", 60.0f, true, std::make_unique<gd::TextInput>(L"TextInput", L"在这里输入…", L"Hello Fusion", deps.dwriteFactory, deps.fieldFormat, deps.surfaceColor, deps.outlineColor, deps.textColor, deps.mutedTextColor, deps.accentColor, false, [note](std::wstring_view) { note(L"input"); }));
				return first;
			}

			inline ComponentPtr MakeCollections(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"list";
				auto first = std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"Alpha", L"Beta", L"Gamma", L"Delta"}, deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, [note](std::wstring_view) { note(L"listbox"); });
				deps.AddRow(L"combo", 42.0f, true, std::make_unique<gd::ComboBox>(std::vector<std::wstring>{L"选项一", L"选项二", L"选项三"}, deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, [note](std::wstring_view) { note(L"combo"); }));
				deps.AddRow(L"chips", 68.0f, false, std::make_unique<gd::ChipStrip>(L"ChipStrip", deps.dwriteFactory, deps.bodyFormat, deps.captionFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, std::vector<std::wstring>{L"C++20", L"Direct2D", L"Win32", L"TSF"}));
				deps.AddRow(L"tabs", 42.0f, true, std::make_unique<gd::Tabs>(std::vector<std::wstring>{L"列表", L"下拉", L"表格"}, deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.outlineColor, deps.textColor, deps.mutedTextColor, 0, [note](int) { note(L"tab"); }));
				deps.AddRow(L"table", 120.0f, false, std::make_unique<gd::Table>(std::vector<std::wstring>{L"名称", L"数量"}, std::vector<std::vector<std::wstring>>{{L"ListBox", L"1"}, {L"Tabs", L"3"}, {L"Table", L"3"}}, deps.dwriteFactory, deps.captionFormat, deps.surfaceColor, deps.outlineColor, deps.textColor, deps.mutedTextColor));
				return first;
			}

			inline ComponentPtr MakeDateTime(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"sl";
				auto first = std::make_unique<gd::Slider>(L"日期范围", deps.dwriteFactory, deps.captionFormat, deps.surfaceAltColor, deps.accentColor, deps.textColor, deps.outlineColor, 0.5f, [note](float) { note(L"slider"); });
				deps.AddRow(L"knob", 92.0f, true, std::make_unique<gd::Knob>(L"时间刻度", deps.dwriteFactory, deps.captionFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, 0.5f, [note](float) { note(L"knob"); }));
				deps.AddRow(L"combo", 42.0f, true, std::make_unique<gd::ComboBox>(std::vector<std::wstring>{L"今天", L"本周", L"本月"}, deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, [note](std::wstring_view) { note(L"combo"); }));
				deps.AddRow(L"sw", 34.0f, true, std::make_unique<gd::Switch>(L"启用提醒", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, true, [note](bool) { note(L"switch"); }));
				return first;
			}

			inline ComponentPtr MakeDialogs(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"b1";
				auto first = std::make_unique<gd::Button>(L"打开对话框", deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.surfaceAltColor, deps.outlineColor, deps.surfaceColor, [note]() { note(L"dialog"); }, true);
				deps.AddRow(L"tg", 40.0f, true, std::make_unique<gd::ToggleButton>(L"固定浮出层", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, false, [note](bool) { note(L"toggle"); }));
				deps.AddRow(L"note", 88.0f, true, std::make_unique<gd::ExpandableNote>(L"浮出层说明", L"浮出层用于承载临时操作；关闭后焦点回到触发按钮。", deps.dwriteFactory, deps.bodyFormat, deps.captionFormat, deps.surfaceAltColor, deps.outlineColor, deps.textColor, deps.mutedTextColor));
				deps.AddRow(L"badge", 26.0f, false, std::make_unique<gd::Badge>(L"Modal", deps.dwriteFactory, deps.captionFormat, deps.accentColor, deps.textColor));
				return first;
			}

			inline ComponentPtr MakeLayout(CatalogDeps& deps) {
				deps.firstRowId = L"sep";
				auto first = std::make_unique<gd::Separator>(deps.dwriteFactory, deps.captionFormat, deps.outlineColor, deps.mutedTextColor, L"分组");
				deps.AddRow(L"note", 88.0f, true, std::make_unique<gd::ExpandableNote>(L"布局说明", L"VerticalStackLayout 按控件高度堆叠，间距 20。", deps.dwriteFactory, deps.bodyFormat, deps.captionFormat, deps.surfaceAltColor, deps.outlineColor, deps.textColor, deps.mutedTextColor));
				deps.AddRow(L"t", 34.0f, false, std::make_unique<gd::TextBlock>(L"内容区宽度自适应，卡片内部有 24 的内边距；卡片本身是 ScrollArea。", deps.dwriteFactory, deps.bodyFormat, deps.textColor));
				deps.AddRow(L"image", 100.0f, false, std::make_unique<gd::ImageFrame>(deps.outlineColor, deps.accentColor, deps.surfaceAltColor));
				return first;
			}

			inline ComponentPtr MakeMedia(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"image";
				auto first = std::make_unique<gd::ImageFrame>(deps.outlineColor, deps.accentColor, deps.surfaceAltColor);
				deps.AddRow(L"ib", 44.0f, true, std::make_unique<gd::ImageButton>(L"播放", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, [note]() { note(L"play"); }));
				deps.AddRow(L"avatar", 40.0f, false, std::make_unique<gd::Avatar>(L"ME", deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.surfaceColor, deps.textColor));
				deps.AddRow(L"sp", 36.0f, false, std::make_unique<gd::Spinner>(deps.d2dFactory, deps.accentColor, deps.outlineColor));
				return first;
			}

			inline ComponentPtr MakeMenus(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"list";
				auto first = std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"文件", L"编辑", L"视图", L"帮助"}, deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, [note](std::wstring_view) { note(L"menu"); });
				deps.AddRow(L"sep", 22.0f, false, std::make_unique<gd::Separator>(deps.dwriteFactory, deps.captionFormat, deps.outlineColor, deps.mutedTextColor, L""));
				deps.AddRow(L"b1", 44.0f, true, std::make_unique<gd::Button>(L"命令", deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.surfaceAltColor, deps.outlineColor, deps.textColor, [note]() { note(L"command"); }, false));
				deps.AddRow(L"chips", 68.0f, false, std::make_unique<gd::ChipStrip>(L"工具栏", deps.dwriteFactory, deps.bodyFormat, deps.captionFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, std::vector<std::wstring>{L"新建", L"打开", L"保存"}));
				return first;
			}

			inline ComponentPtr MakeMotion(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"sp";
				auto first = std::make_unique<gd::Spinner>(deps.d2dFactory, deps.accentColor, deps.outlineColor);
				deps.AddRow(L"pb", 50.0f, false, std::make_unique<gd::ProgressBar>(L"动画进度（动态）", deps.dwriteFactory, deps.captionFormat, deps.surfaceAltColor, deps.accentColor, deps.textColor, deps.progressAnimation));
				{
					auto staticBar = std::make_unique<gd::ProgressBar>(L"静态进度 65%", deps.dwriteFactory, deps.captionFormat, deps.surfaceAltColor, deps.accentColor, deps.textColor, nullptr);
					staticBar->SetValue(0.65f);
					deps.AddRow(L"pb_static", 50.0f, false, std::move(staticBar));
				}
				deps.AddRow(L"sw", 34.0f, true, std::make_unique<gd::Switch>(L"启用动效", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, true, [note](bool) { note(L"switch"); }));
				deps.AddRow(L"knob", 92.0f, true, std::make_unique<gd::Knob>(L"动效强度", deps.dwriteFactory, deps.captionFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, 0.5f, [note](float) { note(L"knob"); }));
				return first;
			}

			inline ComponentPtr MakeNavigation(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"tabs";
				auto first = std::make_unique<gd::Tabs>(std::vector<std::wstring>{L"首页", L"设置", L"关于"}, deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.outlineColor, deps.textColor, deps.mutedTextColor, 0, [note](int) { note(L"tab"); });
				deps.AddRow(L"list", 108.0f, true, std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"Home", L"Settings", L"About"}, deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, [note](std::wstring_view) { note(L"nav"); }));
				deps.AddRow(L"b1", 44.0f, true, std::make_unique<gd::Button>(L"返回上一页", deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.surfaceAltColor, deps.outlineColor, deps.textColor, [note]() { note(L"back"); }, false));
				return first;
			}

			inline ComponentPtr MakeScrolling(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"note";
				auto first = std::make_unique<gd::ExpandableNote>(L"滚动说明", L"ScrollArea 负责裁剪与滚动条；内容高度由布局给出。", deps.dwriteFactory, deps.bodyFormat, deps.captionFormat, deps.surfaceAltColor, deps.outlineColor, deps.textColor, deps.mutedTextColor);
				deps.AddRow(L"memo", 132.0f, true, std::make_unique<gd::TextInput>(L"多行输入", L"支持换行与内部滚动…", L"第一行\n第二行\n第三行", deps.dwriteFactory, deps.fieldFormat, deps.surfaceColor, deps.outlineColor, deps.textColor, deps.mutedTextColor, deps.accentColor, true, [note](std::wstring_view) { note(L"memo"); }));
				deps.AddRow(L"list", 160.0f, true, std::make_unique<gd::ListBox>(std::vector<std::wstring>{L"第一项", L"第二项", L"第三项", L"第四项", L"第五项"}, deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, [note](std::wstring_view) { note(L"listbox"); }));
				return first;
			}

			inline ComponentPtr MakeStatus(CatalogDeps& deps) {
				deps.firstRowId = L"badge";
				auto first = std::make_unique<gd::Badge>(L"Ready", deps.dwriteFactory, deps.captionFormat, deps.accentColor, deps.textColor);
				deps.AddRow(L"pb", 50.0f, false, std::make_unique<gd::ProgressBar>(L"处理中（动态）", deps.dwriteFactory, deps.captionFormat, deps.surfaceAltColor, deps.accentColor, deps.textColor, deps.progressAnimation));
				deps.AddRow(L"sp", 36.0f, false, std::make_unique<gd::Spinner>(deps.d2dFactory, deps.accentColor, deps.outlineColor));
				deps.AddRow(L"avatar", 40.0f, false, std::make_unique<gd::Avatar>(L"OK", deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.surfaceColor, deps.textColor));
				return first;
			}

			inline ComponentPtr MakeStyles(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"t";
				auto first = std::make_unique<gd::TextBlock>(L"标题样式：Segoe UI Semibold 24。", deps.dwriteFactory, deps.bodyFormat, deps.textColor);
				deps.AddRow(L"b1", 44.0f, true, std::make_unique<gd::Button>(L"Primary", deps.dwriteFactory, deps.bodyFormat, deps.accentColor, deps.surfaceAltColor, deps.outlineColor, deps.surfaceColor, [note]() { note(L"primary"); }, true));
				deps.AddRow(L"tg", 40.0f, true, std::make_unique<gd::ToggleButton>(L"ToggleButton", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, false, [note](bool) { note(L"toggle"); }));
				deps.AddRow(L"sw", 34.0f, true, std::make_unique<gd::Switch>(L"Switch", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, true, [note](bool) { note(L"switch"); }));
				return first;
			}

			inline ComponentPtr MakeSystem(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"sl";
				auto first = std::make_unique<gd::Slider>(L"Slider", deps.dwriteFactory, deps.captionFormat, deps.surfaceAltColor, deps.accentColor, deps.textColor, deps.outlineColor, 0.35f, [note](float) { note(L"slider"); });
				deps.AddRow(L"knob", 92.0f, true, std::make_unique<gd::Knob>(L"Knob", deps.dwriteFactory, deps.captionFormat, deps.surfaceColor, deps.accentColor, deps.outlineColor, deps.textColor, 0.5f, [note](float) { note(L"knob"); }));
				deps.AddRow(L"sw", 34.0f, true, std::make_unique<gd::Switch>(L"Switch", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, false, [note](bool) { note(L"switch"); }));
				deps.AddRow(L"cb", 34.0f, true, std::make_unique<gd::Checkbox>(L"Checkbox", deps.dwriteFactory, deps.bodyFormat, deps.surfaceColor, deps.accentColor, deps.textColor, deps.outlineColor, true, [note](bool) { note(L"checkbox"); }));
				deps.AddRow(L"table", 100.0f, false, std::make_unique<gd::Table>(std::vector<std::wstring>{L"系统项", L"值"}, std::vector<std::vector<std::wstring>>{{L"DPI", L"192"}, {L"主题", L"Light"}}, deps.dwriteFactory, deps.captionFormat, deps.surfaceColor, deps.outlineColor, deps.textColor, deps.mutedTextColor));
				return first;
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
			default: return L"";
			}
		}

	} // namespace catalog
} // namespace gallery