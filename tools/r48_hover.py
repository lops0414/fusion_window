import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")
old = "- 定位：先量 drawDelta，再二分 `WantsHostFrameTick`/`IsAnimating`；禁止关动画/砍功能过验收。"
new = old + "\n- **hover 结束不许残留 tick**：hover/press/focus 槽到终值必须停；鼠标移开 1.5s 后 3s 内 `drawDelta=0`；\n  `SetHostHovered`/`OnHover` 必须幂等，禁止每帧重复 reveal；`dirty redraws==0` 时一个字都不画。"
assert t.count(old) == 1
p.write_text(t.replace(old, new), encoding="utf-8", newline="\n")
print("bytes =", p.stat().st_size)
