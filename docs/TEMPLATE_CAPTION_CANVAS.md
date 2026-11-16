# 复制即用模板：标题 + 菜单 band + Canvas（R52 / R47）

`examples/caption_canvas_window.cpp` 是一个**单文件、可复制**的窗口模板：

- `WindowFrame::System` + `extendIntoClientArea`，客户区从窗口顶端 `y=0` 开始；
- **一条 band**（高 = `StandardCaptionHeight`）同时承载两种外观：
  - **标题态**：真实 **HICON** 应用图标（`SM_CXSMICON`）+ 标题；两者左边界与
    同 DPI 下 `ui::App` 默认 System caption 完全相同（`iconLeft = frame + padded`，
    192dpi 时可见左边 15px / 标题 54px），`MenuBar.bandActive=false`（不画、不命中、不要帧）；
  - **菜单态**：`File / Edit / View` 从 band 左端 `x=0` 贴左，图标+标题整体淡出；
- 指针进入**菜单栏矩形**（`y∈[0,captionH]`，`x∈[0,menuRight)`）→ 150ms 交叉淡入淡出；
  从菜单区移入 `[menuRight, 三键左界)` 的空白段 = 离开 band → 回标题态（`bandActive=0`、
  不请求帧）；空白段仍可拖（`HTCAPTION`），但**不切菜单态**；
  **关弹层但指针仍在菜单区 / 弹层内 → 保持菜单态**；
- 三键仍由 DWM 画、系统处理点击（模板不画三键）；band 视觉/命中右端止于 `CaptionButtonBounds().left`；
- 内容区只有一个 Canvas，从 `captionH` 开始、默认**静态**（R48）；
- 默认窗口 960×600 DIP（1280×800 的 0.75 倍），建窗后居中，不最大化。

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

### 1) 窗口外观（System + 扩展帧 + 不要重定向位图）

```cpp
config.frame.frameless = false;
config.frame.extendIntoClientArea = true;
config.frame.customCaption = false;
config.frame.captionHeightLogical = platform::dwm::StandardCaptionHeight(nullptr);
config.captionHeight = config.frame.captionHeightLogical;
config.noRedirectionBitmap = true;             // 正式路径：DWM 直接合成
```

`ui::App` 的 System 正式路径会再强制 `noRedirectionBitmap = true`、把交换链
clear 成透明、按 caption 以下铺内容层背景、并用 `protectDwmCaptionButtons`
逐层擦掉 DWM 三键矩形。app **不要**自己碰 DWM，也不要在 band 上铺不透明底。

### 2) band 布局：Overlay + 标题行 + MenuBar（同一行、同一 lane）

```cpp
auto& root = app.Root(ui::Column{ .gap = 0, .padding = 2 });   // 坑位 2
auto& band = root.Add<ui::Overlay>({});
band.preferredHeight = captionDip;

// 图标/标题的物理像素由 MeasureCaption(hwnd) 按系统度量算（见 2b）。
const CaptionMetrics m = MeasureCaption(state.hwnd);
auto& titleRow = band.Add<ui::Row>({ .gap = 0, .padding = 0 });
auto& iconLead = titleRow.Add<ui::Spacer>({ .width = m.IconLeftDip() });
auto& icon = titleRow.Add<ui::detail::CaptionIconWidget>(
    ui::detail::CaptionIconWidget::Options{ .hwnd = hwnd, .iconPixels = m.iconPixels,
        .leftMarginPixels = 0, .dpiScale = m.scale, .width = m.IconSizeDip(),
        .height = captionDip });
icon.preferredWidth = m.IconSizeDip(); icon.preferredHeight = captionDip;
icon.Component()->enabled = false;                              // 命中由 HTSYSMENU 管
auto& titleGap = titleRow.Add<ui::Spacer>({ .width = m.TitleGapDip() });
auto& title = titleRow.Add<ui::TextBlock>(title...);           // caption 字体，enabled=false

auto& menu = band.Add<ui::MenuBar>({ .items = MenuItems() });
menu.floatingLane = true;    // 不参与卡片裁剪（band/弹层都安全，坑位 7）
menu.popupLane = false;      // 避免 R48 每帧空转（坑位 6）
```

MenuBar **不要**放进标题 `Row` 里（否则菜单标签永远跟在标题后面，菜单态不贴左）；
用 `Overlay` 让两者叠在同一行，各占各的坐标。MenuBar 用显式 `bounds`：

```cpp
menu.bounds = D2D1::RectF(0, 0, std::min(kMenuHitRight, buttonsLeft), captionDip);
```

`captionContentRect` 使用同一矩形；右端必须夹到三键左界（R7/R14）。
`enabled=false` 只关闭标题/图标命中，不影响绘制与透明度。

### 2b) 真实 HICON + 与 System 原生 caption 同一左边界

**图标必须是 HICON，不是字体 glyph。** 模板在窗口创建前从 exe 的 `RT_GROUP_ICON #1`
加载（`LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, SM_CXSMICON, ...)`，
失败再 `LoadIconW(hInstance, ...)`，没有资源才 `LoadIconW(nullptr, IDI_APPLICATION)`），
写进 `config.iconSmall`；band 里用仓库现成的 `ui::detail::CaptionIconWidget`
（内部 `platform::icon::CreateIconBitmap` 做 HICON→D2D 位图）绘制，**不要自己再写一套**。
它仍是 `WidgetFacade`，所以 `icon.opacity` 与标题共用同一个 `1 - menuAlpha`。

**左边界不能写死 8/12**，基准是同一 DPI 下 `build\Release\ui_menu_test.exe`
（`ui::App` 默认配置、System 原生 caption，DWM 画图标/标题/三键）：

```cpp
const int frame  = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi);
const int padded = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
const int border = max(1, GetSystemMetricsForDpi(SM_CXBORDER, dpi));
const int iconPx = GetSystemMetricsForDpi(SM_CXSMICON, dpi);

iconLeftPx  = frame + padded;                                  // 192dpi: 5 + 8 = 13
titleLeftPx = iconLeftPx + iconPx + frame + border;            // 192dpi: 13+32+5+1 = 51
```

客户端原点比窗口可见左边右 2px（192dpi），所以屏幕像素：
`iconLeft = 2 + 13 = 15`，`titleLeft = 2 + 51 + 1(字体左 bearing) = 54`。
这两个数分别与 `ui_menu_test` 的 15 / 54 一致（误差 0px）。96dpi 下同一公式
`iconLeft = 4 + 4 = 8`，正是经典 Win32 caption 的图标左边距。
最大化时那条 2px 可见边框消失，屏幕像素变成 13 / 52；**客户端内坐标仍是 13 / 51**，
所以布局没有“最大化特判”，两种状态只差系统边框。

> **取证坑位**：`PrintWindow(hwnd, hdc, 2)` 在扩展帧窗口上把位图原点放在
> `WindowRect`（192dpi 比可见左边多 11px），直接读它的 x 会得到 26/65 的假数字。
> 必须用 `DwmGetWindowAttribute(DWMWA_EXTENDED_FRAME_BOUNDS)` 的**屏幕**像素。
> `artifacts/selftest/template_icon_probe.ps1` 同时截 `ui_menu_test` 与模板，输出
> `template_icon.txt` + `artifacts/template/caption_vs_reference.png`（上=原生，下=模板）。

### 2c) 激活区域 = 菜单栏矩形，不是整条 caption

`menuRect = RectF(0, 0, min(kMenuHitRight, buttonsLeft), captionDip)`。
`ObservePointer` 的 `inBand` 必须是 `menuRect`，**不能**用 `buttonsLeft`：

```cpp
const LONG menuRightPx = static_cast<LONG>(
    min(kMenuHitRight, static_cast<float>(buttonsLeft) / scale) * scale);
const bool inBand = pt.y >= 0 && pt.y < captionPx
    && pt.x >= 0 && pt.x < menuRightPx;   // ← 不是 buttonsLeft
```

- `[menuRight, buttonsLeft)` 是空白段：平台仍返回 `HTCAPTION`（整条带可拖），
  但 app 不置 `bandActive`、不画菜单、不请求帧；指针从菜单区进入空白段
  按“离开 band”处理 → 回标题态；
- 弹层打开时，指针在 `inPopupZone`（band 下方、`x<menuRight`）仍由
  `popupHoldsBand` 保持菜单态；
- `captionContentRect` 继续 = `menuRect`，不要又扩回三键。

### 3) 双态驱动（R47）

band 在 System 扩展帧下是**非客户区**：真实指针移动只来 `WM_NCMOUSEMOVE` /
`WM_NCMOUSELEAVE`（客户区才是 `WM_MOUSEMOVE`）。用 `hooks.windowProc` 观察这三条消息：

```cpp
if (msg == WM_NCMOUSEMOVE || msg == WM_NCMOUSELEAVE || msg == WM_MOUSEMOVE) {
    ObservePointer(state, hwnd);   // GetCursorPos + 几何判定 → 原子
    return false;                  // 绝不吞 NC 消息（R51）
}
```

注意**不要用 lParam 判带内**：平台会用合成 NC move 去驱动 DWM 三键
（`DriveDwmCaptionLeave`），只有 `GetCursorPos` 的当前位置是真的。
指针位置存原子，帧首 `onFrame` 落成 MenuBar 状态：

```cpp
bool wanted = inBand || (inPopupZone && menu.active);   // inBand 已夹到 menuRight
if (forceTitle) wanted = false;

menu.bandActive = wanted;                  // false→true 150ms 淡入；true→false 淡出
float titleAlpha = 1.0f - menu.menuAlpha;  // 图标与标题用同一个 alpha
icon.opacity = titleAlpha;
title.opacity = titleAlpha;
```

- `menu.bandActive=false`：不画菜单标签、不参与命中、`WantsFrameTick=false`；
- `menu.bandActive=true`：菜单标签 150ms 淡入（动画中途反向从当前进度）；
- 图标与标题是**一个整体**：写同一个 `titleAlpha`，不允许一个先没、一个还在；
- 指针进入弹层（band 下方）时 `menu.active` 仍为 true，band 保持菜单态，否则
  用户没法把指针移进弹层点条目；
- 指针离开 band：app 直接写 `bandActive=false`，不依赖宿主一定补 `OnHover(false)`
  （从 band 直接进三键时平台走 NC 三键分支，宿主可能收不到 hover 离开）。

### 4) Esc 只关弹层；失焦才回标题

MenuBar 自己的键盘 `Esc` 路径会 `Close(); DeactivateBand();`，即使指针还在 band
内也会把标题淡回来。模板在 `windowProc` 里消费 Esc，改成“点一下当前指针下的顶层菜单项”：

```cpp
if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && wParam == VK_ESCAPE
    && state.menuOpen && state.pointerInBand) {
    // 弹层已打开 + 指针在 band：用一次真实点击语义关闭（MenuBar 对已展开项是 Close()）
    PostMessageW(hwnd, WM_MOUSEMOVE, 0, xy);
    PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, xy);
    PostMessageW(hwnd, WM_LBUTTONUP, 0, xy);
    return true;    // 吞掉 Esc，宿主的 DeactivateBand 不会跑
}
```

`state.menuOpen` 由 `menu.OnMenuOpened/OnMenuClosed` 维护。
指针不在 band 内时 Esc 原样交回宿主（关弹层并回标题，符合 R47 的离开带语义）。
窗口失焦（`WM_ACTIVATE` 的 `WA_INACTIVE`）会置 `forceTitle`，回标题态；重新激活后
按指针位置重新判定。

### 5) 一个 Canvas（只占 caption 以下）

Canvas 的**内容坐标从 0 开始**，但组件的 `bounds.top` 必须是 `captionH`，这样渲染
原点落在 band 下面。模板里两件事必须一起做：

```cpp
// （a）真正的 CanvasComponent 指针在 ctx.canvas 上，不在 facade->Component() 上
if (auto* c = static_cast<UIComponent*>(state.canvas->ctx.canvas)) {
    c->bounds = D2D1::RectF(0, caption, width, height);   // 每帧确认（BuildHost 会先写成 (0,0,1,h)）
}
// （b）命令列表用内容区本地坐标（0,0 = 客户区 (0,caption)）
DrawCanvasScene(canvas, width, height - caption, tokens, face);
```

`Canvas` 的 facade 自己声明了一个 `component_` 成员，遮蔽了 `WidgetFacade` 的基类
成员，所以 `facade->Component()` 对它返回空；`ctx.canvas` 才是底层对象指针。
父 Overlay 的 `OverlayArrange` 会因此跳过 Canvas，初始 bounds 停在 `(0,0,1,h)`；
不每帧写回的话，画布会从客户区 `y=0` 开始，把 band 和标题一起盖住（坑位 8）。

Canvas 绘制顺序：背景 → `y=0` 的 1px 分隔线 → 渐变/网格/形状 → 状态行。
band 背景不归 Canvas 画（由 DWM caption 透出），所以不需要 `clearRect` band。

## 三、常见坑

1. **两行 band**：`extendIntoClientArea` 是创建后才落地；不显式
   `SWP_FRAMECHANGED`，客户区仍从系统 caption 下方开始。App 正式路径会自动做，
   自己接平台 `BeginUiWindow` 的代码要手动做一次。
2. **root 内容偏 2px**：App 拥有场景时 root 矩形是 `(-2,-2,w+2,h+2)`；用
   `Root(ui::Column{ .padding = 2 })` 校准到 `(0,0)`。
3. **NC 消息被吞 → 三键 hover 卡住 / DWM 淡出停在中值**（R51）：不要
   `return true` 吞 `WM_NCMOUSEMOVE`/`WM_NCMOUSELEAVE`，不要 `SetCapture`，
   不要用控件盖住三键。模板只观察，不拦截。
4. **三键看不见**：`noRedirectionBitmap=true` 时必须让 caption 带透明、
   内容从 `captionH` 开始；正式路径已经做了层拆分与 `protectDwmCaptionButtons`。
   不要把不透明内容画进三键矩形（band 右端仍夹到三键左界，R7）。
5. **菜单宽度**：MenuBar 没有 SizeHint，必须给显式 bounds（或 preferredWidth）；
   右端夹到三键左界。
6. **`popupLane=true` 会破坏 R48 静止零重绘**：Popup lane 的控件在弹层关闭后
   不会被 `AcknowledgeDraw` 清 dirty，宿主每帧都看到“有脏控件”，于是 60fps 空转
   （实测 3s CPU 172–344ms）。模板把 MenuBar 放普通内容 lane：弹层仍由 MenuBar
   自己在 `Render` 里画在正文之上；本模板没有诊断浮层，所以不需要 Popup lane。
   如果宿主开启诊断浮层且要求菜单压过它，需要自行评估这个取舍（R50/R48 优先）。
7. **MenuBar 用 Floating lane，但不要开 popupLane**：Floating 只影响命中所属 lane /
   卡片裁剪，标题行与菜单标签仍共用同一行几何；`popupLane` 才是 R48 空转的来源
   （见坑位 6）。Floating lane 让弹层不被卡片裁剪，band 视觉不变。
8. **Canvas 盖住 band / 原点错**：见 2.5。两条都必须遵守：
   `ctx.canvas->bounds.top = captionH`（每帧确认）+ 命令用内容本地坐标。
9. **Esc 回标题**：MenuBar 的键盘 Esc 会 `DeactivateBand`；模板消费 Esc 并走
   “点击同一项关闭”，指针仍在菜单区内时保持菜单态（R47）。
10. **静止空转**：`MenuBar` 只有在 band 激活时才可能有帧；标题态下
    `bandActive=false` 会同时关闭 `WantsFrameTick`。不要每帧无条件写
    `bandActive`/`opacity`（只在值变化时写，避免制造脏帧）。
11. **图标画成字体 glyph / 左边界写死**：System caption 的图标是 HICON，
    `X=2/8/26` 都不是原生位置。用 `MeasureCaption()` 的
    `frame + padded`（192dpi=13px 客户区）和 `CaptionIconWidget`；验收截图必须从
    `DWMWA_EXTENDED_FRAME_BOUNDS` 抓，不能信 `PrintWindow` 的 x（+11px 原点偏移）。
12. **Row.padding 不能当左边距**：`Row.padding` 同时缩上下，28DIP band 里放
    16DIP 图标会把图标挤歪。用 `Spacer` 宽度 + `Row.padding=0`。
13. **空白段也切菜单态**：`inBand` 若用 `buttonsLeft`，会把
    `[menuRight, buttonsLeft)` 的空白段算进 band（用户 2026-11-13 判不合格）。
    必须用 `menuRect.right`/`menuRightPx`；空白段仍是 `HTCAPTION`（可拖），
    但不画菜单、`bandActive=0`、不请求帧。

## 四、验收（2026-11-12，200% DPI，HEAD 构建）

```powershell
cmake --build build --config Release --target ui_caption_canvas
cmake --build build --config Debug   --target ui_caption_canvas
powershell.exe -NoProfile -ExecutionPolicy Bypass -File artifacts/selftest/template_band_probe.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File artifacts/selftest/template_icon_probe.ps1
```

真实鼠标（探针用 `SetCursorPos` + 真实 `mouse_event` 点击 + 真实 Esc）：

| 项 | 值 |
| --- | --- |
| 标题态 / 菜单态 band 像素差 | `4.64`（判据 >2） |
| 菜单态 vs Esc 后（指针仍在菜单区） | `0.00` → 仍菜单态 |
| 标题态 vs 三键→客户区之后 | `0.00` → 回标题态 |
| 菜单态 vs 弹层打开 | `3.28`（弹层可见） |
| band 激活区域 | `menuRight=480 < buttonsLeft=1642`；空白段悬停 = `title`，菜单区 = `menu`，`blankBandActive=0` |
| 空白段静止 | 悬停 `menuRight..buttonsLeft` 空白段 3s CPU `0ms`（不请求帧） |
| band_state 采样 | 47 行，中间值 34 个（0<a<1），终值 `titleAlpha=1.0000 / menuAlpha=0.0000` |
| DWM 三键 | 可见 glyph 74px；命中 `HTMINBUTTON/HTMAXBUTTON/HTCLOSE = 8/9/20` |
| 应用图标 | 真实 HICON（`WM_GETICON` 非空）；`iconLeft=15`、`refIconLeft=15`、`delta=0`；`iconSize=32x26` 与参照一致 |
| 标题左边界 | `titleLeft=54`、`refTitleLeft=54`、`delta=0`（参照 `ui_menu_test`，同 192dpi） |
| 图标命中 | 图标中心 `WM_NCHITTEST = HTSYSMENU(3)`；单击/双击交 `DefWindowProc`（R13） |
| 最大化 | 应用侧 `FUSION_TEMPLATE_MAXIMIZED=1`：可见 13/52（最大化无 2px 边框），**客户端内** 13/52 与还原态一致 |
| rows | 分隔线在 `captionH`（delta=1px） |
| noRedirect | `1`（App 正式路径强制 true） |
| 窗口 | 内容 `960×600` DIP |
| 静止 3s CPU 增量 | `0ms`（Release；外部 `TotalProcessorTime` 采样） |
| 关闭 | `exit=0`，多次复测 `63–90ms`（Release/Debug，均 <2s） |
| 双配置 | Release / Debug 均构建绿，探针均 `pass=1` |

`artifacts/selftest/template_caption.txt`：

```text
template caption=1 dualState=1 titleAlphaEnd=0/1 menuEnd=0/1 dwmButtons=1 rows=1 noRedirect=1 win=960x600 close=0 pass=1
bandRegion=menuOnly
```

`artifacts/selftest/template_band_region.txt`（空白段 vs 菜单区）：

```text
band_region menuRight=480 buttonsLeft=1642 blankHoverState=title menuHoverState=menu blankBandActive=0 pass=1
# diff: blankVsTitle=0.00 blankVsMenu=4.64 menuRegionVsMenu=0.00 menuRegionVsTitle=4.64
# blankX=1637 menuX=626 bandY=291 blankIdle3sMs=0
```

`artifacts/selftest/template_icon.txt`（图标/左边界像素，参照 `ui_menu_test`）：

```text
template_icon ref=ui_menu_test dpi=192 iconLeft=15 refIconLeft=15 deltaPx=0 iconSize=32x26 refIconSize=32x26 titleLeft=54 refTitleLeft=54 deltaPx=0 hicon=1 pass=1
# hit: WM_NCHITTEST at icon center (605,291) = 3 (HTSYSMENU=3), sysmenu=1
# maximized: visible iconLeft=13 titleLeft=52; clientRelative iconLeft=13 titleLeft=52; restored clientRelative=13/52; pass=1
```

截图（`artifacts/template/`，本地证据目录，不提交）：

- `caption_vs_reference.png`：**上=ui_menu_test 原生 caption，下=模板 caption**，
  同一 DPI、都从 `DWMWA_EXTENDED_FRAME_BOUNDS` 左边开始，图标左边界/标题起点对齐；
- `ref_menu_caption.png` / `template_caption.png`：对照图上下两半的原始裁剪；
- `band_1_title.png`：标题态（HICON 图标 + 标题，右上三键可见）；
- `band_2_menu.png`：指针进**菜单区**的菜单态（图标/标题消失，File/Edit/View 贴左）；
- `band_3_popup.png`：点开 File 的弹层；
- `band_4_esc_band.png`：Esc 关闭后指针仍在菜单区（仍菜单态，与 2 几乎逐像素一致）；
- `band_5_buttons_to_client.png`：指针移到三键再下移进客户区后的标题态（过渡播完）；
- `band_6_blank_no_menu.png`：指针在 `menuRight..buttonsLeft` 空白段 → **标题态**（图标+标题在、菜单不在）；
- `band_7_menu_region.png`：指针在 File/Edit/View 上 → **菜单态**。

复现：本机探针 `artifacts/selftest/template_band_probe.ps1` 与
`artifacts/selftest/template_icon_probe.ps1`（R12：证据脚本放本地 `artifacts/selftest`；
可用 `-Exe`/`-OutDir`/`-OutTxt` 指向 Debug 构建，输出 `template_caption_debug.txt` /
`template_icon_debug.txt` / `template_band_region_debug.txt`）。数值 trace 由
`FUSION_TEMPLATE_BAND_TRACE=<path>` 开关驱动，行格式：

```text
band_state t=<ms> inBand=0/1 bandActive=0/1 menuAlpha=0.0000 titleAlpha=1.0000
icon_geom dpi=192 iconPx=32 iconLeftPx=13 titleLeftPx=51 bounds=(12.0,0.0)-(28.0,28.0) iconRect=(12.0,6.0)-(28.0,22.0)
```

`icon_geom` 是**客户端 DIP** 的布局/命中矩形；`template_icon.txt` 里的
`iconLeft=15 / titleLeft=54` 是**窗口可见左边**的屏幕像素（客户端 + 2px 边框）。

## 五、与规则的对应

| 规则 | 落点 |
| --- | --- |
| R7 二合一 / 整条带可拖 / 菜单命中带 | System + extend；band 一行；`captionContentRect` 只标菜单；平台整条带 `HTCAPTION`；app 只在 `menuRect` 内激活菜单 |
| R14 三键优先 | `ButtonsLeftDip()` 用 `DWMWA_CAPTION_BUTTON_BOUNDS`；菜单右端夹到三键左界 |
| R46 图标+标题整体同 alpha | 两者都写 `1 - menuAlpha`，同一个 slot |
| R47 双态 / 关弹层保持菜单态 | `bandActive` + `menuRect` 指针几何；空白段=离开 band；Esc 走“点同一项关闭” |
| R48 静止零重绘 | 标题态 `bandActive=false`；不设 popupLane；只写变化值 |
| R51 NC 消息转发 | `windowProc` 只观察，不吞 NC 消息 |
| R52 带高/图标/默认尺寸 | `StandardCaptionHeight(hwnd)`；真实 HICON（`SM_CXSMICON`）+ 原生 `frame+padded` 左边界；960×600、居中；`noRedirect=true` |

## 六、重定向位图（2026-11-12 用户明确纠正）

- **只有 demo（`fusion_window`）**因为有原生 Win32 子控件，才需要
  `config.noRedirectionBitmap = false`。
- **其它所有用例 / 模板 / 新程序一律 `config.noRedirectionBitmap = true`**，
  不需要黑色 hack，DWM 直接合成，三键与客户区关系更干净。
- 模板 `examples/caption_canvas_window.cpp` 必须用 `true`；文档里不要把 demo 的
  `false` 当通用做法抄。