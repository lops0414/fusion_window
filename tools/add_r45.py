p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r45 = """
## R45 — `ui_gallery` 左侧必须是**分类树**：点分类展开/折叠，点细分控件才切换右侧页面

- **左侧导航**（对齐 WinUI Gallery）：9 个分类 + 53 个细分控件（见 `docs/GALLERY_NAV.md`）：
  基础/反馈、选择/表单、文本、容器/布局、列表/表格、选择器/日期、导航、媒体、弹层。
- **行为**：
  1. 分类行点击**只**展开/折叠（150–250ms 高度动画，R23），**不切换**右侧页面；
  2. 细分控件行点击 → 右侧只显示该控件页（同一时刻一页），左栏该行高亮 `accent` 并对齐箭头；
  3. 展开状态/选中项跨启动保留（`app.settings` 或注册表项），默认展开"基础/反馈"并选中 Button；
  4. 左栏必须 TreeView（R25 可组合 Row：图标+文本+可选 Badge）+ 统一 ScrollBar（R24/R36，预留 8DIP）；
  5. 键盘：↑↓ 移动、←→ 折叠/展开、Enter 选中、Home/End、类型搜索（可选）；
  6. 53 个条目必须**全部可达**；尚未实现的控件页显示统一"planned"占位页（不隐藏条目不报错）。
- **验收**：`artifacts/selftest/gallery_nav.txt`：
  `gallery_nav categories=9 leaves=53 expandAnim=1 categoryNoSwitch=1 leafSwitch=1 persist=1 scrollbar=1 pass=1`
  + 展开/折叠中间值 ≥3、点击分类后右侧页面标题不变、点击 53 个叶子各一次页面 id 正确。
"""

if '## R45 —' not in t:
    t = t.rstrip('\n') + '\n' + r45
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R45 added, bytes =', len(t.encode('utf-8')))