import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')

old = "  7. **主题切换位置**：放在右页标题行右上角的 ghost 图标按钮（32×32，sun/moon），点开 DropdownMenu\n     选择 Light/Dark/System/Brand（带 check）；**不要**塞在左栏底部（会被窗口高度截断）。"
new = old + ("\n  8. **左右两栏都不得有边框/圆角卡片/阴影**：右页也不许包成卡片；两栏之间只用**一根 1px 竖线**分隔\n"
             "     （`tokens.border`，从内容区顶部到底部，左边距/右边距各 16DIP 留白；不随主题变粗）。")
assert t.count(old) == 1
t = t.replace(old, new)
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)