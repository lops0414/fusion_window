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