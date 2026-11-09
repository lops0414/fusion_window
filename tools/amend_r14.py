p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

anchor = "- **验收（真实鼠标，逐条给状态断言）**："
add = """- **实现细则（2026-11-09 回归复盘，必须照做）**：
  1. System 的 `WM_NCHITTEST` **先调 `DwmDefWindowProc`**；有答案就用它的（悬停高亮由 DWM 原生绘制）。
     只有 DWM 不回答时才用 `DWMWA_CAPTION_BUTTON_BOUNDS` 的实际矩形三等分兜底——
     **禁止**用 `SM_CXSIZE` 估算按钮区（估偏会把关闭键命中成最大化键）。
  2. `WM_NCMOUSEMOVE` / `WM_NCMOUSELEAVE` 在 System 下**必须转发 `DefWindowProc`**
     （否则系统不重绘三键悬停，表现为"悬停没有任何反应"）；Frameless 才由自绘控件处理。
  3. 菜单命中带（`captionContentRect`）的右边界必须**夹到三键左边界**；
     命中判定里三键区**永远优先**于菜单带。
  4. 这些路径只允许在 `platform/` 内实现；app 层不许再写一遍 NCHITTEST/NC 消息。
- **验收（真实鼠标，逐条给状态断言）**："""
assert t.count(anchor) == 1
t = t.replace(anchor, add)
out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
open(p, 'wb').write(out)
print('R14 addendum added, bytes =', len(out))