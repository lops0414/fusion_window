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

# 修正 R38.1 的"点击才展开子菜单"，改为 hover 展开
old = """- 展开时机：**点击才展开**（见 R39；v1 的行为是"点击展开、已展开后悬停切换"），
  键盘 `→` 在 flyout 语境下展开子菜单；父条目点击**不触发命令**，只保持/切换展开；"""
new = """- 展开时机：**父行 hover 即展开 flyout**（同时支持点击父行 toggle、键盘 `→` 展开 / `←` 收起）；
  **父菜刚打开时 flyout 必须处于折叠态**（见 R42）；父条目点击**不触发命令**，只切换展开；"""
assert t.count(old) == 1
t = t.replace(old, new)

r42 = """
## R42 — 子菜单（flyout）**必须默认折叠，hover 才展开**

- **父菜单刚打开时**：`openChild_` 必须为 **-1**，任何子菜单都**不得**自动展开。
  （当前 bug：`Open()` 里把 `openChild_` 指到第一个有子项的行，导致一打开"文件"就看到
  "打开近期"的子项已经摊开——这是错的。）
- **展开**：鼠标 hover 到父行（含 `›` 箭头区）→ 展开该行 flyout；键盘 `→` 同样展开；
  点击父行 = toggle（展开↔收起）。
- **换图**：已展开时 hover 到**另一个父行** → 旧 flyout 关、新 flyout 开（可动画重叠）。
- **收起**：鼠标离开"父行 ∪ flyout"联合区域 → 关闭 flyout（允许 ≤120ms 容错延迟，
  防止从父行斜向移动到 flyout 时被误关）；`←`/`Esc` 关闭；父菜单关闭时一并关闭。
- **禁止**：父菜单打开就自动展开第一个子菜单；hover 父行无反应；从父行移向 flyout 途中被关掉。
- 验收（真实鼠标）：
  ① 点"文件"打开 → **四个 flyout 全部折叠**（截图 + `openChild_ == -1` 断言）；
  ② hover "打开近期" → 右侧 flyout 出现（截图）；
  ③ 不点击，把鼠标斜向移进 flyout 内 → flyout **不消失**（截图或断言）；
  ④ hover 到"退出"（无子项）→ 上一个 flyout 关闭；
  ⑤ 鼠标移出弹层 → flyout 与 popup 依次收起（可动画）。
"""

if '## R42 —' not in t:
    t = t.rstrip('\n') + '\n' + r42
    write(p, t, bom, crlf)
    print('R42 added + R38.1 corrected')