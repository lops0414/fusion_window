from PIL import Image

p = r'D:\contribute\fusion_window\artifacts\frames_ime\memo_gap_a3.png'
im = Image.open(p).convert('RGB')
W, H = im.size
px = im.load()

# 在右栏里找输入框：扫描 y=560..900，统计每行"暗像素"(文字) 与"边框像素"
def row_stats(y, x0=800, x1=min(W, 1545)):
    dark = 0
    for x in range(x0, x1):
        r, g, b = px[x, y]
        if r < 120 and g < 120 and b < 120:
            dark += 1
    return dark

rows = [(y, row_stats(y)) for y in range(560, min(H, 940))]
text_rows = [y for y, d in rows if d > 6]
print('text row range:', (min(text_rows), max(text_rows)) if text_rows else None)
# 找连续的文本行块（行与行间隔 < 5px 视为同一行）
blocks = []
cur = None
for y in range(560, min(H, 940)):
    d = row_stats(y)
    if d > 6:
        if cur is None:
            cur = [y, y]
        else:
            cur[1] = y
    else:
        if cur is not None and y - cur[1] > 2:
            blocks.append(tuple(cur)); cur = None
if cur:
    blocks.append(tuple(cur))
print('text blocks (y0,y1):')
for b in blocks:
    print('  ', b, 'height', b[1] - b[0] + 1)

# 找边框：整行亮度接近边框色 (200..225) 且几乎整行一致
def border_rows():
    out = []
    for y in range(560, min(H, 940)):
        n = 0
        for x in range(810, min(W, 1540), 4):
            r, g, b = px[x, y]
            if 170 < r < 232 and abs(r - g) < 8 and abs(g - b) < 8:
                n += 1
        if n > 150:
            out.append(y)
    return out

br = border_rows()
print('border-ish rows:', br[:6], '...', br[-6:] if len(br) > 6 else '')