# System/Chrome 窗口的上屏路径与三键区（R60 / R59）

## 结论（现行实现，2026-11-16）

一个窗口 = **1 块 swapchain（离屏渲染目标）+ 1 个 `IDCompositionVirtualSurface`（上屏）**：

1. swapchain 仍由 D3D 创建，D2D 照常画到它的后台缓冲（所有渲染/缓存代码不变）；
2. 每帧 `EndDraw` 后：`CopyResource` 后台缓冲 → SRV 纹理 → D2D `DrawImage` 写进 virtual surface（`BeginDraw`/`EndDraw`，处理 `offset`）；
3. `virtualSurface` 作为 `swapChainVisual` 的内容；`dcompDevice->Commit()` 上屏；合成路径**不再 `Present/Present1`**（`presentedFrames` 由 Commit 驱动）；
4. band（标题+菜单）画在 caption 条内；**移除**了 `DESTINATION_OUT` 擦除三键矩形的逻辑——那正是漏后窗的根因（三键矩形底缘多擦一行）。

## 为什么不是直接 Present

DWM 的三键合成在我们内容**之下**：swapchain 直接 Present 时内容压在 caption 之上，一填就把三键盖没；改用 virtual surface 作为 visual 内容后，三键与 band 可同显，且三键区不再被擦成 alpha=0（`leakPx=0`）。

## 与参考实现的关系

`tetrisBot/src/3rdparty/chrome`（= `custom-chrome-master` 同一套）用 `CreateVirtualSurface` + `SetContent` + `BeginDraw/EndDraw` 上屏、`WM_NCCALCSIZE` 只减左右/底边框、`margins={0,0,captionH,0}`。我们照抄其"virtual surface 作为 visual 内容"的做法，但保留 swapchain 作为渲染目标（用户要求的 B 方案：swapchain 只作渲染目标，内容进 virtual surface）。

## 验收（缺一判失败）

1. 全屏截图（品红底窗）：三键可见 + 标题/菜单可见；
2. 三键矩形全采样 `leakPx=0`；三键中心取样 = band 底色；
3. 命中表：最小化 `IsIconic=True`；最大化两次 `IsZoomed False→True→False`；关闭 exit=0 且 <2s（点击坐标 `windowRect.left + buttonBounds.left + buttonWidth*(i+0.5)`）；
4. `artifacts/selftest/chrome_caption.txt`：`virtualSurface=1 presentSkipped=1 buttonsVisible=1 titleMenuVisible=1 leakPx=0 hit=3 pass=1`。
