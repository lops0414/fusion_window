import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')

def repl(text, start, end, new):
    i = text.find(start); j = text.find(end, i + len(start))
    assert i != -1 and j != -1, (start, i, j)
    return text[:i] + new + text[j:]

r17 = """## R17 — 必须补齐 shadcn 类热门控件：TreeView / SpinButton / DatePicker / ColorPicker

- 四个都必须：**facade（`ui::TreeView/SpinButton/DatePicker/ColorPicker`）+ `Property` + 真实窗口验收 + 参与命中**；
  禁止只做 detail 内部件。
- **通用**：状态一律 `Property`（`expanded/value/date/color/checkedIds` 等），动作带括号（`expand()/stepUp()`）；
  键盘方向键/Enter/Space/Esc/Tab 全定义；焦点环可见；禁用不可交互；
  动画走 `AnimateSlot/transition`（90–180ms，R23）；行/按钮/滑块命中走 `HitTest/LocalPoint`（R15）；
  弹层走 Popup lane（压诊断、点外部/Esc 关、Esc 逐级）；尺寸按 DPI、颜色取 tokens（R18/R19）。
- **TreeView**：`TreeNode{text,id,hasChildren}`；`AddNode/RemoveNode/Clear`（R4 帧边界合并）；
  展开/收起动画、单选/多选、复选三态、`selectedId`、`OnSelectionChanged`；**可组合 Row（R25）**、
  **每节点都有动画（R26 不设槽上限）**、**复选命中 ≥20DIP 且不触发行选中**、**必须带统一 ScrollBar（R24/R36）**；
  1 万节点虚拟化（R21）、10 层展开、键盘全路径、命中随滚动正确。
- **SpinButton**：`min/max/step/value/wrap/decimals`、`Property<double> value`、`stepUp/stepDown`；
  长按 500ms 后 3× 加速、键盘 Up/Down/PageUp/Down/Home/End、内嵌输入（Enter/失焦提交、非法回退）、
  边界禁用；验收 0.1 步长无浮点毛刺、长按 2s、clamp/wrap、键盘、回退。
- **DatePicker**：`Property<ui::Date> date`、`Open/Close`、`OnDateChanged`；键入 `YYYY-MM-DD` 校验回退 +
  日历弹层（月/年、今天、清除）；min/max 置灰；键盘方向键/PageUp/Down/Enter/Esc；弹层 140–180ms；
  验收跨月/跨年、min/max、键盘、非法回退、Esc/点外关闭、60Hz。
- **ColorPicker**：`Property<ColorF> color`；SV 面板 + 色相 + alpha + hex（`#RRGGBB`/`#AARRGGBB`，R16 `rgba`）+
  最近色 8；键盘 Tab 分区（R32 焦点作用域）/方向键 ±1、Shift ±10；验收 hex 往返、HSV↔RGB ΔE≤1、alpha、
  键盘、弹层关闭。
- **画廊/文档**：4 页可交互示例 + `pages` 更新；`docs/API_DESIGN.md` 控件目录；证据落
  `artifacts/selftest/` 与 `artifacts/<控件>/`。细节见 `docs/` 对应控件文档与 `docs/SHADCN_COVERAGE.md`。

"""

r21 = """## R21 — 一切大列表必须虚拟滚动（O(可见)），禁止为全部行创建控件

- **范围**：TreeView/ListBox/Table/Select/Combobox/MessageScroller/日志/命令结果/颜色字体列表等所有可能很大的列表；
  新列表控件一律先接虚拟化。基类 `include/ui/components/virtual_list.hpp`；`ScrollView::Virtualize(model)`。
- **模型**：行控件复用池（可见 + overscan 4）只 re-bind；固定高 O(1)；变高用测高缓存 + Fenwick 前缀和；
  区间 `first=floor(scrollY/h)−overscan`、`count=ceil(viewport/h)+2×overscan` 后 clamp；
  行控件实现 `RowView{bind/unbind}`，复用时不得重建动画 owner。
- **交互**：↑↓/PageUp/Down/Home/End/Ctrl+End + `EnsureVisible`；命中只对已实现行；选择跟 row id；
  TreeView 展开/折叠重算区间、隐藏焦点回落父节点；`ScrollToIndex` 150–250ms；空态/增量加载不跳 scrollY。
- **禁止**：全量建控件/全量 Arrange/"渲染全部再裁剪"冒充虚拟化/变高全量重测/给 Table 开例外。
- **验收（真实窗口）**：10 万行滚动 10s `p50≤17.5/p99≤20/drop<1%/over=0`，行控件 ≤ 可见+8；
  100 万行同指标、内存增量 ≤ 可见行×行控件+常数；1 万变高 `p99≤25ms`、测高命中 >95%；
  TreeView 1 万节点 10 层；滚动 500px 后同 row id 命中；Ctrl/Shift 选择滚回不变；Home/End/Ctrl+End 焦点可见。
- **记录**：`virt=<control> rows=... visible=... overscan=4 p50=... p99=... drop=... over=0 rebuilds=... pass=1`。
  完整设计见 `docs/VIRTUAL_SCROLL.md`。

"""

t = repl(t, '## R17 —', '## R18 —', r17)
t = repl(t, '## R21 —', '## R22 —', r21)
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)
i = t.find('## R38')
print('R38 complete =', t[i:].rstrip().endswith('pass=1`。'))