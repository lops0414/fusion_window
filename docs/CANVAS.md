# Canvas 控件（对齐 Web Canvas 2D）

> 目标：`ui::Canvas` 的 2D 绘制接口与浏览器 `CanvasRenderingContext2D` **一比一对齐**，
> 名字、参数顺序、语义都照抄；同时提供两种渲染模式，用来展示图层的解耦能力。

## 1. 用户视角

```cpp
auto& canvas = form.Add<ui::Canvas>({ .width = 320, .height = 200 });
canvas.mode = ui::CanvasMode::Composited;      // 或 ui::CanvasMode::Swapchain（独立交换链）

canvas.ctx.fillStyle = ui::css::hex(0x2D6CDF);
canvas.ctx.fillRect(0, 0, 320, 120);

canvas.ctx.beginPath();
canvas.ctx.arc(160, 120, 60, 0, 3.14159f * 2);
canvas.ctx.fillStyle = ui::css::rgba(255, 255, 255, 0.9f);
canvas.ctx.fill();

canvas.ctx.font = L"20px Segoe UI";
canvas.ctx.fillStyle = ui::css::hex(0x111111);
canvas.ctx.fillText(L"Canvas 2D", 96, 128);
```

- `canvas.ctx` 是**属性**（R29）：换一个 ctx 配置不需要方法调用；
- `ctx.*()` 是**动作**（画图 = 触发行为），保留括号，和 Web API 一致；
- 任意线程调用 `ctx` 的绘制方法都安全（R27：内部按帧缓冲 + 原子命令入队，
  写操作在绘制线程落地；见 §5）。

## 2. 与 Web `CanvasRenderingContext2D` 的对照表

| Web | 这里 | 备注 |
| --- | --- | --- |
| `ctx.canvas` | `canvas` | 反向引用 |
| `ctx.save()` / `restore()` | 同名 | 状态栈（变换/裁剪/样式） |
| `ctx.scale/rotate/translate/transform/setTransform/resetTransform` | 同名 | 全 3×2 仿射矩阵 |
| `ctx.globalAlpha/globalCompositeOperation` | 同名 | 合成模式子集：`source-over`/`destination-out`/`lighter` |
| `ctx.lineWidth/lineCap/lineJoin/miterLimit/lineDashOffset` | 同名 | `setLineDash([...])`/`getLineDash()` 同名 |
| `ctx.strokeStyle/fillStyle` | 同名 | 接受 `css::hex/rgba`、`CanvasGradient`、`CanvasPattern` |
| `ctx.createLinearGradient/createRadialGradient/createConicGradient` | 同名 | 返回 `ui::CanvasGradient&`（属性 `addColorStop(offset, color)`） |
| `ctx.createPattern(image, repeat)` | 同名 | `repeat`：`repeat`/`repeat-x`/`repeat-y`/`no-repeat` |
| `ctx.shadowBlur/shadowColor/shadowOffsetX/shadowOffsetY` | 同名 | |
| `ctx.beginPath/closePath/moveTo/lineTo/bezierCurveTo/quadraticCurveTo/arc/arcTo/ellipse/rect/roundRect` | 同名 | `ellipse`/`roundRect` 参数顺序照 Web |
| `ctx.fill(rule)/stroke()/clip(rule)` | 同名 | `rule`：`nonzero`/`evenodd` |
| `ctx.fillRect/strokeRect/clearRect` | 同名 | |
| `ctx.fillText/strokeText/measureText` | 同名 | `measureText` 返回 `TextMetrics{ width, actualBoundingBoxAscent/Descent, ... }` |
| `ctx.textAlign/textBaseline/direction/font/letterSpacing` | 同名 | `font` 解析 `"20px Segoe UI"` 形式 |
| `ctx.drawImage(image, dx, dy[, dw, dh])` 及 9 参数版 | 同名 | `image`：`ui::Image`/`ui::Bitmap` |
| `ctx.createImageData/getImageData/putImageData` | 同名 | `ImageData{ width, height, data (RGBA8) }` |
| `ctx.setTransform(a,b,c,d,e,f)` | 同名 | |
| `ctx.isPointInPath(x,y[,rule])` | 同名 | 用于命中测试 |
| `ctx.reset()` | 同名 | 清空状态与路径（不清画布） |

**不实现**（明确写清，避免以后被问）：`filter`、`drawFocusIfNeeded`、`fontKerning`（可用 `letterSpacing` 近似）、
`isPointInStroke`（可后续补）、`getTransform`（返回矩阵值对象）。

## 3. 两种渲染模式（解耦图层能力）

| 模式 | 实现 | 优点 | 代价/约束 |
| --- | --- | --- | --- |
| `CanvasMode::Composited`（默认） | 画进场景的命令列表，走静态段缓存 | 零额外 GPU 表面、和普通控件一致、可被父容器裁剪 | 内容变化会让该段重录（`#1/#2`），大画布重录贵 |
| `CanvasMode::Swapchain` | **自己的 DXGI flip swapchain + DComp visual = 一个 Layer**（见 `docs/LAYERS.md`），作为窗口 visual 的子节点 | 独立帧节奏、独立分辨率、与主场景解耦；**该层上可以继续 `Add<控件>`**（HUD/小地图/按钮） | 需要与主帧同步点、自己的 Present、DPI/尺寸变更要重建、被裁剪只能靠 DComp 裁剪 |

规则：

- 模式是**属性**：`canvas.mode = ui::CanvasMode::Swapchain;` 运行期可切换（内部销毁/重建 visual，
  切换期间保留最后一次绘制结果，不许闪白）。
- **Swapchain 模式必须与主帧有同步点**：主帧 Present 前 `WaitForSingleObject(canvasFrameReady, ...)`
  只允许等**本帧已提交**的那一帧（超时 1ms 即用上一帧，绝不允许无限等）；
  这条不得违反 R23「渲染线程不许等外部回执」。
- **预算**：两种模式都计入 R15。Swapchain 模式的 `BeginDraw→EndDraw` 单独记账并打印
  `canvas: mode=swapchain draw=X.XXms`；主帧预算里只加同步开销。
- **DPI**：Swapchain 模式按 `dpiScale` 分配缓冲；DPI 变化时重建。
- **命中测试/事件**：仍由场景树按 `bounds` 负责（与模式无关），事件按 §EVENTS 转发。
- **透明度**：Swapchain 模式支持 premultiplied alpha，和 DComp visual 的 `Opacity` 正交。
- **销毁顺序**：窗口销毁前先 detach visual → 释放 swapchain → 再拆 DComp 设备（写进 `platform/dcomp.hpp` 注释）。

## 4. 测试（必须做，缺一不算完成）

1. **接口一致性**：写一个 `artifacts/selftest/canvas_api_probe.ps1`（或 C++ 自检）逐项调用
   §2 表里的每一个成员，确保**名字/参数个数/顺序**与 Web 文档一致（编译期断言 + 运行期不崩）。
2. **两种模式像素一致**：同一段绘制脚本，`Composited` 与 `Swapchain` 各渲一次，
   用 `getImageData` 或截图逐像素比，差异 **≤ 2/255**（抗锯齿容差），差异超了就是 bug。
3. **解耦证明**：Swapchain 画布上跑一个每帧变化的动画，同时让主场景静止；
   抓两帧证明主场景 `Dirty redraws 0`、画布仍在更新（截图 + 诊断浮层读数）。
4. **性能**：Canvas 大画布（1024×768）`fillRect`×100 + `arc`×50 + `fillText`×20，
   `Composited` 模式 `peakMs` 涨幅 ≤0.3ms；`Swapchain` 模式画布自身 draw ≤1.0ms。
5. **关闭**：两种模式下 `WM_CLOSE` 都必须在 2s 内退出（R24 §3 的推广）。

## 5. 线程模型（R27）

- `ctx` 的绘制调用可来自任意线程：内部把命令写进**本画布的帧缓冲队列**
  （MPSC，节点预分配，写方无锁），场景线程在帧首 `swap` 出来一次性执行。
- `ctx` 的样式属性（`fillStyle`/`lineWidth`/`font`…）按 `Property` 处理：
  ≤8 字节原子、>8 字节 seqlock 双槽；读侧在绘制线程本地化，不跨线程读。
- 跨线程调用 `ctx.*` 后必须 `canvas.dirty = true`（内部自动置位），
  不许让用户手动 `invalidate()`。


## 接口清单（必须与 `CanvasRenderingContext2D` 1:1，缺一算失败）

### 变换（transformation）——**全部必须有**
| 成员 | 语义 |
| --- | --- |
| `getTransform()` | 返回当前变换矩阵（`DOMMatrix` 等价物，我们返回 `ui::Matrix3x2`） |
| `rotate(angle)` | 在当前矩阵上叠加顺时针旋转（弧度） |
| `scale(x, y)` | 叠加缩放 |
| `translate(x, y)` | 叠加平移 |
| `transform(a, b, c, d, e, f)` | 用参数矩阵多次叠加当前变换 |
| `setTransform(a,b,c,d,e,f)` / `setTransform(matrix)` | **重置为单位矩阵后再叠加**给定矩阵 |
| `resetTransform()` | 重置为单位矩阵 |

要求：所有绘制（路径、文本、图形、`Path2D`）都必须应用当前变换；
`save()/restore()` 必须保存/恢复变换、`globalAlpha`、`globalCompositeOperation`、裁剪、样式；
`getTransform()` 读到的必须是**当前生效**的矩阵（`setTransform` 后立刻一致）。

### 合成（compositing）——**全部必须有**
| 成员 | 语义 |
| --- | --- |
| `globalAlpha` | 0..1，默认 1.0；作用于所有绘制（含文本/图片/填充/描边） |
| `globalCompositeOperation` | 至少支持 `source-over`、`source-in`、`source-out`、`source-atop`、`destination-over`、`destination-in`、`destination-out`、`destination-atop`、`lighter`、`copy`、`xor`，默认为 `source-over` |

注意：
- `globalAlpha` 与 `globalCompositeOperation` 是**属性**（R29），不是 setter 方法；
- 二者必须参与 `save/restore`；
- `globalAlpha=0.5` 画两层重叠矩形，重叠区必须比单层更不透明（合成确实生效），
  `lighter`/`xor` 等模式要有像素级验证（同一场景在不同 mode 下 diff 非 0）。

### 其它必需成员（同样缺一算失败）
状态：`save()` / `restore()`
路径：`beginPath()` / `closePath()` / `moveTo()` / `lineTo()` / `bezierCurveTo()` / `quadraticCurveTo()` /
`arc()` / `arcTo()` / `rect()` / `roundRect()`
绘制：`fill()` / `stroke()` / `fillRect()` / `strokeRect()` / `clearRect()` / `clip()`
样式（属性）：`fillStyle` / `strokeStyle` / `lineWidth` / `lineCap` / `lineJoin` / `miterLimit` / `lineDashOffset`
线型方法：`setLineDash()` / `getLineDash()`
文本：`fillText()` / `strokeText()` / `measureText()`；属性 `font` / `textAlign` / `textBaseline`
图像：`drawImage()`（至少 `(image,dx,dy)` 与 `(image,dx,dy,dw,dh)` 两种重载）、`createImageData()`/`putImageData()` 可选
像素：`getImageData()` 可选（Swapchain 模式需要回读时再实现）
