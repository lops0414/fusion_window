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

old = """4. **标题/程序图标不得因菜单交互消失**：菜单展开时标题可淡出，但**图标必须常驻**；
   菜单收起后标题与图标必须**立即恢复到原透明度**（同一帧内），不允许残留淡出态。"""
new = """4. **程序图标与标题文本视为一个整体，同 alpha 淡入淡出**（用户明确更正，此前"图标常驻"的说法作废）：
   菜单展开时二者**一起**淡出、收起时**一起**恢复；**不许**出现"图标先没了标题还在""标题先回来图标没回来"
   这类脱节。实现上必须用**同一个** slot/alpha 值同时作用于图标与标题文字，
   且收起后**同一帧内**恢复到原透明度（检查 `menuAlpha` 是否停在 0 没回去）。"""
assert t.count(old) == 1
t = t.replace(old, new)

old2 = """  d) 展开→收起后标题与图标像素与初始态 diff 为 0；"""
new2 = """  d) 展开→收起后"图标+标题"整体与初始态 diff 为 0，且淡出/恢复过程中二者 alpha 始终同值（两帧对比）；"""
assert t.count(old2) == 1
t = t.replace(old2, new2)

write(p, t, bom, crlf)
print('R46 item 4 corrected')