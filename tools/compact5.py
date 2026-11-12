import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')

def repl(text, start, end, new):
    i = text.find(start); j = text.find(end, i + len(start))
    assert i != -1 and j != -1, (start, i, j)
    return text[:i] + new + text[j:]

r35 = """## R35 — 内容绘制必须给滚动条预留区域（横/竖/全版）

- 每个可滚动控件定义 `ContentRect() = Bounds − 预留带`；**绘制、clip、命中、布局、EnsureVisible 全用它**。
- 竖版 `right -= t`；横版 `bottom -= t`；双条 `right/bottom 各 -= t`（右下只扣一次，留 8×8 空白）；无条不预留。
- `t = ScrollBar::ReserveExtent()`（**8DIP，R43**），控件禁止写死；条出现/消失布局只变 8DIP。
- 默认**预留**；`overlay=true` 仅显式例外（内容额外 ≥2DIP、命中穿透、可随时关）。
- hover 只改透明度，不改宽、不改 ContentRect（不抖动）。
- 验收：内容右/下 ≤ ContentRect（像素扫边）；最后一列/行完整可见；`bounds−ContentRect` ∈ {0,8,16}；
  `scrollbar_reserve_<control>.txt`：`reserve=<c> band=8 lastColVisible=1 hoverStable=1 pass=1`。

"""

r36 = """## R36 — 滚动条提升到独立 ScrollBar Lane（不参与内容裁剪/重录）

- 每窗口一条 **ScrollBar Lane**（`Layer`，`z=内容+1`，Popup 之下）；条只属于该 Lane，内容层不画条。
- 尺寸固定 8DIP（R43）：hover 只改透明度（0.62→0.74），**不改宽**、不触发内容布局/重折行。
- 条 hover/press/thumb 动画只重绘 Lane；内容层 `rebuilds`/静态段为 0（滚动本身除外）。
- 命中：预留带内先命中 Lane（`SizeWE/NS`），带外 1px 命中内容行。
- 生命周期：`scrollbar lane detach → layer release` → 再销毁内容；不可见不 Present；无条不建 Lane。
- 验收：`scrollbar_layer.txt`：`lane=1 z=content+1 hoverRebuilds=0 thumbDragRebuilds=.. over=0 pass=1`
  + Layer 日志、带内/带外命中 row id。设计见 `docs/SCROLLBAR_LAYER.md`。

"""

r41 = """## R41 — 滚动条外观必须从源码复原（禁止自创深色粗条）

- **唯一基准**：`text_layout_cache.hpp` 的 `ScrollbarState` + `RenderStandardScrollbar`/`DrawRadixScrollbar`。
- 几何：`baseThickness=hoverThickness=8`、`inset=10`、`edgePadding=2`、`minThumb=24`、thumb 轴向缩进 0.5、
  圆角 `min(w,h)*0.5`；颜色：thumb=`primary`、track=`background`（facades ScrollArea 传参）。
- 透明度：track `0.14/0.18/0.22`，thumb `0.62/0.74/0.84`，均 ×visibility。
- 要求：必须调用 `RenderStandardScrollbar`；禁止 muted/mutedForeground 映射；禁止 10/12DIP 宽。
- 验收：`scrollbar_visual.txt`：`thumbWidth=8 hoverWidth=8 inset=10 edge=2 thumb=primary track=background galleryDiff=0 pass=1`
  + light/dark 裁剪对比。

"""

r43 = """## R43 — 滚动条必须照抄 `ScrollbarState`：宽 8、hover 8、inset 10、edgePadding 2、颜色 primary/background

- `baseThickness=hoverThickness=8`（hover 不改宽）、`inset=10`、`edgePadding=2`、`minThumbExtent=24`；
  TrackBounds：竖条 `right=viewport.right-2, left=right-8, top+10, bottom-10`；横条同理。
- 颜色：`thumb=primary`、`track=background`（原 ScrollArea 调用点）；**禁止** muted/mutedForeground。
- 预留带/命中/ContentRect 都按 **8DIP**（R35），不是 10/12。
- 验收：`scrollbar_color.txt`：`thumbWidth=8 hoverWidth=8 inset=10 edgePadding=2 thumb=primary track=background galleryDiff=0 pass=1`
  + light/dark 同点取色 ±2。
"""

t = repl(t, '## R35 —', '## R36 —', r35)
t = repl(t, '## R36 —', '## R37 —', r36)
t = repl(t, '## R41 —', '## R42 —', r41)
i = t.find('## R43 —')
assert i != -1
t = t[:i] + r43
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)
print('tail =', t.rstrip().splitlines()[-1][:60])