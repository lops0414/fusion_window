import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')

def repl(text, start, end, new):
    i = text.find(start); j = text.find(end, i + len(start))
    assert i != -1 and j != -1, (start, i, j)
    return text[:i] + new + text[j:]

r17 = """## R17 — 必须补齐 shadcn 类热门控件：TreeView / SpinButton / DatePicker / ColorPicker

- 四个都要：facade + `Property` + 真实窗口验收 + 参与命中，不许只做 detail 内部件。
- 通用：状态 `Property`，动作带括号；方向键/Enter/Space/Esc/Tab 全定义；焦点环可见；禁用不可交互；
  动画 90–180ms（TreeView 展开按 R45）；命中 `HitTest/LocalPoint`（R15）；弹层走 Popup lane；tokens-only。
- TreeView：`TreeNode{text,id,hasChildren}`、Add/Remove/Clear、单选/多选/复选三态、`selectedId`；
  Row 可组合（R25）、每节点动画（R26）、复选命中 ≥20DIP、统一 ScrollBar、1 万节点虚拟化（R21）。
- SpinButton：min/max/step/value/wrap/decimals、长按 500ms 后 3×、键盘全路径、内嵌输入校验回退、边界禁用。
- DatePicker：`Property<ui::Date>`、日历弹层、min/max 置灰、键盘全路径、140–180ms、非法输入回退。
- ColorPicker：`Property<ColorF>`、SV+色相+alpha+hex、最近色 8、Tab 分区（R32）、方向键 ±1/Shift ±10。

"""

r21 = """## R21 — 一切大列表必须虚拟滚动（O(可见)）

- 范围：TreeView/ListBox/Table/Select/Combobox/日志/命令结果/颜色字体列表等所有可能很大的列表；
  新列表一律先接虚拟化。基类 `virtual_list.hpp`；`ScrollView::Virtualize(model)`。
- 行控件复用池 = 可见 + overscan 4，只 re-bind；固定高 O(1)；变高用测高缓存 + Fenwick 前缀和；
  行控件实现 `RowView{bind/unbind}`，复用时不得重建动画 owner。
- 交互：↑↓/PageUp/Down/Home/End/Ctrl+End + `EnsureVisible`；命中只对已实现行；选择跟 row id；
  `ScrollToIndex` 150–250ms；空态/增量加载不跳 scrollY。
- 禁止：全量建控件/全量 Arrange/"渲染全部再裁剪"/变高全量重测/给 Table 开例外。
- 验收：10 万行 10s `p50≤17.5/p99≤20/drop<1%/over=0`、行控件 ≤ 可见+8；100 万行同指标；
  1 万变高 `p99≤25ms`、测高命中 >95%；记录 `virt=... p50 p99 drop over=0 pass=1`。

"""

t = repl(t, '## R17 —', '## R18 —', r17)
t = repl(t, '## R21 —', '## R22 —', r21)

r49 = """
## R49 — demo 三件套红线：左栏 Win32 经典面板、DWM 三键、静止零重绘，任何改动后必须复验

- **事故**：一次改动后 `ui_demo` 左栏原生面板消失、System 三键不见、静止仍持续重绘。
- **不可逾越**：
  1. 左栏 Win32 经典控件面板必须可见可交互（不是 planned/占位/空卡）；
  2. `WindowFrame::System` 的 DWM 三键（最小化/最大化/关闭）必须存在、可点（R14），不许被我们的控件盖住；
  3. 静止 3s 零重绘（R48）。
- **规则**：任何触碰 `platform/`、`host`、`app`、`canvas_layer`、`dwm` 的提交，必须同时给
  `artifacts/selftest/demo_regress.txt`：`demo leftPanel=1 dwmButtons=1 idleDrawDelta=0 close=0 pass=1`
  + 截图（整窗）；缺一项视为该提交未完成。
"""

if '## R49 —' not in t:
    t = t.rstrip('\n') + '\n' + r49
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)