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

r44 = """
## R44 — 一旦开始拖拽标题/菜单带，菜单**必须立即折叠**（拖拽优先）

- **触发**：在标题+菜单带内按下并移动（位移 ≥3 DIP，进入系统移动循环）即视为拖拽开始。
- **动作**：拖拽开始的**同一帧/同一次消息处理内**必须 `Close()` 所有菜单（popup + flyout），
  且 `openChild_ = -1`、`active_ = false`、相关 hover 态清理。
- **拖拽期间**：不得再打开任何菜单——hover 不弹、点击不弹、`Alt` 加速键也不弹；
  菜单状态必须保持"全关"直到拖拽结束。
- **拖拽结束**（`WM_EXITSIZEMOVE` / 抬起）后：**不得**自动恢复或重新打开刚才的菜单；
  下一次交互按 R39/R40 的规则重新判定。
- 不允许“先关再拖，但 hover 又把菜单弹回来”的闪回。
- 验收（真实鼠标，每步截图 + 菜单可见性断言）：
  ① 点开"文件"（弹层可见）→ 在**菜单项文字上**按下并拖 60px → 窗口位移、**拖拽中弹层已消失**、
     拖拽结束后**仍无弹层**；
  ② 点开"文件" → 在 band **空白/标题文字**上按下拖 60px → 同样"拖拽开始即取消菜单、结束后不恢复"；
  ③ 拖拽过程中把指针移回原菜单项位置 → **不得**出现弹层（hover 不得趁拖拽重新打开）。
"""

if '## R44 —' not in t:
    t = t.rstrip('\n') + '\n' + r44
    write(p, t, bom, crlf)
    print('R44 added')