# Gallery 左栏导航（R45）

9 个分类 / 54 个细分控件。分类行点击**只展开折叠**，细分行点击**才切右页**。

| # | 分类 | 细分控件 |
|---|------|----------|
| 1 | 基础 / 反馈 | Button, ToggleButton, ImageButton, CaptionButton, Badge, Avatar, ProgressBar, Spinner, Label, Kbd, Skeleton, Alert, Toast, Tooltip, Empty |
| 2 | 选择 / 表单 | Checkbox, RadioButton, SwitchToggle, Slider, Knob, ColorPicker, Input, Textarea, Select, Combobox, Field |
| 3 | 文本 | TextBlock, TextInput |
| 4 | 容器 / 布局 | Card, ExpandableNote, ScrollArea, ScrollBar, SplitView, Separator |
| 5 | 列表 / 表格 | ListBox, Table, TreeView, VirtualListView, ChipStrip |
| 6 | 选择器 / 日期 | DatePicker, SpinButton, Calendar |
| 7 | 导航 | Tabs, MenuBar, Pagination, Breadcrumb |
| 8 | 媒体 | ImageFrame, Canvas |
| 9 | 弹层 | Popover, Dialog, AlertDialog, DropdownMenu, ContextMenu, Command |

## 行为
- 左栏 = `ui::TreeView`（R25 Row：图标 + 文本），统一 `ScrollBar`（8DIP 预留，R36 Lane）。
- 分类节点点击 → 展开/折叠（150–250ms 高度动画）；**不**改右页。
- 叶子节点点击 → 右侧渲染该控件页；左栏叶子高亮 `accent`。
- 状态持久化：`HKCU\Software\FusionWindow\Gallery`：`expandedCategories`、`selectedPage`。
- 每页 = 标题 + 一句描述 + 右上 ghost 主题按钮（32×32）+ 控件演示区（真实控件 + 一行页内说明）。

## 页面实现状态（54/54 真实控件，`planned=0`）

| 分类 | 页 | 用的真实控件 |
|------|----|--------------|
| 基础 / 反馈 | button | `ui::Button` ×2 |
| | toggle-button | `ui::ToggleButton` ×2 |
| | image-button | `ui::ImageButton` ×2 |
| | caption-button | `ui::detail::CaptionButtonWidget`（min/max/close，`hwnd=nullptr` 仅演示外观） |
| | badge | `ui::Badge` ×3 |
| | avatar | `ui::Avatar` ×2 |
| | progress-bar | `ui::ProgressBar`（动态 0–100% + 静态 42% / 90%） |
| | spinner | `ui::Spinner` |
| | label | `ui::Label` ×2 |
| | kbd | `ui::Kbd` ×4（Ctrl/Shift/K/Esc） |
| | skeleton | `ui::Skeleton` ×3 |
| | alert | `ui::Alert` ×4（Info/Success/Warning/Destructive） |
| | toast | `ui::Toast` |
| | tooltip | `ui::Tooltip` |
| | empty | `ui::Empty`（EmptyState） |
| 选择 / 表单 | checkbox / radio-button / switch-toggle / slider / knob | 对应 facade（复选/单选组/开关/滑块/旋钮） |
| | color-picker | `ui::ColorPicker`（SV + 色相 + alpha + hex + 最近色） |
| | input | `ui::Input` ×2（正常 + error） |
| | textarea | `ui::Textarea` |
| | select | `ui::Select`（Popup lane 候选列表，5 项） |
| | combobox | `ui::Combobox`（可输入过滤，5 项） |
| | field | `ui::Label` + `ui::Input` + description/error 行（Field 是纯组合，无独立绘制） |
| 文本 | text-block | `ui::TextBlock` ×3（正文/粗体/斜体） |
| | text-input | `ui::TextInput` ×2（单行 + 多行） |
| 容器 / 布局 | card | `ui::Card`（五槽位） |
| | expandable-note | `ui::ExpandableNote` |
| | scroll-area | `ui::ScrollArea`（contentHeight=720 演示溢出） |
| | scroll-bar | `ui::ScrollBar`（竖 + 横） |
| | split-view | `ui::detail::SplitViewHandleFacade`（真实 8DIP 分隔条 + 拖拽宿主）+ 两个 Pane |
| | separator | `ui::Separator` ×3 |
| 列表 / 表格 | list-box / table / chip-strip | 对应 facade（均接统一 ScrollBar） |
| | tree-view | `ui::TreeView`（11110 节点 / 三态复选 / 全键盘） |
| | virtual-list-view | `ui::VirtualScrollView`（10k / 1M 行切换） |
| 选择器 / 日期 | date-picker | `ui::DatePicker`（日历弹层 + min/max） |
| | spin-button | `ui::SpinButton`（0..100 / step 1 / decimals 0） |
| | calendar | `fusion::ui::detail::Calendar`（真实日历控件，6×7 网格） |
| 导航 | tabs / pagination / breadcrumb | 对应 facade |
| | menu-bar | `ui::MenuBar`（文件/编辑/视图，含子菜单与快捷键） |
| 媒体 | image-frame | `ui::ImageFrame` |
| | canvas | `ui::Canvas`（`CanvasRenderingContext2D`：网格 / 带状渐变 / translate+rotate / globalAlpha / clip / lighter）；默认静态一帧，`Play` 才持续重绘 |
| 弹层 | popover | `ui::Popover`（follow 触发按钮） |
| | dialog | `ui::Dialog` |
| | alert-dialog | `ui::AlertDialog`（destructive） |
| | dropdown-menu | `ui::DropdownMenu`（含子菜单） |
| | context-menu | `ui::ContextMenu`（指针处打开） |
| | command | `ui::Command`（命令面板 + 过滤 + 虚拟列表） |

**弹层落点**：gallery 场景没有 `ui::App` 容器，`facade.popupLane` 没有落点；
这 6 个弹层页面由 `catalog::CatalogDeps::addPopup` 交给场景，放进真实的
`SceneGraph::Lane::Popup`（诊断浮层之后绘制、不被卡片裁剪）。触发按钮仍在页内，
是真实控件；切页时自动 `Close()`。

**Badge 口径**：`Planned` 已全部清零（54 个控件都有实现），左栏 Badge 只剩
`New`（TreeView / VirtualListView）与 `Updated`（Badge / Tabs）两种。因此验收断言
**不是**把阈值调低，而是：`badgeKinds` 必须等于 catalog 里实际出现过的全部 Badge
种类（逐条统计、漏一种即失败）且 ≥2，同时 `planned=0`。当前实际值
`gallery_nav ... badge=2`（原 R45 行的 `badge=3` 建立在 `Planned` 占位上）。

**已知限制**：`Field` 与 `SplitView` 在库里是「容器组合 / App 容器」形态，
gallery 页面没有 App 容器；页面用它们真实的组成部分（Label+Input+error 行、
真实 `SplitViewHandle` + 两个 Pane）演示，不是占位页。
`CaptionButton` 需要真实 HWND 才能执行窗口动作，页面用 `hwnd=nullptr` 只演示外观。
`MenuBar` 页面用 facade 新增的 `persistent=true` **常显**标签（默认 false 仍是 frameless
"指针在带内才显示"的行为）；hover 展开 / Enter / Esc 键盘路径完全不变。
`Tooltip` 需要 hover 400ms 才出气泡。
`Calendar` 是内联控件，页面按正常流式布局紧接在描述之后（不再套选择器舞台）。
`ColorPicker` 页面进入时自动 `Open()`（离开自动 `Close()`），所以 SV 面板/色相/alpha/hex
在页面上直接可见；`Select` / `Combobox` / `DatePicker` 的弹层点触发器打开。
主题 DropdownMenu 的条目规格已与 `ui::Select` 候选行同源：h32、左右 padding 8、
hover/键盘高亮 `accent`、圆角 4、选中右侧 check（`primary`）、面板圆角 8 + R47 阴影。

**Canvas（54 号叶子）**：真实 `ui::Canvas`（`CanvasRenderingContext2D`）；演示网格、
translate/rotate 旋转矩形+圆、`globalAlpha` 叠加、`clip()` 条纹区、
`globalCompositeOperation=lighter`。`ui::Canvas` 目前没有 `createLinearGradient`
对象 API，渐变用 48 段 `fillRect` 做等价带状填充（颜色仍全部来自 tokens）。
页面**默认静态一帧**（满足 R48）；`Play` 时由 `CanvasDemoDriver` 每帧重画旋转角
（允许的动画例外），`Pause` 后不再要帧、保留最后一帧。`FUSION_GALLERY_IDLE_PAGE=canvas`
可让静止探针停在 Canvas 页复验 `drawDelta=0`。

## 验收
`artifacts/selftest/gallery_nav.txt` 一行：
`gallery_nav categories=9 leaves=54 expandAnim=1 categoryNoSwitch=1 leafSwitch=54/54 persist=1 scrollbar=1 pass=1`

`artifacts/selftest/gallery_pages.txt` 一行：
`gallery_pages total=54 real=54 planned=0 pass=1`

截图：`artifacts/gallery/pages53/page_*.png`（9 个分类至少各一张）。