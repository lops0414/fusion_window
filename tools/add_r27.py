p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r27 = """
## R27 — 主题切换**不得破坏裁剪**（视区外不得出现内容像素）

- **事故**：gallery 连续切换主题几次后内容越出视区（卡片/文字画到 ScrollArea 视口外）。
  根因类别：主题重烘只换颜色没重算 clip；重排后旧 viewport 未下发；静态段缓存保留旧 clip；
  段 key 未包含 clip；`PushLayer` 与 clip 顺序颠倒。
- **不变量**：
  1. **裁剪是每帧真值**：绘制前所有 clip 由当前帧 `bounds/viewport/scrollY` 计算，禁止复用上帧/上主题 clip；
  2. **重烘必带 clip**：命令列表颜色重烘或几何重烘时，重建命令必须携带当前 clip；
  3. **主题切换后**：静态段缓存（`archivedSegments_`）失效或按新 clip 重录；
  4. **溢出即背景**：客户区/ScrollArea 视口之外像素必须等于背景色（容差 ≤2/255），不得有残影；
  5. `RenderCached` 的段 key **必须包含 clip**；`ScrollArea` 绘制必然 `PushAxisAlignedClip(viewport)` 且成对 Pop；
  6. 命中索引只在几何变化时失效（R15），纯颜色切换不得重建。
- **回归测试（必须自动化，不许只看一眼）**：
  1. 连续切主题 **20 次**（Light/Dark/System/Brand 循环）；
  2. 每次切完滚到 **25% / 50% / 100%** 三个位置；
  3. 每步抓图，断言：视口外 8px 环像素 == 背景（≤2/255）、内容 bbox 不越界、`over=0`、纯颜色切换 `rebuilds` 不增；
  4. 结果 `artifacts/selftest/theme_clip_regression.txt`：
     `theme_clipping toggles=20 scroll=3 outOfViewportPixels=0 over=0 pass=1`；
  5. 失败必须保留截图并标出越界区域，不许"重跑一次就过"。
- 设计与排查清单见 `docs/THEME_CLIPPING.md`。
"""

if '## R27 —' not in t:
    t = t.rstrip('\n') + '\n' + r27
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R27 added')