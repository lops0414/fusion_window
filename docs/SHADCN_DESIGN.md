# shadcn/ui 设计严格对齐（Tokens + 组件几何 + 像素验收）

> 规则 **R18**。设计稿：`docs/@shadcn_ui - Design System (Community).fig`（Figma，社区版）。
> 本文件把"1:1 复刻"拆成可执行的 token、几何与像素验收；**没有数字的对齐不算对齐**。

## 1. 设计源与基准

- `.fig` 是 Figma 导出包（zip：`canvas.fig` + `meta.json` + `thumbnail.png` + `images/`），
  `meta.json` 记录画布背景 `#F9F9F9`（0.975）、渲染区域 `5202×4294`；
- 可作为像素基准的参考图：`thumbnail.png`（400×330 总览）；
  组件级裁剪参考由 `artifacts/fig/` 下解出的图片提供（不提交大文件）；
- 无法解析 `canvas.fig` 的矢量细节时，**以 shadcn 官方默认 token 为规范**（下表），并以 `.fig` 总览校对外形。

## 2. 设计 Token（唯一来源 `ui::ThemeTokens`）

### 2.1 颜色（light）

| token | 值 | 用途 |
| --- | --- | --- |
| background | `#FFFFFF` | 页面底 |
| foreground | `#09090B` | 主文字 |
| card / popover | `#FFFFFF` | 卡片/浮层底 |
| primary | `#18181B` | 主按钮 |
| primary-foreground | `#FAFAFA` | 主按钮文字 |
| secondary / muted / accent | `#F4F4F5` | 次按钮/hover |
| muted-foreground | `#71717A` | 说明文字 |
| destructive | `#EF4444` | 危险 |
| border / input | `#E4E4E7` | 边框/输入框 |
| ring | `#A1A1AA` | 焦点环 |
| radius | `8px`（`rounded-md`）/ 卡片 `12px` | 圆角 |

### 2.2 颜色（dark）

| token | 值 |
| --- | --- |
| background | `#09090B` |
| foreground | `#FAFAFA` |
| card / popover | `#09090B` |
| primary | `#FAFAFA` |
| primary-foreground | `#18181B` |
| secondary / muted / accent | `#27272A` |
| muted-foreground | `#A1A1AA` |
| destructive | `#7F1D1D`（文字 `#FAFAFA`） |
| border / input | `#27272A` |
| ring | `#D4D4D8` |

### 2.3 排版 / 间距 / 阴影

- 字体：`Inter`（回退 `Segoe UI`，中文 `Microsoft YaHei`，见 R16）；字重 400/500/600；
- 字号阶梯：`xs 12 / sm 14 / base 16 / lg 18 / xl 20 / 2xl 24 / 3xl 30 / 4xl 36`，行高 1.5（标题 1.2）；
- 间距：4px 网格（`gap-1..gap-8` = 4/8/12/16/20/24/32）；
- 圆角：`sm 4 / md 6 / lg 8 / xl 12 / full`；控件默认 `md`，卡片 `xl`；
- 阴影：`sm` = `0 1px 2px rgba(0,0,0,.05)`；`md` = `0 4px 6px -1px rgba(0,0,0,.1)`；
- 焦点环：`2px` outline，颜色 `ring`，`outline-offset: 2px`。

## 3. 组件几何（1:1 必须照做）

| 组件 | 高度 | 水平内边距 | 圆角 | 字号/字重 | 边框/阴影 |
| --- | --- | --- | --- | --- | --- |
| Button (default) | 36 | 16 | 8 | 14 / 500 | 无边框 |
| Button (sm / lg) | 32 / 40 | 12 / 24 | 8 | 14 / 14 | — |
| Input / Select trigger | 36 | 12 | 8 | 14 / 400 | 1px `input` |
| Textarea | 最小 80 | 12 | 8 | 14 | 1px `input` |
| Card | 自适应 | 24（p-6） | 12 | — | 1px `border` + `sm` 阴影 |
| Badge | 22 | 10 | 999 | 12 / 500 | 无 |
| Checkbox / Radio | 16 | — | 4 / 999 | — | 1px `input`，选中 `primary` |
| Switch | 24×44（track） | — | 999 | — | thumb 20 |
| Slider track | 6（高） | — | 999 | — | thumb 16 |
| Dialog | 最小 320 宽 | 24 | 12 | — | 遮罩 `rgba(0,0,0,.8)` |
| Popover / Dropdown | 自适应 | 4（内边距） | 8 | 14 | 1px `border` + `md` |
| Tabs list | 36 | 4 | 8 | 14 / 500 | 底 `muted` |
| Toast | 自适应 | 16 | 8 | 14 | 1px `border` + `md` |

## 4. 状态与变体（必须齐全）

- **Button**：default / secondary / destructive / outline / ghost / link；尺寸 sm/default/lg/icon；disabled、loading（Spinner）；
- **Input**：default / focus（ring）/ error（destructive 边框 + 说明）/ disabled / 前后缀图标；
- **Badge**：default / secondary / destructive / outline；
- **Alert**：info / success / warning / destructive（图标 + 标题 + 描述）；
- **Card**：Header / Title / Description / Content / Footer 槽位；
- **焦点可见**：键盘 Tab 时 ring 必须出现（鼠标点击不出现，`:focus-visible` 语义）；
- **动效**：hover 90–120ms、弹层 140–180ms（R7），禁止瞬变。

## 5. 像素验收（硬口径）

1. **渲染基准**：`ui_gallery` 新增 "shadcn parity" 页，每组件按 token 渲染在固定原点；
2. **几何**：组件 bbox 与设计稿裁剪图逐边比较，**误差 ≤1px**（100% DPI；200% 时按 2× 换算）；
3. **颜色**：填充/边框/文字取色与 token **完全相等**（`#RRGGBB` 逐字节比较，抗锯齿像素除外）；
4. **圆角**：按 4 点采样判断，误差 ≤1px；
5. **文字**：字体度量（行高/基线）误差 ≤1px；字形栅格允许抗锯齿掩码，但 bbox 必须一致；
6. **三种对照**：每组件给 light / dark / focus 三张裁剪图 + diff 像素数（0 为达标，除文字抗锯齿掩码）；
7. **grep 约束**：组件源码中**禁止出现硬编码 `#RRGGBB` 与 `Segoe UI`**（token 与 FontSpec 除外）。

## 6. 落地顺序

1. `ui::ThemeTokens`（light/dark）+ `Theme` 切换，先替换 `SurfaceStyle` 的写死色；
2. Button / Input / Card / Badge / Alert 五个基础件按上表重排几何；
3. Dialog / Popover / Dropdown / Toast 弹层体系；
4. shadcn parity 画廊页 + 像素 diff 工具（`tools/shadcn_parity.py`）；
5. 新增控件（R17）从一开始就按本表实现，不做事后对齐。

## 7. 例外与记录

- 中文字形与 Inter 度量不同：中文行高允许 +1px，需在 diff 报告里单列；
- 系统 DPI 非 100% 时按 2× 渲染再比较，避免半像素误差；
- 任何偏离本表的实现必须在 `docs/SHADCN_COVERAGE.md` 里登记理由，否则视为不合格。