p = 'include/ui/components/text_input.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

old = """						ensureCaretVisible_ = false;
					}
					if (!NearlyEqual(previousScrollY, scrollY_, 0.001f)) {"""
new = """						ensureCaretVisible_ = false;
					}
					// 夹到"最后一行贴底"的上限：不让最小滚动把视区推过文档末尾。
					scrollY_ = (std::clamp)(scrollY_, 0.0f, maxScrollY);
					if (!NearlyEqual(previousScrollY, scrollY_, 0.001f)) {"""
assert t.count(old) == 1, t.count(old)
t = t.replace(old, new)
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('clamp restored')