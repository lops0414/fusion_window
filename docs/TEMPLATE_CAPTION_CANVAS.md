# 复制即用模板：标题 + 菜单 band + Canvas（R52）

`examples/caption_canvas_window.cpp` 是一个**单文件、可复制**的窗口模板：

- `WindowFrame::System` + `extendIntoClientArea`，客户区从窗口顶端开始；
- **一行 band**：应用图标(16DIP) → 标题 → `MenuBar`（File / Edit / View），整体贴左；
- 三键仍由 DWM 画、系统处理点击（模板不画三键）；band 右端止于 `CaptionButtonBounds().left`；
- band 整条由平台返回 `HTCAPTION`（可拖）；图标命中由 `windowProc` 回 `HTSYSMENU`；
- 内容区一个 Canvas：band 背景/图标/标题 + 网格 + 渐变 + 两个形状 + `globalAlpha`；
- 默认**静态**：只在客户区尺寸/DPI/带高变化时重画。

## 一、三步复制法

1. 复制 `examples/caption_canvas_window.cpp` → 例如 `examples/my_window.cpp`。
2. 改两处常量：`kAppTitle`（band 标题）和 `MenuItems()`（菜单项与 flyout 子项）。
3. 在 `CMakeLists.txt` 加 target：

```cmake
add_executable(my_window WIN32 "${CMAKE_CURRENT_SOURCE_DIR}/examples/my_window.cpp" ${FUSION_HEADERS})
target_link_libraries(my_window PRIVATE fusion_ui)
target_link_options(my_window PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(my_window PRIVATE "/bigobj")
```

## 二、关键代码

### 1) 窗口外观（System + 扩展帧）

```cpp
config.frame.frameless = false;
config.frame.extendIntoClientArea = true;
config.frame.customCaption = false;
config.frame.captionHeightLogical = platform::dwm::StandardCaptionHeight(nullptr);
config.captionHeight = config.frame.captionHeightLogical;
config.noRedirectionBitmap = false;
```

建窗后再调用一次：

```cpp
SetWindowPos(hwnd, nullptr, 0,0,0,0,
    SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
```

这一步是**坑位 1**：`extendIntoClientArea` 是创建后才落地的，不显式重算 NC 区，
客户区仍从系统标题栏下方开始，会出现"系统 caption + 自绘 band"两行。

### 2) band 布局

```cpp
auto& root = app.Root(ui::Column{ .gap = 0, .padding = 2 });   // 坑位 2
auto& band = root.Add(ui::Row{ .gap = 4, .padding = 0 });
band.preferredHeight = captionDip;
band.Add<ui::TextBlock>(icon...);          // 16DIP 字体图标，enabled=false
band.Add<ui::TextBlock>(title...);         // caption 字体、垂直居中、enabled=false
auto& menu = band.Add<ui::MenuBar>({ .items = MenuItems() });
menu.preferredWidth = 300.0f;              // MenuBar 没有"按项自然宽"，必须给宽度
menu.floatingLane = true;                  // 不参与卡片裁剪
menu.popupLane = true;                     // flyout 走 Popup lane，压在内容之上
```

`enabled=false` 只关闭控件命中（标题/图标不能挡住 band 拖动与 MenuBar），不影响绘制。
band 的图标/标题实际由 Canvas 在 band 区域画（同一行、同一基线），Row 只负责给
MenuBar 预留"图标 + 标题"的宽度；这样菜单起点紧跟标题，不会甩到中间。

### 3) 菜单命中带（R7/R14）

```cpp
frame.captionContentRect = D2D1::RectF(0, 0,
    std::min(kMenuHitRight, ButtonsLeftDip(hwnd, width)), caption);
```

右端必须夹到三键左边界；整条 band 的可拖区由平台按 `HTCAPTION` 给
（x ∈ [0, 三键左边界)），`captionContentRect` 只标记菜单标签的命中区。

### 4) 一个 Canvas

Canvas 覆盖整个客户区，绘制顺序：背景 → band 底/1px 分隔线 → 图标/标题 →
（y ≥ caption 的）渐变、网格、两个形状、状态行。这样 band 与内容在**同一个
Canvas** 上，保证 band 顶在客户区 y=0、标题与菜单同一行。

Canvas 没有渐变对象，竖直渐变用 64 条细横条拼；整圆用
`roundRect(半径=半边长)`（`arc(0..2π)` 的 start==end 由 D2D 补圆心，实测偏移）。

`onFrame` 里只在尺寸/DPI/带高变化时 `ctx.reset()` + 重画。

### 5) 图标 `HTSYSMENU`

```cpp
hooks.windowProc = [](HWND hwnd, UINT msg, WPARAM, LPARAM lParam, LRESULT& result) {
    if (msg != WM_NCHITTEST) return false;      // NC 鼠标消息一律不碰（R51）
    POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    ScreenToClient(hwnd, &pt);
    if (!PointInAppIcon(state, hwnd, pt)) return false;
    result = HTSYSMENU;                          // 单击系统菜单、双击关闭
    return true;
};
```

## 三、常见坑

1. **两行 band**：必须显式触发一次 `SWP_FRAMECHANGED`（坑位 1）。
2. **root 内容偏 2px**：App 拥有场景时 root 矩形是 `(-2,-2,w+2,h+2)`；用
   `Root(ui::Column{ .padding = 2 })` 校准到 `(0,0)`。
3. **NC 消息被吞 → 三键 hover 卡住**（R51）：不要 `return true` 吞
   `WM_NCMOUSEMOVE`/`WM_NCMOUSELEAVE`，不要 `SetCapture`，不要用控件盖住三键。
4. **三键不出现**：System + 扩展帧下三键由 DWM 画。本模板实测 DWM 的
   `DWMWA_CAPTION_BUTTON_BOUNDS` 有值、`WM_NCHITTEST` 也返回
   `HTMINBUTTON/HTMAXBUTTON/HTCLOSE`（点击可用），但像素未出现在 swapchain
   上（UiHost 与 DWM frame 的层级问题，demo 用另一套 Composition 层结构）。
   这是平台/宿主的层结构问题，模板没有绕过（见 `template_caption.txt` 的
   `dwmButtons=1` 只代表命中/动作可用）。
5. **菜单宽度**：MenuBar 没有 SizeHint，Row 里必须给 `preferredWidth`。
6. **鼠标 hover 常驻 tick**：`MenuBar` 的 `flyoutAlpha` 初值为 1.0，
   `WantsFrameTick()` 因此恒真 → 静止 CPU 不为 0（实测 ~200ms/3s）。
   需要修 `include/ui/components/menu_bar.hpp`（本模板不动组件）。
7. **DPI**：几何全用 DIP；只有 `CaptionButtonBounds/GetClientRect/SM_CXSIZE`
   是物理像素，除以 `dpi/96`。
8. **clearColor**：保持不透明主题背景；透明会让扩展帧露出 DWM 框架。

## 四、与规则的对应

| 规则 | 落点 |
| --- | --- |
| R7 二合一 / 整条带可拖 / 菜单命中带 | System + extend；band Row 同一行；`captionContentRect` 只标菜单 |
| R14 三键优先 | `ButtonsLeftDip()` 用 `DWMWA_CAPTION_BUTTON_BOUNDS`；菜单带夹到三键左边界 |
| R51 NC 消息转发 | `windowProc` 只处理 `HTCAPTION` 图标命中，其余 NC 消息原样 |
| R48 静止零重绘 | 无动画、无 wantsFrame；Canvas 只在尺寸变化时重画 |
| R52 带高/图标/默认尺寸 | `StandardCaptionHeight(hwnd)`；16DIP 图标；960×600 内容、居中 |

## 五、验收

```powershell
cmake --build build --config Release --target ui_caption_canvas
cmake --build build --config Debug   --target ui_caption_canvas
build\Release\ui_caption_canvas.exe
```

- 整窗截图：`artifacts/template/caption_canvas.png`；标题态/菜单态分别是
  `caption_title_state.png` / `caption_menu_state.png`。
- 证据：`artifacts/selftest/template_caption.txt`。
- 实测（2026-11-12，200% DPI）：`WM_NCHITTEST` 命中 `HTMIN/HTMAX/HTCLOSE`，
  最大化 `False→True→False`、最小化 `IsIconic=True`、关闭 exit=0 / 309ms；
  静止 3s CPU 增量 219ms（见坑位 6，未达 ≤30ms）。