p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

r21 = """
## R21 — 一切大列表必须**虚拟滚动**（O(可见)），禁止为全部行创建控件

- **适用范围**：TreeView、ListBox、Table、Select/Combobox、MessageScroller、日志/命令结果列表、
  颜色/字体选择列表等所有"行数可能很大"的控件；**新增列表控件一律先接虚拟化**。
- **模型**：行控件**复用池**（可见 + overscan 4）只 re-bind 数据，不新建/销毁；
  固定行高 O(1)；变高行用**测高缓存 + 前缀和（Fenwick）**，未知行先估后回填；
  区间 `first = floor(scrollY/h) − overscan`、`count = ceil(viewport/h) + 2×overscan` 并 clamp。
- **交互**：键盘 ↑↓/PageUp/Down/Home/End/Ctrl+End 且 `EnsureVisible(row)`；命中只对已实现行；
  选择状态跟 **row id** 不跟控件实例；TreeView 展开/折叠后重算区间、隐藏焦点回落父节点；
  `ScrollToIndex` 顶对齐/最小滚动，带动画 150–250ms；空态/增量加载不跳 scrollY。
- **禁止**：为全部行创建控件或布局；每帧全量 `Arrange()`；"渲染全部再裁剪"假装虚拟化；
  变高行每次滚动全量重测；只给静态列表做虚拟化而 TreeView/Table 例外。
- **性能验收（真实窗口，硬指标）**：
  1. **10 万行固定高滚动 10s**：`p50≤17ms / p99≤20ms / dropRate<1% / over=0`，
     行控件数 ≤ 可见行 + 2×overscan；
  2. **100 万行**：指标同上（证明与总行数无关），内存增量 ≤ 可见行×行控件 + 常数；
  3. **1 万行变高（18–80px）**：`p99≤25ms`，测高缓存命中率 >95%；
  4. **TreeView 1 万节点展开 10 层**：展开/折叠后区间正确、无全量重排、`over=0`；
  5. **命中/选择**：滚动 500px 后点同一行命中同一 row id；Ctrl/Shift 选择后滚动回来集合不变；
  6. **键盘**：Home/End/Ctrl+End 后焦点行可见，PageDown 方向正确。
- **落点**：`include/ui/components/virtual_list.hpp`（区间 + 复用池 + 变高缓存 + EnsureVisible）作为
  TreeView/ListBox/Table/Select/MessageScroller 的共同基类；`ScrollView::Virtualize(model)`；
  行控件实现 `RowView{bind/unbind}`，复用时不得重建动画 owner。
- **记录**：每个虚拟化控件在 `artifacts/selftest/` 输出
  `virt=<control> rows=... visible=... overscan=4 p50=... p99=... drop=... over=0 rebuilds=... pass=1`。
  完整设计见 `docs/VIRTUAL_SCROLL.md`。
"""

if '## R21 —' not in t:
    t = t.rstrip('\n') + '\n' + r21
    out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
    open(p, 'wb').write(out)
    print('R21 added, bytes =', len(out))