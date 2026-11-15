#ifndef FUSION_GALLERY_CATALOG_HPP
#define FUSION_GALLERY_CATALOG_HPP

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

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cwctype>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "fusion/ui/api/native_ui.hpp"
#include "fusion/ui/api/widgets.hpp"
#include "fusion/ui/api/app.hpp"
#include "fusion/ui/api/facades_primitives.hpp"
#include "fusion/ui/api/facades_overlay.hpp"
#include "fusion/ui/api/facades_input.hpp"
#include "fusion/ui/api/menu_bar.hpp"
#include "fusion/ui/components/inputs/calendar.hpp"
#include "fusion/ui/components/primitives/caption_button.hpp"
#include "fusion/ui/components/inputs/color_picker_facade.hpp"
#include "fusion/ui/components/inputs/date_picker_facade.hpp"
#include "fusion/ui/components/inputs/spin_button_facade.hpp"
#include "fusion/ui/components/data/split_view.hpp"
#include "fusion/ui/components/data/tree_view_facade.hpp"
#include "fusion/ui/components/data/virtual_list_view.hpp"
#include "gallery/canvas_demo.hpp"

namespace gallery {
	namespace catalog {

		using Component = fusion::ui::UIComponent;
		using ComponentPtr = std::unique_ptr<Component>;

		// 页面工厂除了 facade 之外还要长期持有的对象（例如 SplitView 的分隔条宿主）。
		// 与 facades 一样由场景持有，组件活着时它不能死。
		struct PageOwnerBase {
			virtual ~PageOwnerBase() = default;
		};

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
			// 页面工厂自己 new 出来的非 facade 宿主（SplitView 分隔条宿主等）。
			std::vector<std::unique_ptr<PageOwnerBase>> owners;
			// 弹层（Popover/Dialog/Menu/Command…）交给场景放 Popup lane：
			// gallery 的页面不是 App 容器，facade.popupLane 在这里没有落点，
			// 所以由场景用真实 Lane::Popup 承接（压诊断浮层、不被卡片裁剪）。
			std::function<void(const wchar_t*, ComponentPtr)> addPopup;
			// 固定舞台：用于"控件本体 36DIP + 弹层 300DIP"的选择器类控件。
			// 组件放 Popup lane（弹层不被裁剪、命中走 modal 路径），bounds 由场景
			// 每帧按 (y, height) 锚到右页内容原点。
			std::function<void(const wchar_t*, ComponentPtr, float, float)> addStage;
			// 页面显隐钩子：切到本页时执行 show、离开时执行 hide。
			// 用于"弹层默认展开"的演示页（ColorPicker 面板要在页面上直接可见）。
			std::function<void(std::function<void()>, std::function<void()>)> addPageHooks;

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

			// 弹层版：把 facade 的组件交给场景的 Popup lane（不再进 rows）。
			void AddPopup(const wchar_t* id, ui::WidgetFacade& widget) {
				if (addPopup) {
					addPopup(id, widget.ReleaseComponent());
				}
			}

			// 舞台版：控件放 Popup lane 的固定矩形（y / height 相对右页内容原点）。
			void AddStage(const wchar_t* id, ui::WidgetFacade& widget, float y, float height) {
				if (addStage) {
					addStage(id, widget.ReleaseComponent(), y, height);
				}
			}

			// 页面显隐钩子（show/hide 都允许为空）。
			void OnPage(std::function<void()> show, std::function<void()> hide = {}) {
				if (addPageHooks && (show || hide)) {
					addPageHooks(std::move(show), std::move(hide));
				}
			}
		};

		// 53 个叶子的页面工厂。函数名按页面分类命名，顺序与 Pages() 一致；
		// 每个函数只建自己的行，不碰场景（AddPage/AddSceneComponent 由宿主负责）。
		//
		// 约定（与 v1 一致）：deps.firstRowId 是本页首行的页内短 id；其余行按显示
		// 顺序 deps.AddRow 登记。控件一律走 facade（ui::Xxx），拿不到 facade 的
		// detail 控件（Calendar / CaptionButton / SplitView 分隔条）在这里直接建，
		// 仍然是**真实控件**，不是占位。
		namespace detail {

			// 页内说明行（演示区的一段小字，不是控件本体）。
			inline void AddHint(CatalogDeps& deps, const wchar_t* id, std::wstring text, float height = 34.0f) {
				deps.AddRow(id, height, false, deps.Add<ui::TextBlock>({
					.text = std::move(text), .fontSize = 12.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP }));
			}

			// ---- 1. 基础 / 反馈 ----
			inline ComponentPtr MakeButton(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"b1";
				auto& primary = deps.Add<ui::Button>({ .text = L"Primary", .primary = true });
				primary.OnClick([note]() { if (note) note(L"Button primary clicked"); });
				auto& secondary = deps.Add<ui::Button>({ .text = L"Secondary" });
				secondary.OnClick([note]() { if (note) note(L"Button secondary clicked"); });
				deps.AddRow(L"b2", 44.0f, true, secondary);
				AddHint(deps, L"hint", L"Button：primary / secondary 两个变体；主按钮用 tokens.primary 填充。");
				return primary.ReleaseComponent();
			}

			inline ComponentPtr MakeToggleButton(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"tg1";
				auto& first = deps.Add<ui::ToggleButton>({ .text = L"ToggleButton（未按下）", .pressed = false });
				first.OnInput([note](bool value) { if (note) note(value ? L"ToggleButton on" : L"ToggleButton off"); });
				auto& second = deps.Add<ui::ToggleButton>({ .text = L"ToggleButton（按下）", .pressed = true });
				second.OnInput([note](bool value) { if (note) note(value ? L"ToggleButton on" : L"ToggleButton off"); });
				deps.AddRow(L"tg2", 40.0f, true, second);
				AddHint(deps, L"hint", L"ToggleButton：pressed 为 Property，点击/空格切换，hover/press 走 100/70ms。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeImageButton(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"ib1";
				auto& first = deps.Add<ui::ImageButton>({ .text = L"打开文件" });
				first.OnClick([note]() { if (note) note(L"ImageButton clicked"); });
				auto& second = deps.Add<ui::ImageButton>({ .text = L"播放" });
				second.OnClick([note]() { if (note) note(L"ImageButton play"); });
				deps.AddRow(L"ib2", 44.0f, true, second);
				AddHint(deps, L"hint", L"ImageButton：带图标位的操作按钮（图标由控件自绘，不额外贴图）。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeCaptionButton(CatalogDeps& deps) {
				deps.firstRowId = L"cap-min";
				auto& min = deps.Add<ui::detail::CaptionButtonWidget>({
					.kind = fusion::ui::detail::CaptionButtonKind::Minimize, .width = 46.0f, .height = 32.0f });
				auto& max = deps.Add<ui::detail::CaptionButtonWidget>({
					.kind = fusion::ui::detail::CaptionButtonKind::Maximize, .width = 46.0f, .height = 32.0f });
				deps.AddRow(L"cap-max", 40.0f, false, max);
				auto& close = deps.Add<ui::detail::CaptionButtonWidget>({
					.kind = fusion::ui::detail::CaptionButtonKind::Close, .width = 46.0f, .height = 32.0f });
				deps.AddRow(L"cap-close", 40.0f, false, close);
				AddHint(deps, L"hint", L"CaptionButton：标题栏三键（min / max / close），hover/press 走主题 tokens；此处 hwnd 为空，仅演示外观。");
				return min.ReleaseComponent();
			}

			inline ComponentPtr MakeBadge(CatalogDeps& deps) {
				deps.firstRowId = L"bd1";
				auto& first = deps.Add<ui::Badge>({ .text = L"Ready" });
				deps.AddRow(L"bd2", 26.0f, false, deps.Add<ui::Badge>({ .text = L"Updated" }));
				deps.AddRow(L"bd3", 26.0f, false, deps.Add<ui::Badge>({ .text = L"New" }));
				AddHint(deps, L"hint", L"Badge：状态徽章（h24、full 圆角、primary 底 + foreground 字），文本是 Property。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeAvatar(CatalogDeps& deps) {
				deps.firstRowId = L"av1";
				auto& first = deps.Add<ui::Avatar>({ .initials = L"FU" });
				deps.AddRow(L"av2", 56.0f, false, deps.Add<ui::Avatar>({ .initials = L"AI", .bold = true }));
				AddHint(deps, L"hint", L"Avatar：缩写文本圆头像，primary 底 / background 字，尺寸跟随行高。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeProgressBar(CatalogDeps& deps) {
				deps.firstRowId = L"pb-dyn";
				auto& dynamic = deps.Add<ui::ProgressBar>({
					.label = L"ProgressBar（动态 0–100%）", .animation = deps.progressAnimation });
				auto& static42 = deps.Add<ui::ProgressBar>({ .label = L"ProgressBar（静态 42%）" });
				static42.value = 0.42f;
				deps.AddRow(L"pb42", 50.0f, false, static42);
				auto& static90 = deps.Add<ui::ProgressBar>({ .label = L"ProgressBar（静态 90%）" });
				static90.value = 0.90f;
				deps.AddRow(L"pb90", 50.0f, false, static90);
				return dynamic.ReleaseComponent();
			}

			inline ComponentPtr MakeSpinner(CatalogDeps& deps) {
				deps.firstRowId = L"sp";
				auto& first = deps.Add<ui::Spinner>({});
				AddHint(deps, L"hint", L"Spinner：无限旋转的加载指示器（UIAnimation 驱动，静止时不空转）。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeLabel(CatalogDeps& deps) {
				deps.firstRowId = L"lb1";
				auto& first = deps.Add<ui::Label>({ .text = L"邮箱地址", .htmlFor = L"email" });
				deps.AddRow(L"lb2", 20.0f, false, deps.Add<ui::Label>({ .text = L"必填字段 *", .htmlFor = L"name", .fontSize = 12.0f }));
				AddHint(deps, L"hint", L"Label：表单标签（htmlFor 语义 + 点击激活槽），12/14px 两档。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeKbd(CatalogDeps& deps) {
				deps.firstRowId = L"k1";
				auto& first = deps.Add<ui::Kbd>({ .text = L"Ctrl" });
				deps.AddRow(L"k2", 24.0f, false, deps.Add<ui::Kbd>({ .text = L"Shift" }));
				deps.AddRow(L"k3", 24.0f, false, deps.Add<ui::Kbd>({ .text = L"K" }));
				deps.AddRow(L"k4", 24.0f, false, deps.Add<ui::Kbd>({ .text = L"Esc" }));
				AddHint(deps, L"hint", L"Kbd：键盘按键提示（muted 底 + border 描边 + 等宽字体）。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeSkeleton(CatalogDeps& deps) {
				deps.firstRowId = L"sk1";
				auto& first = deps.Add<ui::Skeleton>({ .width = 240.0f, .height = 16.0f });
				deps.AddRow(L"sk2", 24.0f, false, deps.Add<ui::Skeleton>({ .width = 180.0f, .height = 16.0f }));
				deps.AddRow(L"sk3", 24.0f, false, deps.Add<ui::Skeleton>({ .width = 300.0f, .height = 16.0f }));
				AddHint(deps, L"hint", L"Skeleton：骨架屏占位（1.2s shimmer，走 motionShimmer token）。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeAlert(CatalogDeps& deps) {
				deps.firstRowId = L"al1";
				auto& first = deps.Add<ui::Alert>({
					.title = L"Info", .description = L"提示信息：这里是一条普通说明。", .variant = ui::Alert::Variant::Info });
				deps.AddRow(L"al2", 72.0f, false, deps.Add<ui::Alert>({
					.title = L"Success", .description = L"操作已成功完成。", .variant = ui::Alert::Variant::Success }));
				deps.AddRow(L"al3", 72.0f, false, deps.Add<ui::Alert>({
					.title = L"Warning", .description = L"请注意：该操作不可撤销。", .variant = ui::Alert::Variant::Warning }));
				deps.AddRow(L"al4", 72.0f, false, deps.Add<ui::Alert>({
					.title = L"Destructive", .description = L"错误：请求失败，请重试。", .variant = ui::Alert::Variant::Destructive }));
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeToast(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"toast";
				auto& first = deps.Add<ui::Toast>({
					.title = L"已保存", .description = L"Toast：3 秒后自动消失，也可点右侧关闭。", .variant = 0 });
				first.OnClosed([note]() { if (note) note(L"Toast closed"); });
				AddHint(deps, L"hint", L"Toast：右下角轻提示（enter/exit 160ms，可手动关闭）。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeTooltip(CatalogDeps& deps) {
				deps.firstRowId = L"tt";
				auto& first = deps.Add<ui::Tooltip>({ .trigger = L"悬停查看", .text = L"Tooltip 内容", .delayMs = 300.0 });
				AddHint(deps, L"hint", L"Tooltip：hover 300ms 后 160ms 淡入气泡；Esc / 移出关闭。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeEmpty(CatalogDeps& deps) {
				deps.firstRowId = L"empty";
				auto& first = deps.Add<ui::Empty>({
					.title = L"暂无内容", .description = L"EmptyState：列表为空时给标题 + 说明 + 一个操作。", .actionText = L"新建项目" });
				AddHint(deps, L"hint", L"EmptyState：居中标题/说明/操作按钮，适合空列表与搜索无结果。");
				return first.ReleaseComponent();
			}

			// ---- 2. 选择 / 表单 ----
			inline ComponentPtr MakeCheckbox(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"cb1";
				auto& first = deps.Add<ui::Checkbox>({ .text = L"Checkbox（选中）", .checked = true });
				first.OnChanged([note](bool value) { if (note) note(value ? L"checkbox on" : L"checkbox off"); });
				auto& second = deps.Add<ui::Checkbox>({ .text = L"Checkbox（未选中）", .checked = false });
				second.OnChanged([note](bool value) { if (note) note(value ? L"checkbox on" : L"checkbox off"); });
				deps.AddRow(L"cb2", 34.0f, true, second);
				AddHint(deps, L"hint", L"Checkbox：16px 方框 + 文本；空格/点击切换，checked 是 Property。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeRadioButton(CatalogDeps& deps) {
				auto note = deps.note;
				auto group = std::make_shared<fusion::ui::Property<int>>(0);
				deps.firstRowId = L"r0";
				auto& first = deps.Add<ui::RadioButton>({ .text = L"RadioButton A", .value = 0, .group = group });
				first.OnInput([note](int) { if (note) note(L"radio A"); });
				auto& second = deps.Add<ui::RadioButton>({ .text = L"RadioButton B", .value = 1, .group = group });
				second.OnInput([note](int) { if (note) note(L"radio B"); });
				deps.AddRow(L"r1", 34.0f, true, second);
				auto& third = deps.Add<ui::RadioButton>({ .text = L"RadioButton C", .value = 2, .group = group });
				third.OnInput([note](int) { if (note) note(L"radio C"); });
				deps.AddRow(L"r2", 34.0f, true, third);
				AddHint(deps, L"hint", L"RadioButton：同一 group（共享 Property<int>）内单选。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeSwitch(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"sw1";
				auto& first = deps.Add<ui::Switch>({ .text = L"Switch（开）", .checked = true });
				first.OnChanged([note](bool value) { if (note) note(value ? L"switch on" : L"switch off"); });
				auto& second = deps.Add<ui::Switch>({ .text = L"Switch（关）", .checked = false });
				second.OnChanged([note](bool value) { if (note) note(value ? L"switch on" : L"switch off"); });
				deps.AddRow(L"sw2", 36.0f, true, second);
				AddHint(deps, L"hint", L"Switch：track 44×24、thumb 20，点击/空格切换，滑动 160ms。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeSlider(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"sl";
				auto& first = deps.Add<ui::Slider>({ .label = L"Slider（0–1）", .value = 0.4f });
				first.OnInput([note](float) { if (note) note(L"slider changed"); });
				AddHint(deps, L"hint", L"Slider：连续值 0–1，方向键 ±1%，Shift ±10%，拖动跟手。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeKnob(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"knob";
				auto& first = deps.Add<ui::Knob>({ .label = L"Knob", .value = 0.5f });
				first.OnInput([note](float) { if (note) note(L"knob changed"); });
				AddHint(deps, L"hint", L"Knob：旋钮，拖拽调值；指针角度由 value 直接驱动。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeColorPicker(CatalogDeps& deps) {
				auto note = deps.note;
				// 舞台页：控件本体 40DIP；弹层（SV 面板 + 色相/alpha + hex + 最近色）
				// 由 Popup lane 承接。进入本页自动 Open()，页面直接展示完整面板
				// （用户要的是"看得见面板"，不是只有一个色块）；离开本页 Close()。
				deps.firstRowId = L"cp-space";
				auto& spacer = deps.Add<ui::TextBlock>({ .text = L"", .fontSize = 12.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
				auto& picker = deps.Add<ui::ColorPicker>(ui::ColorPickerOptions{
					.mode = ui::ColorMode::Both, .alpha = true, .showRecent = true });
				picker.color = ui::rgb(0x7C3AED);
				picker.OnColorChanged([note](const ui::ColorF&) { if (note) note(L"color changed"); });
				deps.AddStage(L"cp", picker, 86.0f, 40.0f);
				deps.OnPage([&picker]() { picker.Open(); }, [&picker]() { picker.Close(); });
				return spacer.ReleaseComponent();
			}

			inline ComponentPtr MakeInput(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"in1";
				auto& first = deps.Add<ui::Input>({
					.text = L"hello@fusion.dev", .placeholder = L"输入邮箱…", .prefixIcon = L"\uE715", .clearable = true });
				first.OnChanged([note](const std::wstring&) { if (note) note(L"input changed"); });
				deps.AddRow(L"in2", 40.0f, true, deps.Add<ui::Input>({
					.text = L"错误示例", .placeholder = L"错误状态", .error = true }));
				AddHint(deps, L"hint", L"Input：h36 / px12，五态（默认 / focus ring / error / disabled / 带图标）。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeTextarea(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"ta";
				auto& first = deps.Add<ui::Textarea>({
					.text = L"第一行\n第二行\n第三行", .placeholder = L"支持换行…", .minRows = 3, .maxRows = 8 });
				first.OnChanged([note](const std::wstring&) { if (note) note(L"textarea changed"); });
				AddHint(deps, L"hint", L"Textarea：多行输入 + 统一 ScrollBar（内容溢出才淡入）。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeSelect(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"sel-space";
				auto& spacer = deps.Add<ui::TextBlock>({ .text = L"", .fontSize = 12.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
				auto& select = deps.Add<ui::Select>({
					.items = { L"Light", L"Dark", L"System", L"Brand", L"High contrast" },
					.selectedIndex = 0, .placeholder = L"选择主题…", .maxVisibleRows = 5, .check = true });
				select.OnChanged([note](int) { if (note) note(L"select changed"); });
				deps.AddStage(L"sel", select, 86.0f, 40.0f);
				return spacer.ReleaseComponent();
			}

			inline ComponentPtr MakeCombobox(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"combo-space";
				auto& spacer = deps.Add<ui::TextBlock>({ .text = L"", .fontSize = 12.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
				auto& combo = deps.Add<ui::Combobox>({
					.items = { L"Apple", L"Banana", L"Cherry", L"Date", L"Elderberry" },
					.selectedIndex = 1, .placeholder = L"搜索水果…", .maxVisibleRows = 5, .allowCustom = true });
				combo.OnChanged([note](int) { if (note) note(L"combobox changed"); });
				deps.AddStage(L"combo", combo, 86.0f, 40.0f);
				return spacer.ReleaseComponent();
			}

			inline ComponentPtr MakeField(CatalogDeps& deps) {
				deps.firstRowId = L"f-label";
				auto& label = deps.Add<ui::Label>({ .text = L"邮箱地址 *", .htmlFor = L"field-email" });
				deps.AddRow(L"f-desc", 24.0f, false, deps.Add<ui::TextBlock>({
					.text = L"Field：label + 控件槽 + description + error 常驻行（错误出现不推布局）。", .fontSize = 12.0f }));
				deps.AddRow(L"f-input", 40.0f, true, deps.Add<ui::Input>({
					.text = L"", .placeholder = L"you@example.com", .error = true }));
				deps.AddRow(L"f-error", 24.0f, false, deps.Add<ui::TextBlock>({
					.text = L"Email is required", .fontSize = 12.0f }));
				return label.ReleaseComponent();
			}

			// ---- 3. 文本 ----
			inline ComponentPtr MakeTextBlock(CatalogDeps& deps) {
				deps.firstRowId = L"t1";
				auto& first = deps.Add<ui::TextBlock>({
					.text = L"TextBlock：正文 / 粗体 / 斜体 / 颜色都由 TextStyle 控制。", .fontSize = 14.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
				deps.AddRow(L"t2", 30.0f, false, deps.Add<ui::TextBlock>({
					.text = L"粗体标题（600）", .fontSize = 18.0f, .bold = true, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP }));
				deps.AddRow(L"t3", 30.0f, false, deps.Add<ui::TextBlock>({
					.text = L"斜体说明（italic）", .fontSize = 13.0f, .italic = true, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP }));
				AddHint(deps, L"hint", L"TextBlock：唯一文本控件，支持 canvas 式样式、换行与内容驱动高度。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeTextInput(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"ti";
				auto& first = deps.Add<ui::TextInput>({
					.label = L"单行 TextInput", .placeholder = L"单行输入…", .text = L"Hello Fusion", .multiline = false });
				first.OnTextChanged([note](const fusion::ui::TextChange&) { if (note) note(L"text input changed"); });
				auto& memo = deps.Add<ui::TextInput>({
					.label = L"多行 TextInput", .placeholder = L"支持换行…", .text = L"第一行\n第二行\n第三行", .multiline = true });
				memo.OnTextChanged([note](const fusion::ui::TextChange&) { if (note) note(L"memo changed"); });
				deps.AddRow(L"memo", 120.0f, true, memo);
				return first.ReleaseComponent();
			}

			// ---- 4. 容器 / 布局 ----
			inline ComponentPtr MakeCard(CatalogDeps& deps) {
				deps.firstRowId = L"card";
				auto& first = deps.Add<ui::Card>({
					.header = L"Header", .title = L"Card 标题",
					.description = L"Card：五槽位（header / title / description / content / footer）。",
					.content = L"正文区域：卡片是 surface + 1px border + 圆角 12 + sm 阴影，所有颜色取自 tokens。",
					.footer = L"Footer · 最后更新于今天" });
				AddHint(deps, L"hint", L"Card 是纯容器：内容不推到卡片外，v1 的五槽位布局一致。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeExpandableNote(CatalogDeps& deps) {
				deps.firstRowId = L"note";
				auto& first = deps.Add<ui::ExpandableNote>({
					.title = L"ExpandableNote 标题",
					.body = L"可折叠说明：点标题展开/收起正文，高度动画 150–250ms（R23），展开状态是 Property。",
					.boldTitle = false });
				AddHint(deps, L"hint", L"ExpandableNote：标题行 + 折叠正文；expanded 是 Property（点标题切换）。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeScrollArea(CatalogDeps& deps) {
				deps.firstRowId = L"area";
				auto& first = deps.Add<ui::ScrollArea>({ .contentHeight = 720.0f });
				first.scrollOffset = 0.0f;
				AddHint(deps, L"hint", L"ScrollArea：裁剪 + 统一 ScrollBar（8DIP 预留、闲置淡出），内容高 720 演示溢出。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeScrollBar(CatalogDeps& deps) {
				deps.firstRowId = L"sb";
				auto& first = deps.Add<ui::ScrollBar>({
					.orientation = fusion::ui::detail::ScrollOrientation::Vertical, .value = 0.25f, .pageSize = 0.25f });
				auto& horizontal = deps.Add<ui::ScrollBar>({
					.orientation = fusion::ui::detail::ScrollOrientation::Horizontal, .value = 0.35f, .pageSize = 0.4f });
				deps.AddRow(L"sb-h", 18.0f, false, horizontal);
				AddHint(deps, L"hint", L"ScrollBar：全库唯一实现（R39/R40/R43）：宽 8、inset 10、edge 2、thumb primary、track background。");
				return first.ReleaseComponent();
			}

			// SplitView 的分隔条需要宿主实现 SplitViewTarget。gallery 页面没有 App 容器，
			// 这里用一个最小宿主保持"真实分隔条"（拖拽跟手、SizeNS 光标、hover 2px）。
			class SplitDemoOwner final : public PageOwnerBase, public fusion::ui::detail::SplitViewTarget {
			public:
				explicit SplitDemoOwner(fusion::ui::UIComponent* readout) : readout_(readout) {}

				void SplitHandleBeginDrag(int, D2D1_POINT_2F point) override {
					lastY_ = point.y;
				}
				void SplitHandleDragTo(int, D2D1_POINT_2F point) override {
					ratio_ = (std::clamp)(ratio_ + (point.y - lastY_) / 160.0f, 0.2f, 0.8f);
					lastY_ = point.y;
					UpdateReadout();
				}
				void SplitHandleEndDrag(int) override {}
				void SplitHandleDoubleClick(int) override {
					ratio_ = 0.5f;
					UpdateReadout();
				}
				void SplitHandleKey(int, WPARAM key, const fusion::ui::KeyModifiers& modifiers) override {
					const float step = modifiers.shift ? 32.0f : 8.0f;
					if (key == VK_UP) {
						ratio_ = (std::clamp)(ratio_ - step / 160.0f, 0.2f, 0.8f);
					}
					else if (key == VK_DOWN) {
						ratio_ = (std::clamp)(ratio_ + step / 160.0f, 0.2f, 0.8f);
					}
					else if (key == VK_HOME) {
						ratio_ = 0.2f;
					}
					else if (key == VK_END) {
						ratio_ = 0.8f;
					}
					UpdateReadout();
				}
				void SplitRefreshGeometry() override {}
				void SplitApplyAnimatedRatio(int, float ratio) override {
					ratio_ = (std::clamp)(ratio, 0.2f, 0.8f);
					UpdateReadout();
				}
				[[nodiscard]] float SplitCurrentRatio() const override { return ratio_; }
				[[nodiscard]] float Ratio() const { return ratio_; }

			private:
				void UpdateReadout() {
					// readout_ 是页内 TextBlock 的组件（宿主持有，随页面销毁）。
					if (readout_ != nullptr) {
						auto* block = dynamic_cast<fusion::ui::detail::TextBlock*>(readout_);
						if (block != nullptr) {
							block->text = std::format(L"SplitView：上栏占比 {:.0f}% · 拖分隔条 / ↑↓ / 双击复位", ratio_ * 100.0f);
						}
					}
				}

				fusion::ui::UIComponent* readout_ = nullptr;
				float ratio_ = 0.5f;
				float lastY_ = 0.0f;
			};

			inline ComponentPtr MakeSplitView(CatalogDeps& deps) {
				deps.firstRowId = L"pane-a";
				auto& top = deps.Add<ui::TextBlock>({
					.text = L"Pane A：上栏内容（拖动中间的分隔条可调整上下比例）", .fontSize = 13.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
				auto& bottom = deps.Add<ui::TextBlock>({
					.text = L"Pane B：下栏内容", .fontSize = 13.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
				auto& readout = deps.Add<ui::TextBlock>({
					.text = L"SplitView：上栏占比 50% · 拖分隔条 / ↑↓ / 双击复位", .fontSize = 12.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
				fusion::ui::UIComponent* readoutComponent = readout.Component();
				auto owner = std::make_unique<SplitDemoOwner>(readoutComponent);
				SplitDemoOwner* ownerRaw = owner.get();
				deps.owners.push_back(std::move(owner));
				auto& handle = deps.Add<fusion::ui::detail::SplitViewHandleFacade>({
					.orientation = ::ui::SplitOrientation::Vertical, .index = 0, .owner = ownerRaw });
				deps.AddRow(L"split-handle", 8.0f, true, handle);
				deps.AddRow(L"pane-b", 90.0f, false, bottom);
				deps.AddRow(L"split-readout", 26.0f, false, readout);
				AddHint(deps, L"hint", L"SplitView：分隔条视觉 1px border、命中 8DIP、hover 2px ring、SizeNS 光标（R22/R33/R34）。");
				return top.ReleaseComponent();
			}

			inline ComponentPtr MakeSeparator(CatalogDeps& deps) {
				deps.firstRowId = L"sep1";
				auto& first = deps.Add<ui::Separator>({ .label = L"基础控件" });
				deps.AddRow(L"sep2", 26.0f, false, deps.Add<ui::Separator>({ .label = L"输入与集合" }));
				deps.AddRow(L"sep3", 26.0f, false, deps.Add<ui::Separator>({ .label = L"" }));
				AddHint(deps, L"hint", L"Separator：分组标题 + 1px 横线；空 label 只画线。");
				return first.ReleaseComponent();
			}

			// ---- 5. 列表 / 表格 ----
			inline ComponentPtr MakeListBox(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"list";
				auto& first = deps.Add<ui::ListBox>({ .items = {
					L"Alpha", L"Beta", L"Gamma", L"Delta", L"Epsilon", L"Zeta", L"Eta", L"Theta" } });
				first.OnSelectionChanged([note](std::wstring_view) { if (note) note(L"list selection changed"); });
				AddHint(deps, L"hint", L"ListBox：虚拟化列表 + 统一 ScrollBar；↑↓/Home/End 选择。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeTable(CatalogDeps& deps) {
				deps.firstRowId = L"table";
				auto& first = deps.Add<ui::Table>({
					.headers = { L"控件", L"类型", L"状态" },
					.rows = {
						{ L"Button", L"按下", L"就绪" },
						{ L"Switch", L"开关", L"开" },
						{ L"Tabs", L"切换", L"选中" },
						{ L"TreeView", L"树", L"展开" },
						{ L"Table", L"表格", L"就绪" } } });
				AddHint(deps, L"hint", L"Table：表头 + 虚拟化行（R21），列宽可拖（SizeWE 光标）。");
				return first.ReleaseComponent();
			}

			// R17.2 / R21：1 万节点 TreeView（10 层展开、三态复选、全键盘）。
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
				tree.OnSelectionChanged([note](std::wstring_view id) { if (note) note(L"tree " + std::wstring(id)); });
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

			// R21：VirtualScrollView（10k / 1M 行切换、复用池、行内滚动条）。
			inline ComponentPtr MakeVirtualListsPage(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"vlist";
				auto& list = deps.Add<ui::VirtualScrollView>(ui::VirtualListView::Options{
					.list = { .rowHeight = 28.0f, .showScrollbar = true, .preferredHeight = 260.0f } });
				list.Virtualize(10000, [](size_t row) {
					return L"Row " + std::to_wstring(row) + L"  ·  10k 模式";
				});
				list.selectedId = L"row:0";
				list.OnSelectionChanged([note](std::wstring_view id) { if (note) note(L"vlist " + std::wstring(id)); });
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
				deps.AddRow(L"vlist-status", 26.0f, false, status);
				return list.ReleaseComponent();
			}

			inline ComponentPtr MakeChipStrip(CatalogDeps& deps) {
				deps.firstRowId = L"chips";
				auto& first = deps.Add<ui::ChipStrip>({ .label = L"ChipStrip", .items = {
					L"C++20", L"Direct2D", L"Win32", L"TSF", L"UIAnimation" } });
				AddHint(deps, L"hint", L"ChipStrip：横向胶囊标签条；内容溢出时由统一 ScrollBar 横滚。");
				return first.ReleaseComponent();
			}

			// ---- 6. 选择器 / 日期 ----
			inline ComponentPtr MakeDatePicker(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"dp-space";
				auto& spacer = deps.Add<ui::TextBlock>({ .text = L"", .fontSize = 12.0f, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
				auto& picker = deps.Add<ui::DatePicker>(ui::DatePickerOptions{
					.mode = ui::DatePickerMode::Date,
					.min = ui::MakeDate(2026, 1, 1),
					.max = ui::MakeDate(2026, 12, 31),
					.firstDayOfWeek = ui::FirstDayOfWeek::Monday });
				picker.date = ui::MakeDate(2026, 3, 15);
				picker.OnDateChanged([note](const ui::Date&) { if (note) note(L"date changed"); });
				deps.AddStage(L"dp", picker, 86.0f, 40.0f);
				return spacer.ReleaseComponent();
			}

			inline ComponentPtr MakeSpinButton(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"spin";
				auto& first = deps.Add<ui::SpinButton>(ui::SpinButtonOptions{
					.min = 0.0, .max = 100.0, .step = 1.0, .value = 42.0, .decimals = 0, .wrap = false });
				first.OnValueChanged([note](double) { if (note) note(L"spin changed"); });
				AddHint(deps, L"hint", L"SpinButton：min/max/step/wrap/decimals；长按 500ms 后 3× 步进，边界禁用（R17）。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeCalendar(CatalogDeps& deps) {
				// 内联控件：标题/描述之后**紧接**日历（16DIP 间距由页内空行留给布局的 gap），
				// 不再套"40DIP 本体 + 大弹层区"的舞台，避免顶部大片空白。
				deps.firstRowId = L"cal";
				auto format = ui::detail::CreateWidgetTextFormat(deps.widgetContext, 12.0f,
					DWRITE_FONT_WEIGHT_NORMAL, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
				auto headerFormat = ui::detail::CreateWidgetTextFormat(deps.widgetContext, 13.0f,
					DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
				auto calendar = std::make_unique<fusion::ui::detail::Calendar>(
					fusion::ui::detail::CalendarOptions{ .firstDayOfWeek = ui::FirstDayOfWeek::Monday, .showWeekNumbers = false,
						.showSurface = true, .min = ui::MakeDate(2026, 1, 1), .max = ui::MakeDate(2026, 12, 31) },
					deps.widgetContext.dwriteFactory, format, headerFormat, deps.widgetContext.tokens);
				calendar->selected = ui::MakeDate(2026, 3, 15);
				AddHint(deps, L"hint", L"Calendar：6×7 日网格 + 月视图；DatePicker 的弹层也复用它（R17）。");
				return calendar;
			}

			// ---- 7. 导航 ----
			inline ComponentPtr MakeTabs(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"tabs";
				auto& first = deps.Add<ui::Tabs>({ .items = { L"账户", L"通知", L"外观" }, .selected = 0 });
				first.OnInput([note](int) { if (note) note(L"tab changed"); });
				AddHint(deps, L"hint", L"Tabs：下划线指示条 160ms 滑动；selected 是 Property，方向键可切。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeMenuBar(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"mb";
				std::vector<ui::MenuBar::Item> items;
				items.push_back(ui::MenuBar::Item{ .text = L"文件", .accelerator = L'F', .children = {
					{ .text = L"新建", .shortcut = L"Ctrl+N", .command = 1 },
					{ .text = L"打开…", .shortcut = L"Ctrl+O", .command = 2 },
					{ .text = L"", .separator = true },
					{ .text = L"退出", .command = 3 } } });
				items.push_back(ui::MenuBar::Item{ .text = L"编辑", .accelerator = L'E', .children = {
					{ .text = L"撤销", .shortcut = L"Ctrl+Z", .command = 4 },
					{ .text = L"重做", .shortcut = L"Ctrl+Y", .command = 5 } } });
				items.push_back(ui::MenuBar::Item{ .text = L"视图", .accelerator = L'V', .children = {
					{ .text = L"浅色", .checked = true, .command = 6 },
					{ .text = L"深色", .command = 7 } } });
				auto& first = deps.Add<ui::MenuBar>({ .items = std::move(items), .persistent = true });
				first.OnTriggered([note](int) { if (note) note(L"menubar command"); });
				AddHint(deps, L"hint", L"MenuBar：数据驱动菜单条；hover 展开、点击父行无效、Enter/Esc 全键盘（R7）。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakePagination(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"page";
				auto& first = deps.Add<ui::Pagination>({ .current = 1, .totalPages = 10 });
				first.OnPageChanged([note](int page) { if (note) note(L"pagination " + std::to_wstring(page)); });
				AddHint(deps, L"hint", L"Pagination：上一页/页码/省略号/下一页；页码命中区 ≥28DIP。");
				return first.ReleaseComponent();
			}

			inline ComponentPtr MakeBreadcrumb(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"bc";
				auto& first = deps.Add<ui::Breadcrumb>({ .items = { L"首页", L"控件", L"导航", L"Breadcrumb" }, .separator = L"/" });
				first.OnItemClicked([note](int index) { if (note) note(L"breadcrumb " + std::to_wstring(index)); });
				AddHint(deps, L"hint", L"Breadcrumb：层级路径 + 分隔符；末项是当前页，不可点击。");
				return first.ReleaseComponent();
			}

			// ---- 8. 媒体 ----
			inline ComponentPtr MakeImageFrame(CatalogDeps& deps) {
				deps.firstRowId = L"img";
				auto& first = deps.Add<ui::ImageFrame>({});
				AddHint(deps, L"hint", L"ImageFrame：等比图片框（无图时显示占位棋盘），圆角/描边走 tokens。");
				return first.ReleaseComponent();
			}

			// R45（54 号叶子）：真实 ui::Canvas（CanvasRenderingContext2D）。
			// 默认静态一帧（Play=Pause 都是零重绘）；Play 时 driver 每帧重画旋转角。
			inline ComponentPtr MakeCanvas(CatalogDeps& deps) {
				deps.firstRowId = L"canvas";
				constexpr float kWidth = 720.0f;
				constexpr float kHeight = 320.0f;
				auto& canvas = deps.Add<ui::Canvas>({
					.width = kWidth, .height = kHeight, .mode = ui::CanvasMode::Composited });
				// 静态首帧：进入页面就能看到网格 / 渐变带 / 旋转矩形 / clip 条纹 / 合成。
				canvas_demo::DrawScene(canvas, kWidth, kHeight, 0.0f);
				auto driver = std::make_unique<CanvasDemoDriver>(&canvas, kWidth, kHeight);
				CanvasDemoDriver* driverPtr = driver.get();
				deps.AddRow(L"canvas-driver", 0.0f, false, std::move(driver));
				auto& play = deps.Add<ui::Button>({ .text = L"Play" });
				auto* playPtr = &play;
				play.OnClick([driverPtr, playPtr]() {
					const bool playing = driverPtr->Toggle();
					playPtr->text = playing ? L"Pause" : L"Play";
				});
				deps.AddRow(L"canvas-play", 40.0f, true, play);
				deps.AddRow(L"hint", 48.0f, false, deps.Add<ui::TextBlock>({
					.text = L"Canvas：网格 / 带状渐变 / translate+rotate / globalAlpha / clip / lighter。"
						L"默认静态；Play 持续重绘、Pause 恢复静止。",
					.fontSize = 12.0f, .wrap = DWRITE_WORD_WRAPPING_WRAP }));
				return canvas.ReleaseComponent();
			}

			// ---- 9. 弹层 ----
			// 弹层页面：触发按钮在页内（真实控件），弹层面板本体放 Popup lane（压诊断、不被
			// 卡片裁剪），这是 gallery 场景对 facade.popupLane 的等价实现。
			inline ComponentPtr MakePopoverPage(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"open";
				auto& open = deps.Add<ui::Button>({ .text = L"打开 Popover", .primary = true });
				auto& popover = deps.Add<ui::Popover>({
					.title = L"Popover 标题", .description = L"浮出层承载临时内容；Esc 或点外部关闭，焦点回到触发按钮。",
					.width = 280.0f });
				auto* popoverPtr = &popover;
				auto* triggerPtr = &open;
				open.OnClick([popoverPtr, triggerPtr, note]() {
					popoverPtr->follow(*triggerPtr);
					popoverPtr->Open();
					if (note) note(L"popover opened");
				});
				deps.AddPopup(L"popover", popover);
				AddHint(deps, L"hint", L"Popover：锚定触发按钮、160ms 淡入 + 缩放，点外部/Esc 关闭。");
				return open.ReleaseComponent();
			}

			inline ComponentPtr MakeDialogPage(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"open";
				auto& open = deps.Add<ui::Button>({ .text = L"打开 Dialog", .primary = true });
				auto& dialog = deps.Add<ui::Dialog>({
					.title = L"Dialog 标题", .description = L"对话框：遮罩 + 面板；Tab 在作用域内循环，Esc 关闭后焦点回触发按钮。",
					.actions = { L"取消", L"确认" } });
				auto* dialogPtr = &dialog;
				open.OnClick([dialogPtr, note]() {
					dialogPtr->Open();
					if (note) note(L"dialog opened");
				});
				deps.AddPopup(L"dialog", dialog);
				AddHint(deps, L"hint", L"Dialog：模态弹层，遮罩 rgba(0,0,0,.8)，面板 420 宽、圆角 12。");
				return open.ReleaseComponent();
			}

			inline ComponentPtr MakeAlertDialogPage(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"open";
				auto& open = deps.Add<ui::Button>({ .text = L"删除项目…" });
				auto& alert = deps.Add<ui::AlertDialog>({
					.title = L"确认删除？", .description = L"该操作不可撤销。AlertDialog 会把焦点默认放在“取消”上。",
					.confirmText = L"删除", .cancelText = L"取消", .destructive = true });
				auto* alertPtr = &alert;
				open.OnClick([alertPtr, note]() {
					alertPtr->Open();
					if (note) note(L"alert dialog opened");
				});
				alert.OnConfirm([note]() { if (note) note(L"alert dialog confirmed"); });
				deps.AddPopup(L"alert-dialog", alert);
				AddHint(deps, L"hint", L"AlertDialog：destructive 确认框，确认在右、取消默认聚焦。");
				return open.ReleaseComponent();
			}

			inline ComponentPtr MakeDropdownMenuPage(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"open";
				auto& open = deps.Add<ui::Button>({ .text = L"打开 DropdownMenu" });
				std::vector<ui::MenuItem> items;
				items.push_back(ui::MenuItem{ .text = L"个人资料", .shortcut = L"Ctrl+P", .command = 1 });
				items.push_back(ui::MenuItem{ .text = L"设置", .shortcut = L"Ctrl+,", .command = 2 });
				items.push_back(ui::MenuItem{ .text = L"更多", .children = {
					{ .text = L"复制", .command = 3 }, { .text = L"粘贴", .command = 4 } } });
				items.push_back(ui::MenuItem{ .text = L"", .separator = true });
				items.push_back(ui::MenuItem{ .text = L"退出", .command = 5 });
				auto& menu = deps.Add<ui::DropdownMenu>({ .items = std::move(items), .width = 224.0f });
				auto* menuPtr = &menu;
				auto* triggerPtr = &open;
				open.OnClick([menuPtr, triggerPtr, note]() {
					if (const auto* component = triggerPtr->Component()) {
						menuPtr->anchor = component->Bounds();
					}
					menuPtr->Open();
					if (note) note(L"dropdown opened");
				});
				deps.AddPopup(L"dropdown", menu);
				AddHint(deps, L"hint", L"DropdownMenu：锚定触发按钮的菜单，↑↓/Enter/Esc，子菜单 hover 展开。");
				return open.ReleaseComponent();
			}

			inline ComponentPtr MakeContextMenuPage(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"open";
				auto& open = deps.Add<ui::Button>({ .text = L"在指针处打开 ContextMenu" });
				std::vector<ui::MenuItem> items;
				items.push_back(ui::MenuItem{ .text = L"剪切", .shortcut = L"Ctrl+X", .command = 1 });
				items.push_back(ui::MenuItem{ .text = L"复制", .shortcut = L"Ctrl+C", .command = 2 });
				items.push_back(ui::MenuItem{ .text = L"粘贴", .shortcut = L"Ctrl+V", .command = 3 });
				items.push_back(ui::MenuItem{ .text = L"", .separator = true });
				items.push_back(ui::MenuItem{ .text = L"属性", .command = 4 });
				auto& menu = deps.Add<ui::ContextMenu>({ .items = std::move(items), .width = 224.0f });
				auto* menuPtr = &menu;
				auto* triggerPtr = &open;
				open.OnClick([menuPtr, triggerPtr, note]() {
					const auto* component = triggerPtr->Component();
					const D2D1_RECT_F bounds = component != nullptr ? component->Bounds() : D2D1::RectF();
					menuPtr->OpenAt(D2D1::Point2F((bounds.left + bounds.right) * 0.5f,
						(bounds.top + bounds.bottom) * 0.5f));
					if (note) note(L"context menu opened");
				});
				deps.AddPopup(L"context-menu", menu);
				AddHint(deps, L"hint", L"ContextMenu：在指针处打开，越界自动翻转（R46）。");
				return open.ReleaseComponent();
			}

			inline ComponentPtr MakeCommandPage(CatalogDeps& deps) {
				auto note = deps.note;
				deps.firstRowId = L"open";
				auto& open = deps.Add<ui::Button>({ .text = L"打开 Command 面板" });
				std::vector<ui::CommandItem> items;
				for (const wchar_t* title : { L"新建文件", L"打开文件", L"保存全部", L"切换主题", L"打开设置", L"搜索文档" }) {
					items.push_back(ui::CommandItem{ .id = title, .title = title, .group = L"命令", .shortcut = L"" });
				}
				auto& command = deps.Add<ui::Command>({ .items = std::move(items), .width = 520.0f });
				auto* commandPtr = &command;
				open.OnClick([commandPtr, note]() {
					commandPtr->Open();
					if (note) note(L"command opened");
				});
				command.OnExecute([note](const ui::CommandItem&) { if (note) note(L"command executed"); });
				deps.AddPopup(L"command", command);
				AddHint(deps, L"hint", L"Command：命令面板，输入过滤 + 虚拟化结果列表，↑↓/Enter/Esc。");
				return open.ReleaseComponent();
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
			{ L"cat.media", L"媒体", L"\uE722", 46, 2 },
			{ L"cat.overlay", L"弹层", L"\uE8A5", 48, 6 },
		};

		inline const LeafSpec kLeaves[] = {
			// 1. 基础 / 反馈（15）
			{ L"button", L"Button", L"", L"按钮：主/次按钮、状态与点击回调。", 44.0f, true, &detail::MakeButton,
				L"auto& b = deps.Add<ui::Button>({ .text = L\"Primary\", .primary = true }); b.OnClick(...);" },
			{ L"toggle-button", L"ToggleButton", L"", L"可切换按下状态的按钮。", 40.0f, true, &detail::MakeToggleButton,
				L"ui::ToggleButton t({ .text = L\"Toggle\", .pressed = false }); t.OnInput(...);" },
			{ L"image-button", L"ImageButton", L"", L"带图标的操作按钮。", 44.0f, true, &detail::MakeImageButton,
				L"ui::ImageButton ib({ .text = L\"播放\" }); ib.OnClick(...);" },
			{ L"caption-button", L"CaptionButton", L"", L"标题栏三键（最小化/最大化/关闭）。", 40.0f, false, &detail::MakeCaptionButton,
				L"ui::detail::CaptionButtonWidget b({ .kind = CaptionButtonKind::Close });" },
			{ L"badge", L"Badge", L"Updated", L"状态徽章：Ready / Updated / New。", 26.0f, false, &detail::MakeBadge,
				L"deps.Add<ui::Badge>({ .text = L\"Ready\" });" },
			{ L"avatar", L"Avatar", L"", L"头像：缩写文本占位。", 56.0f, false, &detail::MakeAvatar,
				L"deps.Add<ui::Avatar>({ .initials = L\"FU\" });" },
			{ L"progress-bar", L"ProgressBar", L"", L"进度条：静态与动画两种。", 50.0f, false, &detail::MakeProgressBar,
				L"ui::ProgressBar pb({ .label = L\"Progress\" }); pb.value = 0.42f;" },
			{ L"spinner", L"Spinner", L"", L"加载指示器。", 36.0f, false, &detail::MakeSpinner,
				L"deps.Add<ui::Spinner>({});" },
			{ L"label", L"Label", L"", L"表单标签与说明文字。", 20.0f, false, &detail::MakeLabel,
				L"ui::Label label({ .text = L\"邮箱\", .htmlFor = L\"email\" });" },
			{ L"kbd", L"Kbd", L"", L"键盘按键提示。", 24.0f, false, &detail::MakeKbd,
				L"deps.Add<ui::Kbd>({ .text = L\"Ctrl\" });" },
			{ L"skeleton", L"Skeleton", L"", L"骨架屏占位。", 24.0f, false, &detail::MakeSkeleton,
				L"deps.Add<ui::Skeleton>({ .width = 240.0f });" },
			{ L"alert", L"Alert", L"", L"警告条：四语义。", 72.0f, false, &detail::MakeAlert,
				L"ui::Alert a({ .title = L\"Info\", .variant = Alert::Variant::Info });" },
			{ L"toast", L"Toast", L"", L"轻提示 Toast。", 76.0f, false, &detail::MakeToast,
				L"ui::Toast t({ .title = L\"已保存\", .description = L\"...\" });" },
			{ L"tooltip", L"Tooltip", L"", L"悬浮提示 Tooltip。", 32.0f, false, &detail::MakeTooltip,
				L"ui::Tooltip t({ .trigger = L\"悬停查看\", .text = L\"...\" });" },
			{ L"empty", L"Empty", L"", L"空状态占位。", 180.0f, false, &detail::MakeEmpty,
				L"ui::Empty e({ .title = L\"暂无内容\", .actionText = L\"新建\" });" },
			// 2. 选择 / 表单（11）
			{ L"checkbox", L"Checkbox", L"", L"复选：开关型状态。", 34.0f, true, &detail::MakeCheckbox,
				L"ui::Checkbox cb({ .text = L\"Checkbox\", .checked = true }); cb.OnChanged(...);" },
			{ L"radio-button", L"RadioButton", L"", L"单选组：共享选中值。", 34.0f, true, &detail::MakeRadioButton,
				L"ui::RadioButton rb({ .text = L\"A\", .value = 0, .group = shared });" },
			{ L"switch-toggle", L"SwitchToggle", L"", L"开关：空格键也能切。", 36.0f, true, &detail::MakeSwitch,
				L"ui::Switch sw({ .text = L\"Switch\", .checked = true }); sw.OnChanged(...);" },
			{ L"slider", L"Slider", L"", L"滑块：0..1 连续值。", 52.0f, true, &detail::MakeSlider,
				L"ui::Slider s({ .label = L\"Slider\", .value = 0.4f }); s.OnInput(...);" },
			{ L"knob", L"Knob", L"", L"旋钮：拖拽调值。", 100.0f, true, &detail::MakeKnob,
				L"ui::Knob k({ .label = L\"Knob\", .value = 0.5f }); k.OnInput(...);" },
			{ L"color-picker", L"ColorPicker", L"", L"颜色选择：SV 面板 + 色相 + hex。", 110.0f, true, &detail::MakeColorPicker,
				L"auto& cp = deps.Add<ui::ColorPicker>(ui::ColorPickerOptions{}); cp.color = ui::rgb(0x7C3AED);" },
			{ L"input", L"Input", L"", L"单行输入框。", 40.0f, true, &detail::MakeInput,
				L"ui::Input in({ .placeholder = L\"…\" }); in.OnChanged(...);" },
			{ L"textarea", L"Textarea", L"", L"多行输入。", 120.0f, true, &detail::MakeTextarea,
				L"ui::Textarea ta({ .minRows = 3 });" },
			{ L"select", L"Select", L"", L"下拉选择。", 110.0f, true, &detail::MakeSelect,
				L"ui::Select sel({ .items = { L\"A\", L\"B\" } });" },
			{ L"combobox", L"Combobox", L"", L"可输入的下拉框。", 110.0f, true, &detail::MakeCombobox,
				L"ui::Combobox combo({ .items = { L\"一\", L\"二\" }, .allowCustom = true });" },
			{ L"field", L"Field", L"", L"表单字段组合（label + 控件 + 错误行）。", 24.0f, false, &detail::MakeField,
				L"// Field = Label + Input + description + error（组合，无独立绘制）" },
			// 3. 文本（2）
			{ L"text-block", L"TextBlock", L"", L"文本块：样式/对齐/换行。", 30.0f, false, &detail::MakeTextBlock,
				L"ui::TextBlock t({ .text = L\"TextBlock\" });" },
			{ L"text-input", L"TextInput", L"", L"文本输入：单行/多行。", 60.0f, true, &detail::MakeTextInput,
				L"ui::TextInput in({ .multiline = false });" },
			// 4. 容器 / 布局（6）
			{ L"card", L"Card", L"", L"卡片容器：五槽位。", 240.0f, false, &detail::MakeCard,
				L"deps.Add<ui::Card>({ .title = L\"…\", .content = L\"…\" });" },
			{ L"expandable-note", L"ExpandableNote", L"", L"可折叠说明。", 100.0f, true, &detail::MakeExpandableNote,
				L"ui::ExpandableNote n({ .title = L\"…\", .body = L\"…\" });" },
			{ L"scroll-area", L"ScrollArea", L"", L"滚动容器：裁剪与滚动条。", 220.0f, false, &detail::MakeScrollArea,
				L"ui::ScrollArea area({ .contentHeight = 720.0f });" },
			{ L"scroll-bar", L"ScrollBar", L"", L"统一滚动条（8DIP 预留，R24/R43）。", 200.0f, false, &detail::MakeScrollBar,
				L"ui::ScrollBar sb({ .value = 0.25f, .pageSize = 0.25f });" },
			{ L"split-view", L"SplitView", L"", L"可拖拽分栏。", 90.0f, true, &detail::MakeSplitView,
				L"// 页内：Pane A + SplitViewHandle(8DIP) + Pane B；拖拽 1:1 跟手" },
			{ L"separator", L"Separator", L"", L"分组分隔线。", 26.0f, false, &detail::MakeSeparator,
				L"deps.Add<ui::Separator>({ .label = L\"分组\" });" },
			// 5. 列表 / 表格（5）
			{ L"list-box", L"ListBox", L"", L"列表：单选与滚动。", 160.0f, true, &detail::MakeListBox,
				L"ui::ListBox list({ .items = { L\"Alpha\", L\"Beta\" } });" },
			{ L"table", L"Table", L"", L"表格：表头 + 行。", 160.0f, false, &detail::MakeTable,
				L"ui::Table t({ .headers = { L\"名称\" }, .rows = { { L\"值\" } } });" },
			{ L"tree-view", L"TreeView", L"New", L"树：1 万节点虚拟化、10 层展开、全键盘。", 280.0f, true, &detail::MakeTreeViewPage,
				L"auto& tree = deps.Add<ui::TreeView>({ .tree = { .rowHeight = 40.0f } }); tree.AddNode(...);" },
			{ L"virtual-list-view", L"VirtualListView", L"New", L"虚拟滚动：10k/1M 行切换。", 260.0f, true, &detail::MakeVirtualListsPage,
				L"ui::VirtualScrollView v({}); v.Virtualize(1000000, [](size_t i) { return RowText(i); });" },
			{ L"chip-strip", L"ChipStrip", L"", L"胶囊标签条。", 68.0f, false, &detail::MakeChipStrip,
				L"ui::ChipStrip c({ .items = { L\"C++20\", L\"D2D\" } });" },
			// 6. 选择器 / 日期（3）
			{ L"date-picker", L"DatePicker", L"", L"日期选择器。", 110.0f, true, &detail::MakeDatePicker,
				L"auto& dp = deps.Add<ui::DatePicker>(ui::DatePickerOptions{}); dp.date = ui::MakeDate(2026, 3, 15);" },
			{ L"spin-button", L"SpinButton", L"", L"数字步进器。", 36.0f, true, &detail::MakeSpinButton,
				L"deps.Add<ui::SpinButton>(ui::SpinButtonOptions{ .min = 0.0, .max = 100.0, .value = 42.0 });" },
			{ L"calendar", L"Calendar", L"", L"日历。", 300.0f, false, &detail::MakeCalendar,
				L"ui::detail::Calendar cal({ .firstDayOfWeek = FirstDayOfWeek::Monday }, ...);" },
			// 7. 导航（4）
			{ L"tabs", L"Tabs", L"Updated", L"标签页。", 42.0f, true, &detail::MakeTabs,
				L"ui::Tabs tabs({ .items = { L\"A\", L\"B\" } });" },
			{ L"menu-bar", L"MenuBar", L"", L"菜单栏。", 28.0f, true, &detail::MakeMenuBar,
				L"auto& mb = deps.Add<ui::MenuBar>({ .items = { ... } }); mb.OnTriggered(...);" },
			{ L"pagination", L"Pagination", L"", L"分页。", 36.0f, true, &detail::MakePagination,
				L"ui::Pagination p({ .current = 1, .totalPages = 10 });" },
			{ L"breadcrumb", L"Breadcrumb", L"", L"面包屑。", 26.0f, true, &detail::MakeBreadcrumb,
				L"ui::Breadcrumb b({ .items = { L\"首页\", L\"控件\" } });" },
			// 8. 媒体（2）
			{ L"image-frame", L"ImageFrame", L"", L"图片框。", 120.0f, false, &detail::MakeImageFrame,
				L"deps.Add<ui::ImageFrame>({});" },
			{ L"canvas", L"Canvas", L"New", L"CanvasRenderingContext2D：变换/渐变/alpha/composite/clip。", 320.0f, false, &detail::MakeCanvas,
				L"auto& c = deps.Add<ui::Canvas>({ .width = 720.0f, .height = 320.0f }); c.ctx.fillRect(...);" },
			// 9. 弹层（6）
			{ L"popover", L"Popover", L"", L"浮出层。", 44.0f, true, &detail::MakePopoverPage,
				L"auto& p = deps.Add<ui::Popover>({ ... }); p.follow(trigger); p.Open();" },
			{ L"dialog", L"Dialog", L"", L"对话框。", 44.0f, true, &detail::MakeDialogPage,
				L"auto& d = deps.Add<ui::Dialog>({ ... }); d.Open();" },
			{ L"alert-dialog", L"AlertDialog", L"", L"确认对话框。", 44.0f, true, &detail::MakeAlertDialogPage,
				L"auto& a = deps.Add<ui::AlertDialog>({ .destructive = true }); a.Open();" },
			{ L"dropdown-menu", L"DropdownMenu", L"", L"下拉菜单。", 44.0f, true, &detail::MakeDropdownMenuPage,
				L"auto& m = deps.Add<ui::DropdownMenu>({ .items = ... }); m.Open();" },
			{ L"context-menu", L"ContextMenu", L"", L"右键菜单。", 44.0f, true, &detail::MakeContextMenuPage,
				L"auto& m = deps.Add<ui::ContextMenu>({ .items = ... }); m.OpenAt(point);" },
			{ L"command", L"Command", L"", L"命令面板。", 44.0f, true, &detail::MakeCommandPage,
				L"auto& c = deps.Add<ui::Command>({ .items = ... }); c.Open();" },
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

#endif  // FUSION_GALLERY_CATALOG_HPP
