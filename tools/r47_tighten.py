import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')
i = t.find('## R47 —')
assert i != -1
new = """## R47 — 弹层必须加**柔和阴影**（表面/圆角/内边距保持现状，不要改）

- **事故**：Select/Combobox 候选列表只有描边、没有阴影，缺浮起感；首版阴影又太紧/太淡，像"硬边"，比 shadcn 差。
- **范围**：只改阴影。**面板白底、1px border、圆角 8、内边距 4 保持不动**（用户已认可表面）。
- **阴影规格**（D2D `D2D1Shadow`）：
  1. 输入是**面板圆角矩形本身**（不含 padding 扩展），`blurRadius=12`、`offsetY=4`、`spread=0`；
  2. alpha **0.12（light）/ 0.20（dark）**；颜色用 `foreground` 的黑/白推导，不许纯黑硬编码；
  3. 面板外扩 **16DIP** 作为阴影绘制区，**Layer/swapchain bounds 必须含这 16DIP**，四边都不许裁；
  4. 阴影不参与命中（命中仍按面板矩形）。
- **必须实测审核**（不许只看一眼）：
  - 沿面板四边各取 2/6/12DIP 外一行的像素，打印 RGB 与"相对背景的暗度"；
  - 要求：四边**单调渐变**（越远越接近背景）、相邻采样差值 ≤8/255（无硬边）、
    左右同一距离差 ≤2/255（水平对称）、底部暗度 > 顶部（offsetY）；
  - 若任一条不满足，调 `blurRadius/offsetY/alpha` 重来，不许改圆角/边框/内边距。
- 验收：`popup_surface.txt`：
  `shadowBlur=12 offsetY=4 alpha=0.12/0.20 margin=16 clipped=0 hardEdge=0 symDelta=.. monotonic=1 pass=1`
  + light/dark 各一张弹层裁剪图（含四周 16DIP）+ 四边采样表。
"""
t = t[:i] + new
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)