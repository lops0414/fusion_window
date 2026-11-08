import io
import os

root = r'D:\contribute\fusion_window'


def read_text(path):
    raw = open(path, 'rb').read()
    bom = raw.startswith(b'\xef\xbb\xbf')
    txt = (raw[3:] if bom else raw).decode('utf-8')
    crlf = '\r\n' in txt
    if crlf:
        txt = txt.replace('\r\n', '\n')
    return txt, bom, crlf


def write_text(path, txt, bom, crlf):
    out = txt.replace('\n', '\r\n') if crlf else txt
    open(path, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))


# 1) TEXT_INPUT.md 追加一节
p = os.path.join(root, 'docs', 'TEXT_INPUT.md')
txt, bom, crlf = read_text(p)
section = """
## 多行输入的竖直滚动偏移（2026-11 修）

- **现象**：多行输入里连续打字/回车，文本整体被顶上去太多，文字下面出现整块空白
  （实测文档末尾 18.85px ≈ 1.1 行；光标在文档中部时 51.87px ≈ 3.1 行）。
- **根因**：`SyncScrollOffsets()` 里
  `maxScrollY = textMetrics.height + EstimateLineHeight() - visibleHeight`
  给文档末尾**多留了一整行**的可滚动空间；而 `scrollY_ = anchorY` 又把锚点行顶到
  视区顶端。两者叠加：既滚得过界（dump 里 `scrollY > maxScrollY`），底部还空一行。
- **改法**：`maxScrollY = max(0, textMetrics.height - visibleHeight)`。
  滚动上限就是"最后一行刚好贴住视区下沿"。
- **证据**：`artifacts/frames_ime/memo_gap_ab.png`（上=改前 下=改后）、
  `memo_gap_before.png` / `memo_gap_c1.png`。dump 读数：
  改前 `scrollY=244.545 > maxScrollY=225.695`、底部 gap=18.85px；
  改后 `scrollY=133.144 == maxScrollY=133.144`、底部 gap=0.00px、`caretVis=1`。
- **别踩**：不要为了"最小滚动"把锚点从"跟住光标"改成"只在滚轮时变"——
  多行分片窗口是按 `scrollAnchor_` 切片的，锚点不再跟光标时窗口停在文档开头，
  巨量文本下 caret 会被判成不在窗口内（`caretVis=0`，压测 L 阶段变红）。
  锚点继续跟光标，滚动过界由 `maxScrollY` 收口。
"""
if '多行输入的竖直滚动偏移' not in txt:
    txt = txt.rstrip('\n') + '\n' + section
    write_text(p, txt, bom, crlf)
    print('TEXT_INPUT.md appended')

# 2) README 索引加一行
p = os.path.join(root, 'docs', 'README.md')
txt, bom, crlf = read_text(p)
anchor = '| [TEXT_INPUT.md](TEXT_INPUT.md)'
lines = txt.split('\n')
idx = next(i for i, l in enumerate(lines) if l.startswith(anchor))
row = ('| [SURFACE_STYLE.md](SURFACE_STYLE.md) | 控件的"表面"：逐边边框宽度/颜色、逐角圆角、'
       '逐边内边距，`SurfaceViewport`/`FillSurface`/`DrawSurfaceBorder` |')
if 'SURFACE_STYLE.md' not in txt:
    lines.insert(idx + 1, row)
    write_text(p, '\n'.join(lines), bom, crlf)
    print('README index updated')