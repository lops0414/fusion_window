p = 'include/ui/components/text_input.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

old = 'const float maxScrollY = (std::max)(0.0f, textMetrics.height + EstimateLineHeight() - visibleHeight);'
new = ('// 能滚到的最远处就是"最后一行贴住视区下沿"：不再额外预留一整行。\n'
       '\t\t\t\t\t// 多留的那一行会让文档末尾出现整行空白，也是"整体上滚过头"的来源之一。\n'
       '\t\t\t\t\tconst float maxScrollY = (std::max)(0.0f, textMetrics.height - visibleHeight);')
assert t.count(old) == 1, t.count(old)
t = t.replace(old, new)
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('maxScrollY fixed')