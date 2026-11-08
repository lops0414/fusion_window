# 窗口层：合成顺序与三条硬约束

`include/platform/ui_window.hpp` 里的 `UiWindowLayer` 是这套窗口层的唯一抽象：

```cpp
struct UiWindowLayer {
    enum class Surface { SwapChain, Composition };  // 最底层通常是交换链
    enum class Role { Host, App };                  // Host 画 UiHost；App 交给回调自绘
    Surface surface = Surface::Composition;
    Role role = Role::App;
    std::function<void(ID2D1DeviceContext*, const D2D1_RECT_F& bounds)> draw;
    std::function<D2D1_RECT_F()> hostBounds;        // 只有 Host 层用
};
```

`UiWindowConfig::layers` 是一个 `std::vector`，**顺序就是自底向上的合成顺序**。

---

## 1. 合成链是怎么搭的

`BuildLayers()`（`ui_window.hpp` 约 470–560 行）：

1. 需要 DComp 承载时，先建 `swapChainVisual` 并 `AddVisual` 到 `rootVisual`（`previous = swapChainVisual`）；
2. 然后按 `config.layers` 顺序，为每一层建 `IDCompositionVisual`（`Composition` 层还带
   `IDCompositionSurface`），把它 `AddVisual(layer.visual, TRUE, previous)` —— 即**叠在上一层之上**；
3. 每层绘制完才 `Commit()`，所以 resize 期间不会露出半成品表面。

因此：**数组里靠前的层在下面，靠后的在上面**。最底层如果配成 `Surface::SwapChain`，
它就是交换链本身占的那张视觉；其余层都是 DComp surface。

## 2. demo 的三层（也是验收基准）

`src/demo.cpp` 约 2097–2133 行：

| 顺序 | 层 | Surface | Role | 画什么 |
|---|---|---|---|---|
| 0（最底） | `canvasLayer` | `SwapChain` | `App` | 画布：网格、准星、命中标记 |
| 1 | `titleLayer` | `Composition` | `App` | 自绘标题栏 + 菜单条（`DrawTitle`） |
| 2（最上） | `hostLayer` | `Composition` | `Host` | `UiHost`，`hostBounds` 裁掉左侧原生面板与标题栏高度 |

画廊只有默认一层（`config.layers` 为空 ⇒ 单个 Host 层铺满交换链），所以两边行为不同，
但走的是同一套代码。

## 3. 硬约束：标题栏与菜单条必须是**同一层**，且位于 Host 层**之下**

- **同一层**：标题栏和菜单条在 `titleLayer.draw` 里一次画完。拆成两层意味着两次
  `Commit`，两个视觉的相对位置要自己维护；改一级菜单或窗口尺寸时很容易只更新一层，
  表现为"标题栏动了、菜单没动"。
- **在 Host 层之下**：`UiHost` 的视口从 `hostBounds` 开始，正常情况下两者不重叠；
  但一旦把 title 层放到 Host 层之上，它会盖住宿主内容（诊断浮层、右上角按钮），
  而且 `WM_NCHITTEST` 的命中区域仍按"标题栏在最上"计算——点击就落到错误的目标上。

这条在这套代码里是**验收项**，不是风格偏好：破坏它等于自绘标题栏失效。

## 4. 三个与层相关的配置位（弄错都是"看不见/关不掉"）

| 配置 | 默认 | 弄错的表现 |
|---|---|---|
| `noRedirectionBitmap` | 跟随宏 `FUSION_UI_WINDOW_NOREDIRECTION_BITMAP`（默认 1） | 窗口里放原生 Win32 子控件时，控件**不可见**——因为没有重定向位图可合成 |
| `clipChildren` | `true` | 关掉后父窗口每帧把子窗口那块重画一遍：面板闪、露底 |
| `manageTextService` | `true` | demo 必须设 `false`：基线自己管 TSF，否则同一窗口两套 TSF 客户端，焦点与候选窗互相覆盖 |

## 5. 与其它文档的关系

- 线程模型与渲染循环：`docs/FRAME_SCHEDULING.md` §1。
- 窗口层迁移时踩过的三个坑（跑左上角、缩放光标消失、关不掉）：`docs/PORTING.md`
  「窗口层迁移的三条硬伤」。
- 标题栏按钮在 resize 后整块消失（`CS_HREDRAW/CS_VREDRAW`）：
  `docs/PERF_PITFALLS.md` 第十八条。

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

