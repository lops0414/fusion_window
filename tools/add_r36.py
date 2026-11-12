p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r36 = """
## R36 — 滚动条尺寸固定，并**提升到独立 Layer**（不参与内容裁剪/重录）

- **背景**：ScrollBar 尺寸是固定的（R24：10DIP，hover 视觉 12DIP 不改变布局）。若和内容画在同一层，
  条的 hover 动画、thumb 拖动会污染内容的静态段/命令列表缓重录（R1/R27），还要为它反复算裁剪。
- **要求**：
  1. **独立 Layer**：每个窗口（或每个滚动宿主）有一个 **ScrollBar Lane**——独立的 `Layer`（R9：
     swapchain/DComp visual，`z` 在内容之上、Popup 之下）；所有滚动条控件属于该 Lane，**不画在内容层**；
  2. **尺寸固定**：`ScrollBar` 预留带恒为 10DIP（`ReserveExtent()`），hover 视觉 12DIP 只在自己的 Lane 内
     向外扩，**绝不触发内容层布局/重折行**（R35 的 `ContentRect` 仍是 `-10DIP`）；
  3. **互不重录**：条的 hover/press/thumb 动画只重绘 ScrollBar Lane；内容层的 `rebuilds`/命令列表缓存
     必须为 **0**（滚动本身引起的内容变化除外）；
  4. **命中优先**：指针落在预留带内 → 先命中 ScrollBar Lane（`SizeWE/SizeNS` 光标按 R33），
     不落到内容；不在带内 → 内容层命中（R15 同步）；
  5. **生命周期**：宿主销毁 → 先摘 bar 的 visual → 释放 Lane → 再销毁内容控件（日志
     `scrollbar lane detach` → `layer release`）；宿主不可见时 bar Lane 也不 Present；
  6. **层级顺序**：内容层 < ScrollBar Lane < Popup Lane < 诊断浮层（与 R7 弹层顺序一致）；
  7. **无条不建 Lane**：内容不溢出、无任何滚动条时不创建空 Lane（不浪费 visual/swapchain）。
- **验收（每个可滚动控件 / 每窗口）**：
  a) 同一窗口存在滚动条时 Layer 列表出现 `scrollbar` Lane，`z=内容+1`，日志有 `scrollbar lane`；
  b) 条 hover 5s：`contentRebuilds=0`、`contentStaticSegments` 数量不变、`over=0`；
  c) 拖动 thumb 5s：内容层只按滚动位置重绘（`rebuilds` 仅由 scrollY 变化产生），bar Lane 独立计时；
  d) 预留带点击命中 bar（`cursor=SizeWE/NS`），带外 1px 命中内容行（row id 正确）；
  e) 双条（横+竖）同 Lane，右下 10×10 空白；hover 时 12DIP 外扩只在 Lane 内，不遮内容文字；
  f) 窗口关闭顺序日志完整、exit=0、关窗 <2s；
  g) 记录 `artifacts/selftest/scrollbar_layer.txt`：
     `scrollbar_layer lane=1 z=content+1 hoverRebuilds=0 thumbDragRebuilds=.. over=0 pass=1`。
- 设计与实现要点见 `docs/SCROLLBAR_LAYER.md`。
"""

if '## R36 —' not in t:
    t = t.rstrip('\n') + '\n' + r36
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R36 added, bytes =', len(t.encode('utf-8')))