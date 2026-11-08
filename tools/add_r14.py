p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

r14 = """
## R14 — `WindowFrame::System` 的 DWM 三键必须**真正可点**（回归红线）

- **现象**：非 Frameless（System）窗口，标题栏右侧 DWM 绘制的 最小化/最大化/关闭 点击无反应。
  根因是命中/消息被自绘路径吃掉：NCHITTEST 对整条 band 返回 `HTCAPTION`，或
  `WM_NCLBUTTONDOWN` 把 `HTMINBUTTON/HTMAXBUTTON/HTCLOSE` 无条件路由给 TitleBar 控件
  （System 下根本没有这些控件），且没有交回 `DefWindowProc`。
- **要求**：
  1. **System 的命中由平台判定**：在扩展帧（caption 变客户区）下，`platform::dwm::HitTest`
     必须按系统度量给出三键命中——从客户区右缘往左：`HTCLOSE` / `HTMAXBUTTON` / `HTMINBUTTON`，
     按钮宽度用 `GetSystemMetricsForDpi(SM_CXSIZE, dpi)`，其余 caption 带才返回 `HTCAPTION`；
  2. **System 的三键消息必须交回系统**：`WM_NCLBUTTONDOWN`/`WM_NCLBUTTONDBLCLK` 命中三键时
     `break` → `DefWindowProc`（由系统执行 close/maximize/minimize），**禁止**走 TitleBar 控件路由、
     禁止 `SetCapture` 后什么都不做；
  3. band 拖拽与菜单命中只能作用于**三键左侧**的区域；菜单命中区（`captionContentRect`）优先走场景命中；
  4. Frameless 的三键仍走自绘控件（R13），两条路径不得互相污染。
- **验收（真实鼠标，逐条给状态断言）**：
  a) `WM_NCHITTEST` 在关闭/最大化/最小化按钮上分别返回 `HTCLOSE(20)/HTMAXBUTTON(9)/HTMINBUTTON(8)`，
     按钮左侧同一高度返回 `HTCAPTION(2)`；
  b) 点最大化两次 → `IsZoomed` 由 `False→True→False`；
  c) 点最小化 → `IsIconic == True`；
  d) 点关闭 → 进程 `exit=0`，关窗 <2s；
  e) 点 band 空白仍能拖动窗口（`HTCAPTION`），点菜单项仍能展开菜单。
"""

if '## R14 —' not in t:
    t = t.rstrip('\n') + '\n' + r14
    out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
    open(p, 'wb').write(out)
    print('R14 added, bytes =', len(out))