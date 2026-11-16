# System/Chrome 窗口的 swapchain 与三键区（R60 / R59）

## 结论（设计基线）

一个窗口**只有一个 swapchain**，且它只服务 **band（标题 + 菜单二合一）**：

```
swapchain rect = x ∈ [0, DWM 三键左边界] × y ∈ [0, band 高度]
```

- **三键矩形不在 swapchain 内**，也不被任何 DComp visual 覆盖：三键由系统 frame 绘制（系统提供不透明 caption 底 + DWM 画最小化/最大化/关闭）。
- 客户区内容**不走 swapchain**（普通客户区绘制/重定向位图）。
- 禁止"整窗 swapchain + alpha 挖洞"，禁止第二个 `IDXGISwapChain1`。

## 为什么（两种错误做法的实测）

| 做法 | 结果 |
|---|---|
| 三键区填不透明 band 底色 | DWM 三键被盖掉，完全看不见（三键中心取样 = 填充色） |
| 三键区 `DESTINATION_OUT` 擦成 alpha=0 | 激活态看似正常（DWM 画了 caption 底板），**未激活/关透明效果/Win10** 时真透出后面窗口（品红底窗对照实测 `leakPx=1746/1746`） |

根因：三键是 DWM 画在**我们内容之下**的。内容层只要覆盖该矩形，要么盖住按钮，要么（alpha=0 时）漏出后窗。唯一正解是**内容层不覆盖三键矩形**。

## 实现要点

- `platform/ui_window.hpp`：`BuildLayers` / `EnsureSwapChain` / `ResizeSwapChain` / `RenderFrame` 负责 swapchain/visual 几何；swapchain 只铺 band 矩形，band 右边界 = 三键左边界。
- 三键矩形取 `DWMWA_CAPTION_BUTTON_BOUNDS` 实测值，并按 `WindowRect → ClientRect` 偏移换算（该值相对 WindowRect，客户区会被 resize 边框内缩，实测偏差 8–12px）。
- 命中仍走 `platform/dwm.hpp`（`HTMINBUTTON/HTMAXBUTTON/HTCLOSE`），三键区永远优先于 band 拖动/菜单。

## 验收（缺一判失败）

1. 全屏截图：三键可见；三键区后面压另一个窗口时**看不到它**（品红底窗 `leakPx=0`）。
2. 三键中心取样 = 系统 caption 底色；`swapchains=1`、`coversButtons=0`。
3. 命中表：最小化 `IsIconic=True`；最大化两次 `IsZoomed False→True→False`；关闭 exit=0 且 <2s。
4. `Frameless` / `Default` 三键区同点 `diffPx=0`（不许改坏另外两形态）。
5. 证据：`artifacts/selftest/chrome_swapchain.txt`（`swapchains=1 coversButtons=0 leakPx=0 buttonsVisible=1 hit=3 pass=1`）+ `artifacts/selftest/chrome_caption.txt`。
