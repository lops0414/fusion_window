# Layer：有 swapchain 才叫 Layer，控件可以放到任意 Layer 上

> 核心规则（R31）：**一个 Layer = 一个 swapchain + 一个 DComp visual**。
> **窗口本身就是一层**（它的 swapchain 就是 Layer 0）。任何 `CanvasMode::Swapchain` 的 Canvas
> 也**是一个 Layer**，并且**必须能承载控件**——否则"Canvas 走 swapchain"就等于把控件挡在门外。

## 1. 模型

```
Window (Layer 0, 主 swapchain)
 ├─ visual(Layer 0)
 │   ├─ 普通控件（绘制进 Layer 0 的命令列表）
 │   └─ Canvas(mode=Swapchain) ──► Layer 1（自己的 swapchain + 子 visual）
 │                                  ├─ canvas 自身的 2D 内容
 │                                  └─ 挂在 Layer 1 上的控件（按钮/HUD/小地图…）
 └─ visual(Layer 2)  ← 另一个 Swapchain Canvas
```

- 每层有：自己的 DXGI flip swapchain、自己的 `BeginDraw/EndDraw`、自己的 DPI、自己的 Present。
- 层的**合成顺序**由 DComp visual 树决定：`layer.z`（整数）或显式 `MoveAbove/MoveBelow`。
- 控件属于**某一层**：`form.Add<ui::Button>(...)` 默认在 Layer 0；
  `layer.Add<ui::Button>(...)`（或 `form.Add` 后 `w.layer = 1`）把控件放进目标层。
- 命中测试：仍走场景树（控件的 `bounds` 是**层内坐标**）；跨层事件按层的 z 序从上到下派发，
  第一层消费（返回 `true`）即止。
- 拖拽可跨层：`OnDrag` 期间用 `app.layerAt(point)` 决定落点层，`OnDropTarget` 拿到目标层。

## 2. API 形状

```cpp
ui::App app({ .title = L"Layered", .size = { 960, 600 } });

// 主层就是窗口自己
auto& main = app.Root(ui::Column{ .gap = 8, .padding = 12 });
main.Add<ui::TextBlock>({ .text = L"主层内容" });

// Swapchain 模式的 Canvas 本身是一层，并且可以再放控件
auto& hud = main.Add<ui::Canvas>({ .width = 640, .height = 360 });
hud.mode = ui::CanvasMode::Swapchain;
hud.layer.z = 10;

auto& over = hud.Add<ui::Button>({ .text = L"画在中上层的按钮" });   // 直接加到该层
over.bounds = ui::rect(24, 24, 120, 44);                            // 层内坐标
over.OnClick([&] { hud.ctx.clearRect(0, 0, 640, 360); });
```

- `app.layers` 只读列表；`app.CreateLayer({ .width, .height, .z })` 造一个纯空白 Layer
  （不带 Canvas 内容，用于承载控件/HUD）。
- `widget.layer = 1;` 移动控件到别的层（运行期可改，帧边界生效）。
- `layer.canvas` 可选：一个 Layer 可以没有 Canvas 内容，只用来装控件。

## 3. 与 Canvas 的关系（CANVAS.md 的补充）

- `CanvasMode::Composited`：**不是** Layer，画进宿主层的命令列表，控件与它同层。
- `CanvasMode::Swapchain`：**是** Layer。`canvas.ctx` 画的内容和 `canvas.Add<...>` 的控件
  画在**同一层**，所以"Canvas 走 swapchain 后控件放不上去"这个问题从模型上就不存在。
- 从 Composited 切到 Swapchain：该 Canvas 及其子控件整体迁到新 Layer（保留画面最后一帧，不闪白）；
  反向切换：Layer 销毁，子控件迁回父层。

## 4. 性能与预算（R15 扩展）

- **总预算仍是每帧 3ms**，是**所有可见层之和**：`sum(layer.drawMs) + 同步开销 ≤ 3ms`。
- 每层单独记账并打印：`layer: id=1 mode=swapchain draw=0.42ms present=0.10ms`。
- 同步点：主帧 Present 前只等**本帧已提交**的层（超时 1ms 用上一帧），绝不允许无限等（R23）。
- 不可见层（被遮挡/隐藏/`layer.visible=false`）跳过绘制与 Present。
- 每层的 swapchain 必须与窗口 DPI 同步；DPI 变化时全部重建（一次性，不在帧中间做）。

## 5. 生命周期与销毁顺序

1. 先 `layer.visible = false` 并停止提交；
2. detach 该层的 visual（从 DComp 树上摘下）；
3. 释放该层 swapchain 与 D2D target；
4. 层内控件迁回父层或随之销毁（由 `widget.layer` 决定）；
5. 窗口销毁时：所有层按 z 从上到下拆，最后拆窗口自己的 Layer 0。

## 6. 验收

1. **控件能放在 Swapchain Canvas 层上**：截图证明该按钮画在 Canvas 内容之上（同一层内 z 序），
   且点击命中触发回调；
2. 两层互不干扰：主层静止（`Dirty redraws 0`）时，Canvas 层仍在动（解耦证明）；
3. `sum(layer.drawMs)` 记账正确：`peakMs` 仍取全局最大值，`over=0`；
4. 跨层拖拽：从 Layer 0 拖到 Layer 1 的按钮上，`OnDropTarget` 收到目标层 id；
5. 关窗 <2s，且按 §5 顺序拆（日志可见 `layer detach` → `swapchain release`）。

## 7. 无头模式（Layer 架构的直接产物）

Layer 把"渲染"和"present 到屏幕"解耦，所以可以**不建窗口**：每层渲到离屏纹理、按 z 合成成一张图。
`AppOptions{ .headless = true, .size, .dpiScale, .timeStep }` + `app.RenderFrame()/SaveFrame()`。
详见 `docs/HEADLESS.md`（R32）。这条同时解决"截图验收必须占用用户桌面"的老问题。

## 8. 踩坑：层内控件的帧首提交必须先于层 Render

**症状**：Swapchain 层上的 `Button` 点击命中、`pressed_=1`、`OnPointerUp` 也调用，
但屏幕上的文字永远不变（`Dirty redraws` 主层保持 0，层的 `drawMs` 也只有控件那点开销）。

**根因**（`include/ui/api/app.hpp` 的帧回调顺序）：

```cpp
// 错误顺序：先画层，再提交 WidgetCell
layerHost_->Sync();
layerHost_->Render();
shadowHost.CommitFrame();   // 太晚——本帧层画的是上一帧的文字
```

`WidgetCell` 的语义是"写 = 存 inbox，帧首 `Commit` = 写进底层 `Property`"。
层 Render 早于 `CommitFrame` 时，层读到的永远是上一帧提交前的旧值；主层因为
`Dirty redraws` 统计在 `CommitFrame` 之后才发生，看起来"主层没变"具有欺骗性。

**改法**：帧回调固定为 `userOnFrame → ShadowHost::CommitFrame() → LayerHost::Sync() → LayerHost::Render()`。
层内控件的属性变更仍然只走控件自己的 `WidgetCell`/`Property`；CommitFrame 后
`LayerHost::WantsFrame()` 会看到 `NeedsRedraw()`，只让**该层**重录与 Present，
**不要**为了让它动而把主层标脏（主层 `rebuilds` 必须保持 0）。

**取证**（`artifacts/canvas/7b_result.json`、`7b_window_trace.log`）：

- `layer: hud onClick fired`；
- `layer: id=1 button=ui.app.layer.widget.1 text=HUD reason=2` → 点击后
  `text=CLICKED reason=5`（`#5` = 帧直绘，不是缓存重录）；
- 同一进程点击前后 HUD 区域像素差 **516**；关窗 `exit=0`、`close=72.6ms`。

**另一条同源坑**：外部探针重复注入 `WM_LBUTTONDOWN`（例如自点击线程与探针各投一次）会把
`host.captured_` 清空，导致 `WM_LBUTTONUP` 找不到按下目标——点击"打了但不生效"。
验收只允许**一次**按下/抬起序列。
