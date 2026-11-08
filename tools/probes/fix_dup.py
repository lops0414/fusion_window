p = 'include/ui/components/text_input.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')
L = t.split('\n')
# 找重复的 if (SUCCEEDED(layout->HitTestTextPosition( 连续两行块
dup_at = None
for i in range(len(L) - 1):
    if (L[i].strip() == 'if (SUCCEEDED(layout->HitTestTextPosition('
            and L[i + 1].strip().startswith('static_cast<UINT32>(anchorLocal)')
            and L[i + 2].strip() == 'if (SUCCEEDED(layout->HitTestTextPosition('):
        dup_at = i
        break
assert dup_at is not None, 'dup block not found'
del L[dup_at + 2]
del L[dup_at + 1]
t = '\n'.join(L)
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('dedup ok, lines =', len(L))