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


p = r'D:\contribute\fusion_window\docs\API_DESIGN.md'
t, bom, crlf = read(p)

anchor = '**M1b（与 M1 同一步交付）—— 自绘标题栏 + 菜单栏必须换成库控件**'
assert t.count(anchor) == 1
note = """> **审查要点（用户点名，复核重点）**：**demo 是有边框窗口**
> （`platform` 用 `WS_OVERLAPPEDWINDOW` / `WS_POPUP|WS_CAPTION|WS_THICKFRAME|WS_MINIMIZEBOX|...` 建窗，
> 见 `include/platform/ui_window.hpp`）。所以：
> - demo 必须走 `WindowFrame::System`，**标题栏与三键归 DWM**；
> - demo **不许**用 `ui::TitleBar`（那是 `Frameless` 专用，构造即断言失败）；
> - demo 现在那套 `IsPointInCaptionButtons` / `compute_sector_of_window`（返回 `HTCAPTION`）
>   属于"自己实现非客户区命中"，必须整体收进 `platform/dwm.hpp`，demo 里不许再出现；
> - demo 真正要换成库控件的是**菜单栏**（`g_MenuItems`/`g_MenuStartX` 手绘那套）→ `ui::MenuBar`，
>   位置在客户区顶部（DWM 标题栏之下），背景/分隔线走 `SurfaceStyle`；
> - `Frameless + ui::TitleBar` 的组合由一个**单独的示例**演示（例如 `ui_hello` 的 frameless 变体），
>   不要拿 demo 去证明它。

"""
t = t.replace(anchor, anchor + '\n\n' + note)
write(p, t, bom, crlf)
print('demo framed review note added')