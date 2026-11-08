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

r40 = """
## R40 — 菜单项"按下-移动-抬起"的精确语义：**点击切换开关，按住移动只拖窗**

标题+菜单带内一次鼠标交互的完整判定（与 v1 完全一致，逐条实现）：

1. **按下（button down）**：只记录 `pressPoint`、命中的菜单项、窗口起始 rect、
   按下前的菜单状态（`wasOpen` / `wasOpenItem`）。**按下本身不展开、不收起任何菜单**。
2. **按住移动**：
   - 位移 **≥ 3 DIP** 即判定为**拖拽**：整窗跟随移动（走系统移动循环 / R37.1）；
   - 拖拽一旦成立，**本次交互的"点击"语义作废**：抬起后**不得**打开或关闭菜单；
   - 拖拽中可以移出 band、移出窗口，窗口继续跟随。
3. **抬起（button up）且全程位移 < 3 DIP** → 判定为**点击**：
   - 若该菜单项**当前未展开** → 展开它；
   - 若该菜单项**当前已展开**（就是它自己） → **关闭它**（**再点即关，toggle**）；
   - 若当前展开的是**别的**项 → 切换到被点击项（不等价于"关"）。
4. **双击**：双击间隔内两次"点击"落在同一项时，**第二次按 toggle 关掉**（不要变成"关了又开"）。
5. 以上判定只针对**菜单项上的点击**；band 空白/标题文字上的按下+移动 = 纯拖窗，
   按下+原地抬起 = 什么都不做（不打开任何菜单）。

**禁止**：
- 按下就展开（现在有这个问题就改）；
- 拖拽结束后又补一次"点击"（会变成"拖完顺手弹菜单"）；
- 点击已展开的项时"先关再开"（视觉上闪一下）；
- 用 hover 代替点击（R39 已禁止）。

**验收（真实鼠标，逐条给窗口 rect 与菜单可见性）**
a) 点"文件"→ 开；再点"文件"→ 关（两张截图 + 可见性断言）；
b) 按住"文件"不动 200ms 再抬起 → 开（按下不展开，抬起才开）；
c) 按住"文件"移动 60px 再抬起 → 窗口位移，菜单**仍然关闭**；
d) 点"文件"开 → 按住"文件"拖 60px 抬起 → 窗口位移 + 菜单**仍保持开**（不切换、不闪）；
e) band 空白按下移动 → 仅拖窗；空白按下原地抬起 → 菜单状态不变。
"""

if '## R40 —' not in t:
    t = t.rstrip('\n') + '\n' + r40
    write(p, t, bom, crlf)
    print('R40 added')