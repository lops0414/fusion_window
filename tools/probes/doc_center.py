p = r'D:\contribute\fusion_window\docs\SURFACE_STYLE.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

section = """
## 描边居中 vs 内缩（`centerStroke`）

`DrawSurfaceBorder(context, bounds, style, brush, centerStroke = false)`

- `centerStroke = false`（默认）：描边**向内缩半个线宽**，整条边框落在框内。
  好处是边框不会超出 bounds（相邻控件不会互相压边）。
- `centerStroke = true`：描边**居中**在 bounds 上，等价于解耦前的
  `DrawRoundedRectangle(D2D1::RoundedRect(bounds, r, r), brush, width)`。

**输入框必须用居中**：它聚焦时线宽从 1.0 加粗到 1.8，内缩会把 1.8 整条塞进白底里，
圆角半径还会被 `radius - half` 削小，视觉上比原来"粗一圈"（用户实测反馈）。
居中描边与解耦前逐像素一致：路径就是 `bounds`、半径就是 `style.radius`、宽度就是
`edge.width`，没有半宽偏移。

以后迁移控件时：如果它在解耦前用 `DrawRoundedRectangle(box, r, r, brush, w)` 画边框，
就应该传 `centerStroke = true`；原来就画在 `bounds` 内缩位置（或本身是内嵌描边）的，
保持默认 `false`。
"""

if 'centerStroke' not in t:
    t = t.rstrip('\n') + '\n' + section
    out = t.replace('\n', '\r\n') if crlf else t
    open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
    print('SURFACE_STYLE.md updated')
else:
    print('already documented')