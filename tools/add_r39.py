p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r39 = """
## R39 — 全库**只能有一套 ScrollBar**，且必须与 `ui_gallery` 里的滚动条像素一致

- **事故**：仓库里同时存在 `include/ui/components/scroll_bar.hpp`（gallery/ScrollArea 用的旧实现）与
  `scrollbar_unified.hpp`（新迁移控件用的实现），两个类都叫 `ScrollBar`、外观/时序/命中各不相同——
  所以控件里的滚动条和 gallery 里的**不是同一条**。
- **要求**：
  1. **唯一实现**：全库只允许一个 `ui::ScrollBar`（`scrollbar_unified.hpp` 为实现，
     `scroll_bar.hpp` 只能做转发 include 或删除）；禁止第二份同名类、禁止复制粘贴变体；
  2. **gallery 是外观基准**：新实现必须与 `ui_gallery` 中滚动条的**视觉逐像素一致**——
     宽度 10DIP（hover 12）、圆角、track `muted` 30%、thumb `muted-foreground` 45%/hover 65%、
     thumb 最小 24DIP、淡入 150ms/淡出 200ms/保持 800ms（R38）、预留 10DIP（R35）；
  3. **gallery 自身也必须用这一套**：`ScrollArea`/gallery 的所有滚动条改为同一个 `ui::ScrollBar`，
     不允许"gallery 是老的、控件是新的"；
  4. **像素对拍**：任取一控件滚动条与 gallery 滚动条，在相同内容/滚动位置/主题下裁剪对比，
     `diff_px=0`（抗锯齿掩码除外）；hover 态、淡入中间态、双条右下角也要一致；
  5. **删除旧类**：迁移完成后 `git grep -n "class ScrollBar" -- include/ui/components` 只能命中
     `scrollbar_unified.hpp`；`scroll_bar.hpp` 不得再定义类；
  6. **主题/DPI**：两者在同一 `ThemeTokens` 与 DPI 下取色、尺寸完全一致，禁止一个读 tokens、另一个写死。
- **验收**：
  a) `git grep -n "class ScrollBar"` 只有 1 处；
  b) 控件滚动条 vs gallery 滚动条：light/dark × 静止/hover/淡入中 的裁剪图 `diff_px=0`；
  c) 两边 `thumbPx/trackPx/band` 数字相同（误差 ≤1px）；
  d) 两边淡入淡出时序相同（150/800/200，trace 各 ≥3 中间值）；
  e) `artifacts/selftest/scrollbar_single_source.txt`：
     `scrollbar_single_source impl=scrollbar_unified.hpp gallery=same diff_px=0 classCount=1 pass=1`。
"""

if '## R39 —' not in t:
    t = t.rstrip('\n') + '\n' + r39
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R39 added, bytes =', len(t.encode('utf-8')))