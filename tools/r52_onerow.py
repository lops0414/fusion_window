import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")
old = "- 模板窗口：`WindowFrame::System` + `extendIntoClientArea` + band 标题/MenuBar + 右侧止于三键 +\n  整条带可拖 + 三键区优先；内容区**一个 Canvas**（默认静态，不常驻动画）。"
new = ("- 模板窗口：`WindowFrame::System` + `extendIntoClientArea` + band 标题/MenuBar + 右侧止于三键 +\n"
       "  整条带可拖 + 三键区优先；内容区**一个 Canvas**（默认静态，不常驻动画）。\n"
       "- **标题与菜单必须同一行**（二合一）：band 顶在客户区 y=0，标题与菜单同一水平线；\n"
       "  **禁止**系统 caption 行 + 自绘 band 行叠成两行（曾因未处理 NCCALCSIZE/未清窗口文本被判不合格）。")
assert t.count(old) == 1
p.write_text(t.replace(old, new), encoding="utf-8", newline="\n")
print("bytes =", p.stat().st_size)
