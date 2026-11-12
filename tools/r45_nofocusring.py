import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')

old = "  5. 左栏 = TreeView（R25 Row）+ 统一 ScrollBar（R24/R36，8DIP 预留，右侧悬浮不压文本）；"
new = ("  5. 左栏 = TreeView（R25 Row）+ 统一 ScrollBar（R24/R36，8DIP 预留，右侧悬浮不压文本）；\n"
       "     左栏容器**任何状态都不得有边框/圆角卡片/焦点环**（含键盘聚焦时）；键盘焦点只靠选中行 `accent` 体现，\n"
       "     `navBorder=0` 必须对 idle / hover / focus 三种状态都成立；")
assert t.count(old) == 1
t = t.replace(old, new)
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)