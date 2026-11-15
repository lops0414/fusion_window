import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")
old = "- 交付：`examples/caption_canvas_window.cpp`（单文件、可复制）+ CMake target `ui_caption_canvas`"
new = ("- **行为必须遵守 `docs/RULES_ARCHIVE.md` 标题菜单栏全套 R35–R47**（双态 band/整宽可拖/点击语义/\n"
       "  flyout 折叠与 hover/拖拽即收菜单/同 alpha/压诊断），模板只是它的可复制封装。\n"
       + old)
assert t.count(old) == 1
p.write_text(t.replace(old, new), encoding="utf-8", newline="\n")
print("bytes =", p.stat().st_size)
