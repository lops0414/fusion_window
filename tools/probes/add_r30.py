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

# 1) API_DESIGN.md：加"窗口边框是 App 的职责"一节
p = os.path.join(root, 'docs', 'API_DESIGN.md')
t, bom, crlf = read(p)
anchor = '### 属性 vs 方法（硬边界）'
assert t.count(anchor) == 1
section = """### 窗口边框与系统外观是 `App` 的职责，不是各 app 的

`DwmExtendFrameIntoClientArea` / 深色模式 / 标题栏与边框颜色，全部由 `ui::App` 统一处理，
对外同样是**属性**（R29），不是 `SetFrame()` 之类的方法：

```cpp
ui::App app({ .title = L"Hello", .size = { 520, 360 } });

app.frame = ui::FrameStyle{
    .extendIntoClientArea = true,   // 把 DWM 边框扩进客户区（自绘标题栏的前提）
    .customCaption        = true,   // 标题栏由框架画（命中测试走 platform 层）
    .darkMode             = true,   // DWMWA_USE_IMMERSIVE_DARK_MODE
    .captionColor         = ui::rgb(0x202020),
    .borderColor          = ui::rgb(0x2A2A2A),
};
```

规则：

- **唯一入口**：所有 DWM 调用收在 `platform/dwm.hpp`，只有 `App` 调它；
  `demo.cpp` / `gallery.cpp` 里**不许**再出现 `DwmExtendFrameIntoClientArea` /
  `DwmSetWindowAttribute`。
- **可不可以**把控件放到非客户区是另一件事（见 `customCaption` 的扩展点）；
  **想不想**用它由用户通过 `app.frame` 决定，默认关（系统标题栏 + 系统三键）。
- 运行期改 `app.frame` 也要生效：DWM 调用在窗口线程执行（帧边界提交，R27），
  属性写本身仍是原子/无锁。
- 命中测试（`HTCLOSE`/`HTMAXBUTTON`/`HTLEFT`…）由 `platform` 层根据
  `app.frame.customCaption` 统一返回，不许每个 app 各写一份 `WM_NCHITTEST`。
- `demo` 是 `customCaption = true` 的第一个使用方；`gallery` 用默认（系统边框）。
  两者都必须经 `ui::App` 建窗，这是 v2 第 3 步的验收项。

"""
t = t.replace(anchor, section + anchor)
write(p, t, bom, crlf)
print('API_DESIGN: frame section added')

# 2) AGENTS.md 追加 R30
p2 = os.path.join(root, 'AGENTS.md')
t2, bom2, crlf2 = read(p2)
r30 = """
## R30 — 窗口边框/系统外观由 `ui::App` 统一支持，不许各 app 自己调 DWM

- `ui::App` **必须原生支持** `DwmExtendFrameIntoClientArea`、深色模式、
  标题栏/边框颜色，并以**属性**暴露（R29）：`app.frame = ui::FrameStyle{ ... }`，
  不许出现 `app.SetFrame(...)` / `app.EnableCustomCaption()` 这类方法。
- **唯一入口**：所有 DWM 调用集中在 `platform/dwm.hpp`，只有 `App` 调用它；
  `src/demo.cpp`、`src/gallery.cpp` 里**禁止**出现 `DwmExtendFrameIntoClientArea`、
  `DwmSetWindowAttribute`、`DwmGetWindowAttribute`（读标题栏按钮矩形的调试代码也要收进 platform）。
- **能力 ≠ 默认**：能不能把控件放进非客户区是一回事，用户想不想是另一回事。
  默认关（系统标题栏 + 三键）；用户写 `customCaption = true` 才走自绘路径。
  判定非客户区命中（`HTCLOSE`/`HTMAXBUTTON`/`HTLEFT`…）由 platform 层按
  `app.frame.customCaption` 统一返回，不许每个 app 各写一份 `WM_NCHITTEST`。
- 运行期改 `app.frame` 必须生效：属性写是原子的，DWM 调用在窗口线程执行（帧边界提交，R27）。
- 验收：`grep -r "DwmExtendFrameIntoClientArea|DwmSetWindowAttribute" src/ include/`
  只允许命中 `include/platform/dwm.hpp`（以及 `ui/app.hpp` 里对它的调用）；
  `demo` 与 `gallery` 都必须经 `ui::App` 建窗；两配置构建 + 画廊自检 + demo 关窗全绿。
"""
if '## R30 —' not in t2:
    t2 = t2.rstrip('\n') + '\n' + r30
    write(p2, t2, bom2, crlf2)
    print('R30 added')