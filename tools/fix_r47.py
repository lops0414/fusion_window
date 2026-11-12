import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')
i = t.find('## R47 —')
assert i != -1
new = """## R47 — 弹层必须加**柔和阴影**（表面/圆角/内边距保持现状，不要改）

- **事故**：Select/Combobox 候选列表只有描边、没有阴影，缺浮起感，比 shadcn 示例"违和"。
- **范围**：只加阴影。**现有面板的白底、1px border、圆角 8、内边距 4 保持不动**（用户已认可感官）。
- **阴影规格**：D2D `D2D1Shadow` 效果，`blurRadius=8`、`offsetY=2`、
  alpha **0.10（light）/ 0.16（dark）**；面板四周外扩 **12DIP** 画阴影，
  **Layer / swapchain bounds 必须含阴影区，不许被裁半**；阴影不参与命中（命中仍按面板矩形）。
- 适用：Select / Combobox / DropdownMenu / ContextMenu / Popover / Command / DatePicker / Tooltip。
- **禁止**：实心矩形冒充模糊、阴影被裁、暗色用亮色阴影、顺手改圆角/内边距/边框。
- 验收：`popup_surface.txt`：`shadowBlur=8 offsetY=2 alpha=0.10/0.16 clipped=0 outerPx=#RRGGBB bg=#RRGGBB pass=1`
  + light/dark 各一张弹层裁剪图（面板外 12px 环像素不等于背景）。
"""
t = t[:i] + new
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)