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

r47 = """
## R47 — 指针在菜单带内，band 必须**一直显示菜单标签**（不得因弹层关闭而回显标题）

- **状态定义**：band 有两种外观——**标题态**（图标+标题）与**菜单态**（文件/编辑/视图/帮助 标签）。
  切换的判据是**指针是否在 band 内**（或键盘 Alt/F10 聚焦），**不是弹层是否打开**。
- **要求**：
  1. 指针进入 band（y ∈ [0, captionHeight]，x ∈ [0, 三键左边界]）→ 切到菜单态（可带短动画，如 120–180ms）。
  2. **在菜单态下点击某个菜单项、再点同项把弹层关掉**——只要指针**仍在 band 内**，
     必须**保持菜单态**，**不得**闪回标题态。弹层关闭 ≠ band 失活。
  3. 只有指针**离开 band**（允许 ≤120ms 容错延迟）才回到标题态；
     离开期间若弹层仍开着，按 R42 的规则先收弹层、再回标题。
  4. 键盘 `Alt`/`F10` 聚焦同样保持菜单态，直到 `Esc`/离开 band/弹层全部关闭且键盘失焦。
- **反例（现在就是错的）**：点开菜单 → 再点关闭 → 弹层消失的同时 band 立刻回标题，指针明明还在 band 上。
- 验收（真实鼠标，三张截图 + 状态断言）：
  a) 指针移入 band → 菜单态（标题隐含）；
  b) 点开"文件" → 弹层出现；再点"文件"关闭 → **指针不动**，band **仍是菜单态**（对比 a 的截图应一致）；
  c) 指针移出 band → 回到标题态（图标+标题回来）；
  d) 指针再移入 → 又回到菜单态。
"""

if '## R47 —' not in t:
    t = t.rstrip('\n') + '\n' + r47
    write(p, t, bom, crlf)
    print('R47 added')