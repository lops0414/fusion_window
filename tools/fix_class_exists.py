p = r'D:\contribute\fusion_window\include\platform\ui_window.hpp'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

old = """\t\t\tif (!RegisterClassExW(&wc)) {
\t\t\t\treturn nullptr;
\t\t\t}"""
new = """\t\t\tif (!RegisterClassExW(&wc)) {
\t\t\t\t// R31：同一进程里创建第二个 App/窗口时，窗口类已注册过是正常情况
\t\t\t\t//（同一个 UiWindowProc、同一实例），不能当成失败——否则多窗口/多 App
\t\t\t\t// 场景会直接 abort（date_picker_test 就踩到了）。
\t\t\t\tif (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
\t\t\t\t\treturn nullptr;
\t\t\t\t}
\t\t\t}"""
assert t.count(old) == 1, t.count(old)
t = t.replace(old, new)
open(p, 'w', encoding='utf-8', newline='\n').write(t)
print('window class tolerance patched')