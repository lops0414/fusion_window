p = 'include/ui/components/text_input.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')
L = t.split('\n')
start = None
for i, line in enumerate(L):
    if 'state.content.top = (std::max)(state.content.top,' in line:
        start = i
        break
assert start is not None, 'anchor block not found'
# 往上找注释起点（连续注释行）
j = start
while j > 0 and (L[j - 1].strip().startswith('//')):
    j -= 1
# if 块：if (!hasVerticalScroll_ && ...) { ... } —— start-1 是 if 行？
k = start
while k > 0 and 'if (!hasVerticalScroll_' not in L[k]:
    k -= 1
assert 'if (!hasVerticalScroll_' in L[k], 'if line not found'
end = start
while L[end].strip() != '}':
    end += 1
del L[k:end + 1]
t = '\n'.join(L)
assert 'state.content.top = (std::max)(state.content.top,' not in t
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('bottom-anchor reverted, lines =', len(L))