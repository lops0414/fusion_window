# 主题切换不得破坏裁剪（Theme × Clipping）

> 规则 **R27**。事故：gallery 连续切主题几次后，内容越出视区（ScrollArea 裁剪失效/静态段 clip 陈旧）。

## 1. 为什么主题会碰裁剪

主题切换会触发两类重录：
- **颜色重录**：命令列表里烘焙的颜色必须重烘（`cacheRebuilds=1`）；
- **几何重录**：`radius/controlHeight/spacing` 变化 → 布局重排 → ScrollArea 视口/行高/滚动范围变化。

若重烘只换颜色、不重算 **clip 矩形**，或重排后没把新的 viewport 写回裁剪栈/静态段，
就会出现"内容画到视区外"——尤其在 gallery 的 ScrollArea + 卡片 + 圆角卡片组合里。

## 2. 不变量（必须成立）

1. **裁剪是每帧真值**：绘制前所有裁剪矩形由**当前帧**的 `bounds`/`viewport`/`scrollY` 计算，
   不许复用上帧或上主题的 clip；
2. **重烘必带 clip**：命令列表重烘（颜色或几何）时，重建命令必须携带**当前** clip；
3. **主题切换后**：静态段缓存（`archivedSegments_`）必须失效或重录，不许保留旧 clip 的段；
4. **溢出即背景**：客户区/ScrollArea 视口之外的像素必须等于页面背景色（或父级内容），
   不许出现卡片/文字/描边残影；
5. **测试可复现**：主题切换 + 滚动组合下，视口边缘 8px 环内不得有内容像素。

## 3. 实现要求

- `ThemeService` 切主题后：
  a) 失效所有命令列表（颜色重烘）；
  b) 若几何 token 变化 → 标 layout dirty → 重排 → **裁剪栈重算**；
  c) 清空静态段缓存（或按新 clip 重录）；
  d) 命中索引按 R15 只在几何变化时失效；
- `RenderCached` 录制时把 clip 作为段 key 的一部分（clip 变了必须换段，不许复用）；
- `ScrollArea` 绘制前用 `PushAxisAlignedClip(viewport)` + 变换后的内容，结束时必然 `Pop`；
- 断言：`aver::verify(clip 在 client 内)`（R3）。

## 4. 回归测试（必须）

`ui_gallery` 增加自动化用例（可脚本驱动 F5–F8 + 滚轮）：
1. **连续切主题 20 次**（Light/Dark/System/Brand 循环）；
2. 每次切换后滚到 25%/50%/100% 三个位置；
3. 每步抓图，检查：
   - 视口外 8px 环像素 == 背景色（容差 ≤2/255）；
   - `over=0`、`rebuilds` 合理（纯颜色切换不增 layout）；
   - 内容 bbox 不超出视口（按卡片/文本 bbox 计算）；
4. 结果写 `artifacts/selftest/theme_clip_regression.txt`：
   `theme_clipping toggles=20 scroll=3 outOfViewportPixels=0 over=0 pass=1`；
5. 任何一次失败保留截图到 `artifacts/theme/clip_fail_*.png` 并标出越界区域。

## 5. 已知薄弱点（修复时重点看）

- `archivedSegments_` 的 clip 缓存在主题几何变化后未失效；
- `RenderCached` 段 key 未包含 clip；
- ScrollArea 的 `viewport` 在重排后没重新下发；
- 圆角卡片重烘时 `PushLayer` 与 clip 顺序颠倒（先 clip 后 layer 才不越界）；
- 高 DPI 下 clip 取整（`floor/ceil`）导致 1px 越界，需统一取整策略。