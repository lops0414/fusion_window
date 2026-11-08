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

r35 = """
## R35 — **`WindowFrame::System` 下"标题栏 + 菜单栏二合一"必须成立**，禁止"菜单下沉"

- 有边框窗口（`System`，demo 就是）**必须**能做到"标题栏与菜单栏在**同一条带**里"，
  也就是 v1 那种二合一外观。**不许**用"菜单下沉到 caption 下方 26px 条"作为替代方案，
  那不是迁移，是改版；再出现这种"替代"视为失败。
- 实现方式唯一：`WindowFrame::System` **+ `extendIntoClientArea`**（`DwmExtendFrameIntoClientArea`
  的 margins 覆盖整条 caption 高度）→ 客户区从**窗口顶端**开始 → 我们在这条带里用**控件**
  画标题（`TextBlock`）与 `MenuBar`；**最小化/最大化/关闭三键仍由 DWM 画**（R30 不变，绝不自绘三键）。
- 布局必须**给三键让位**：用 `platform::CaptionButtonBounds(hwnd)`（或 `dwm.hpp` 的等价接口）
  取三键区域，band 的右侧内容止于该区域左边界；窗口宽度变化/DPI 变化时重算。
- 命中测试：band 内的空白区返回 `HTCAPTION`（保持拖动 / 双击最大化）；band 内属于我们控件的区域
  返回 `HTCLIENT`；三键区域交回 `DefWindowProc`/`DwmDefWindowProc`（R30）。
- 客户区原点 `client top == window top`（v1 就是这样），`hostViewport` 的 caption 偏移按此归零；
  任何"扩展后客户区下移"的副作用必须在本步修掉。
- 验收（R33 口径）：与 **v1 的 0cb699c** 逐像素比，"标题+菜单条"整条带差异 **0**；
  三键由 DWM 画且位置正确；拖动/双击最大化/边缘 resize 正常；关窗 <2s。
- 之前文档里那句"二合一与 R30 冲突、菜单下沉是批准的替代方案"**作废**，需改写。
"""

if '## R35 —' not in t:
    t = t.rstrip('\n') + '\n' + r35
    write(p, t, bom, crlf)
    print('R35 added')