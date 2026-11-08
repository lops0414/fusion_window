import os

p = r'D:\contribute\fusion_window\docs\API_DESIGN.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

anchor = '**M2（第 6 步结束时）—— gallery 页面走 catalog + facade**'
assert t.count(anchor) == 1
extra = """**M1b（与 M1 同一步交付）—— 自绘标题栏 + 菜单栏必须换成库控件**

demo 现在的标题栏（`g_CaptionHeight`、`GetCaptionButtonBounds`、`HTCLOSE/HTMAXBUTTON` 判定）
和菜单（`g_MenuItems`/`g_MenuStartX` 手绘 + 手算命中）全部是**自己画的**。
迁移后必须由库控件承担，且**功能完全一致**：

| 现在的行为 | 迁移后由谁提供 |
| --- | --- |
| 标题栏高度/DPI/深色 | `ui::TitleBar`（属性：`title`/`height`/`darkMode`，内部读 `platform::CaptionButtonBounds`） |
| 最小化/最大化/关闭三键 + 悬停/按下态 | `ui::TitleBar` 内建三个 `ImageButton`（`OnMinimize/OnMaximize/OnClose` 事件） |
| 拖拽移动、双击最大化、边缘 resize、系统菜单(Alt+Space) | `TitleBar` 通过 `platform/dwm.hpp` 的命中契约（`app.frame.customCaption`）统一返回，不在 demo 里写 `WM_NCHITTEST` |
| 菜单栏（文件/编辑/视图/帮助） | `ui::MenuBar` + `ui::Menu`（数据驱动：`MenuBar::items = { {L"文件(F)", {...}}, ... }`） |
| 菜单展开/收起、悬停切换、键盘导航、加速键 | `MenuBar` 负责（事件：`OnMenuOpened/Closed/Triggered`），demo 只处理 `OnTriggered` 的业务 |
| 标题栏与菜单栏二合一（共处一行） | `ui::TitleBar` 允许内嵌 `MenuBar`（`titlebar.Add<ui::MenuBar>(...)`）或 `MenuBar` 作为标题栏的右侧区域 |

验收：
1. `src/demo.cpp` 里不再出现 `g_MenuItems`/`g_MenuStartX`/`GetCaptionButtonBounds`/
   `HTCLOSE`/`HTMAXBUTTON`/`WM_NCHITTEST`（全部收进 `platform/dwm.hpp` 与 `ui/title_bar.hpp`）；
2. 功能逐条对拍：拖拽、双击最大化、三键、边缘 resize、四个菜单、加速键、Alt+Space、
   深色/DPI 缩放；每一项都要有截图或消息探针取证（例如发 `WM_NCHITTEST` 断言命中 `HTCLOSE`）；
3. `TitleBar`/`MenuBar` 只能用公开 API 组合现有控件（`ImageButton`/`TextBlock`/`Popup`），
   不许在控件内部再写一套 D2D 手绘；标题栏背景/分隔线走 `SurfaceStyle`（已有）。

"""
t = t.replace(anchor, extra + anchor)
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('M1b added')