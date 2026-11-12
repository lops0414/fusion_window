p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r28 = """
## R28 — 列表行必须**真实布局 + 行级裁剪**（禁止手写像素偏移；禁止重叠/截断/空白池行）

- **事故**：TreeView 行内复选框压字、文本被硬裁（`b1182` 显示 `b118`）、行重叠、底部空白行。
  根因：手写 `x = 8 + level*16` 画元素、文本没减槽位宽度、池行未隐藏、无行级 clip。
- **行模型**：每行 = 水平布局容器，固定槽位：
  `[缩进 level×indent] [展开箭头 16] [复选框 16+4] [图标 16+4] [文本 flex+ellipsis] [尾部 Badge/按钮]`；
  文本宽度 = 行宽 − 缩进 − 箭头 − 复选框 − 图标 − 尾部 − padding；**必须 CharacterEllipsis/WordEllipsis**；
  行内元素垂直居中；绘制前 `PushAxisAlignedClip(row bounds)`，结束 Pop。
- **虚拟定位**：第 i 行 y = `RowTop(i) − scrollY`；只 Bind/绘制与视口相交的行；未绑定池行 `visible=false`；
  展开/收起时后续行 y 由前缀和重算，动画中行高用当前插值（R15 命中同帧）。
- **禁止**：手写偏移直接绘制、文本不设 trimming、超行 bounds 不裁剪、空白池行绘制、行高与元素不一致。
- **验收（写 `artifacts/selftest/row_layout_<control>.txt`）**：
  1. 相邻元素 bbox 不相交（`right_i <= left_{i+1}+0.5px`），截图逐行；
  2. 长文本出 `…`、短文本完整；`HitTest` 文本区仍返回该行；
  3. 行间无像素重叠（边界扫线）；行绘制不越 row bounds；
  4. 滚动到任意位置 `boundRows == visibleRows`，无空白池行；
  5. 10 层缩进 = 160DIP，最深层文本仍 ≥40px（否则省略号）；
  6. 固定行高全为 28±0.5；命中：文本/复选框（≥20DIP）/箭头/行空白各自正确；
  7. 记录 `overlaps=0 clipped=0 emptyPoolRows=0 rowHeight=28 indent=16 ellipsis=1 pass=1`。
- 设计与排查清单见 `docs/ROW_LAYOUT.md`。
"""

if '## R28 —' not in t:
    t = t.rstrip('\n') + '\n' + r28
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R28 added')