import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")
old = "- 验收 `idle_redraw.txt`：`window=3s drawDelta=0 presentDelta=0 rebuildsDelta=0 dirtyFrames=0 pass=1` + 3s 日志。"
new = old + "\n- **外部独立核验（必做）**：静置 3s 内进程 CPU 时间增量 ≤30ms（Release）、窗口 HUD `Dirty redraws` 不变、\n  无 `RequestRedraw` 调用；探针只作辅证，不许只信自报数字。"
assert t.count(old) == 1, t.count(old)
p.write_text(t.replace(old, new), encoding="utf-8", newline="\n")
print("bytes =", p.stat().st_size)
