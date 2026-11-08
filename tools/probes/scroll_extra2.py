p = 'include/ui/components/text_input.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

# 1) 成员（紧跟 scrollY_ 声明，全文唯一）
anchor = '\t\t\tfloat scrollY_ = 0.0f;'
assert t.count(anchor) == 1, t.count(anchor)
t = t.replace(anchor, anchor + """
			// scrollY_ 相对锚点行 y 的额外偏移。多行分片窗口变化会让锚点行的
			// **局部** y 改变，用"锚点 + 额外量"表达偏移才能随窗口一起平移；
			// 只存绝对 scrollY_ 的话，巨量文本下光标会被甩出视区（caretVis=0）。
			float scrollExtra_ = 0.0f;""")

# 2) SyncScrollOffsets 里唯一的 scrollY_ = anchorY;
old = """						if (lastScrollAnchor_ != scrollAnchor_) {
							scrollY_ = anchorY;
						}"""
new = """						if (lastScrollAnchor_ != scrollAnchor_) {
							scrollExtra_ = 0.0f;
						}
						scrollY_ = anchorY + scrollExtra_;"""
assert t.count(old) == 1, ('anchor block', t.count(old))
t = t.replace(old, new)

# 3) clamp 之后回写额外量
old2 = """					// 夹到"最后一行贴底"的上限：不让最小滚动把视区推过文档末尾。
					scrollY_ = (std::clamp)(scrollY_, 0.0f, maxScrollY);"""
assert t.count(old2) == 1, ('clamp', t.count(old2))
t = t.replace(old2, old2 + """
					scrollExtra_ = scrollY_ - anchorY;""")

out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('extra ok, lines =', len(out.split('\n')))