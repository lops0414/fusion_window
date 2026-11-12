# shadcn 控件覆盖对照表（现状 / 缺口 / 优先级）

> 对应规则 **R17**。本表是"库完整性"的唯一清单：每次新增控件要更新本表 + `ui_gallery` 页数 + `docs/API_DESIGN.md`。
> 状态：✅ 已有 facade｜🟡 部分（缺关键能力）｜❌ 缺失。
> 优先级：**P0** 基础必备（本轮）｜**P1** 组合/数据类｜**P2** 业务/高级。

## 1. 总览

| 状态 | 数量 |
| --- | --- |
| ✅ 已有 | 22 |
| 🟡 部分 | 8 |
| ❌ 缺失 | 36+ |

## 2. 逐项对照

| shadcn | 现状 | 本项目对应 | 达标要求（缺什么） | 优先级 |
| --- | --- | --- | --- | --- |
| Accordion | 🟡 | `ExpandableNote` | 多项互斥/允许多开、箭头动画、键盘 Home/End | P1 |
| Alert | ❌ | — | info/success/warning/destructive 四变体 + 图标 + 关闭按钮 + 进入动画 | P0 |
| Alert Dialog | ❌ | — | 模态遮罩、焦点陷阱、Esc/点遮罩关闭、危险操作按钮 | P0 |
| Aspect Ratio | ❌ | — | 容器按比例约束子项（`ratio` 属性），resize 保持 | P1 |
| Attachment | ❌ | — | 附件卡片（文件名/大小/进度/移除），拖入支持 | P2 |
| Avatar | ✅ | `Avatar` | 已有；补 fallback 首字母与在线点 | — |
| Badge | ✅ | `Badge` | 已有；补 dot 变体 | — |
| Breadcrumb | ❌ | — | 层级路径 + 折叠省略 + 分隔符 + 键盘 | P0 |
| Bubble | ❌ | — | 聊天气泡（左右/尾巴/时间戳） | P2 |
| Button | ✅ | `Button` | 已有 | — |
| Button Group | ❌ | — | 相邻按钮合并圆角/分隔线、单选/多选模式 | P1 |
| Calendar | ❌ | — | 月视图/周起始/min-max/键盘（DatePicker 复用） | P1 |
| Card | 🟡 | `ImageFrame`/手写面板 | 完整 Card（Header/Title/Description/Content/Footer 槽位 + hover 阴影过渡） | P0 |
| Carousel | ❌ | — | 横向分页、拖拽切换、循环、指示点、自动播放 | P2 |
| Chart | ❌ | — | 折线/柱状/面积 + 轴/网格/tooltip/图例（可用 Canvas） | P2 |
| Checkbox | ✅ | `Checkbox` | 已有；补 indeterminate 三态 | — |
| Code Block | ❌ | — | 等宽字体 + 行号 + 复制按钮 + 轻量高亮 | P2 |
| Collapsible | 🟡 | `ExpandableNote` | 纯折叠容器（无标题装饰）+ 高度动画 | P0 |
| Combobox | 🟡 | `ComboBox` | 可搜索/过滤、远程建议、键盘导航、空态 | P0 |
| Command | ❌ | — | 命令面板（搜索 + 分组 + 快捷键 + 键盘上下/Enter） | P0 |
| Context Menu | ❌ | `MenuBar` 弹层可复用 | 右键定位、子菜单、禁用项、Esc/点外关闭 | P0 |
| Data Table | 🟡 | `Table` | 排序/过滤/分页/列宽拖动/行选择/虚拟化 | P1 |
| Date Picker | ❌ | R17 已立项 | 见 R17.4 | P0 |
| Dialog | ❌ | — | 模态 + 非模态、焦点陷阱、Esc/遮罩、进入/退出动画 | P0 |
| Direction | ❌ | — | RTL/LTR 基础设施（布局镜像、`direction` 属性） | P2 |
| Drawer | ❌ | — | 侧滑面板（上/下/左/右）+ 遮罩 + 拖拽关闭 | P1 |
| Dropdown Menu | ❌ | `MenuBar` 弹层可复用 | 锚点定位、子菜单、勾选项、快捷键列、禁用项 | P0 |
| Empty | ❌ | — | 空态：图标/标题/描述/操作按钮 | P0 |
| Field | ❌ | — | 表单字段组合（Label + 控件 + Description + Error + 必填标记） | P0 |
| Hover Card | ❌ | — | 悬停 300ms 显示富卡片、延迟关闭、Esc | P1 |
| Input | 🟡 | `TextInput` | 单行完整（前缀/后缀图标、清除按钮、错误态） | P0 |
| Input Group | ❌ | — | 前后缀/按钮组合输入、聚焦合并描边 | P1 |
| Input OTP | ❌ | — | 分格输入、自动跳格、粘贴分发、退格回退 | P1 |
| Item | ❌ | — | 通用列表项容器（媒体/标题/描述/操作） | P1 |
| Kbd | ❌ | — | 快捷键键帽（组合键拆分、等宽字体、主题色） | P0 |
| Label | ❌ | — | 与控件 `for` 关联、必填星号、禁用态 | P0 |
| Marker | ❌ | — | 时间线/步骤标记（点 + 连接线 + 状态） | P2 |
| Menubar | 🟡 | `MenuBar` | 已有菜单带；补标准 Menubar 组件形态（非窗口标题栏） | P1 |
| Message | ❌ | — | 消息条（头像/内容/时间/状态） | P2 |
| Message Scroller | ❌ | — | 消息列表自动滚底、加载更多、时间分组 | P2 |
| Native Select | 🟡 | `ComboBox` | 非搜索下拉（轻量）与原生一致性 | P1 |
| Navigation Menu | ❌ | — | 顶部导航 + 下拉面板 + 键盘 | P1 |
| Pagination | ❌ | — | 页码/上一页/下一页/省略号/每页条数 | P0 |
| Popover | ❌ | 宿主有 popup lane | 公开 Popover facade（锚点、点外关闭、Esc、动画） | P0 |
| Progress | ✅ | `ProgressBar` | 已有 | — |
| Questionnaire | ❌ | — | 多题问卷（单选/多选/填空/进度/提交） | P2 |
| Radio Group | 🟡 | `RadioButton` | 组容器 + 键盘方向键切换 + roving tabindex | P1 |
| Resizable | ❌ | — | 分栏拖拽（左右/上下）、最小尺寸、双击复位 | P1 |
| Scroll Area | ✅ | `ScrollArea` | 已有 | — |
| Select | 🟡 | `ComboBox` | 标准下拉（分组、禁用项、多选） | P0 |
| Separator | ✅ | `Separator` | 已有 | — |
| Sheet | ❌ | — | 从边缘滑出的面板（与 Drawer 二选一实现，API 分开） | P1 |
| Sidebar | ❌ | — | 可折叠侧边栏 + 分组 + 选中态 + 快捷键 | P1 |
| Skeleton | ❌ | — | 骨架屏 + shimmer 动画（守 R7 同 alpha） | P0 |
| Slider | ✅ | `Slider` | 已有；补双滑块（range） | — |
| Spinner | ✅ | `Spinner` | 已有（加载圈） | — |
| Switch | ✅ | `SwitchToggle` | 已有 | — |
| Table | ✅ | `Table` | 已有基础版；Data Table 另列 | — |
| Tabs | ✅ | `Tabs` | 已有 | — |
| Textarea | 🟡 | `TextInput` | 多行 facade + 自动高度 + 字数统计 | P0 |
| Toast | ❌ | — | 堆叠、自动消失、操作按钮、位置、动画 | P0 |
| Toggle | ✅ | `ToggleButton` | 已有 | — |
| Toggle Group | ❌ | `ChipStrip` 部分 | 单选/多选组 + 键盘 roving | P1 |
| Tooltip | ❌ | — | 延迟显示、方向、跟随禁用控件、Esc | P0 |
| Trace | ❌ | — | 调用链/轨迹可视化（时间轴 + 缩进 + 状态色） | P2 |
| Typography | 🟡 | `TextBlock` | H1–H4/正文/说明/代码 语义化样式 + 字号阶梯 | P0 |

## 3. 本轮（P0）交付顺序

1. **基础原语**：Label、Kbd、Skeleton、Empty、Alert、Toast、Tooltip、Card、Pagination、Breadcrumb；
2. **弹层体系**：Popover（公开 facade）→ Dialog → Alert Dialog → Dropdown Menu → Context Menu → Command；
3. **输入体系**：Input（前缀/后缀/清除/错误）、Textarea（自动高度）、Select（标准）、Combobox（搜索）、Field；
4. **R17 四件**：TreeView、SpinButton、DatePicker（复用 Calendar）、ColorPicker；
5. **Typographie**：Typography 语义化样式。

## 4. 验收通用口径（所有新增控件）

- facade + `Property` 状态；键盘全路径；焦点环可见；禁用态；
- 动画 90–180ms、守 R7 同 alpha；命中走 `HitTest/LocalPoint`（R15）；弹层走 `Popup` lane；
- 真实窗口截图 + 数值 trace（动画/键盘/命中）；`over=0`、关窗 <2s、双配置 exit=0；
- `ui_gallery` 加页（`pages` 计数更新），本表状态更新为 ✅，并在 `docs/API_DESIGN.md` 控件目录登记。

## 5. 明确不做（本轮）

- Chart / Carousel / Questionnaire / Message Scroller / Bubble / Trace / Attachment / Marker / Direction（RTL）——
  标记 P2，等基础控件稳定后再评估；**不允许**在没有本表登记的情况下"顺手加"。