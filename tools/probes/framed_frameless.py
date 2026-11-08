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

# 1) AGENTS.md：R30 追加"有边框/无边框"硬规则
p = os.path.join(root, 'AGENTS.md')
t, bom, crlf = read(p)
old = """- **能力 ≠ 默认**：能不能把控件放进非客户区是一回事，用户想不想是另一回事。
  默认关（系统标题栏 + 三键）；用户写 `customCaption = true` 才走自绘路径。"""
new = """- **有边框 / 无边框必须是 App 的两个模式，不许混淆**（`ui::WindowFrame::System` /
  `ui::WindowFrame::Frameless`，默认 `System`）：
  - **有边框窗口**：标题栏与**最小化/最大化/关闭三键全部交给 DWM 画**。
    我**们绝不自绘**三大金刚键、也不许在客户区画一条假标题栏。
    我们的职责只有：`DWMWA_CAPTION_COLOR`/`DWMWA_BORDER_COLOR`/`DWMWA_USE_IMMERSIVE_DARK_MODE`
    这类"调色"属性，以及把 `WM_NCHITTEST` 原样交回 `DefWindowProc`。
  - **无边框窗口**（`Frameless`，且必须同时 `customCaption = true`）：
    才允许出现 `ui::TitleBar` 与内建的最小化/最大化/关闭三个 `ImageButton`；
    此时拖拽/双击最大化/边缘 resize/`Alt+Space` 的命中由 `platform/dwm.hpp` 统一返回，
    不许每个 app 自己写 `WM_NCHITTEST`。
  - 断言：`TitleBar` 只能在 `Frameless` 下创建（`aver::verify`），
    在 `System` 模式下构造它直接失败——不给"先画着再说"留口子。
- **能力 ≠ 默认**：能不能把控件放进非客户区是一回事，用户想不想是另一回事。
  默认 `System`（系统标题栏 + DWM 三键）；只有显式 `Frameless` 才走自绘路径。"""
assert t.count(old) == 1, t.count(old)
t = t.replace(old, new)
write(p, t, bom, crlf)
print('R30 extended: framed vs frameless')

# 2) docs/API_DESIGN.md：FrameStyle 示例 + M1b 修正
p2 = os.path.join(root, 'docs', 'API_DESIGN.md')
t2, bom2, crlf2 = read(p2)

old2 = """```cpp
ui::App app({ .title = L"Hello", .size = { 520, 360 } });

app.frame = ui::FrameStyle{
    .extendIntoClientArea = true,   // 把 DWM 边框扩进客户区（自绘标题栏的前提）
    .customCaption        = true,   // 标题栏由框架画（命中测试走 platform 层）
    .darkMode             = true,   // DWMWA_USE_IMMERSIVE_DARK_MODE
    .captionColor         = ui::rgb(0x202020),
    .borderColor          = ui::rgb(0x2A2A2A),
};
```"""
new2 = """```cpp
ui::App app({ .title = L"Hello", .size = { 520, 360 } });

// 默认：有边框窗口。标题栏与三键由 DWM 画，我们只管调色，绝不自绘。
app.frame = ui::FrameStyle{
    .window               = ui::WindowFrame::System,
    .darkMode             = true,                   // DWMWA_USE_IMMERSIVE_DARK_MODE
    .captionColor         = ui::rgb(0x202020),      // DWMWA_CAPTION_COLOR
    .borderColor          = ui::rgb(0x2A2A2A),      // DWMWA_BORDER_COLOR
};

// 无边框窗口（例如启动器/播放器/自绘标题栏的专用程序）才自绘三键：
app.frame = ui::FrameStyle{
    .window               = ui::WindowFrame::Frameless,
    .extendIntoClientArea = true,   // DWM 边框扩进客户区（自绘标题栏的前提）
    .customCaption        = true,   // 由 ui::TitleBar 提供标题栏与三键
    .darkMode             = true,
};
```

**铁律**：`WindowFrame::System` 下**绝不自绘**最小化/最大化/关闭三键，也不画假标题栏；
`WM_NCHITTEST` 原样交回 `DefWindowProc`，尊重 DWM 的绘制与命中。只有在
`WindowFrame::Frameless` 下才允许 `ui::TitleBar` 与内建三键（`TitleBar` 构造时断言）。"""
assert t2.count(old2) == 1, t2.count(old2)
t2 = t2.replace(old2, new2)

old3 = """| 最小化/最大化/关闭三键 + 悬停/按下态 | `ui::TitleBar` 内建三个 `ImageButton`（`OnMinimize/OnMaximize/OnClose` 事件） |"""
new3 = """| 最小化/最大化/关闭三键 + 悬停/按下态 | **仅 `WindowFrame::Frameless`**：`ui::TitleBar` 内建三个 `ImageButton`（`OnMinimize/OnMaximize/OnClose`）；`WindowFrame::System` 下**不出现**这三个键（DWM 画） |"""
assert t2.count(old3) == 1, t2.count(old3)
t2 = t2.replace(old3, new3)

old4 = """| 标题栏与菜单栏二合一（共处一行） | `ui::TitleBar` 允许内嵌 `MenuBar`（`titlebar.Add<ui::MenuBar>(...)`）或 `MenuBar` 作为标题栏的右侧区域 |"""
new4 = """| 标题栏与菜单栏二合一（共处一行） | **仅 `Frameless`**：`ui::TitleBar` 允许内嵌 `MenuBar`（`titlebar.Add<ui::MenuBar>(...)`）；`System` 模式用 `ui::MenuBar` 单独一条（系统标题栏下面） |"""
assert t2.count(old4) == 1, t2.count(old4)
t2 = t2.replace(old4, new4)

# M1b 验收补一条
old5 = """3. `TitleBar`/`MenuBar` 只能用公开 API 组合现有控件（`ImageButton`/`TextBlock`/`Popup`），
   不许在控件内部再写一套 D2D 手绘；标题栏背景/分隔线走 `SurfaceStyle`（已有）。"""
new5 = """3. `TitleBar`/`MenuBar` 只能用公开 API 组合现有控件（`ImageButton`/`TextBlock`/`Popup`），
   不许在控件内部再写一套 D2D 手绘；标题栏背景/分隔线走 `SurfaceStyle`（已有）。
4. **有边框窗口不许出现自绘三键**：`demo` 用 `Frameless` 才允许 `TitleBar`；
   另外造一个 `System` 模式的示例（gallery 或 hello_app）验证"系统标题栏 + DWM 三键"路径，
   并断言在 `System` 下创建 `TitleBar` 会失败（`aver::verify`）；`WM_NCHITTEST` 在 `System`
   下必须返回 `DefWindowProc` 的结果（探针验证）。"""
assert t2.count(old5) == 1, t2.count(old5)
t2 = t2.replace(old5, new5)

write(p2, t2, bom2, crlf2)
print('API_DESIGN updated: framed vs frameless')