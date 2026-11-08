# 无头模式：Layer 架构的直接产物

> **Layer = swapchain + DComp visual**（`docs/LAYERS.md`）带来的最大红利：
> 把"present 到屏幕"从渲染链路里摘掉，就得到**离屏渲染**。
> 同一套控件树、同一套布局、同一套缓存，**不建窗口**也能渲染出一帧图片。

## 1. 为什么这是里程碑

1. **验收不再依赖"窗口在前台"**：像素级回归（截图比对）可以在无窗口、无桌面、
   甚至无显示器的环境跑，彻底摆脱"抓屏抓到用户桌面/鼠标抢焦点"的老问题（R25/R26 的根源）。
2. **同一份代码三个用途**：交互应用（有窗口）、无头截图（CI 里出图）、导出/打印（按尺寸重渲染）。
3. **确定性**：无头模式固定 DPI、固定时间步，动画/基于时间的控件可以用"虚拟时钟"推进，
   截图比对可复现（这对 FreeCell 的"固定 seed 回放"验收尤其关键）。
4. **省钱**：不建 swapchain、不 Present、不等垂直同步；批量出图时 CPU 全在真正绘制上。

## 2. API 形状

```cpp
ui::App app({
    .headless = true,          // 不建窗口、不建 swapchain、不 Present
    .size     = { 960, 600 },
    .dpiScale = 2.0f,          // 无头时必须显式给 DPI（没有窗口可问）
});

auto& root = app.Root(ui::Column{ .gap = 12, .padding = 20 });
root.Add<ui::TextBlock>({ .text = L"离屏渲染的一帧" });
auto& canvas = root.Add<ui::Canvas>({ .width = 320, .height = 200 });
canvas.ctx.fillStyle = ui::css::hex(0x2D6CDF);
canvas.ctx.fillRect(0, 0, 320, 200);

app.RenderFrame();                     // 渲染一帧到离屏目标（动作）
std::wstring path = app.SaveFrame(L"artifacts/frame.png");   // 存 PNG（动作）
// 或拿像素：auto img = app.image;   // ImageData{ width, height, RGBA8 }
```

- `headless` 是**构造期**属性（没有窗口可谈"运行期开无头"）——`AppOptions::headless`。
- `app.RenderFrame()` / `app.SaveFrame(path)` / `app.image` 是动作与属性，符合 R29 的边界。
- 事件照常可用：无头模式没有鼠标，但可以 `ui::Post<E>(widget, ...)` 合成事件，
  于是"点这个按钮 → 出这张图"的流程也能自动化。

## 3. 与 Layer 的关系

- 无头模式下 `Layer` 仍存在、`layer.z` 仍决定合成顺序，只是**不创建 swapchain**：
  每层渲染到自己的离屏纹理（`ID2D1Bitmap1`），最后按 z 合成到 `app.image`。
- `CanvasMode::Swapchain` 的 Canvas 在无头下退化为"独立离屏层 + 合成"，语义不变
  （校验解耦、跨层合成、控件挂层都能测）。
- `Composited` 与 `Swapchain` 两种模式在无头下**必须产出同一张图**（差 ≤2/255），
  这条直接复用 `CANVAS.md` §4 的像素比对，不需要窗口。

## 4. 虚拟时钟（确定性渲染）

- `app.timeStep = 1.0f / 60.0f;`（帧间隔，无头默认 16.666ms）与 `app.now`（只读虚拟时间）。
- `app.Advance(frames)`（动作）：推进 N 帧并各渲染一次，用于动画/拖拽/滚动序列截图。
- 所有动画/闪烁/caret 的时间来源必须走 `app.now`（内部由注入的钟驱动），
  **不许**直接 `std::chrono::steady_clock::now()` 取墙钟——否则无头截图不可复现。

## 5. 验收口径：**真实窗口是唯一验收路径**，无头只是产品能力

> 用户明确：测试必须用真实窗口，不允许用无头测试代替——有些 bug 只在真实窗口下复现。

- **所有验收**（自检、压测、探针、像素比对、交互）**必须跑真实 HWND**：真实 DComp/swapchain、
  真实输入路径、真实 DWM 合成、真实 Present、真实焦点/前台门禁。
- **无头不是测试手段**。它只用于：导出图片、无桌面环境生成素材、以及"真实窗口已证明过的画面"
  额外产出一份素材（报告里必须注明证据来自真实窗口运行）。
- 为什么不能替代：以下问题在无头下**根本不会出现**——
  DWM 合成/边框/`WM_NCHITTEST`、DPI 切换与 resize、TSF/输入法线程交互、
  焦点与前台门禁（`scroll-not-swept` 假失败就是典型）、Present/垂直同步、
  窗口销毁顺序与 swapchain 释放、`DwmExtendFrameIntoClientArea` 的合成路径代价。
- 无头功能自身仍有自测（不替代窗口验收）：`ui_hello --headless --out out.png` 与有窗口版
  pixel-diff ≤2/255；`gallery --headless --pages all` 出 17 张；`Advance(60)` 与有窗口 1 秒 diff ≤2/255；
  日志断言无 HWND/DComp/swapchain 创建；`peakMs` 照记 `over=0`。