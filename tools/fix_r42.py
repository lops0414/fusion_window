import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')
i = t.find('## R42 —')
assert i != -1
t = t[:i] + """## R42 — 滚动条外观只认源码函数，禁止照截图重画

- `RenderStandardScrollbar`/`DrawRadixScrollbar` 是唯一绘制实现，控件/主题/DPI 都调用它。
- 禁止自写 thumb/track、自定圆角/透明度；`scroll_bar.hpp` 内不得有第二套 thumb/track 绘制。
- 检查：`git grep -n "DrawRadixScrollbar"` 至少 1 处调用；`git grep -n "FillRoundedRectangle" scroll_bar.hpp`
  只允许出现在调用该函数之外为零。
"""
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)