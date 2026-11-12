p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r34 = """
## R34 — 拖拽必须**1:1 跟随指针**（拖哪停哪；禁止"按比例估算/丢步/回弹"）

- **事故**：SplitView 分隔条拖动不跟手——用户拖到某处松手，分隔条不在指针下，感觉"拖哪不停哪"。
  根因通常是：用"累计 delta × 比例"而不是"指针绝对位置 − 抓取偏移"；帧边界合并丢了中间位置；
  clamp 到 minSize 后没有保持抓取偏移；DPI 缩放换算错误。
- **要求**：
  1. **抓取偏移（grab offset）**：pointer down 时记录 `grabOffset = dividerCenter − pointerPos`；
     拖动中 `dividerCenter_target = pointerPos + grabOffset`（1:1，不做平滑/弹簧），
     再换算为 `ratio = (target − paneStart) / paneExtent`；
  2. **误差 ≤1px**：拖动全过程，分隔条实际中心与 `pointerPos + grabOffset` 的偏差 ≤1px（DPI 下按物理像素算）；
  3. **夹紧只在边界**：触碰 `minSize/maxSize` 时停住，但不改变 grabOffset；反向拖动应立即跟回
     （不许"先回弹一段才开始动"）；
  4. **不做比例平滑**：拖动中禁止对 ratio 做缓动/阻尼/四舍五入；松手后保持最终位置，
     不允许"松手吸附到最近整格"（除非显式开启吸附并在 UI 上标注）；
  5. **帧边界合并只允许"最新位置胜出"**：一帧内多个 move 必须用最后一个指针位置算，
     不许用累计 delta 相加（丢步来源）；
  6. **两种轴**：水平分隔条看 X、垂直看 Y；坐标统一用**客户区物理像素**，与 `LocalPoint` 一致（R15）。
- **验收（真实鼠标，必须实际拖动而非合成事件）**：
  a) 从分隔条中心按下，拖到 20 个不同位置（含左/右/中/接近 min/max），
     每个采样点 `|dividerCenter − (pointer + grabOffset)| ≤1px`；
  b) 拖到最左 minSize 后反向拖回，反向第一帧即开始跟随（无"回弹死区"）；
  c) 松手位置 = 松手时指针位置（±1px），不吸附、不跳变；
  d) 快速甩动（500px/0.2s）后松手，最终位置与最后指针位置一致（不丢步）；
  e) 嵌套 SplitView 的内层拖动同样 ≤1px；
  f) 记录 `artifacts/selftest/split_drag_precision.txt`：
     `split_drag samples=20 maxErr=.. minClamp=.. reverse=1 noSnap=1 pass=1`，并附拖动过程截图。
"""

if '## R34 —' not in t:
    t = t.rstrip('\n') + '\n' + r34
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R34 added')