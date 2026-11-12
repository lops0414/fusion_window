# ChromeWindow / FramelessWindow —— 窗口 chrome 装饰器规范（R53）

> 目标：把「标题+菜单二合一 band + 三键」做成 **App 上的可选装饰器**。
> App 必须先写、config/hooks 完全保留；标题与菜单都从 App 取，facade **不接受** title/menus 构造参数。

## 1. 唯一正确写法

```cpp
#include "ui/api/app.hpp"
#include "ui/api/chrome_window.hpp"      // 或 "ui/api/frameless_window.hpp"

ui::App app(config, hooks);          // config.title 即窗口标题；hooks 完全自由
app.menus = {                        // App 上的 Property（R4）
    { .text = L"文件(F)", .children = { /* ... */ } },
    { .text = L"编辑(E)", .children = { /* ... */ } },
    { .text = L"视图(V)", .children = { /* ... */ } },
};

auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 }) | ui::ChromeWindow;
form.Add<ui::TextBlock>({ .text = L"Hello" });
form.Add<ui::Button>({ .text = L"确定" });
return app.Run();
```

- `ui::ChromeWindow` / `ui::FramelessWindow` 是**空 tag**（`struct ChromeWindow {};`）。
- `operator|` 返回 **content 容器引用**，类型与 `app.Root(spec)` 一致，可继续 `.Add<T>()`。
- band 在 content **上方**，高度 = `captionHeight`；不继承用户 spec 的 `padding/gap`。
- 用户不用自己算 caption 偏移，也不用拼层。

## 2. 标题 / 菜单来源

| 内容 | 来源 | 说明 |
| --- | --- | --- |
| 标题 | `config.title` | 已有 config，不改自由度 |
| 应用图标 | exe `HICON`（`MAKEINTRESOURCEW(1)`，兜底 `IDI_APPLICATION`） | 真实 HICON，不是字体字形 |
| 菜单 | `app.menus` | `Property<std::vector<MenuBar::Item>>`；运行期赋值在帧边界重建 band；空则只显示图标+标题 |

禁止：

```cpp
// ❌ 禁止：把 title/menus 塞回 facade 构造参数
ui::ChromeWindow chrome(app, { .title = L"...", .menus = menus });
// ❌ 禁止：facade 自己拥有 App / 绕过 config 与 hooks
```

## 3. 两种窗口 chrome

| | `ui::ChromeWindow` | `ui::FramelessWindow` |
| --- | --- | --- |
| 边框 | `WindowFrame::System` + 扩展帧 | `WindowFrame::Frameless` |
| 三键 | **DWM 原生绘制**（R14/R51） | **自绘**（R13：E921/E922/E923、hover 100–150ms、关闭 `#C42B1C`/按下 `#B22A1D`） |
| 重定向位图 | `noRedirectionBitmap=true`（仅 demo 例外） | `true` |
| band | 双态、仅菜单区激活、整宽可拖 | 同左 |
| 内容 | `app.Root(spec) \| ...` 返回的 content | 同左 |

## 4. 行为约束（引用规则）

- band 双态：常态「图标+标题」；指针进入**菜单栏区域**（`menuRight`，不是三键左界）才淡入菜单；
  关弹层但指针仍在菜单区 → 保持菜单态；离开 → 回标题态（R47/R35–R47 + 模板实测）。
- 整条 band 可拖、单击菜单单次 toggle、hover flyout、Esc 逐级、拖拽即收菜单（归档 R37/R39/R42/R44/R46）。
- 三键命中：`HTSYSMENU / HTMINBUTTON / HTMAXBUTTON / HTCLOSE`；最大化/还原、最小化、关闭正常。
- 静止零重绘：只放 band 的窗口静止 3s CPU ≤30ms（R48/R50）。
- `ChromeWindow` 三键像素由 DWM 画；应用层用 `protectDwmCaptionButtons` 只对自己的表面做 DESTINATION_OUT。

## 5. core 最小支撑（仅此两处）

1. `Container::WrapWith(Column bandSpec)`：仅在 `app.Root(spec)` 之后、children 为空时使用，
   `aver::verify` 守住；把 root 包成 `Column{ band, content(原 spec) }`。
2. `App::AddWindowProcHook/AddFrameCallback`：attach-before-Run；构造时用 dispatcher 遍历 vector，
   平台已复制的 hooks 仍能看到后续 attach；空 vector 走快路径。

不改 `platform/*`、不改 `components/*`。

## 6. 验收（chrome_facade.txt）

```
chrome=1 frameless=1 pipeOp=1 appFirst=1 configFreedom=1
menusViaApp=1 titleViaConfig=1 noOptionsArg=1 contentCustom=1
dualState=1 dwmButtons=1 customButtons=1 close=0 pass=1
```

- 两个 demo：`examples/chrome_window_demo.cpp`、`examples/frameless_window_demo.cpp`，内容均为**非 Canvas**，
  必须用 `app.Root(...) | ui::ChromeWindow` 写法；
- 截图：`artifacts/template/chrome_demo.png`、`frameless_demo.png`；
- 默认路径回归（`demo_regress`、`ui_gallery --auto`）双配置绿，证明 core 改动不影响老写法。

## 7. 最小 config（默认值原则）

用户**只写真正定制的项**（通常只有 `title`）：

```cpp
ui::App app({ .title = L"ChromeWindow Demo", .size = { 960, 600 } }, hooks);
```

以下由默认值提供，不需要写：

| 字段 | 默认 |
| --- | --- |
| `resizable` / `manageTextService` / `noRedirectionBitmap` | `true` |
| `logicalWidth/Height` | `960×600` |
| `className` | 自动生成唯一类名 |
| `clearColor` | 主题 background（需要透明才显式设） |
| `frame.captionHeightLogical` | `StandardCaptionHeight(hwnd)`（DPI 感知） |
| `config.captionHeight` / `captionButtonsWidth` | 由上面自动派生 |

`frame` 相关**由装饰器要求并覆盖**：
- `| ui::ChromeWindow` → `frameless=false / extendIntoClientArea=true / customCaption=false` + 重新下发 frame style；
- `| ui::FramelessWindow` → `frameless=true / customCaption=true / extendIntoClientArea=true`；
- 若某属性（如 `noRedirectionBitmap`）必须在 CreateWindow 前确定，靠**默认 true** 解决，不要求用户写。

## 8. 建窗时机（必须精确）

```
ui::App app(config, hooks);                       // 不建窗
auto& form = app.Root(ui::Column{...})            // 只建场景容器
             | ui::ChromeWindow;                  // ★ 表达式求值时：写 frame → EnsureWindow() → 包 band
form.Add<ui::TextBlock>({...});
return app.Run();                                 // 仅消息循环，不再建窗
```

- `operator|` 内顺序固定：`verify(!WindowCreated)` → `ApplyChromeFrame(mode)` → `EnsureWindow()` → `WrapWithChrome(content)`；
- **`Run()` 不负责建窗**；没有装饰器时才由 `Root()/WindowHandle()/Run()` 首次需要时建窗（老行为）；
- `WindowHandle()` 在装饰器之前调用 → 窗口已按默认原生 caption 建好，之后 `|` 必须 `aver::verify` 失败并说明双行原因。
