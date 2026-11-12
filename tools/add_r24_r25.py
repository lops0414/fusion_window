p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

# R24 追加
r24 = """
## R24 — **所有可滚动控件统一使用 `ui::ScrollBar`**（禁止自绘/自算滚动条）

- **强制**：ScrollView、VirtualScrollView、TreeView、ListBox、Table、日志视图、命令面板结果等
  一切可滚动控件，**必须**用 `ui::ScrollBar` 管理滚动条；发现自绘方块/细线或自己算 thumb 的，返工。
- **绑定**：控件实现 `ScrollableContent{ContentHeight/ViewportHeight/ScrollY/SetScrollY}`，调 `ScrollBar::Bind(content)`；
  滚动条只画 thumb/track 并处理指针键盘，把归一化值写回内容；**双向同步**（滚轮/拖动/thum 三者一致）。
- **外观**：竖宽 10DIP（hover 12）、横向 10DIP；thumb 最小 24DIP；track=`muted` 30% 透明、
  thumb=`muted-foreground` 45%/hover 65%（token）；圆角 full；右下角 10×10 留空。
- **显示**：内容超出才显示；**淡入 150ms / 淡出 200ms**（R23）；滚动中保持可见 800ms。
- **交互**：拖动捕获跟手、点轨道翻页（pageStep）、Shift+点击跳转、键盘 PageUp/Down/Home/End 同步；
  命中区 ≥8DIP（`LocalPoint`，R15）；默认 `overlay` 浮层不挤压内容，`overlay=false` 时内容扣条宽。
- **验收（每个可滚动控件，写 `artifacts/selftest/scrollbar_<control>.txt`）**：
  1. 溢出可见/不溢出隐藏（淡出 200ms）；
  2. `thumb = viewport/content × track` 误差 ≤1px；拖到底=内容底；
  3. 滚轮与拖动双向同步、无抖动；点击轨道=PageDown；
  4. hover 宽 10→12、色 45%→65%（90ms）；移出恢复；
  5. TreeView/虚拟列表 100 万行拖动 `p99≤20ms`、`over=0`；
  6. 主题切换后 track/thumb 取色来自 tokens；
  7. `overlay` 下滚动条不挡行点击（命中穿透）。
- 设计与 API 见 `docs/SCROLLBAR.md`。

## R25 — TreeView 节点必须是**可组合 Row**，全部节点动画一致，复选可点

- **Row 可组合**：`TreeNode` 的显示内容不是单一文本——
  `tree.RowFactory([](const TreeNode& n) -> RowSpec)` 返回 `RowSpec{ std::vector<RowPart> parts; }`，
  `RowPart` 支持：文本（带 `FontSpec`/颜色）、图标（字体图标或位图）、Badge、复选框、自定义控件
  （`Add<Button>` 等，行内可交互）；**禁止**只画文本或把行内容写死在 `TreeView` 内部。
- **动画一致性（本次 bug）**：展开/收起**每个节点都必须有动画**；不允许"前 8 个有、后面瞬变"。
  实现要求：动画按**行高进度**驱动（`VirtualList` 的 row-height animator），
  或动画槽池 ≥ 可见行数（`pool ≥ visible + overscan`），池不足时必须降级为"整段高度插值"而不是直接跳变；
  trace 里每个展开节点都要有 ≥3 个中间值。
- **复选可点（本次 bug）**：`checkable` 时复选框命中区 ≥20DIP，点击切换并阻止行选中冒泡冲突；
  三态（勾/半勾/空）正确；键盘 Space 切换；`checkedIds` 变化回调恰好一次。
- **滚动条（本次 bug）**：TreeView 必须带 `ui::ScrollBar`（R24），随内容/视口显示与淡出。
- **验收**：1000 节点随机展开 20 个（跨视口内外）全部有动画中间值；复选点击 20 次计数正确；
  Row 组合示例（图标+文本+Badge+行内按钮）可交互；滚动条可见且拖动/滚轮同步；100 万行 `over=0`。
"""

if '## R24 —' not in t:
    t = t.rstrip('\n') + '\n' + r24
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R24/R25 added')