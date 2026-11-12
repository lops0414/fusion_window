p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r38 = """
## R38 — 滚动条必须**自动隐藏 + 淡入淡出**（不是常驻可见）；自绘一律返工

- **事故**：所谓"统一 ScrollBar"实际上是**常驻可见**的条，没有闲置隐藏/淡入淡出；并且
  `combo_box` / `chip_strip` / `image_frame` 仍在自算 `TrackBounds/ThumbBounds` 并自己拖动——
  这不算统一。
- **要求**：
  1. **自动隐藏**：内容溢出时默认 **opacity=0**（不可见）；只有下列任一发生才淡入：
     指针进入宿主（含预留带）、滚轮滚动、拖动 thumb、键盘 PageUp/Down/Home/End、焦点进入；
  2. **时序**：淡入 **150ms**（R23 `EaseOut`）；最后一次活动后保持可见 **800ms**，
     再 **200ms** 淡出到 0。禁止常驻、禁止瞬现瞬隐；
  3. **例外**：`alwaysVisible=true` 必须显式设置（并写入文档/控件选项），默认 false；
  4. **opacity 影响全部**：track、thumb、hover 加粗同一 alpha（R7 同 alpha 规则），不得只淡 thumb；
  5. **不可见时零命中**：opacity≈0 时 bar 不参与命中（滚轮仍归内容）；
  6. **自绘清零**：`TrackBounds/ThumbBounds/scrollThumb/DrawThumb` 等只允许出现在
     `scrollbar_unified.hpp`/`scroll_bar.hpp`；`combo_box`、`chip_strip`、`image_frame`
     以及其它可滚动控件必须改为 `ScrollBar::Bind`；滑块（Slider/ColorPicker 色相）不属于滚动条，
     但必须用 `ui::Slider`，不许自绘轨道。
- **验收（真实窗口，数值 trace）**：
  a) 溢出但闲置：`opacity=0`、截图无条像素；指针进入 → 150ms 到 1（给 ≥3 中间值）；
  b) 移出 800ms 后 → 200ms 回到 0（给 ≥3 中间值）；期间鼠标滚轮重新拉起；
  c) `alwaysVisible=false` 默认；设 true 才常驻；
  d) 淡出完成后点击原 bar 区域 → 命中内容行（不是 bar）；
  e) `git grep -n -E "TrackBounds|ThumbBounds|DrawThumb|scrollThumb" -- include/ui/components`
     只命中 scrollbar 两文件（Slider 用 Slider 自己的轨道，命名不同）；
  f) 记录 `artifacts/selftest/scrollbar_fade_<control>.txt`：
     `scrollbar_fade <control> idleOpacity=0 fadeIn=150 fadeOut=200 hold=800 samples=.. pass=1`。
"""

if '## R38 —' not in t:
    t = t.rstrip('\n') + '\n' + r38
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R38 added, bytes =', len(t.encode('utf-8')))