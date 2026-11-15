import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")
old = "- **外部独立核验（必做）**：静置 3s 内进程 CPU 时间增量 ≤30ms（Release）、窗口 HUD `Dirty redraws` 不变、"
new = ("- **指针移动不算脏**：只移动鼠标、未进入任何可交互控件或 hover 状态未变化时，不许 `MarkContentChanged`/出帧。\n"
       + old)
assert t.count(old) == 1
p.write_text(t.replace(old, new), encoding="utf-8", newline="\n")
print("bytes =", p.stat().st_size)
