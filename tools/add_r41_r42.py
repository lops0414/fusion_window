import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')
i = t.find('## R41 —')
assert i != -1
new = r"""## R41 — 滚动条外观必须**从源码复原原实现**，1:1 对齐 gallery（禁止自创深色粗条）

- **事故**：统一后的条被"重新设计"成深色、粗、几乎占满预留带；gallery 原条是**细、浅灰、
  track 弱可见、full 圆角**。不是"调色"问题，是**没有复用原始绘制代码**。
- **唯一基准（源码）**：`include/ui/components/text_layout_cache.hpp` 的
  **`RenderStandardScrollbar` / `DrawRadixScrollbar`**（v1 与 HEAD 都在）就是 gallery 的原绘制：
  1. 几何：`thumb` 在 track 内沿轴向缩进 **0.5DIP**；圆角半径 = `min(width,height)*0.5`（full）；
  2. **track 不是不可见**：`trackOpacity = dragging?0.22 : hovered?0.18 : 0.14`，再 × visibility；
  3. **thumb**：`thumbOpacity = dragging?0.84 : hovered?0.74 : 0.62`，再 × visibility；
  4. 颜色：thumb 用 `accentColor`（即 `scrollThumbColor`），track 用 `outlineColor`（即 `scrollTrackColor`），
     经 `PrepareSharedBrush` 走主题解析；宽 = 10DIP（原 SurfaceStyle 的 10）。
- **要求**：
  1. `ScrollBar` 的绘制**必须调用 `RenderStandardScrollbar`**（或逐行复制这两个函数的几何/透明度），
     **禁止**另写一套 FillRoundedRectangle + 自定 alpha；
  2. 禁止深色（`#3F3F46`/`#27272A`）作常态 thumb；thumb 宽不得 ≥ 预留带 80%；
  3. hover 只按 0.62→0.74、drag 0.84 变化，不改宽；track 0.14/0.18/0.22；
  4. light/dark 由 tokens 决定，数值逻辑同一套；
  5. 如 gallery 当前也被新实现污染，先从 `git show v1:include/ui/components/scroll_bar.hpp` 恢复，
     再让所有控件调用同一函数。
- **验收**：`scrollbar_visual.txt`：
  `thumbWidth=10 trackOpacity=0.14/0.18/0.22 thumbOpacity=0.62/0.74/0.84 radius=full source=DrawRadixScrollbar galleryDiff=0 pass=1`
  + 控件条 vs gallery 条裁剪对比图（light/dark、静止/hover），`diff_px=0`（抗锯齿掩码除外）。

## R42 — 滚动条外观**只认源码函数**，不允许"照着截图重画"

- `RenderStandardScrollbar`/`DrawRadixScrollbar` 是**唯一绘制实现**；任何控件/主题/DPI 下都调用它。
- 禁止：自写 thumb/track 渐变、自定圆角、自定透明度、用"看起来像"的常量替代；禁止只截图比对不查源码。
- 代码检查：`git grep -n "DrawRadixScrollbar"` 至少 1 处调用；`scroll_bar.hpp` 内不得出现第二套
  `FillRoundedRectangle` 的 thumb/track 绘制（除调用该函数外的其它自绘）。
- 记录：`artifacts/selftest/scrollbar_single_draw.txt`：
  `scrollbar_single_draw impl=DrawRadixScrollbar callers=N duplicatePaint=0 pass=1`。
"""
t = t[:i] + new
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)
print('tail =', t.rstrip().splitlines()[-1][:60])