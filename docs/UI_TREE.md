# UI_TREE — `include/ui` 目录归属与 include 规范（R54）

本文件是 `include/ui` 的**唯一归属表**。任何新增/移动头文件，必须先在本文件登记，
再提交代码；没有归属目录的源文件一律退回。

## 0. 硬规则（R54）

1. **顶层只允许目录**：`api/ core/ gfx/ theme/ components/ detail/`。
   `include/ui/*.hpp` 一个都不许有（`Get-ChildItem include/ui -File` 必须为空）。
2. **`components/` 根下只允许子目录**：`primitives/ inputs/ overlays/ data/ text/`。
   `Get-ChildItem include/ui/components -File` 必须为空。
3. **一个概念一个文件**：同义重复必须合并，禁止两份同名类/复制变体。
4. **include 一律写全路径**：`#include "ui/<dir>/<file>.hpp"`
   - 禁止旧路径（`ui/app.hpp`、`ui/widgets.hpp`、`ui/facades*.hpp`、`ui/components/button.hpp` 等）；
   - 禁止 `../` 跨目录相对包含；
   - `detail/` 只允许被 `ui/` 内部包含（对外 facade 不得暴露 `detail/` 类型）。
5. **新增顶层目录**：必须先在本文档登记职责，否则视为违规。
6. `include/ui/api/ui.hpp` 是**公共 API 聚合头**（一键 include 常用 facade），只做聚合、不放实现。

## 1. 顶层目录职责

| 目录 | 职责 | 允许放什么 | 禁止放什么 |
|---|---|---|---|
| `api/` | 公共入口/门面 | `App`、控件 facade、布局门面、窗口 chrome tag、聚合头 | 控件绘制实现、COM/平台细节 |
| `core/` | 场景/布局/属性/动画/层基座 | `UIComponent`、`Property`、事件、Layer、布局策略、动画槽 | 具体控件、facade |
| `gfx/` | 绘制基础设施 | Canvas（含 2D 上下文）、颜色、字体描述 | 控件、App |
| `theme/` | 主题 token 与主题服务 | `ThemeTokens`/`Theme`/`ThemeRegistry`/主题切换 | 具体控件 |
| `components/` | 控件实现（内部 `detail::`），必须再分子目录 | 控件类、控件内部状态机/动画/命中 | 公共 facade、App |
| `detail/` | 跨模块内部设施 | 动画后端、字体注册表、弹层定位/阴影、主题色映射、测试模式 | 任何对外类型 |

## 2. `api/` — 公共入口/门面

| 文件 | 归属/职责 |
|---|---|
| `api/app.hpp` | `ui::App` / `AppOptions` / `Run/Quit/Root/Add/AddOverlay`；帧调度、诊断、`app.menus`、`operator\|` 装饰器入口 |
| `api/layout.hpp` | 公共布局门面：`Column/Row/ScrollView/Overlay` + `Container` 容器树 + `WidgetFacade`（**与 `core/layout.hpp` 分工见 §7**） |
| `api/widgets.hpp` | 控件 facade 聚合（24+ 控件 facade、`WidgetFacade` 基类、facade 选项） |
| `api/facades.hpp` | 基础 facade：Button / Badge / ProgressBar / ChipStrip / ComboBox / ExpandableNote / ScrollArea 等 |
| `api/facades_input.hpp` | 输入族 facade：Input / Textarea / Select / Combobox / Field |
| `api/facades_overlay.hpp` | 弹层族 facade：Popover / Dialog / AlertDialog / DropdownMenu / ContextMenu / Command |
| `api/facades_primitives.hpp` | 展示族 facade：Alert / Breadcrumb / Card / EmptyState / Kbd / Label / Pagination / Skeleton / Toast / Tooltip |
| `api/chrome_window.hpp` | `ui::ChromeWindow` pipe 空 tag：System 帧 + 扩展帧 + band（R52/R53） |
| `api/frameless_window.hpp` | `ui::FramelessWindow` pipe 空 tag：自绘三键（R13） |
| `api/title_bar.hpp` | Frameless 自绘标题栏 facade（三键/图标/拖动） |
| `api/menu_bar.hpp` | `ui::MenuBar` **门面**：`WidgetFacade`、`Item = detail::MenuEntry`、`items` Property、`OnMenuOpened/OnTriggered`（**实现见 §6 `components/overlays/menu_bar.hpp`**） |
| `api/native_ui.hpp` | Win32 原生控件互操作 facade（原生子窗口 + 经典控件） |
| `api/ui.hpp` | 公共 API 聚合头：`#include "ui/api/ui.hpp"` 一键拿到 app/widgets/facades*/chrome/frameless/title_bar/menu_bar/native_ui/layout |

## 3. `gfx/` — 绘制

| 文件 | 归属/职责 |
|---|---|
| `gfx/canvas.hpp` | `ui::Canvas` + `CanvasRenderingContext2D`（`docs/CANVAS.md` 1:1 清单） |
| `gfx/color.hpp` | `ColorF` / `rgb()` / 颜色换算 |
| `gfx/font.hpp` | `FontSpec`（families 回退链、weight/style/stretch/size/features） |

## 4. `theme/` — 主题

| 文件 | 归属/职责 |
|---|---|
| `theme/theme.hpp` | `ThemeTokens`（light/dark 全表）、`Theme`（不可变值）、`ThemeRegistry` |
| `theme/theme_service.hpp` | 主题切换服务：运行期切换、跟随 OS、帧边界生效 |

## 5. `core/` — 场景/布局/属性/动画/层基座

| 文件 | 归属/职责 |
|---|---|
| `core/animation.hpp` | 动画桥 `ui::animate` / `AnimateSlot` / UIAnimation 运行时入口 |
| `core/canvas_layer.hpp` | Canvas 作为 Layer 的宿主（swapchain 层） |
| `core/concurrency.hpp` | 并发原语（semaphore / chunked ring 等） |
| `core/drag_event.hpp` | 拖拽事件载荷 `DragEvent` |
| `core/events.hpp` | 事件/信号/`ui::Post<E>` 投递队列 |
| `core/hit_index_async.hpp` | 异步命中索引（R15 帧首重建） |
| `core/host.hpp` | 宿主抽象：`SceneHost` / `WindowExecutor` |
| `core/layer.hpp` | `Layer`（swapchain + DComp visual、`layer.z`、生命周期） |
| `core/layout.hpp` | **布局契约**：`LayoutBase` / `VerticalStackLayout` / `HorizontalStackLayout` / `AlignmentLayout` |
| `core/property.hpp` | `Property<T>`：原子（≤8B）/ seqlock 双槽（>8B）、无锁读 |
| `core/scene_graph.hpp` | 场景图（控件树、提交、脏标记） |
| `core/surface_style.hpp` | `SurfaceStyle`：逐边边框/逐角圆角/逐边内边距 |
| `core/transition.hpp` | 过渡槽（hover/press/focus，R23 token） |
| `core/ui_component.hpp` | `UIComponent` 基类：bounds/命中/绘制/键盘/指针/`WantsTab` |
| `core/widget_cell.hpp` | 控件 cell 存储（无锁快照） |

## 5.5 `detail/` — 跨模块内部设施（只允许 `ui/` 内部包含）

| 文件 | 归属/职责 |
|---|---|
| `detail/animation_backend.hpp` | UIAnimation 后端（`IUIAnimationVariable`/storyboard/槽池） |
| `detail/font_registry.hpp` | `FontRegistry`（按 `FontSpec` 缓存 `IDWriteTextFormat`、回退链、自定义字体） |
| `detail/popup_placement.hpp` | `PlacePopup` 弹层自适应定位（R46：上下翻转/左右翻转/限高） |
| `detail/popup_shadow.hpp` | 弹层柔和阴影（R47：D2D1Shadow / 等价高斯） |
| `detail/test_mode.hpp` | 测试模式统一 helper（`--auto`/`FUSION_TEST_AUTO`，R37/R44） |
| `detail/theme_color_map.hpp` | 主题 token → 绘制颜色的映射表 |

## 6. `components/` — 控件实现

> 约定：`components/` 下所有类型都在 `fusion::ui::detail`；对外只经 `api/` 的 facade 暴露。

### 6.1 `components/primitives/` — 基础件

| 文件 | 类 |
|---|---|
| `primitives/avatar.hpp` | `Avatar` |
| `primitives/badge.hpp` | `Badge` |
| `primitives/button.hpp` | `Button` |
| `primitives/caption_button.hpp` | `CaptionButton`（Frameless 三键） |
| `primitives/checkbox.hpp` | `Checkbox` |
| `primitives/chip_strip.hpp` | `ChipStrip`（含内部 ScrollBar） |
| `primitives/image_button.hpp` | `ImageButton` |
| `primitives/kbd.hpp` | `Kbd` |
| `primitives/knob.hpp` | `Knob` |
| `primitives/label.hpp` | `Label` |
| `primitives/progress_bar.hpp` | `ProgressBar` |
| `primitives/radio_button.hpp` | `RadioButton` |
| `primitives/separator.hpp` | `Separator` |
| `primitives/skeleton.hpp` | `Skeleton` |
| `primitives/slider.hpp` | `Slider` |
| `primitives/spinner.hpp` | `Spinner` |
| `primitives/switch_toggle.hpp` | `Switch` |
| `primitives/toggle_button.hpp` | `ToggleButton` |

### 6.2 `components/inputs/` — 输入类

| 文件 | 类/职责 |
|---|---|
| `inputs/calendar.hpp` | `ui::Date` + `Calendar`（月历，被 DatePicker 复用） |
| `inputs/color_picker.hpp` | `ColorPicker` 实现（SV/色相/alpha/hex，R17） |
| `inputs/color_picker_facade.hpp` | 内部 facade 装配（options → 控件） |
| `inputs/combobox.hpp` | **合并文件**：`detail::Combobox`（可输入过滤）+ `detail::ComboBox`（动画下拉），见 §8 |
| `inputs/date_picker.hpp` | `DatePicker` 实现（日历弹层，R17） |
| `inputs/date_picker_facade.hpp` | 内部 facade 装配 |
| `inputs/field.hpp` | `Field`（label + input + hint/error 组合） |
| `inputs/input_field.hpp` | `TextInputSurface` / `InputOptions`（输入外壳） |
| `inputs/select.hpp` | `SelectList` / `SelectOptions`（弹层列表，Combobox 复用） |
| `inputs/spin_button.hpp` | `SpinButton`（min/max/step/wrap/decimals/长按加速，R17） |
| `inputs/spin_button_facade.hpp` | 内部 facade 装配 |
| `inputs/textarea.hpp` | `Textarea`（多行输入外壳） |
| `inputs/text_input.hpp` | `TextInput`（唯一文本副本、TSF/IME，R5） |

### 6.3 `components/overlays/` — 弹层/菜单

| 文件 | 类/职责 |
|---|---|
| `overlays/alert_dialog.hpp` | `AlertDialog`（确认弹层） |
| `overlays/command.hpp` | `CommandPalette`（命令面板，虚拟列表） |
| `overlays/context_menu.hpp` | `ContextMenuOverlay`（右键菜单） |
| `overlays/dialog.hpp` | `Dialog`（模态弹层 + FocusScope，R32） |
| `overlays/dropdown_menu.hpp` | `MenuOverlay` / `MenuItem`（下拉菜单） |
| `overlays/menu_bar.hpp` | **控件实现**：`detail::MenuBar` + `MenuEntry`（band 菜单、flyout、键盘/命中/动画） |
| `overlays/popover.hpp` | `Popover`（弹层基座 + `FocusBridge`） |
| `overlays/toast.hpp` | `Toast` |
| `overlays/tooltip.hpp` | `Tooltip` |

### 6.4 `components/data/` — 列表/表格/树/滚动/分栏等数据展示与容器件

| 文件 | 类/职责 |
|---|---|
| `data/alert.hpp` | `Alert` / `AlertPalette`（提示条） |
| `data/breadcrumb.hpp` | `Breadcrumb` + `Entry` |
| `data/card.hpp` | `Card` |
| `data/common.hpp` | 公共常量与工厂（`kControlHeight`/`MakeColor`/`NearlyEqual` 等），仅供组件内部使用 |
| `data/empty_state.hpp` | `EmptyState`（空态） |
| `data/expandable_note.hpp` | `ExpandableNote`（可展开说明卡） |
| `data/image_frame.hpp` | `ImageFrame`（图片容器 + 内部 ScrollBar） |
| `data/list_box.hpp` | `ListBox` + `ListRowView`（虚拟列表） |
| `data/pagination.hpp` | `Pagination` + `Item` |
| `data/scroll_area.hpp` | `ScrollArea`（视口 + 统一 ScrollBar + 预留带） |
| `data/scroll_bar.hpp` | **唯一** `ScrollBar`/`ScrollableContent`/`ScrollBarLane` 实现（R39/R40） |
| `data/scroll_lane.hpp` | `ScrollBarLane`（独立滚动条 Lane，R36） |
| `data/split_view.hpp` | `SplitView` 实现 + `PaneSpec`/`SplitViewMetrics`（R22/R34） |
| `data/split_view_facade.hpp` | `SplitView` facade 装配（options → 控件） |
| `data/table.hpp` | `Table` + `TableRowView`（虚拟表格、列宽拖拽） |
| `data/tabs.hpp` | `Tabs`（下划线过渡动画） |
| `data/text_layout_cache.hpp` | 文本排版缓存 + **`RenderStandardScrollbar`/`DrawRadixScrollbar` 唯一滚动条绘制基准**（R41/R42） |
| `data/tree_view.hpp` | `TreeView` + `TreeNode`/`RowPart`（可组合 Row，R25） |
| `data/tree_view_facade.hpp` | `TreeView` facade 装配 |
| `data/tree_view_impl.hpp` | TreeView 内部 `Snapshot`/展开动画实现 |
| `data/virtual_list.hpp` | `VirtualList`/`RowView`/Fenwick 前缀和（O(可见) 虚拟滚动，R21） |
| `data/virtual_list_view.hpp` | `VirtualScrollView` + `VirtualRowView`（虚拟列表视图） |

### 6.5 `components/text/` — 纯文本展示

| 文件 | 类/职责 |
|---|---|
| `text/text_block.hpp` | `TextBlock`（纯文本展示：文本 + `FontSpec` + 对齐） |

> 说明：只有 `text_block.hpp` 是「纯文本展示」的最小件；其余带布局/滚动/图片的展示件
> （`card`/`alert`/`expandable_note`/`image_frame` 等）依赖 data 层的容器与滚动条设施，
> 按「同类项」归 `components/data/`，避免 `text/` 反向依赖 `data/` 造成目录耦合。

## 7. 语义相近但不合并（已读代码确认）

| 文件 A | 文件 B | 为什么不合并 |
|---|---|---|
| `api/layout.hpp` | `core/layout.hpp` | A 是**公共布局门面**（`Column/Row/ScrollView/Overlay` + `Container` 树 + `WidgetFacade`，用户 `app.Root(ui::Column{...})` 直接写），B 是**内部布局契约**（`LayoutBase` 及 Stack/Alignment 策略实现）。A 依赖 B 的实现语义，但 B 不感知 facade 树；两者职责不同，分别归 `api/` 与 `core/`。 |
| `api/menu_bar.hpp` | `components/overlays/menu_bar.hpp` | A 是**公共门面** `ui::MenuBar`（`WidgetFacade`、`Property`/`OnXxx` 事件、`app.menus` 的 `Item` 类型别名），B 是**控件实现** `detail::MenuBar`（band 绘制、flyout、键盘/命中、动画）。A include B 并只做装配，职责不重叠。 |
| `data/split_view.hpp` | `data/split_view_facade.hpp` | 前者是控件实现（几何/拖拽/命中），后者是 facade 装配（options → 控件 + `WidgetFacade` 适配）。 |
| `data/tree_view.hpp` / `tree_view_impl.hpp` / `tree_view_facade.hpp` | 同左 | 公开数据模型（`TreeNode`/`RowPart`）/ 内部快照与展开动画 / facade 装配，三层职责分离。 |
| `core/layer.hpp` | `core/canvas_layer.hpp` | `Layer` 是通用 swapchain+DComp 层；`canvas_layer` 是 Canvas 专用的层宿主。 |

## 8. 合并记录（duplicate removal）

| 旧文件 | 处置 | 说明 |
|---|---|---|
| `components/combo_box.hpp` | **删除**，内容并入 `components/inputs/combobox.hpp`；`knob.hpp`、`src/scrollbar_controls_test.cpp` 的 include 已改到 `ui/components/inputs/combobox.hpp` | 两个类的**语义不同**，类不合并：`detail::Combobox`（Select 弹层 + TextInput 过滤，facade `ui::Combobox`）与 `detail::ComboBox`（带动画/自绘 chevron 的下拉框，facade `ui::ComboBox`）。它们各有独立 gallery 页与验收（page 6 与 page 24），合并类会改变控件行为，违反「不改行为」；因此只把**重复的同类文件**收口为一份，保留两个类。 |

**未合并的疑点已排除**：没有其它同名类/复制变体（`git grep -n "class ScrollBar"` 仍只有 1 处）。

## 9. 新增文件流程

1. 先确定归属目录（对照 §1 职责表）；
2. 在本文档对应小节加一行「文件 → 职责」；
3. 文件内 include 写全路径 `ui/<dir>/<file>.hpp`；
4. 提交前跑 §10 的验收命令。

## 10. 验收命令

```powershell
# 1) 顶层与 components 根下不得有裸文件
(Get-ChildItem include/ui -File).Count              # 期望 0
(Get-ChildItem include/ui/components -File).Count   # 期望 0

# 2) 不得残留旧 include 路径（源码范围）
git grep -n '#include "ui/[a-z_]*\.hpp"' -- include src examples   # 期望空
git grep -n '#include "ui/components/[a-z_]*\.hpp"' -- include src examples  # 期望空

# 3) 树与文档一致
git ls-files include/ui
```