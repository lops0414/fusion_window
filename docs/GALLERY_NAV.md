# Gallery 左栏导航（R45）

9 个分类 / 53 个细分控件。分类行点击**只展开折叠**，细分行点击**才切右页**。

| # | 分类 | 细分控件 |
|---|------|----------|
| 1 | 基础 / 反馈 | Button, ToggleButton, ImageButton, CaptionButton, Badge, Avatar, ProgressBar, Spinner, Label, Kbd, Skeleton, Alert, Toast, Tooltip, Empty |
| 2 | 选择 / 表单 | Checkbox, RadioButton, SwitchToggle, Slider, Knob, ColorPicker, Input, Textarea, Select, Combobox, Field |
| 3 | 文本 | TextBlock, TextInput |
| 4 | 容器 / 布局 | Card, ExpandableNote, ScrollArea, ScrollBar, SplitView, Separator |
| 5 | 列表 / 表格 | ListBox, Table, TreeView, VirtualListView, ChipStrip |
| 6 | 选择器 / 日期 | DatePicker, SpinButton, Calendar |
| 7 | 导航 | Tabs, MenuBar, Pagination, Breadcrumb |
| 8 | 媒体 | ImageFrame |
| 9 | 弹层 | Popover, Dialog, AlertDialog, DropdownMenu, ContextMenu, Command |

## 行为
- 左栏 = `ui::TreeView`（R25 Row：图标 + 文本），统一 `ScrollBar`（8DIP 预留，R36 Lane）。
- 分类节点点击 → 展开/折叠（150–250ms 高度动画）；**不**改右页。
- 叶子节点点击 → 右侧渲染该控件页；左栏叶子高亮 `accent`。
- 状态持久化：`HKCU\Software\FusionWindow\Gallery`：`expandedCategories`、`selectedPage`。
- 未实现的控件页渲染统一 `planned` 占位（标题 + "planned" Badge），条目仍存在。

## 验收
`artifacts/selftest/gallery_nav.txt` 一行：
`gallery_nav categories=9 leaves=53 expandAnim=1 categoryNoSwitch=1 leafSwitch=1 persist=1 scrollbar=1 pass=1`