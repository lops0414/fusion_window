import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")
i = t.find("## R47 —")
assert i != -1
new = "## R47 — 弹层必须有柔和阴影（blur12/offsetY4/alpha .12-.20，四边不许裁）\n\n- 只改阴影；面板白底/1px border/圆角8/内边距4 保持不动。\n- D2D1Shadow：blurRadius=12、offsetY=4、spread=0、alpha=0.12(light)/0.20(dark)，颜色由 foreground 推导。\n- 面板外扩 16DIP 阴影区，Layer bounds 必须含它；阴影不参与命中。\n- 实测：四边各取 2/6/12DIP 采 RGB；要求单调、相邻差 ≤8/255、左右差 ≤2/255、底部暗度>顶部。\n- 验收 `popup_surface.txt`：`blur=12 offsetY=4 alpha=.12/.20 margin=16 clipped=0 hardEdge=0 sym=.. monotonic=1 pass=1` + 四边采样表 + 浅/深截图。\n"
p.write_text(t[:i] + new, encoding="utf-8", newline="\n")
print("bytes =", p.stat().st_size)
