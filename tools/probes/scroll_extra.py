p = 'include/ui/components/text_input.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')


def rep(a, b, n=1):
    global t
    assert t.count(a) == n, ('ANCHOR', a[:80], t.count(a))
    t = t.replace(a, b)


# 1) 成员：滚动偏移相对"锚点行 y"的额外量（切片窗口变化时保持稳定）
rep("""			float scrollY_ = 0.0f;""",
    """			float scrollY_ = 0.0f;
			// scrollY_ 相对锚点行 y 的额外偏移。切片窗口(多行分片)变化会让锚点行的
			// **局部** y 改变，用"锚点 + 额外量"表达偏移才能跟着窗口一起平移，
			// 否则巨量文本下光标会被甩出视区(caretVis=0)。
			float scrollExtra_ = 0.0f;""")

# 2) 锚点分支：锚点变了才重算偏移，而且额外量要跟着更新
old = """					FLOAT anchorX = 0.0f;
					FLOAT anchorY = 0.0f;
					DWRITE_HIT_TEST_METRICS anchorMetrics{};
					if (SUCCEEDED(layout->HitTestTextPosition(
						static_cast<UINT32>(anchorLocal), FALSE, &anchorX, &anchorY, &anchorMetrics))) {
						// ֻêб˲ƫƣֵ֡ǰƫơ
						// ǰÿ֡êеж뵽ˣһߣ
						// ƪͱȥһײ´Ƭհס
						if (lastScrollAnchor_ != scrollAnchor_) {
							scrollY_ = anchorY;
						}
					}
					lastScrollAnchor_ = scrollAnchor_;"""
# 中文注释是 GBK 字节，按行定位更稳
lines = t.split('\n')
start = None
for i, line in enumerate(lines):
    if 'FLOAT anchorX = 0.0f;' in line:
        start = i
        break
assert start is not None
end = None
for j in range(start, len(lines)):
    if lines[j].strip() == 'lastScrollAnchor_ = scrollAnchor_;':
        end = j
        break
assert end is not None
new = """					FLOAT anchorX = 0.0f;
					FLOAT anchorY = 0.0f;
					DWRITE_HIT_TEST_METRICS anchorMetrics{};
					bool haveAnchor = false;
					if (SUCCEEDED(layout->HitTestTextPosition(
						static_cast<UINT32>(anchorLocal), FALSE, &anchorX, &anchorY, &anchorMetrics))) {
						haveAnchor = true;
						// 锚点行变化（滚轮/翻页/新的滚动基准）才把它的行顶对到视区顶端；
						// 其余帧保持"锚点 + 额外量"，于是光标在视区内移动不会挪动整篇。
						if (lastScrollAnchor_ != scrollAnchor_) {
							scrollExtra_ = 0.0f;
						}
						scrollY_ = anchorY + scrollExtra_;
					}
					lastScrollAnchor_ = scrollAnchor_;""".split('\n')
lines[start:end + 1] = new
t = '\n'.join(lines)

# 3) ensure-caret 之后：把实际滚动回写成"相对锚点"的额外量，再夹上限
rep("""					// 夹到"最后一行贴底"的上限：不让最小滚动把视区推过文档末尾。
					scrollY_ = (std::clamp)(scrollY_, 0.0f, maxScrollY);""",
    """					// 夹到"最后一行贴底"的上限：不让最小滚动把视区推过文档末尾。
					scrollY_ = (std::clamp)(scrollY_, 0.0f, maxScrollY);
					if (haveAnchor) {
						scrollExtra_ = scrollY_ - anchorY;
					}""")

out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('scroll extra ok')