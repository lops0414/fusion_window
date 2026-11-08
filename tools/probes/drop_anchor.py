p = 'include/ui/components/text_input.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

lines = t.split('\n')
start = None
for i, line in enumerate(lines):
    if 'state.content.top = (std::max)(state.content.top,' in line:
        start = i
        break
assert start is not None, 'anchor line not found'

# 往上找 if (!hasVerticalScroll_ ...) 那一行；再往上把紧邻的注释行也删掉
if_line = start
while if_line > 0 and 'if (!hasVerticalScroll_' not in lines[if_line]:
    if_line -= 1
assert 'if (!hasVerticalScroll_' in lines[if_line], 'if line not found'

# 找到 if 块的结束 '}'
end = start
while end < len(lines) and lines[end].strip() != '}':
    end += 1
assert lines[end].strip() == '}', 'close brace not found'

# 注释块（连续 // 行）一并删掉
c = if_line
while c > 0 and lines[c - 1].strip().startswith('//'):
    c -= 1

removed = lines[c:end + 1]
del lines[c:end + 1]

# 去掉因此留下的连续空行
while c < len(lines) and c > 0 and lines[c].strip() == '' and lines[c - 1].strip() == '':
    del lines[c]

t = '\n'.join(lines)
assert 'state.content.top = (std::max)(state.content.top,' not in t
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('removed %d lines (bottom-anchor block)' % len(removed))
for r in removed:
    print('  -', r.strip()[:100])