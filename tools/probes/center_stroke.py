p = 'include/ui/core/surface_style.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')


def rep(a, b, n=1):
    global t
    assert t.count(a) == n, ('ANCHOR', a[:70], t.count(a))
    t = t.replace(a, b)


# 1) 增加 centerStroke 参数：描边居中（解耦前的几何），而不是向内缩半个线宽
rep("""	inline void DrawSurfaceBorder(ID2D1DeviceContext* context, const D2D1_RECT_F& bounds,
		const SurfaceStyle& style, ID2D1SolidColorBrush* brush) {""",
    """	// centerStroke = true 时描边**居中**在 bounds 上（与解耦前的
	// `DrawRoundedRectangle(RoundedRect(bounds, r, r), brush, width)` 逐像素一致）；
	// false 时向内缩半个线宽（描边整体落在框内）。
	// 输入框这类"聚焦加粗"的控件必须用居中：内缩会把整条边框塞进白底里，
	// 视觉上比原来粗一圈。
	inline void DrawSurfaceBorder(ID2D1DeviceContext* context, const D2D1_RECT_F& bounds,
		const SurfaceStyle& style, ID2D1SolidColorBrush* brush, bool centerStroke = false) {""")

rep("""			if (radius > 0.0f) {
				// 描边以内侧对齐：圆角矩形的外框按半宽内缩，视觉上与逐边线一致。
				const float half = edge.width * 0.5f;
				const D2D1_RECT_F stroke = D2D1::RectF(
					bounds.left + half, bounds.top + half, bounds.right - half, bounds.bottom - half);
				context->DrawRoundedRectangle(
					D2D1::RoundedRect(stroke, (std::max)(0.0f, radius - half), (std::max)(0.0f, radius - half)),
					brush, edge.width);
			}""",
    """			if (radius > 0.0f) {
				const float half = centerStroke ? 0.0f : edge.width * 0.5f;
				const D2D1_RECT_F stroke = D2D1::RectF(
					bounds.left + half, bounds.top + half, bounds.right - half, bounds.bottom - half);
				context->DrawRoundedRectangle(
					D2D1::RoundedRect(stroke, (std::max)(0.0f, radius - half), (std::max)(0.0f, radius - half)),
					brush, edge.width);
			}""")

# 2) 逐边路径同样支持居中
rep("""		drawHorizontal(kBorderTop, bounds.top + (topEdge.Draws() ? topEdge.width * 0.5f : 0.0f));
		drawHorizontal(kBorderBottom, bounds.bottom - (bottomEdge.Draws() ? bottomEdge.width * 0.5f : 0.0f));
		drawVertical(kBorderLeft, bounds.left + (leftEdge.Draws() ? leftEdge.width * 0.5f : 0.0f));
		drawVertical(kBorderRight, bounds.right - (rightEdge.Draws() ? rightEdge.width * 0.5f : 0.0f));""",
    """		const auto halfOf = [centerStroke](const BorderEdge& e) {
			return (centerStroke || !e.Draws()) ? 0.0f : e.width * 0.5f;
		};
		drawHorizontal(kBorderTop, bounds.top + halfOf(topEdge));
		drawHorizontal(kBorderBottom, bounds.bottom - halfOf(bottomEdge));
		drawVertical(kBorderLeft, bounds.left + halfOf(leftEdge));
		drawVertical(kBorderRight, bounds.right - halfOf(rightEdge));""")

out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('DrawSurfaceBorder centerStroke added')

# 3) TextInput 用居中描边，恢复解耦前的聚焦样式
p2 = 'include/ui/components/text_input.hpp'
raw2 = open(p2, 'rb').read()
bom2 = raw2.startswith(b'\xef\xbb\xbf')
t2 = (raw2[3:] if bom2 else raw2).decode('utf-8')
crlf2 = '\r\n' in t2
if crlf2:
    t2 = t2.replace('\r\n', '\n')
old = """				DrawSurfaceBorder(context, box,
					frame.Scaled(focused_ ? 1.8f : 1.0f, 0.58f + FocusProgress() * 0.42f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));"""
new = """				// centerStroke=true：与解耦前 `DrawRoundedRectangle(box, 12, 12, brush, focused?1.8:1.0)`
				// 完全一致（描边居中、半径不缩），否则边框会被整体塞进白底里显粗。
				DrawSurfaceBorder(context, box,
					frame.Scaled(focused_ ? 1.8f : 1.0f, 0.58f + FocusProgress() * 0.42f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f),
					true);"""
assert t2.count(old) == 1, ('textinput border', t2.count(old))
t2 = t2.replace(old, new)
out2 = t2.replace('\n', '\r\n') if crlf2 else t2
open(p2, 'wb').write((b'\xef\xbb\xbf' if bom2 else b'') + out2.encode('utf-8'))
print('TextInput uses centered stroke')