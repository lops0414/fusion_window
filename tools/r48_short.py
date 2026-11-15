import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")
i = t.find("## R48 —")
assert i != -1
new = ("## R48 — 静止帧零重绘（红线）\n\n"
"- 交互结束静置 2s 后，观察 3s：`drawDelta=0 presentDelta=0 rebuildsDelta=0 dirtyFrames=0`。\n"
"- 例外仅：正在播放的动画、TextInput 光标闪烁（仅该控件）、显式 alwaysVisible HUD。\n"
"- 定位顺序：先量 drawDelta，再二分 `WantsHostFrameTick`/`IsAnimating` 的返回者；禁止关动画/砍功能过验收。\n"
"- 验收 `idle_redraw.txt`：`window=3s drawDelta=0 presentDelta=0 rebuildsDelta=0 dirtyFrames=0 pass=1` + 3s 日志。\n")
p.write_text(t[:i] + new, encoding="utf-8", newline="\n")
print("bytes =", p.stat().st_size)
