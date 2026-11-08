import os


def read(p):
    raw = open(p, 'rb').read()
    bom = raw.startswith(b'\xef\xbb\xbf')
    t = (raw[3:] if bom else raw).decode('utf-8')
    crlf = '\r\n' in t
    return (t.replace('\r\n', '\n') if crlf else t), bom, crlf


def write(p, t, bom, crlf):
    out = t.replace('\n', '\r\n') if crlf else t
    open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))


p = r'D:\contribute\fusion_window\AGENTS.md'
t, bom, crlf = read(p)

# 修正 R42 里"点击父行 toggle"的说法（被 R43 取代）
old = """- **展开**：鼠标 hover 到父行（含 `›` 箭头区）→ 展开该行 flyout；键盘 `→` 同样展开；
  点击父行 = toggle（展开↔收起）。"""
new = """- **展开**：鼠标 hover 到父行（含 `›` 箭头区）→ 展开该行 flyout；键盘 `→` 同样展开。
  **点击父行不做任何事（不展开、不折叠、不触发命令）**，见 R43。"""
assert t.count(old) == 1
t = t.replace(old, new)

r43 = """
## R43 — 子菜单与 Windows 原生一致：**hover 进入展开、hover 溢出折叠**，且条目要有 hover 高亮

### 43.1 展开/折叠只由 hover 决定（禁止点击）

- **hover 进入父行（含 `›` 箭头区）→ 展开该 flyout**；允许 0–150ms 的进入延迟，但**不得要求点击**。
- **hover 溢出（离开"父行 ∪ flyout"联合区域）→ 折叠**；允许 ≤120ms 容错（R42），但不得残留。
- **点击父行（有 children）＝ 什么都不做**：不展开、不折叠、不触发命令。
  （R42 里"点击父行 toggle"作废；`R38.1` 同句作废。）
- 展开/折叠仍可用键盘：`→` 展开、`←`/`Esc` 折叠（逐级），与 hover 行为并存。
- 移动路径容错：从父行斜向/横向移入 flyout 的途中**不得**瞬间折叠（联合矩形 + 延迟）。

### 43.2 flyout 条目必须有 hover 高亮（选中提示）

- flyout 内每个条目 hover 时必须有**可见的选中态**：与 popup 条目**同一套**高亮背景 + 文字色
  （圆角 5、内缩 4、透明度 0.10 同款），**不许**只有文字颜色变化或完全无变化。
- 键盘选中（`↑↓`）在 flyout 内也要用同一高亮；hover 与键盘选中可同时存在，视觉取并集。
- **禁用项**：可见但不高亮、不可点、不触发命令。
- 高亮切换必须走 R38.2 的 `hoverAlpha` 淡入淡出（90–120ms 反向），不许瞬变。
- 验收（真实鼠标）：① hover 父行 → flyout 出现（**全程不点击**）；
  ② 鼠标移出联合区域 → flyout 折叠；③ 点击父行 → flyout 状态**不变**、无命令触发；
  ④ flyout 条目 hover → 该行背景像素与未 hover 行不同（给两点取色/像素差）；
  ⑤ 键盘 `↓` 在 flyout 内移动 → 高亮跟着走（截图）；⑥ 禁用项 hover 无高亮。
"""

if '## R43 —' not in t:
    t = t.rstrip('\n') + '\n' + r43
    write(p, t, bom, crlf)
    print('R43 added + R42 corrected')