import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')
i = t.find('## R45 —')
assert i != -1
new = """## R45 — `ui_gallery` 左侧必须是**分类树**（WinUI Gallery 形态）

- **结构**：9 分类 + 53 叶子（`docs/GALLERY_NAV.md`）；分类行 = 可旋转 chevron（收起 ▸/展开 ▾）+ 文本；
  叶子行 = 缩进 24DIP + 文本 + 右侧 Badge 槽（`New` / `Updated` / `Planned`，可空）。
- **行为**：
  1. 点分类行**只**展开/折叠（150–250ms 高度动画 + chevron 旋转同步，R23），**右页不变**；
  2. 点叶子行才切右页；选中行给**整行** `accent` 背景（跨满宽度，圆角 6）+ 文本 `foreground`，
     未选中 hover `accent` 50%；
  3. 行高 40DIP、左 padding 12；分类行无 Badge；叶子 Badge 高度 20、圆角 4、`ring` 描边；
  4. 展开状态/选中项持久化到 `HKCU\\Software\\FusionWindow\\Gallery`，默认展开"基础/反馈"选中 Button；
  5. 左栏 = TreeView（R25 Row）+ 统一 ScrollBar（R24/R36，8DIP 预留，右侧悬浮不压文本）；
  6. 键盘 ↑↓/←→/Enter/Home/End；53 条目全可达，未实现页显示 `Planned` 占位。
- **验收**：`artifacts/selftest/gallery_nav.txt`：
  `gallery_nav categories=9 leaves=53 chevron=1 rowH=40 badge=3 selectedFullRow=1 categoryNoSwitch=1 leafSwitch=53/53 persist=1 scrollbar=1 pass=1`
  + 展开中间值 ≥3、分类点击后右页 id 不变、53 叶子逐个 page id 正确、截图对比 WinUI 形态。
"""
t = t[:i] + new
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)