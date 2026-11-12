import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')

def repl(text, start, end, new):
    i = text.find(start); j = text.find(end, i + len(start))
    assert i != -1 and j != -1, (start, i, j)
    return text[:i] + new + text[j:]

r17 = """## R17 — 必须补齐 shadcn 类热门控件：TreeView / SpinButton / DatePicker / ColorPicker

- 四个都必须：facade（`ui::TreeView/SpinButton/DatePicker/ColorPicker`）+ `Property` + 真实窗口验收 + 参与命中；
  禁止只做 detail 内部件。
- 通用：状态 `Property`，动作带括号（`expand()/stepUp()`）；键盘方向键/Enter/Space/Esc/Tab 全定义；
  焦点环可见；禁用不可交互；动画 90–180ms（R23，TreeView 展开按 R45）；命中 `HitTest/LocalPoint`（R15）；
  弹层走 Popup lane；尺寸按 DPI、颜色取 tokens（R18/R19）。
- TreeView：`TreeNode{text,id,hasChildren}`、`AddNode/RemoveNode/Clear`、单选/多选/复选三态、
  `selectedId`、`OnSelectionChanged`；Row 可组合（R25）、每节点动画（R26）、复选命中 ≥20DIP、
  统一 ScrollBar（R24/R36）、1 万节点虚拟化（R21）。
- SpinButton：`min/max/step/value/wrap/decimals`、`Property<double> value`、长按 500ms 后 3× 加速、
  键盘 Up/Down/PageUp/Down/Home/End、内嵌输入（Enter/失焦提交、非法回退）、边界禁用。
- DatePicker：`Property<ui::Date> date`、日历弹层（月/年/今天/清除）、min/max 置灰、
  键盘方向键/PageUp/Down/Enter/Esc、弹层 140–180ms、非法输入回退。
- ColorPicker：`Property<ColorF> color`、SV 面板 + 色相 + alpha + hex（`#RRGGBB`/`#AARRGGBB`）、
  最近色 8、Tab 分区（R32）、方向键 ±1/Shift ±10、hex 往返与 HSV↔RGB ΔE≤1。
- 证据落 `artifacts/selftest/motion_<control>.txt` 与各控件 accept；细节见 `docs/SHADCN_COVERAGE.md`。

"""

r20 = """## R20 — 以 shadcn PDF 设计稿为像素基准，逐页 1:1（27 页清单见 `docs/SHADCN_PARITY_PAGES.md`）

- 基准：`docs/shadcn ui/pdf/@shadcn_ui - Design System (Community).pdf`（27 页，逻辑 1056×736）；
  必须用 LibreOffice Kit 以 144dpi 渲染到 `artifacts/shadcn_ref/`（gitignore），不许第三方截图。
- 每页结构：大标题 + 一句描述 + 右上 `View docs` 按钮 + 分隔线 + 演示区；`ui_gallery` parity 页同结构、
  同逻辑画布（1056×736）。
- 逐页验收（每页一行）：`page=NN component=... bbox_delta=0 color_delta=0 radius_delta=0
  text_baseline_delta=0 diff_px=0 pass=1`；任一页 `diff_px>0` 即整体不通过。
- 动态内容（如 Progress 60%）按固定值渲染后再比；每完成一页更新 `SHADCN_PARITY_PAGES.md` 状态列。
- 工具 `tools/shadcn_parity.py`；参考图/截图/diff 放 `artifacts/shadcn_ref`、`artifacts/parity`。

"""

r39 = """## R39 — 全库只能有一套 ScrollBar，且必须与 `ui_gallery` 里的滚动条像素一致

- 唯一实现：`ui::ScrollBar` 只在 `include/ui/components/scroll_bar.hpp`（R40）；禁止第二份同名类/复制变体。
- gallery 是外观基准（R41/R43）：宽 8DIP（hover 不改宽）、full 圆角、track 0.14/0.18/0.22、thumb 0.62/0.74/0.84、
  thumb 最小 24DIP、淡入 150/保持 800/淡出 200（R38）、预留 8DIP（R35）；`ScrollArea`/gallery 也必须用这套。
- 像素对拍：控件条 vs gallery 条 light/dark × 静止/hover/淡入中 `diff_px=0`（抗锯齿掩码除外），
  两边 `thumbPx/trackPx/band` 差 ≤1px，时序 trace 各 ≥3 中间值。
- 验收：`git grep -n "class ScrollBar"` 只 1 处；`scrollbar_single_source.txt`：
  `impl=scroll_bar.hpp gallery=same diff_px=0 classCount=1 pass=1`。

"""

t = repl(t, '## R17 —', '## R18 —', r17)
t = repl(t, '## R20 —', '## R21 —', r20)
t = repl(t, '## R39 —', '## R40 —', r39)

i = t.find('## R46 —')
assert i != -1
r46 = """## R46 — 所有弹层必须按可用空间自适应方向（下方不够就往上弹），禁止固定向下

- **事故**：gallery 主
- 统一 `PlacePopup(anchor, preferredSize, workArea)`：先试下方；下方空间 < 所需高度 → 翻到**上方**
  （底边对齐 anchor 顶边）；水平同理（右缘越界翻左）；四向都不够时取空间大的一侧并限高。
- 最大高度 = 可用空间 − 8DIP；超出则列表内部滚动（统一 `ScrollBar`，R24/R35，8DIP 预留）。
- 翻转**立即生效**（不闪）；已打开弹层在窗口 resize 后重算。
- 适用：Select / Combobox / DropdownMenu / ContextMenu / Popover / DatePicker / Command / Tooltip；
  翻转不影响键盘（↑↓/Enter/Esc）与 check/焦点环。
- 验收：贴底边打开 → 向上弹且完整可见；贴右缘 → 左对齐；高度不足 → maxHeight + 滚动到底可见；
  resize 后重定位；`popup_placement.txt`：`below=1 above=1 flipX=1 maxHeight=1 resizeReclip=1 pass=1`。
"""
t = t[:i] + r46
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)