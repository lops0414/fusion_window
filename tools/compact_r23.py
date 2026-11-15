import pathlib
p=pathlib.Path("AGENTS.md"); t=p.read_text(encoding="utf-8").replace("\r\n","\n")
i=t.find("## R23 —"); j=t.find("## R24 —")
new="""## R23 — 所有控件必须有过渡与动画（禁止瞬变）

- 动效 token（`docs/MOTION.md` 唯一规范）：hover 100ms、press 70ms、focus 90ms、fast 120ms、base 160ms、
  popover 160ms、exit 120ms、page 220ms、shimmer 1200ms；一律走 `AnimateSlot`/`transition`/`ui::animate`，
  禁止 `std::this_thread`/每帧手写插值。
- hover/press/focus/选中/展开/弹层/错误/加载/删除态都必须有过渡（reduced-motion 例外，直接跳终值）；
  中断反向从当前进度；hover/press/focus 只改视觉不动布局；几何动画命中同帧跟随（R15）。
- 性能：单控件 ≤0.05ms/帧；同屏 100 动画控件 `over=0`。
- 每控件交 `motion_<control>.txt`：`samples≥3`、时长 token ±20%、终值精确、hover 中途移出可回落。
- 验收：≥3 中间值；100 动画 `over=0`；双配置 exit=0、关窗 <2s；`ui_gallery` 有 Motion 页。

"""
t=t[:i]+new+t[j:]
p.write_text(t,encoding="utf-8",newline="\n"); print(p.stat().st_size)
