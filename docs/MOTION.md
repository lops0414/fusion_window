# 动效规范（Motion）—— 所有控件必须有过渡与动画

> 规则 **R23**。适用：**所有新增控件**（P0/P1/P2）、以及原有控件的补齐。
> 核心：**状态变化不得瞬变**；动画只改视觉（颜色/透明度/位移/缩放），不改布局（除非明确是布局动画）；
> 支持 `reduced-motion`；可用 `trace` 证明。

## 1. 动效 token（唯一来源，勿散落硬编码）

| token | 值 | 用途 |
| --- | --- | --- |
| `motionHover` | 100ms `EaseOut` | hover 背景/边框/文字色 |
| `motionPress` | 70ms `EaseOut` | 按下反馈（缩放 0.98 / 背景加深） |
| `motionFocus` | 90ms `EaseOut` | 焦点环淡入 |
| `motionFast` | 120ms `EaseInOut` | 复选框勾、开关 thumb、tab 指示条 |
| `motionBase` | 160ms `EaseInOut` | 展开/收起、滑块 thumb、菜单项高亮 |
| `motionPopover` | 160ms `EaseOut` | 弹层/气泡进入（100% 缩放 0.98→1 + 透明 0→1） |
| `motionExit` | 120ms `EaseIn` | 弹层/Toast 退出 |
| `motionPage` | 220ms `EaseInOut` | 页面/面板切换、抽屉 |
| `motionShimmer` | 1200ms `Linear` 无限 | 骨架屏 |

- 所有动画走 `AnimateSlot` / `transition` / `ui::animate`（UIAnimation 后端），**禁止 `std::this_thread` 或每帧手写插值**；
- 颜色变化必须**背景/边框/文字/图标同一个 alpha/同一进度**（R7）。

## 2. 每个控件的必备动效矩阵

| 控件 | 必备动效 |
| --- | --- |
| Button | hover 背景、press 缩放 0.98、focus ring 淡入、loading spinner 旋转 |
| Input / Textarea | focus 边框+ring、error 抖动（3 次 ±2px）、clear 按钮淡入 |
| Checkbox | 勾选路径 120ms 画出、背景色过渡 |
| Radio | 圆点缩放 0.6→1、外环过渡 |
| Switch | thumb 位移 150ms `EaseInOut`、track 颜色过渡 |
| Slider | thumb hover 放大 1.15、拖动跟手（无延迟）、值和刻度过渡 |
| Select / Combobox | 展开 160ms（缩放+透明）、选项 hover、选中打勾 |
| Dialog | 遮罩淡入 180ms、卡片 0.96→1 + 透明、退出 120ms |
| Alert Dialog | 同上 + 危险按钮 press |
| Popover / Dropdown / Context Menu | 160ms 进入、120ms 退出、子菜单 100ms |
| Toast | 进入 180ms（上移 8px+透明）、退出 140ms、堆叠重排 200ms |
| Tooltip | 延迟 300ms 显示、120ms 淡入、离开 80ms 淡出 |
| Tabs | 指示条滑动 180ms、面板淡入 150ms |
| Accordion / Collapsible | 高度 160–200ms、箭头旋转 180ms |
| TreeView | 展开/收起 150–200ms、选中行高亮 120ms、拖放指示线淡入 |
| Table | 行 hover 100ms、排序图标旋转 150ms、行展开 180ms |
| Pagination | 页码切换 120ms 背景、禁用态 |
| Breadcrumb | hover 下划线/颜色 100ms |
| Progress | 值变化平滑填充（200ms）、不确定态 1.4s 循环 |
| Skeleton | shimmer 1.2s 无限，`reduced-motion` 时静态灰块 |
| Badge / Kbd / Label | 仅颜色/透明过渡 90ms（hover 时） |
| SplitView 分隔条 | hover 线 2px 90ms、拖动实时、双击复位 200ms |
| DatePicker / ColorPicker | 弹层 160ms、日历月份切换 150ms、色相滑块跟手 |
| Toast/Command/Drawer/Sheet/Sidebar | 进入/退出按面板类 160–220ms |
| 任何列表行 | hover 100ms、选中 120ms、删除 120ms 淡出 |

## 3. 硬性规则

1. **禁止瞬变**：任何 hover/press/focus/展开/弹层/选中/错误状态都必须有过渡；
   唯一允许"瞬时"的是 `reduced-motion` 开启时（直接跳终值）。
2. **中断与反向**：动画进行中状态反转时，必须**从当前进度反向**（`AnimateSlot` 语义），不许跳回起点。
3. **布局 vs 视觉**：hover/press/focus 只改视觉（不变布局）；展开/收起属于布局动画，必须走 R21 的行区间/高度模型，且 `over=0`。
4. **命中同步**：动画改变几何时命中必须同帧跟随（R15）；纯颜色动画不重建命中索引。
5. **性能**：单个控件动画每帧 ≤0.05ms；同屏 100 个动画控件 `over=0`（R1）。
6. **可关闭**：全局 `reduced-motion`（R19 可放 `App` 设置）→ 所有过渡立即生效、无中间帧。
7. **可观测**：新增控件必须在 `artifacts/selftest/motion_<control>.txt` 给 trace：
   `motion=<control> property=opacity from=0 to=1 samples=5 span=98ms reduced=0 pass=1`。

## 4. 验收（每个新增控件）

- 动画 trace：≥3 个中间值、时长在 token ±20% 内、终值精确；
- 反向：hover 进入中途移出，值从当前进度回落（不跳 0）；
- `reduced-motion`：中间值 0、直接终值；
- 命中：几何动画 50% 时点新位置命中（R15），纯视觉动画命中不变；
- 性能：该控件动画 100 个同时跑 `over=0`；
- 双配置 exit=0、关窗 <2s。

## 5. 实施顺序

1. `ui::MotionTokens`（值类型）+ `App` 全局 `reducedMotion` 开关；
2. 新控件（TreeView/SpinButton/DatePicker/ColorPicker/SplitView…）**实现时同步接入**，不做事后补；
3. 原有 22 个控件按上表逐项补齐，每补一个控件更新 `artifacts/selftest/motion_<control>.txt`；
4. `ui_gallery` 增加 "Motion" 页，集中展示 hover/press/focus/展开/弹层五类动画。