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
config.noRedirectionBitmap = true;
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

1. **两行 band**：正式路径里 App 建窗后会自动 `SWP_FRAMECHANGED`；自己接平台
   `BeginUiWindow` 的代码仍需显式触发一次（坑位 1）。
2. **root 内容偏 2px**：App 拥有场景时 root 矩形是 `(-2,-2,w+2,h+2)`；用
   `Root(ui::Column{ .padding = 2 })` 校准到 `(0,0)`。
3. **NC 消息被吞 → 三键 hover 卡住**（R51）：不要 `return true` 吞
   `WM_NCMOUSEMOVE`/`WM_NCMOUSELEAVE`，不要 `SetCapture`，不要用控件盖住三键。
4. **三键不出现**：System + 扩展帧下三键由 DWM 画在交换链/DComp 内容**之下**，
   caption 带里任何不透明像素都会盖住它们。`ui::App` 现在提供正式路径（见第六节）：
   客户区从窗口顶端开始时自动拆层——内容层 `SwapChain` 只画 caption 以下的主题背景，
   caption 带保持透明；场景层 `Composition` 清屏透明。平台还会把 DWM 三键矩形
   **逐层擦成透明**（`UiWindowConfig::protectDwmCaptionButtons`），所以即使 app 在
   band 上画了不透明像素，三键像素也不会被盖住。band 的视觉右端仍应止于三键左边界
   （R7），不要故意把内容画进按钮区。
5. **菜单宽度**：MenuBar 没有 SizeHint，Row 里必须给 `preferredWidth`。
6. **菜单 hover 空转（已修）**：`MenuBar` 的 `flyoutAlpha` 初值已改为 0，
   `WantsFrameTick()` 只在真有动画/真在等 120ms 收起时为 true；只放一个 MenuBar 的
   空场景静止 3s 的 CPU 增量实测 0ms（`artifacts/selftest/menubar_idle.txt`）。
7. **band 双态（R47）**：`MenuBar` 现在有 `Property<bool> bandActive`（推荐用法）：
   ```cpp
   // 每帧按“指针是否在 band 内”写；关弹层但指针仍在 band 内时保持 true。
   menu.bandActive = PointerInBand(hwnd);
   ```
   `false` = 不画菜单标签、不参与命中、`WantsFrameTick=false`；
   `true` = 菜单标签 150ms 淡入（动画中途反向从当前进度）。
   默认 `true` 保持 demo/gallery 的“指针进带内才激活”旧语义。
8. **DPI**：几何全用 DIP；只有 `CaptionButtonBounds/GetClientRect/SM_CXSIZE`
   是物理像素，除以 `dpi/96`。
9. **clearColor**：正式路径会把交换链 clear 覆盖成透明（caption 带要透出 DWM），
   内容区由框架在 caption 以下铺主题背景；app 不需要自己设透明，也不要在 band 上
   覆盖不透明像素。

## 六、Framework 的 System 三键正式路径（R52）

`ui::App` 在下面三个条件同时成立时自动采用受支持的层结构，app **不需要自己拼三层**：

1. `App(config, hooks)` 且不设 `hooks.buildHost`（App 拥有场景）；
2. `config.layers` 为空（没有手工层）；
3. `config.frame.window == WindowFrame::System && config.frame.extendIntoClientArea`。

App 内部自动完成：

| 动作 | 值 |
| --- | --- |
| `config.noRedirectionBitmap` | `true`（正式路径不依赖重定向位图；只有 demo 的原生子控件场景才用 `false`） |
| `captionHeightLogical <= 0` | 默认 `StandardCaptionHeight(nullptr)`（96DPI 物理像素 == DIP） |
| 窗口背景（swapchain clear） | 透明（caption 带必须能透出 DWM） |
| 内容层 | `Surface::SwapChain` + `Role::App`：只在 `y ≥ captionHeight` 铺主题背景 |
| 场景层 | `Surface::Composition` + `Role::Host`：清屏透明，band 标题/菜单/正文画在这里 |
| 三键保护 | `protectDwmCaptionButtons = true`：每层画完后把 DWM 三键矩形擦成透明 |
| NC 重算 | 建窗后自动 `SWP_FRAMECHANGED`（客户区真的从窗口顶端开始，不需要 app 再调） |

`true` 下没有重定向位图，也就不需要 R7 的黑色 hack：DWM 直接合成窗口内容，
caption/三键在 DComp 内容之下；上面的层拆分让 caption 带保持透明，
`protectDwmCaptionButtons` 再把三键矩形逐层擦透明，因此三键像素与
`noRedirectionBitmap=false` 时同样可见（实测 `noRedirect=1 visible=1`）。
正式路径会强制把 `noRedirectionBitmap` 置 `true`（调用方给 `false` 也会被覆盖），
demo 是唯一例外（它走外部宿主，不经过这条路径）。

因此 app 侧只需要：`config.frame.extendIntoClientArea = true` 且
`config.noRedirectionBitmap = true`，内容/Canvas 从 `captionHeight` 开始画，
band 上**不要**铺不透明背景（band 视觉右端止于三键左边界）。
`config.layers` 非空时 App 尊重调用方的完整层配置，不套用上面的拆分。

> 反例：只有 demo（`ui_demo` / `fusion_window`）因为有原生 Win32 子控件必须
> `noRedirectionBitmap=false`；那是特例，不是本正式路径的前提。

证据：`artifacts/selftest/system_caption_visible.txt`（最小 App + 一个 Canvas，
`visible=1 hit=1 noOffset=1 maxRestore=1 close=0 noRedirect=1 pass=1`，整窗截图
`artifacts/template/system_caption_visible.png`）。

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

## 重定向位图（用户 2026-11-12 明确纠正）
- **只有 demo（`fusion_window`）**因为有原生 Win32 子控件，才需要 `config.noRedirectionBitmap = false`。
- **其它所有用例 / 模板 / 新程序一律 `config.noRedirectionBitmap = true`（即"不要重定向位图"）**，
  这样不需要黑色 hack，DWM 直接合成，三键与客户区关系更干净。
- 模板 `examples/caption_canvas_window.cpp` 必须用 `true`；文档里不要把 demo 的 `false` 当通用做法抄。
