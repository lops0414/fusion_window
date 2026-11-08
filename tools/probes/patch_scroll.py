p = 'include/ui/components/text_input.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')


def rep(a, b, n=1):
    global t
    assert t.count(a) == n, ('ANCHOR', a[:90], t.count(a))
    t = t.replace(a, b)


old = """					if (SUCCEEDED(layout->HitTestTextPosition(
						static_cast<UINT32>(anchorLocal), FALSE, &anchorX, &anchorY, &anchorMetrics))) {
						scrollY_ = anchorY;
					}
					// ĩβһпհףĵĩβʱһиպѹڲбϣ
					// Ϊһбеһ롢ѹڿ⡹
					const float maxScrollY = (std::max)(0.0f, textMetrics.height + EstimateLineHeight() - visibleHeight);
					scrollY_ = (std::clamp)(scrollY_, 0.0f, maxScrollY);
					if (ensureCaretVisible_) {
						// 겻ӿʱֻƶ㣬һ֡êзƬ
						FLOAT caretX = 0.0f;
						FLOAT caretY = 0.0f;
						DWRITE_HIT_TEST_METRICS caretMetrics{};
						if (SUCCEEDED(layout->HitTestTextPosition(static_cast<UINT32>(LayoutCaret()), FALSE, &caretX, &caretY, &caretMetrics))) {
							if (caretY < scrollY_ + 1.0f) {
								scrollAnchor_ = (caret_ > 0) ? (caret_ - 1) : 0;
								MarkCacheDirty();
							}
							else if (caretY + caretMetrics.height > scrollY_ + visibleHeight - 1.0f) {
								scrollAnchor_ = caret_;
								MarkCacheDirty();
							}
						}
						ensureCaretVisible_ = false;
					}
"""

# 旧块的中文注释在文件里是 GBK 字节，直接用 ASCII 前缀定位不可行；
# 改为按行号剪裁：找到 "const float maxScrollY" 的上一行到 "ensureCaretVisible_ = false;" 的下一条 "}"
lines = t.split('\n')
start = None
for i, line in enumerate(lines):
    if 'const float maxScrollY = (std::max)(0.0f, textMetrics.height + EstimateLineHeight() - visibleHeight);' in line:
        start = i
        break
assert start is not None, 'maxScrollY line not found'
# 向上找到 scrollY_ = anchorY; 行
anchor_idx = None
for j in range(start, 0, -1):
    if lines[j].strip() == 'scrollY_ = anchorY;':
        anchor_idx = j
        break
assert anchor_idx is not None, 'scrollY_ = anchorY not found'
# 向下找到 ensureCaretVisible_ = false; 之后的第一个 "}"
end = None
for j in range(start, len(lines)):
    if lines[j].strip() == 'ensureCaretVisible_ = false;':
        for k in range(j + 1, len(lines)):
            if lines[k].strip() == '}':
                end = k
                break
        break
assert end is not None, 'end not found'

new_block = """					if (SUCCEEDED(layout->HitTestTextPosition(
						static_cast<UINT32>(anchorLocal), FALSE, &anchorX, &anchorY, &anchorMetrics))) {
						// 只有锚点行变了才用它重算偏移；其余帧保持当前偏移。
						// 以前每帧都把锚点行的行顶对齐到视区顶端：光标一往下走，
						// 整篇就被顶上去一整屏，底部于是留下大片空白。
						if (lastScrollAnchor_ != scrollAnchor_) {
							scrollY_ = anchorY;
						}
					}
					lastScrollAnchor_ = scrollAnchor_;
					// 能滚到的最远处就是"最后一行贴住视区下沿"，不再预留一整行空白。
					const float maxScrollY = (std::max)(0.0f, textMetrics.height - visibleHeight);
					if (ensureCaretVisible_) {
						FLOAT caretX = 0.0f;
						FLOAT caretY = 0.0f;
						DWRITE_HIT_TEST_METRICS caretMetrics{};
						if (SUCCEEDED(layout->HitTestTextPosition(static_cast<UINT32>(LayoutCaret()), FALSE, &caretX, &caretY, &caretMetrics))) {
							// 最小滚动：只上移"刚好让新行底边抵住视区下沿"的距离。
							if (caretY + caretMetrics.height > scrollY_ + visibleHeight - 1.0f) {
								scrollY_ = caretY + caretMetrics.height - visibleHeight + 1.0f;
							}
							else if (caretY < scrollY_ + 1.0f) {
								scrollY_ = caretY;
							}
						}
						ensureCaretVisible_ = false;
					}""".split('\n')

lines[anchor_idx:end + 1] = new_block
t = '\n'.join(lines)

# 成员：记录上一次的滚动锚点
rep("""			float scrollY_ = 0.0f;""",
    """			float scrollY_ = 0.0f;
			// 上一次参与滚动计算的锚点（用来判断"锚点是否变化"，见 SyncScrollOffsets）。
			size_t lastScrollAnchor_ = static_cast<size_t>(-1);""")

out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('scroll patch ok')