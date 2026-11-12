p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r46 = """
## R46 — 所有弹层必须**按可用空间自适应方向**（下方不够就往上弹），禁止固定向下

- **事故**：gallery 主题 Select 在左栏底部打开，候选列表向下弹被窗口底边截断（只露出半行）。
- **要求**：
  1. 弹层定位统一走一个 `PlacePopup(anchor, preferredSize, workArea)`：
     先试**下方**对齐左缘；下方空间 < 所需高度则翻到**上方**（底边对齐 anchor 顶边）；
     水平同理（右缘越界翻左）；四向都放不下时取空间大的一侧并**限制最大高度**；
  2. 最大高度 = 可用空间 − 8DIP 边距；超过则列表**内部滚动**（统一 `ScrollBar`，R24/R35，8DIP 预留）；
  3. 方向翻转必须**立即生效**（不闪、不先向下再跳上）；已有弹层打开时窗口 resize 也要重算；
  4. 适用于 Select / Combobox / DropdownMenu / ContextMenu / Popover / DatePicker / Command / Tooltip；
  5. 命中/键盘不受翻转影响：↑↓/Enter/Esc 行为不变；翻转后焦点环与 check 位置正确。
- **验收**（真实窗口）：
  a) 控件贴窗口底边打开 → 列表向上弹、完整可见（给 anchor/panel 的 y 与高度）；
  b) 贴右边缘 → 向左对齐；
  c) 可用高度不足时 `maxHeight` 生效且出现滚动条，滚到底最后一项可见；
  d) 窗口 resize 后已打开弹层重新定位；
  e) 记录 `artifacts/selftest/popup_placement.txt`：
     `popup_placement below=1 above=1 flipX=1 maxHeight=1 resizeReclip=1 pass=1`。
"""

if '## R46 —' not in t:
    t = t.rstrip('\n') + '\n' + r46
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R46 added, bytes =', len(t.encode('utf-8')))