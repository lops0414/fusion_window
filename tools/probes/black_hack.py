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


root = r'D:\contribute\fusion_window'

# 1) docs/WINDOW_LAYER.md 追加"黑色 hack"一节
p = os.path.join(root, 'docs', 'WINDOW_LAYER.md')
t, bom, crlf = read(p)
if '黑色 hack' not in t:
    section = """
## 黑色 hack：DWM 边框扩展 + 经典 Win32 控件共存

`DwmExtendFrameIntoClientArea` 打开之后，DWM 会把「标题栏/边框」画在客户区的**下层**，
而经典 Win32 控件（`DefWindowProc` 画的非客户区、`WM_ERASEBKGND` 的默认刷子、
`SetWindowTheme` 的主题绘制的滚动条/按钮）仍按老规则工作。两边同时生效时会出现：

- 扩展出来的区域在**重绘前是黑/白噪声**（DWM 还没合成，GDI 先擦了一遍）；
- 经典控件的背景刷是系统色，和自绘内容颜色不一致，出现一条"白边/灰边"；
- 拖动/最大化/切换 DPI 时闪白或残留旧帧。

解决这套问题的惯例（俗称**黑色 hack**）就是让"底层"统一成黑色：

1. **类背景刷黑**：`SetClassLongPtrW(hwnd, GCLP_HBRBACKGROUND, (LONG_PTR)GetStockObject(BLACK_BRUSH))`，
   或者 `WM_ERASEBKGND` 里 `FillRect(..., BLACK_BRUSH)` 并 `return 1`；
   DWM 的边框在黑色上合成不会出现白边。
2. **`SetWindowTheme(hwnd, L"", L"")`**：关掉经典控件对非客户区/滚动条的视觉主题绘制，
   避免系统主题色穿透到自绘层；需要主题的控件再单独打开。
3. **`WM_NCCALCSIZE` / `WM_NCACTIVATE` 必须透传给 `DefWindowProc`**（有边框窗口），
   只在 `WM_NCHITTEST` 上按 `app.frame.customCaption` 决定是否接管；
   透传之前不要自己算客户区，否则 DWM 画的标题栏会和客户区错位。
4. **`DwmDefWindowProc`**：自绘标题栏时用它兜底处理系统菜单/最大化按钮等系统行为，
   不要自己实现 `HTMAXBUTTON` 的 `SC_MAXIMIZE`。
5. **不要给扩展区域填浅色**：浅色底 + DWM 合成会出现"半透明白雾"，
   在 200% DPI 下尤其明显（实测过一次，看起来像整窗蒙了一层灰）。
6. 用户可配置的 `captionColor` 走 `DWMWA_CAPTION_COLOR`，**不要**用它去刷客户区背景。

我们的落法（R30）：

- 这一整套收在 `platform/dwm.hpp` 的 `ApplyFrameStyle(hwnd, style)` 里，`ui::App` 调用；
- `WindowFrame::System`（demo 就是这种）：黑色 hack 只用于**消除闪烁/白边**，
  标题栏与三键仍是 DWM 画；`WM_NCCALCSIZE`、`WM_NCACTIVATE`、`WM_NCHITTEST` 全部透传；
- `WindowFrame::Frameless`：`WM_NCCALCSIZE` 才由我们接管（客户区铺满整窗），
  但仍要 `DwmDefWindowProc` 兜底；
- 断言/探针：切到 System 后 `WM_NCHITTEST(标题栏右上角)` 必须返回 `DefWindowProc` 的结果
  （`HTCLOSE`/`HTMAXBUTTON` 由系统给），不许我们伪造。

"""
    t = t.rstrip('\n') + '\n' + section
    write(p, t, bom, crlf)
    print('WINDOW_LAYER.md: black hack added')

# 2) AGENTS.md R30 追加一句指向
p2 = os.path.join(root, 'AGENTS.md')
t2, bom2, crlf2 = read(p2)
old = """- 运行期改 `app.frame` 必须生效：属性写是原子的，DWM 调用在窗口线程执行（帧边界提交，R27）。"""
new = """- **黑色 hack 必须做对**（见 `docs/WINDOW_LAYER.md`「黑色 hack」）：
  类背景刷黑 / `WM_ERASEBKGND` 填黑、`SetWindowTheme(hwnd, L"", L"")` 关掉非客户区主题绘制、
  `WM_NCCALCSIZE`/`WM_NCACTIVATE` 对 `WindowFrame::System` **必须透传**给 `DefWindowProc`，
  自绘标题栏时用 `DwmDefWindowProc` 兜底；不给扩展区填浅色（浅色 + DWM 合成会出现白雾，200% DPI 更明显）。
  这一整套只允许出现在 `platform/dwm.hpp::ApplyFrameStyle()`，`ui::App` 调用，app 层不许各写一份。
- 运行期改 `app.frame` 必须生效：属性写是原子的，DWM 调用在窗口线程执行（帧边界提交，R27）。"""
assert t2.count(old) == 1, t2.count(old)
t2 = t2.replace(old, new)
write(p2, t2, bom2, crlf2)
print('R30: black hack clause added')