# 列表行布局（Row Layout）与虚拟行定位

> 规则 **R28**。事故：TreeView 行内复选框压住文字、文本被截断（`b1182` 显示成 `b118`）、
> 行与行重叠、底部出现空白行。根因：行内元素用**手写像素偏移**绘制、没有布局测量与裁剪。

## 1. 行布局模型（必须用布局，不许手算偏移）

每一行是**水平布局容器**，固定槽位顺序：

```
[缩进 spacer: level×indent] [展开箭头 16] [复选框 16+4] [图标 16+4] [文本 flex, ellipsis] [尾部 Badge/按钮 0..N]
```

- 所有槽位宽度、间距来自 token（`indent=16`、`gap=4`、`rowPaddingX=8`）；
- **文本宽度 = 行宽 − 缩进 − 箭头 − 复选框 − 图标 − 尾部 − 左右内边距**；
  文本必须 `TextTrimming = CharacterEllipsis`（或 WordEllipsis），**禁止硬裁切**；
- 行高 = `rowHeight`（固定 28 或 provider 给的值）；行内所有元素**垂直居中**，不越出行 bounds；
- 行绘制前 `PushAxisAlignedClip(行 bounds)`，结束后 Pop——任何元素都不得画到相邻行。

## 2. 虚拟行定位（R21 配套）

- 第 `i` 行的屏幕 y = `RowTop(i) − scrollY`；行容器 bounds = `[viewport.left, y, viewport.right, y+height]`；
- 只有 `RowTop(i)+height > viewport.top && RowTop(i) < viewport.bottom` 的行才 Bind/绘制；
- **复用池行**在未绑定数据时必须 `visible=false`，不许出现在视口内（本次"底部空白行"就是没隐藏）；
- 行展开/收起时，后续行的 `RowTop` 由 Fenwick 前缀和重算；动画中的行高取**当前插值高度**，
  下一行 y 跟着动画走（R15 命中同步）。

## 3. 禁止

- 用 `x = 8 + level*16` 这类手写偏移直接 `DrawText`/`DrawRect`（必然重叠/截断）；
- 文本不设 trimming、直接按固定宽度画；
- 行内元素超出 `row bounds` 不裁剪；
- 未绑定的池行仍绘制（导致空白行/残影）；
- 行高与实际内容不一致（复选框 16 放在 28 行高里却偏上/偏下）。

## 4. 验收（必须给数值/像素）

1. **无重叠**：同一行内相邻元素 bbox 不相交（断言 `right_i <= left_{i+1} + 0.5px`）；截图逐行检查；
2. **不截断**：长文本显示省略号 `…`，`HitTest` 文本区仍返回该行；短文本完整显示；
3. **无越界**：每行绘制被裁剪到 row bounds，行间无像素重叠（相邻行边界扫线检查）；
4. **无空白池行**：滚动到任意位置，视口内只出现有数据的行（`boundRows == visibleRows`）；
5. **缩进正确**：10 层节点缩进 = `10×16`，最深层文本仍有 ≥40px 宽度（否则省略号）；
6. **行高一致**：固定行高模式下所有行 `height==28`（±0.5），无重叠；
7. **命中**：文本/复选框/箭头各自命中（复选 ≥20DIP），行空白处命中行选中；
8. 结果写 `artifacts/selftest/row_layout_TreeView.txt`：
   `row_layout overlaps=0 clipped=0 emptyPoolRows=0 rowHeight=28 indent=16 ellipsis=1 pass=1`。

## 5. 排查清单（本次事故）

- 复选框按 `x=8+indent*level` 画，文本也按同一起点画 → **重叠**；
- 文本没减掉复选框/图标宽度 → **被裁**；
- 池行 `visible` 未复位 → **底部空白行**；
- 行高按 28 但元素按 24 垂直居中 → **视觉偏移**；
- 没有行级 clip → 相邻行互相覆盖。