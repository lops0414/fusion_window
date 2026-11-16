# R53：`App` 的可选 chrome 装饰器（`ui::ChromeWindow` / `ui::FramelessWindow`）

`App` 必须先写，config/hooks 完全自由；chrome 只是一个 **pipe 装饰器**：

```cpp
ui::App app(config, hooks);
app.menus = {                                    // 菜单唯一来源
    { .text = L"文件(F)", .children = { { .text = L"退出", .command = 1 } } },
    { .text = L"编辑(E)", .children = { { .text = L"撤销", .shortcut = L"Ctrl+Z" } } },
};
auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 }) | ui::ChromeWindow;
form.Add<ui::TextBlock>({ .text = L"Hello" });
form.Add<ui::Button>({ .text = L"确定" });
return app.Run();
```

`FramelessWindow` 完全同形，只把 tag 换掉：

```cpp
auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 }) | ui::FramelessWindow;
```

- **标题**来自 `config.title`（band 的标题文本跟随 `app.title`）。
- **菜单**来自 `app.menus`（`Property<std::vector<MenuBar::Item>>`）。运行期赋值会在
  帧边界重建 `MenuBar`；空 vector = band 只显示图标 + 标题。
- 禁止 `ChromeWindow({ .title = ..., .menus = ... })`：tag 没有 Options，也没有
  `win.Root()`；用户不需要、也不应该再写一次 `app.Root`。
- `operator|` 返回 **content 容器引用**（与 `app.Root` 同形，可继续 `.Add<T>()`）；
  band 自动在 content 上方、占 `StandardCaptionHeight`；content 从 caption 下方开始。
- 用户 `Root(spec)` 的 `Column` spec（包括 `gap/padding`）**原样落到 content**；
  band 不继承用户 padding。

## 一、两种 facade

| | `ui::ChromeWindow` | `ui::FramelessWindow` |
| --- | --- | --- |
| 框架 | `WindowFrame::System` + `extendIntoClientArea` | `WindowFrame::Frameless` + `customCaption` |
| 三键 | DWM 自绘（R14/R51），band 只画到三键左界 | `ui::TitleBar` 自绘 E921/E922/E923（R13） |
| 图标 | 真实 HICON（`SM_CXSMICON`，窗口图标/`config.iconSmall`） | 同左，由 `TitleBar` HICON→D2D |
| 标题/菜单 | 同一条 band、同一行 | 同一条 band、同一行 |
| 双态 | 只有菜单矩形 `[0,menuRight)` 激活；空白段回标题态 | 同左 |
| 拖拽 | 平台整条带 `HTCAPTION` | 同左 |
| 弹层 | `MenuBar` 层内绘制；`popupLane=false`（R48） | 同左 |

## 二、最小 config：只写真正定制的项

```cpp
ui::App app({ .title = L"我的应用", .size = { 960, 600 } }, hooks);
app.menus = { ... };
auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 }) | ui::ChromeWindow;
```

以下字段已有默认值，**不需要写**：

| 字段 | 默认 |
| --- | --- |
| `resizable` / `manageTextService` / `noRedirectionBitmap` | `true` |
| `logicalWidth/Height` | `960×600` |
| `className` | App 自动生成唯一类名 |
| `clearColor` | 主题 background（不透明；需要透明才显式设） |
| `frame.captionHeightLogical` | `StandardCaptionHeight(hwnd)`（装饰器在 CreateWindow 前写） |
| `captionHeight` / `captionButtonsWidth` | 由上面自动派生 |

`frame` 由装饰器**要求并覆盖**（用户不需要写）：

- `| ui::ChromeWindow`：`frameless=false / extendIntoClientArea=true / customCaption=false`；
- `| ui::FramelessWindow`：`frameless=true / customCaption=true / extendIntoClientArea=true / uiCaptionButtons=true`；
- 装饰器在 `CreateWindow` **之前**写 frame/caption/`noRedirectionBitmap=true`，所以窗口首次显示
  就是单行扩展帧，不会残留原生 caption；`noRedirectionBitmap` 默认 true，用户显式设 false 会断言。

### Frameless 的 root 坐标校准（用户 hooks 自由度）

`FramelessWindow` 还需要 root 坐标校准（否则 `TitleBar`/三键相对客户区偏 2DIP）。
这是用户 hooks 的自由度，不是 facade 强制：

```cpp
std::atomic<HWND> window{ nullptr };
hooks.onCreated = [&window](HWND hwnd) { window.store(hwnd); };
hooks.hostViewport = [&window]() -> D2D1_RECT_F {
    HWND hwnd = window.load();
    RECT client{}; GetClientRect(hwnd, &client);
    const float s = GetDpiForWindow(hwnd) / 96.0f;
    const float w = client.right / s, h = client.bottom / s;
    constexpr float inset = 24.0f;
    return D2D1::RectF(-inset, -inset, w + inset, h + inset);
};
```

`config.title` 是标题来源；`app.title` 运行期变化会同步到 band 标题。`config.iconSmall`
可传 exe 的 HICON；不传时 App 写 `IDI_APPLICATION`（仍是真实 HICON）。

### 惰性建窗时序（R53）

```text
App 构造（不 CreateWindow）
  → app.Root(spec)
  → `|` 装饰器求值：
       ApplyChromeFrame(mode)  // 先写 frame/extend/caption/noRedirect
       EnsureWindow()          // 立即 CreateWindow + 首次显示（单行扩展帧）
       WrapWith(content)       // 包成 Column{ band, content }
  → form.Add<T>()
  → app.Run()                 // 只跑消息循环；有装饰器时窗口已建好
```

无装饰器默认路径：`Root()` 不强制建窗，首次 `WindowHandle()` 或 `Run()` 时建窗；
仍是普通 System 窗口（原生 caption、客户区从 caption 下方开始），无 band、不要求 `app.menus`。

## 三、从原来的 `app.Root` 写法迁移（config/hooks 不受限）

```cpp
// 原来的写法（纯 App 场景，没有 band）
ui::App app(config, hooks);
auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 });
form.Add<ui::TextBlock>({ .text = L"Hello" });
form.Add<ui::Button>({ .text = L"确定" });
return app.Run();

// 加 | ui::ChromeWindow（config/hooks 一个字没改）
ui::App app(config, hooks);
app.menus = { { .text = L"文件(F)" } };          // 想显示菜单时加
auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 }) | ui::ChromeWindow;
form.Add<ui::TextBlock>({ .text = L"Hello" });
form.Add<ui::Button>({ .text = L"确定" });
return app.Run();
```

`form` 的类型、`.Add<T>()`、布局 spec 与 `app.Root` 完全一致；只是 root 被重挂成
`Column{ band, content(原 spec) }`。

## 四、core 的最小支撑（R53）

1. **`Container::WrapWith(Column bandSpec)`**：只允许紧跟 `App::Root(spec)`、`children`
   为空时调用；保存 root 的 `Column` spec，root 归零为 `[band, content]`，返回
   `{band, content}`。有 children 时 `aver::verify` 失败并给中文信息，**不静默搬**。
2. **`App::AddWindowProcHook` / `App::AddFrameCallback`**：attach-before-Run；构造时把
   `hooks_.windowProc/onFrame` 包成 dispatcher（captures `this`），平台已复制的 hook
   仍能看到后续 attach。顺序：用户 hook 先跑，facade hook 按注册顺序追加；帧回调在
   用户 `onFrame` 之后、`ApplyStructureChanges/CommitFrame` 之前。空 vector 有
   `if (empty())` 快路径。
3. **`App::menus`**：`Property<std::vector<MenuBar::Item>>`；setter 拷贝 + 版本号 +
   `RequestLayout`；facade 的帧回调按 `MenusRevision()` 在同一帧重建一次。
4. **惰性建窗**：`App` 构造只保存 config/hooks、准备 root/host，不 `CreateWindow`；
   `EnsureWindow()` 是唯一建窗入口，幂等。`WindowHandle()` 首次调用会建窗；
   `Run()` 在无装饰器时兜底建窗（有装饰器时窗口已在 pipe 求值时建好，Run 只跑循环）。
   `WindowCreated()` 对外可查；用装饰器时在 `|` 之前调过 `WindowHandle()`/`Run()`
   会让 `ApplyChrome` 断言失败（避免双行）。
5. **最小 config 默认值**：`UiWindowConfig` 已有 `960×600`、`resizable/manageTextService/
   noRedirectionBitmap=true`；`className` 自动唯一；`clearColor` 走主题；caption 高度/按钮宽度
   在装饰器建窗前派生。未改 `platform/*`、`components/*`、`AGENTS.md`。

## 五、实现要点/坑位

1. **WrapWith 必须紧跟 Root**：`app.Root(spec) | tag` 是一个表达式；不要先
   `form.Add(...)` 再 pipe。否则 `WrapWith` 的 `children_.empty()` 断言会失败。
2. **`|` 必须在 `WindowHandle()`/`Run()` 之前**：pipe 求值时先写 frame 再建窗；
   提前建窗后 `ApplyChrome` 会 `aver::verify` 失败（否则就是双行原生 caption + band）。
3. **默认路径不要写 `|`**：`ui::App app(config, hooks); app.Root(...); app.Run();`
   仍是普通 System 窗口（原生 caption、客户区从 caption 下方开始），没有 band、不要求
   `app.menus`。回归：`examples/plain_app_demo.cpp` / target `ui_plain_demo`。
4. **Frameless 需要 hostViewport**：不设时内容/三键可能偏 2DIP；这是 `UiHost` 卡片
   内缩的既有行为，照 `examples/ui_frameless.cpp`/`frameless_window_demo.cpp` 写即可。
4. **菜单不是 `win.menu`**：唯一入口是 `app.menus`；运行期改菜单会走帧边界重建。
   菜单命令回调仍由 `MenuBar` 提供，facade 不额外接管（本轮验收只要求 band/双态）。
5. **`popupLane=false`**：`MenuBar` 放 Floating lane，避免 R48 静止空转；弹层仍由
   `MenuBar` 自己画在内容之上。
6. **HICON 不是字体 glyph**：`TitleBar`/`CaptionIconWidget` 都走
   `platform::icon::CreateIconBitmap`；`config.iconSmall`/窗口图标缺省 `IDI_APPLICATION`。
7. **双态区域**：`menuRight = min(240DIP, 三键左界)`；`menuRight..三键` 空白段只可拖、
   不激活菜单（R53 + 模板 2026-11-13 反馈）。
8. **不要用 PrintWindow 量左边界**：扩展帧窗口的 PrintWindow 原点在 WindowRect
   （192dpi 多 11px），验收用 `DWMWA_EXTENDED_FRAME_BOUNDS` 屏幕像素。
9. **三键矩形必须不透明（R59）**：`protectDwmCaptionButtons` 下这块由
   `platform::detail::FillProtectedCaptionButtons` 用 **band 背景色**铺满（`hooks.captionFillColor`，
   App 下发 `theme.tokens.background`）。**不要**再用 `DESTINATION_OUT` 擦成 alpha=0：
   窗口是 `WS_EX_NOREDIRECTIONBITMAP` + DComp，alpha=0 会真的透出后面的其它窗口/桌面
   （只有 DWM 恰好画了 caption 底板时才看不出来，未激活/关透明效果/Win10 就暴露）。
   DWM 的三键与 hover 板画在我们铺的底色之上，所以三键可见性不变（R14/R51）。
   验收：全屏截图 + 三键中心 3 点/band 空白点取样 = band 背景；三形态
   （Chrome/Frameless/Default）同点 `diffPx=0`。见 `artifacts/selftest/chrome_caption.txt`、
   探针 `tools/chrome_caption_probe.ps1`。

## 六、验收（2026-11-13，200% DPI）

```powershell
cmake --build build --config Release --target ui_chrome_demo ui_frameless_demo ui_plain_demo
cmake --build build --config Debug   --target ui_chrome_demo ui_frameless_demo ui_plain_demo
powershell.exe -NoProfile -ExecutionPolicy Bypass -File artifacts/selftest/chrome_facade_probe.ps1
```

`artifacts/selftest/chrome_facade.txt`：

```text
chrome_facade chrome=1 frameless=1 pipeOp=1 appFirst=1 configFreedom=1 menusViaApp=1 titleViaConfig=1 noOptionsArg=1 contentCustom=1 dualState=1 dwmButtons=1 customButtons=1 close=0 pass=1 rootSpec=1 seamlessAppRoot=1 minimalConfig=1 defaultsCover=1 decoratorOverrides=1 lazyBuild=1 singleRow=1 nativeCaptionGone=1 createdAfterDecorator=1 windowAtDecorator=1 runNoCreate=1 decoratorOptional=1 defaultAppUnchanged=1
```

截图：

- `artifacts/template/chrome_demo.png`：上=标题态 band，下=菜单态 band（DWM 三键、
  HICON、文件/编辑/视图；单行，顶部没有第二个原生 caption）；
- `artifacts/template/frameless_demo.png`：同上，三键为自绘（含关闭 hover `#C42B1C`）；
- `artifacts/template/plain_demo.png`：**无装饰器**默认路径，原生 caption 一行、没有 band、
  客户区从 caption 下方开始（`examples/plain_app_demo.cpp`）；
- 整窗截图：`chrome_title_full.png` / `frameless_title_full.png` / `plain_demo.png`。

回归：`ui_gallery --auto`、`tools/demo_regress.ps1`、`ui_menu_test` 手测 Release+Debug
均需通过；core 改动只增加惰性 `EnsureWindow`/hook dispatcher/WrapWith/menus，不改变默认 App 路径。
`artifacts/selftest/chrome_facade_debug.txt` 为 Debug 同口径证据。