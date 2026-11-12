p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r35 = """
## R35 — 内容绘制必须**给滚动条预留区域**（横版/竖版/全版），禁止内容画到滚动条底下

- **事故**：控件把行/文本画到滚动条覆盖区，滚动条压住内容；或者条出现后内容不缩，最后一列/最后一行看不见。
- **要求**：
  1. 每个可滚动控件必须显式定义 `ContentRect()`：
     `ContentRect = Bounds − 滚动条预留区`，**所有绘制、clip、命中、布局、EnsureVisible 都用 ContentRect**；
  2. 预留规则按方向：
     - **竖版（只有垂直滚动条）**：`ContentRect.right -= scrollbarThickness`（10DIP，hover 也不超过 12DIP，
       预留固定 10DIP，不许因 hover 抖动布局）；
     - **横版（只有水平滚动条）**：`ContentRect.bottom -= scrollbarThickness`；
     - **全版（两个都有）**：`right -= t` **且** `bottom -= t`，右下角只扣一次（不许重复扣 20DIP）；
     - **无滚动条**：不预留；
  3. 预留宽度由 `ui::ScrollBar` 的 `ReserveExtent()` 提供（10DIP），禁止各控件写死数字；
  4. **overlay 只是显式例外**：`overlay=true` 时才允许条浮在内容上，且必须同时满足：
     内容额外留 ≥2DIP 安全边、命中区不遮行点击、可随时关闭 overlay 回预留模式；
     默认必须**预留**，不许默认 overlay；
  5. 条出现/消失时布局变化 = 恰好 10DIP（一个方向），不许内容跳动超过 1px；
  6. 嵌套滚动（横+竖）时角部落 10×10 空白，不被任一条占用。
- **验收（每个可滚动控件）**：
  a) 内容右/下边缘 ≤ `ContentRect.right/bottom`（像素扫边，越过即 FAIL）；
  b) 竖条出现后最后一列文本仍完整可见（截图 + 文本 bbox 在 ContentRect 内）；
  c) 横条出现后最后一行仍完整可见；
  d) 双条：右下角 10×10 为空，不重复扣宽；
  e) `bounds.width − ContentRect.width` 等于 0 或 10（或 20 双条），误差 ≤1px；
  f) hover 滚动条（10→12）**不改变** ContentRect（不抖动）；
  g) 记录 `artifacts/selftest/scrollbar_reserve_<control>.txt`：
     `reserve=<control> mode=vertical band=10 contentRight=.. lastColVisible=1 hoverStable=1 pass=1`。
"""

if '## R35 —' not in t:
    t = t.rstrip('\n') + '\n' + r35
    # R24 的 overlay 默认口径同步改成"默认预留，overlay 显式"
    t = t.replace(
        "命中区 ≥8DIP（`LocalPoint`，R15）；默认 `overlay` 浮层不挤压内容，`overlay=false` 时内容扣条宽。",
        "命中区 ≥8DIP（`LocalPoint`，R15）；**默认必须预留条宽（R35）**，只有显式 `overlay=true` 才允许浮层覆盖。")
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R35 added; R24 overlay default synced')