from PIL import Image

src = r'D:\contribute\fusion_window\artifacts\frames_ime\surf_page_13.png'
im = Image.open(src).convert('RGB')
W, H = im.size
px = im.load()

x0, x1 = 800, 1460
y0, y1 = 520, 900

def is_border(c):
    r, g, b = c
    return 190 <= r <= 232 and abs(r - g) <= 8 and abs(g - b) <= 8

def frac_border(y):
    n = 0
    for x in range(x0, x1, 2):
        if is_border(px[x, y]):
            n += 1
    return n / ((x1 - x0) // 2)

def frac_dark(y):
    n = 0
    for x in range(x0, x1):
        r, g, b = px[x, y]
        if r < 120 and g < 120 and b < 120:
            n += 1
    return n

rows_b = [y for y in range(y0, y1) if frac_border(y) > 0.9]
print('border rows:', rows_b)
rows_t = [y for y in range(y0, y1) if frac_dark(y) >= 8]
groups = []
cur = None
for y in rows_t:
    if cur is None:
        cur = [y, y]
    elif y - cur[1] <= 3:
        cur[1] = y
    else:
        groups.append(tuple(cur)); cur = [y, y]
if cur:
    groups.append(tuple(cur))
print('text row groups:', groups)

if rows_b:
    top = rows_b[0]
    bottom = rows_b[-1]
    print('box top=%d bottom=%d height=%d' % (top, bottom, bottom - top))
    inside = [g for g in groups if g[0] > top and g[1] < bottom]
    if inside:
        first = inside[0][0]
        last = inside[-1][1]
        print('first ink y=%d -> top gap=%d px (%.1f DIP @2x)' % (first, first - top, (first - top) / 2.0))
        print('last  ink y=%d -> bottom gap=%d px (%.1f DIP @2x)' % (last, bottom - last, (bottom - last) / 2.0))
        print('text block height=%d px (%.1f DIP)' % (last - first, (last - first) / 2.0))
        im.crop((x0 - 20, top - 20, x1 + 8, bottom + 20)).save(
            r'D:\contribute\fusion_window\artifacts\frames_ime\memo_top_gap_after.png')
        print('crop saved')