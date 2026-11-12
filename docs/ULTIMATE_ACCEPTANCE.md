# 终极验收目标（只有三个）

> 规则 **R30**。终极验收目标 = **三个产品级程序**，用真实场景把控件与框架能力逼到极限。
> 除这三个之外的窗口（demo、gallery、canvas、target range、lifecycle 等）都是**回归/特性测试**，
> 不是终极目标。任何控件/框架能力改动后，三个终极目标必须重跑并给证据。

| 编号 | 终极目标 | 一句话 | 状态 |
| --- | --- | --- | --- |
| **U1** | **Markdown 编辑器** | 文本/富文本/滚动/IME 的极限 | ⬜ |
| **U2** | **空当接龙 FreeCell** | 拖拽/布局/动画/规则的极限 | ⬜ |
| **U3** | **注册表编辑器 regedit** | 真实数据 + TreeView/Table/SplitView 的极限 | ⬜ |

---

## U1 — Markdown 编辑器（`ui_markdown`）

**验证的控件**
- `TextInput` 多行（R5：唯一副本、自顶向下排版、`maxScrollY`、光标锚点）、`TextBlock` 富文本 run
  （R16：`FontSpec`/weight/size/color/link）、`SplitView`（R22：编辑|预览分栏）、`ScrollArea` +
  统一 `ScrollBar`（R24）、`Toolbar`/`Button`/`Menu`、`Badge`（字数/行号）、`Toast`（保存提示）。
- 虚拟化：长文档（1MB / 5 万行）按 R21 行窗口渲染，内存 O(可见)。

**验证的 UI 特性/能力**
- 实时 Markdown 解析 → 预览（标题/粗斜体/列表/引用/代码块/表格/链接/图片占位）；
- 编辑区与预览区滚动同步（比例）、光标所在行高亮；
- IME/TSF 中文输入（组合串、候选窗、光标跟随）；
- 撤销/重做（≥1000 步）、查找替换、快捷键（Ctrl+B/I/K、Tab 缩进、Enter 续列表）；
- 主题切换（R19）下编辑/预览/代码块颜色正确、裁剪不越界（R27）；
- 动效（R23）：弹层/查找条/Toast 过渡。

**硬指标（验收）**
1. 输入延迟 p50 ≤8ms、max ≤30ms（10 万字符文档）；`torture_input.ps1` 12 阶段全绿；
2. 1MB 文档滚动 `p50≤17.5 / p99≤20 / over=0`；光标 `caretVis=1`；
3. 预览与编辑滚动同步误差 ≤2px；光标行高亮跟随 ≤1 帧；
4. 撤销 1000 步后内容与逐步记录一致；查找替换 1 万次不卡；
5. 保存/导出 `.md` roundtrip 字节一致；关窗 <2s；双配置 exit=0；无泄漏。

**证据**：`artifacts/selftest/markdown_accept.txt`、1MB 文档性能 trace、输入延迟直方图、截图/录屏。

---

## U2 — 空当接龙 FreeCell（`ui_freecell`）

**验证的控件**
- 拖拽（第 8 步）：`CapturePointer`/4DIP 阈值/多指针独立/拖动中动画跟手（R15）/销毁 `cancelled`；
- 布局：`Column`/`Row`/`Overlay`/绝对定位、z 顺序、跨列命中；
- 动画（R23/R26）：发牌、移动、翻牌、自动上基座、胜利动画；`AnimateSlot`/`animate` 反向与中断；
- `Menu`/`Button`/`Toast`（提示）、`Dialog`（新游戏/统计）、主题（R19）、统一 `ScrollBar`（R24，若需要）。

**验证的 UI 特性/能力**
- 52 张牌面渲染（圆角/花色/背面纹理/选中高亮）、8 列牌堆 + 4 自由单元 + 4 基座；
- 拖拽多张牌（合法序列）、无效移动回弹（≤200ms）、双击自动上基座、单击选中+点击目标移动；
- 规则与 Windows FreeCell 一致：列移动序列、自由单元容量、基座 A→K、发牌局号可复现（#1 等）；
- 撤销/重做（≥100 步）、新游戏/重开、统计（局数/胜率）、自动完成（全部可上基座时）；
- 键盘：Tab 选牌堆、方向键、Space 拾取/放下、U 撤销、N 新游戏；
- 动画流畅度：发牌 52 张 60Hz、拖拽跟手、胜利动画。

**硬指标（验收）**
1. 发牌 52 张动画 `p99≤18ms`、`drop=0`、`over=0`；拖拽跟手（delta 误差 ≤1px）；
2. 无效移动回弹 ≤200ms；双击自动上基座 ≤120ms；
3. 撤销 100 步状态完全一致（牌面/基座/自由单元逐张比对）；
4. 规则对拍：用同一局号与 Windows FreeCell 走同一组 30 步，终局布局逐张一致；
5. 键盘全路径可用；关窗 <2s；双配置 exit=0；无泄漏。

**证据**：`artifacts/selftest/freecell_accept.txt`、规则对拍表、发牌/拖拽/胜利录屏。

---

## U3 — 注册表编辑器（`ui_regedit`，细则见 `docs/REGEDIT_ACCEPTANCE.md` / R29）

**验证的控件**
- `TreeView`（懒加载/每节点展开动画/10 层缩进/可组合 Row：图标+键名+值数 Badge/键盘/命中）；
- `Table`（名称/类型/数据三列、列宽可拖、行高 28、格式化、多选删除、行/列命中）；
- `SplitView`（R22：左树右表、最小 160DIP、双击复位、比例持久化）；
- 统一 `ScrollBar`（R24：树/表各自、thumb 公式、拖动/滚轮同步、淡入出、overlay 不挡点击）；
- `Dialog`/`Input`/`ComboBox`（编辑值、新建项/值）、`Popover`/`ContextMenu`/`Menu`、
  `Badge`（类型/只读）、`Toast`/状态栏、主题（R19/R27）、虚拟化（R21）。

**验证的 UI 特性/能力**
- **真实注册表**（Win32 API，禁 mock）：五根键、32/64 位视图、懒加载、增量枚举；
- 地址栏跳转、新建项/值、F2 改名、Delete 删除（子项确认）、双击编辑（字符串/DWORD 10/16 进制/
  二进制 hex/MULTI_SZ）、F5 刷新保留选中、Ctrl+F/F3 搜索、收藏夹、`.reg` 导入导出、只读模式。

**硬指标（验收）**
1. 与 `reg.exe query /s` 对拍：`HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion` +
   `HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer` 子键/值/类型/数据 **0 差异**（给 N/M）；
2. 万级 `HKLM\SOFTWARE\Classes` 展开 `p50≤17.5/p99≤20/drop<1%/over=0`；
3. 沙箱闭环（新建→改名→改值→删除）每步 `reg.exe query` 验证真实落盘；
4. 导出→删除→导入 roundtrip 0 差异；只读键写入明确报错不崩；
5. 并发 F5/展开/切根键/边枚举边关窗不崩、关窗 <2s；双配置 exit=0、无泄漏。

**证据**：`artifacts/selftest/regedit_parity.txt`、截图、10s 录屏。

---

## 非终极目标（回归/特性测试，不计入三个）

| 程序 | 作用 |
| --- | --- |
| `ui_gallery`（19 页 + shadcn parity 27 页） | 控件总览与 1:1 视觉回归（R18/R20） |
| `fusion_window`（demo） | 窗口/标题带/菜单/TSF/主题回归（R7/R13/R14） |
| `ui_canvas_test` | Canvas 1:1 与 Layer/交换链（R9） |
| `ui_target_range` | 动画 API 实战（R23/R26/R15） |
| `ui_lifecycle_test` | 动画容量与动态增删（R26/R4） |
| `ui_step8_test` / `ui_font_test` / `ui_theme_window_test` / `ui_hitindex_accept_test` 等 | 单能力回归 |

**通过顺序**：U1 Markdown → U2 FreeCell → U3 regedit（U3 也依赖控件全部收口）；
每个目标验收时逐条对照本文件的"验证控件 / UI 特性 / 硬指标"，缺一项即不通过。