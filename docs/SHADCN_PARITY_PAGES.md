# shadcn 设计稿 1:1 对齐 —— PDF 页面清单与校验流程

> 规则 **R20**（配合 R18/R19）。规范源：`docs/shadcn ui/pdf/*.pdf`（由 `.fig` 导出，LibreOffice Kit 渲染）。
> **PDF 是 1:1 的像素基准**；`.fig` 只作补充（`canvas.fig` 为二进制，不作解析依赖）。

## 1. PDF 概况

- 主文件：`docs/shadcn ui/pdf/@shadcn_ui - Design System (Community).pdf`，**27 页**；
- 页面逻辑尺寸 `1056×736 @96dpi`（渲染 144dpi → `1584×1104`）；
- 每页结构固定：**组件名（大标题）+ 一句描述 + 右上 `View docs` 按钮 + 分隔线 + 演示区**；
  演示区是该组件的标准示例（尺寸/颜色/圆角/间距以它为准）。

## 2. 页面清单（顺序 = 页码）

| 页 | 组件 | 本项目对应 | 目标 |
| --- | --- | --- | --- |
| 1 | Accordion | `ExpandableNote` 扩展 | 互斥/多开、箭头、分隔线、180ms |
| 2 | Alert Dialog | 新增 | 遮罩 + 卡片 + Cancel/Continue 按钮 |
| 3 | Aspect Ratio | 新增 | 16:9 容器 + 子图裁剪 |
| 4 | Avatar | `Avatar` | 圆形头像 + fallback |
| 5 | Badge | `Badge` | pill + 变体 |
| 6 | Button | `Button` | default 变体（黑底白字） |
| 7 | Checkbox | `Checkbox` | 勾选 + 行内 label |
| 8 | Collapsible | `ExpandableNote` | 展开内容 + 图标 |
| 9 | Command | 新增 | 搜索框 + 分组 + 快捷键列 |
| 10 | Context Menu | 新增（复用菜单弹层） | 二级菜单 + 快捷键 |
| 11 | Dialog | 新增 | 表单 + Save changes |
| 12 | Dropdown Menu | 新增 | 分组 + 勾选 + 禁用 + 快捷键 |
| 13 | Hover Card | 新增 | 头像 + 标题 + 描述卡片 |
| 14 | Input | `TextInput` | Email 输入 + 右侧按钮 |
| 15 | Label | 新增 | "Accept terms and condition" |
| 16 | Menubar | `MenuBar`（标准形态） | File/Edit/View 横排 |
| 17 | Navigation Menu | 新增 | 下拉面板 + 三列内容 |
| 18 | Popover | 新增 | Dimensions 面板 |
| 19 | Progress | `ProgressBar` | 60% 进度条 |
| 20 | Radio Group | `RadioButton` | 三项单选 |
| 21 | Scroll Area | `ScrollArea` | 标签列表（垂直滚动） |
| 22 | Select | `ComboBox` | 水果/蔬菜分组列表 |
| 23 | Separator | `Separator` | 横线 + 链接行 |
| 24 | Slider | `Slider` | 单滑块 50% |
| 25 | Switch | `SwitchToggle` | Airplane mode 开关 |
| 26 | Tabs | `Tabs` | Account/Password 两页 |
| 27 | Textarea / Tooltip | `TextInput` 多行 / 新增 | 留言框 / 悬停提示 |

> 注意：PDF 只含 **27 个组件的示例页**，不代表 shadcn 全量（全量见 `docs/SHADCN_COVERAGE.md`）。
> 1:1 的硬目标 = **这 27 页逐页对齐**；其它组件按 R18 token/几何实现。

## 3. 渲染与对齐流程（可复现）

```powershell
# 1) 渲染 27 页（LibreOffice Kit，144dpi）
node <office-kit-cli> render --input "docs\shadcn ui\pdf\@shadcn_ui - Design System (Community).pdf" \
     --output-dir artifacts/shadcn_ref --pages "1-27"

# 2) 我们的 parity 页：ui_gallery 的 "shadcn parity" 页逐页复刻（同 1056×736 逻辑画布）

# 3) 裁剪对比（同一区域：标题/描述/演示区）
python tools/shadcn_parity.py --ref artifacts/shadcn_ref/page-0001.png \
       --shot artifacts/parity/page-0001.png --crop 0,0,1584,1104 --out artifacts/parity/diff-0001.png
```

- 参考图与截图都按 **逻辑 1056×736** 对齐（144dpi 时 1.5×，200% 时 2×）；
- 裁剪区域：标题区 `y 0–120`、描述 `y 120–260`、分隔线 `y 260–280`、演示区 `y 280–736`（逻辑坐标）；
- 颜色/几何/文字度量按 R18 §5 判定；演示区内的动态内容（如进度条 60%）用固定值渲染。

## 4. 每页验收产物

- `artifacts/parity/page-00NN.png`（我们的截图）与 `diff-00NN.png`；
- `artifacts/selftest/parity-00NN.txt`：`page=NN component=... bbox_delta=0 color_delta=0 radius_delta=0 text_baseline_delta=0 diff_px=0 pass=1`；
- `ui_gallery` 的 parity 页显示每页 pass/fail 列表；任一页 `diff_px>0`（文字抗锯齿掩码除外）即整体不通过。

## 5. 与 R18/R19 的关系

- **R18** 定 token 与组件几何；**R19** 定主题切换；**R20** 定"用 PDF 逐页 1:1 校验"的方法与清单；
- 新控件实现顺序按本表页码推进：先做 PDF 里已有的 27 页，再做 `SHADCN_COVERAGE` 的 P0 其余项；
- `.fig` 只用于取整体风格参考，**不得**作为像素基准（无法稳定解析）。