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

# 1) 修正 R38.1 里"悬停即展开"的错误说法
old = """- 展开时机：**鼠标悬停即展开**（与 v1 一致），键盘 `→` 也展开；父条目点击**不触发命令**，只保持/切换展开；"""
new = """- 展开时机：**点击才展开**（见 R39；v1 的行为是"点击展开、已展开后悬停切换"），
  键盘 `→` 在 flyout 语境下展开子菜单；父条目点击**不触发命令**，只保持/切换展开；"""
assert t.count(old) == 1
t = t.replace(old, new)

r39 = """
## R39 — 顶级菜单**点击才展开**，hover **只做"已展开后的切换"**

- **关闭态**：鼠标在标题带/菜单项上滑动 **不展开任何菜单**（可以有过场高亮，但**不得弹出弹层**）。
- **打开**：只有**左键点击**菜单项才展开（按住拖动仍按 R37.1 拖窗，位移 ≥3 DIP 不算点击）。
- **已展开态**：鼠标移到**其它顶级菜单项**上 → **直接切换**到那一项（旧弹层关、新弹层开，
  走 R38.2 的淡出/淡入动画，允许重叠）。
- **收起**：点击同一项再收；点击弹层外任意位置收；`Esc` 收（有子菜单时逐级收，R38.1）；
  窗口失焦/切到别的程序也收。
- **键盘**：`Alt`/`F10` 聚焦菜单（此时可用 `←→` 切顶级、`↑↓` 选项、`Enter` 触发）；
  `Alt+字母` 直接打开该项；聚焦态下 `←→` 切换与"已展开态悬停切换"等价。
- **禁止**：悬停自动展开（现在就是这个 bug）；悬停就用弹层"抢"走用户点击；点击父项却直接触发命令。
- 验收（真实鼠标）：① 关闭态 hover 全部四项各 300ms → 全程**无弹层**（四张截图，弹层区像素与静止一致）；
  ② 点击"文件" → 弹层出现；③ 不点击，鼠标移到"编辑" → **切换**为编辑弹层（旧弹层已收）；
  ④ 再点"编辑" → 收起；⑤ 点弹层外 → 收起；⑥ `Alt+F` → 打开文件菜单。
  每条给截图与"弹层是否可见"的断言值。
"""

if '## R39 —' not in t:
    t = t.rstrip('\n') + '\n' + r39
    write(p, t, bom, crlf)
    print('R39 added + R38.1 corrected')