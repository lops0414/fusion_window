p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

anchor = "8. **验收**（每条给证据）："
add = """8. **标题栏高度必须用系统标准公式**（禁止写死 32/36）：`platform/dwm.hpp` 提供
   `StandardCaptionHeight(HWND)`，内部 `AdjustWindowRectExForDpi(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForWindow(hwnd))`
   后返回 `-rc.top - 2`（物理像素）；Frameless 的 caption 高度、TitleBar 高度（`height<=0` 时取
   `app.frame.captionHeightLogical`）、NCHITTEST 的 caption 带、图标/三键垂直居中、EFB 裁剪全部沿用它。
   验收必须打印 `dpi / rc.top / 物理高度 / DIP`，并证明 `caption_layout(DIP)` 与它 `delta=0`。
9. **验收**（每条给证据）："""

assert t.count(anchor) == 1
t = t.replace(anchor, add)
out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
open(p, 'wb').write(out)
print('R13 amended, bytes =', len(out))