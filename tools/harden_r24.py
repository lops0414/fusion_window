p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

old = "- 设计与 API 见 `docs/SCROLLBAR.md`。"
new = """- **禁止自绘（硬红线）**：任何"有滚动区域/裁剪溢出"的控件——ScrollView、VirtualScrollView、ListBox、
  Table、TreeView、MessageScroller、日志/命令结果、下拉候选、颜色/字体列表、代码编辑器预览等——
  **一律禁止自己画滚动条**：禁止自绘 thumb/track、禁止自算 `viewport/content` 比例、
  禁止自己处理 thumb 拖动与轨道点击。**必须**实现 `ScrollableContent` 并 `ScrollBar::Bind(content)`，
  由标准 `ui::ScrollBar` 统一负责外观、命中、拖动、翻页、淡入淡出、主题取色。
- **新增控件门槛**：新控件若内容会溢出，**先接 `ScrollBar` 再谈提交**；PR/提交说明必须写
  `scrollbar=<control>` 与证据文件名，否则视为未完成。
- **代码级检查（必须过）**：
  1. `git grep -n "thumb" -- include/ui/components` 只允许出现在 `scrollbar_unified.hpp`/`scroll_bar.hpp`；
  2. 控件文件里不得出现 `DrawRoundedRectangle(...thumb...)`、`SetScrollY` 自算比例、
     `IDC_SIZEWE` 自建滚动条等；
  3. 每个可滚动控件必须有 `scrollbar_<control>.txt`，且 `pass=1`。
- 设计与 API 见 `docs/SCROLLBAR.md`。"""
assert t.count(old) == 1, t.count(old)
t = t.replace(old, new)
open(p, 'w', encoding='utf-8', newline='\n').write(t)
print('R24 hardened')