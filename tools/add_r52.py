import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")
i = t.find("## R18 —"); j = t.find("## R19 —")
assert i != -1 and j != -1
r18 = """## R18 — 严格 1:1 对齐 shadcn/ui（token / 几何 / 像素）

- 设计源：`docs/@shadcn_ui - Design System (Community).fig`；唯一规范 `docs/SHADCN_DESIGN.md`。
- token 唯一来源 `ui::ThemeTokens`（light/dark 全表）；组件禁硬编码 `#RRGGBB`；字体 Inter（回退 Segoe UI/雅黑）。
- 几何：Button h36/px16、Input h36/px12、Card p24/圆角12/1px 边框、Badge h22、Checkbox 16、
  Switch 24×44、Dialog 圆角12、Popover 圆角8 + md 阴影；圆角阶梯 4/6/8/12/full；4px 网格。
- focus-visible 才显示 ring；hover 90–120ms、弹层 140–180ms。
- 像素验收：bbox 误差 ≤1px、颜色逐字节相等、圆角 4 点 ≤1px、行高/基线 ≤1px；
  每组件 light/dark/focus 三图 + diff_px=0；例外登记 `docs/SHADCN_COVERAGE.md`。

"""
t = t[:i] + r18 + t[j:]

r52 = """
## R52 — 标题+菜单 band + DWM 三键 必须提供可复制模板示例（Canvas 内容）

- 交付：`examples/caption_canvas_window.cpp`（单文件、可复制）+ CMake target `ui_caption_canvas`
  + `docs/TEMPLATE_CAPTION_CANVAS.md`（三步复制法、关键代码、坑位）。
- 模板窗口：`WindowFrame::System` + `extendIntoClientArea` + band 标题/MenuBar + 右侧止于三键 +
  整条带可拖 + 三键区优先；内容区**一个 Canvas**（默认静态，不常驻动画）。
- 验收 `template_caption.txt`：`caption=1 menu=1 dwmButtons=1 canvas=1 staticIdle=1 close=0 pass=1`
  + 整窗截图 + 三键/菜单真实可操作（关闭 <2s）。
"""
if "## R52 —" not in t:
    t = t.rstrip("\n") + "\n" + r52
p.write_text(t, encoding="utf-8", newline="\n")
print("bytes =", p.stat().st_size)
