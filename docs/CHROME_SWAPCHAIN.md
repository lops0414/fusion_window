# System/Chrome 窗口的 swapchain 与三键区（R60 / R59）

## 结论（设计基线）

一个窗口 = **2 块 swapchain**：

| swapchain | 矩形 | 内容 |
|---|---|---|
| `band` | `x ∈ [0, DWM 三键左边界]` × `y ∈ [0, band 高度]` | 标题 + 菜单（二合一，同一行） |
| `client` | 客户区减去 band 条（其下方，全宽） | 页面内容 |

- **三键矩形**属于**系统 frame**：不在 `band` 内、不在 `client` 内、也不被任何 DComp visual 覆盖 → 系统提供不透明 caption 底，DWM 画最小化/最大化/关闭。
- 两块不重叠、不挖洞；禁止单块整窗 swapchain，也禁止第三块。

## 为什么（两种错误做法的实测）

| 做法 | 结果 |
|---|---|
| 三键区填不透明 band 底色 | DWM 三键被盖掉，完全看不见（三键中心取样 = 填充色） |
| 三键区 `DESTINATION_OUT` 擦成 alpha=0 | 激活态看似正常（DWM 画 caption 底板），**未激活/关透明效果/Win10** 时真透出后面窗口（品红底窗对照 `leakPx=1746/1746`） |

根因：三键是 DWM 画在**我们内容之下**的。内容层只要覆盖该矩形，要么盖住按钮，要么（alpha=0 时）漏出后窗。正解是**把三键矩形从两块 swapchain 里都让出来**。

## 实现要点

- `platform/ui_window.hpp`：`BuildLayers` / `EnsureSwapChain` / `ResizeSwapChain` / `RenderFrame` 负责两块 swapchain 的几何：
  - `band` 只铺 band 矩形（右边界 = 三键左边界）；
  - `client` 从 `bandH` 开始到底部，宽度 = 客户区宽（不含任何与 band/三键的重叠）；
  - `hostViewport` 与 DIP→像素换算按各自矩形分别下发。
- 三键矩形取 `DWMWA_CAPTION_BUTTON_BOUNDS` 实测值，并按 `WindowRect → ClientRect` 偏移换算（该值相对 WindowRect，客户区被 resize 边框内缩，实测偏差 8–12px）。
- 命中仍走 `platform/dwm.hpp`（`HTMINBUTTON/HTMAXBUTTON/HTCLOSE`），三键区永远优先于 band 拖动/菜单。

## 验收（缺一判失败）

1. 全屏截图：三键可见；三键区后面压另一个窗口时**看不到它**（品红底窗 `leakPx=0`）。
2. 三键中心取样 = 系统 caption 底色；`swapchains=2`、`coversButtons=0`。
3. 命中表：最小化 `IsIconic=True`；最大化两次 `IsZoomed False→True→False`；关闭 exit=0 且 <2s。
4. `Frameless` / `Default` 三键区同点 `diffPx=0`（不许改坏另外两形态）。
5. 证据：`artifacts/selftest/chrome_swapchain.txt`（`swapchains=2 coversButtons=0 leakPx=0 buttonsVisible=1 hit=3 pass=1`）+ `artifacts/selftest/chrome_caption.txt`。
