p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r43 = """
## R43 — 滚动条必须照抄 `ScrollbarState` 的**固定几何与颜色**：宽 8DIP、hover 不变宽、inset 10/edgePadding 2

- **事故**：绘制函数换对了，但几何是自定的：宽 10DIP、hover 12DIP → 比原版**宽**，肉眼直接不合格；
  颜色也被映射成 `muted-foreground`/`muted`，与原调用点不同。
- **源码基准（唯一）**：`include/ui/components/text_layout_cache.hpp` 的 `struct ScrollbarState`：
  - `baseThickness = 8.0f`、`hoverThickness = 8.0f`（**hover 不改宽**，只改透明度）；
  - `inset = 10.0f`（track 沿轴向两端内缩 10DIP）；
  - `edgePadding = 2.0f`（track 距视口边缘 2DIP）；
  - `minThumbExtent = 24.0f`；`Thickness()` 取 8；
  - `TrackBounds`：竖条 `right = viewport.right - 2`，`left = right - 8`，`top = viewport.top + 10`，
    `bottom = viewport.bottom - 10`；横条同理（底部 2、两端 10）；
  - `ThumbBounds`：thumb 长 = `max(24, trackExtent * viewport/content)`，再按 offset 归一化。
- **颜色基准**：`include/ui/facades.hpp` 的 `ScrollArea` 传 `thumb=primary`、`track=background`；
  `RenderStandardScrollbar(state, accentColor, outlineColor)`；透明度由 `DrawRadixScrollbar` 给
  （track 0.14/0.18/0.22，thumb 0.62/0.74/0.84，×visibility）。**禁止**改成 muted/mutedForeground。
- **要求**：
  1. `ScrollBar` 直接使用 `ScrollbarState`（或逐字段复制其常量）：宽 **8**、hover **8**、inset **10**、
     edgePadding **2**、minThumb **24**；**禁止 10/12DIP**；
  2. 预留 / 命中 / ContentRect 也必须按 8DIP（R35 的预留带 = 8），不是 10；
  3. 颜色：thumb=`primary`、track=`background`，light/dark 同一映射；
  4. hover 只改透明度（0.62→0.74），**宽度不变**；drag 0.84；
  5. 像素对拍：控件条 vs gallery 条 `thumbWidth` 差 ≤1px、颜色差 ≤2/255、`diff_px=0`。
- **验收**：`artifacts/selftest/scrollbar_color.txt`：
  `scrollbar_color thumbWidth=8 hoverWidth=8 inset=10 edgePadding=2 minThumb=24 thumb=primary track=background galleryDiff=0 pass=1`
  + light/dark 裁剪对比图；同一坐标取色与 gallery 一致（±2）。
"""

if '## R43 —' not in t:
    t = t.rstrip('\n') + '\n' + r43
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R43 added, bytes =', len(t.encode('utf-8')))