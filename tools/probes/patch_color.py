import sys

def load(path):
    raw = open(path, 'rb').read()
    bom = raw.startswith(b'\xef\xbb\xbf')
    txt = (raw[3:] if bom else raw).decode('utf-8')
    crlf = '\r\n' in txt
    if crlf:
        txt = txt.replace('\r\n', '\n')
    return txt, bom, crlf

def save(path, txt, bom, crlf):
    out = txt.replace('\n', '\r\n') if crlf else txt
    open(path, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))

p = 'include/ui/components/text_input.hpp'
txt, bom, crlf = load(p)

def sub(old, new, name, expect=1):
    global txt
    n = txt.count(old)
    if n != expect:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

# ---------------------------------------------------------------
# 1) 选区颜色变淡
# ---------------------------------------------------------------
sub('''				// 1. 选区（在 glyph 下层）
				DrawSelection(context, visual.layout, origin, visual.content,
					PrepareSharedBrush(context, SharedBrushSlot::Primary, selectionColor_));''',
'''				// 1. 选区（在 glyph 下层）
				// 填充用 accent 的淡色版：直接拿 accent 原色铺底太深，正文压在上面
				// 几乎看不清（用户反馈"选区颜色太深不利于查看"）。22% 不透明度在浅色
				// 与深色主题下都是"看得见、不抢字"的强度。
				DrawSelection(context, visual.layout, origin, visual.content, snap,
					PrepareSharedBrush(context, SharedBrushSlot::Primary, SelectionFillColor()));''',
 'selection fill', 1)

# 助手：把 accent 压成淡色（放在 PrepareSharedBrush 之前即可）
sub('''			void DrawSelection(ID2D1DeviceContext* context, IDWriteTextLayout* layout, D2D1_POINT_2F origin, const D2D1_RECT_F& viewportClip, ID2D1SolidColorBrush* selectionBrush) {
				if (!layout || imeActive_ || !HasSelection()) return;''',
'''			// 选区填充色：accent 压到 22% 不透明度（见 Render 里的注释）。
			[[nodiscard]] D2D1_COLOR_F SelectionFillColor() const {
				D2D1_COLOR_F c = selectionColor_;
				c.a = 0.22f;
				return c;
			}

			void DrawSelection(ID2D1DeviceContext* context, IDWriteTextLayout* layout, D2D1_POINT_2F origin, const D2D1_RECT_F& viewportClip, const RenderSnapshot& snap, ID2D1SolidColorBrush* selectionBrush) {
				if (!layout || snap.imeActive || !snap.hasSelection) return;''',
 'selection helper', 1)

save(p, txt, bom, crlf)
print('STEP 1 DONE')