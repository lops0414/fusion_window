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

## 5. 验收（这是"能不能做无头"的判定）

1. `ui_hello --headless --out out.png` 能出图，且与有窗口版本同尺寸下 pixel-diff ≤2/255；
2. 无头跑**全部 17 页画廊**（`gallery --headless --pages all --out dir/`）：
   17 张图、无窗口、无前台要求，总耗时打印出来；
3. `Canvas` 两模式在无头下产出一致图像（复用 CANVAS §4 判据）；
4. `app.Advance(60)` 后的截图与"有窗口跑 1 秒"的截图 diff ≤2/255（虚拟时钟正确）；
5. 无头模式**不许**创建 HWND/DComp visual/swapchain（日志断言）；
   `peakMs` 仍记账、`over=0`；
6. 这套跑完后，`artifacts/` 里所有"窗口截图"类断言应逐步改成无头出图（不再碰用户桌面）。