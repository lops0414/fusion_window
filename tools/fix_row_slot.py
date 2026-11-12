p = r'D:\contribute\fusion_window\include\ui\components\tree_view_impl.hpp'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

old = """\t\tfloat x = rowRect.left + 6.0f + static_cast<float>(record.depth) * options_.indent;
\t\tif (!record.children.empty() || record.hasChildrenFlag) {
\t\t\tx += 16.0f;
\t\t}
\t\tif (options_.checkable) {
\t\t\tx += 24.0f;
\t\t}"""
new = """\t\tfloat x = rowRect.left + 6.0f + static_cast<float>(record.depth) * options_.indent;
\t\t// R28：箭头槽位**始终**保留（叶子行也留 16DIP），否则可勾选的叶子行文本会
\t\t// 从复选框底下开始画（"b504" 的 5 被复选框压住）。
\t\tx += 16.0f;
\t\tif (options_.checkable) {
\t\t\tx += 24.0f;
\t\t}"""
assert t.count(old) == 1, t.count(old)
t = t.replace(old, new)
open(p, 'w', encoding='utf-8', newline='\n').write(t)
print('row slot fixed')