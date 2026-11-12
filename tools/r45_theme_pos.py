import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')

old = "  6. 键盘 ↑↓/←→/Enter/Home/End；53 条目全可达，未实现页显示 `Planned` 占位。"
new = ("  6. 键盘 ↑↓/←→/Enter/Home/End；53 条目全可达，未实现页显示 `Planned` 占位；\n"
       "  7. **主题切换位置**：放在右页标题行右上角的 ghost 图标按钮（32×32，sun/moon），点开 DropdownMenu\n"
       "     选择 Light/Dark/System/Brand（带 check）；**不要**塞在左栏底部（会被窗口高度截断）。")
assert t.count(old) == 1
t = t.replace(old, new)
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)