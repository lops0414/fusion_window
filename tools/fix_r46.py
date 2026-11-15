import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")
t = t.replace("- **事故**：gallery 主\n", "- **事故**：gallery 主题 Select 贴底边打开，候选列表向下弹被窗口底边截断（只露出半行）。\n")
p.write_text(t, encoding="utf-8", newline="\n")
print("bytes =", p.stat().st_size)
