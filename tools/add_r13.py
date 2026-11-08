p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

r13 = """
## R13 — Frameless 标题栏必须**对齐 Win11 原生**：字体图标三键、精确颜色与过渡、App 图标 + HTSYSMENU、NCHITTEST 分区、截图不越界

`ui_frameless` 曾被判不合格，以下逐条为硬要求（实现只在 `platform/dwm.hpp` + `ui/title_bar.hpp`，
app 层不许手绘三键）：

1. **三键必须是字体图标**，不许再用 `ImageButton` 的几何符号：
   `Segoe Fluent Icons`（回退 `Segoe MDL2 Assets`）——最小化 `\\uE921`、最大化 `\\uE922`、
   还原 `\\uE923`、关闭 `\\uE8BB`；尺寸按 `GetSystemMetrics(SM_CXSIZE)`（Win11 常为 46px），
   高度 = 标题栏高，高 DPI 下清晰。
2. **颜色精确**（浅色主题）：常态背景**透明**、图标取主题前景色；最小化/最大化 hover → 背景过渡到
   `#E5E5E5`；**关闭 hover → `#C42B1C`，图标变纯白 `#FFFFFF`**；按下态关闭 `#B22A1D`、
   其它键更深灰，图标不透明度约 0.5。深色主题不得写死浅色值，按主题推导。
3. **hover/press 必须是渐变过渡**（100–150ms，从当前进度反向），禁止瞬间跳色；
   动画只改 alpha/颜色，不改布局、不触发静态段重录。
4. **左侧 App 图标**：用窗口 `HICON`（`WM_GETICON`/`GetClassLongPtr(ICON_SMALL)`）绘制，
   尺寸 `SM_CXSMICON`，左侧留系统标准边距；命中返回 **`HTSYSMENU`**（右键/单击弹系统菜单，
   双击等价关闭由系统处理），不许返回 `HTCAPTION`。
5. **NCHITTEST 分区**：App 图标 `HTSYSMENU`；三键区 `HTMINBUTTON/HTMAXBUTTON/HTCLOSE`
   （最大化按钮在最大化状态仍为 `HTMAXBUTTON`）；标题空白 `HTCAPTION`；四边四角
   `HTLEFT/HTRIGHT/HTTOP/HTBOTTOM/HTTOPLEFT/…`；全部只在 `platform/dwm.hpp` 里判。
6. **WM_NCCALCSIZE**：Frameless 下移除标准边框但**保留 DWM 阴影与缩放动画**（返回 `WVR_ALIGN*`
   或 `0` 视需要，不能把阴影裁掉）。
7. **截图不许越界**：`DwmExtendFrameIntoClientArea` 的 `MARGINS` 用 `{1,1,1,1}`；
   取窗口边界必须用 `DwmGetWindowAttribute(DWMWA_EXTENDED_FRAME_BOUNDS)`（不是 `GetWindowRect`）；
   抓图用 `PrintWindow(hwnd, hdc, PW_RENDERFULLCONTENT = 2)`；截图区域不得出现窗口外的桌面内容。
8. **验收**（每条给证据）：
   a) 三键 hover 前/后各一张截图 + 关闭键 hover 的像素取色 **= `#C42B1C`**、图标 **= `#FFFFFF`**；
   b) 同一交互 t=0/t+80ms 的数值或像素证明"渐变而非瞬变"（R6）；
   c) 命中探针逐点返回 `HTSYSMENU / HTMINBUTTON / HTMAXBUTTON / HTCLOSE / HTCAPTION / HTLEFT…` 表格；
   d) 图标区单击弹出系统菜单（截图），双击关闭窗口（退出码 0）；
   e) `EXTENDED_FRAME_BOUNDS` 与 `PrintWindow(2)` 抓图四周无窗口外像素（与屏幕截图比对）；
   f) 双配置构建绿、关窗 <2s。
"""

if '## R13 —' not in t:
    t = t.rstrip('\n') + '\n' + r13
    out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
    open(p, 'wb').write(out)
    print('R13 added, bytes =', len(out))