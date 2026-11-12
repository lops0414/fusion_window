p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r41 = """
## R41 — 滚动条外观必须**对齐原 gallery 截图**（不许用深色粗条）：取色/量宽后写死为基准

- **事故**：统一后的 ScrollBar 画成了**深色、粗、几乎占满预留带**的条；而原 `ui_gallery` 的滚动条是
  **细、浅灰、圆角 full、track 不可见**。两者肉眼一看就不是一套，属于"统一了接口、没统一外观"。
- **基准**：`ui_gallery` 现有截图（`artifacts/gallery/*.png`）里的滚动条为**唯一外观基准**；
  不许凭印象调，必须从截图像素量出来：
  1. **量宽**：裁出滚动条区域，按 DPI 换算 thumb 宽度（DIP，误差 ±1px）；
  2. **取色**：thumb 中心取 3 个点、hover 态取 3 个点，得到常态/hover 的 RGB 与 alpha；
  3. **track**：确认是否可见；gallery 的 track 基本不可见（透明度 ≈0），不许画成实心灰条；
  4. **圆角**：thumb 两端为 full（半圆），不是小圆角矩形；
  5. **无边距/无描边**：thumb 不贴边 1px 描边，不画外框。
- **要求**：
  1. 把量出的数值写成 `ScrollBar` 的具名常量（`kThumbWidthDip`、`kThumbColor`、`kThumbHoverColor`、
     `kTrackColor`、`kThumbRadius`），并记入 `docs/SCROLLBAR.md`；
  2. **禁止**使用深色（`#3F3F46`/`#27272A` 这类）作为 thumb 常态色；禁止 thumb 宽 ≥ 预留带 80%；
     gallery 的条明显细于 10DIP 预留带，thumb 应视觉居中且两侧留空；
  3. light/dark 两套都必须对齐 gallery 对应主题的截图；
  4. **像素对拍**：控件滚动条与 gallery 滚动条同状态裁剪，`color_delta≤2/255`、`width_delta≤1px`、
     `radius` 一致、`diff_px=0`（抗锯齿掩码除外）；
  5. 若 gallery 自身也用了新实现，则必须先恢复 gallery 的原始外观（从提交历史找旧实现参数），
     再让所有控件对齐它。
- **验收**：
  a) 记录 `artifacts/selftest/scrollbar_visual.txt`：
     `scrollbar_visual thumbWidth=..px color=#RRGGBB hover=#RRGGBB track=a0 radius=full galleryDiff=0 pass=1`；
  b) light/dark 各一张裁剪对比图；图1（深色粗条）形态必须消失；
  c) hover 时只变亮/变深，不改宽度、不出现 track 底。
"""

if '## R41 —' not in t:
    t = t.rstrip('\n') + '\n' + r41
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R41 added, bytes =', len(t.encode('utf-8')))