import os
from PIL import Image

src = r'D:\contribute\fusion_window\artifacts\frames_ime\surf_page_13.png'
im = Image.open(src).convert('RGB')
W, H = im.size
px = im.load()
print('image', W, H)

# 在右栏找多行输入框：扫描 y，找"整行接近边框色"的水平线（圆角矩形的上下边）
def row_border_score(y, x0, x1):
    n = 0
    for x in range(x0, x1, 2):
        r, g, b = px[x, y]
        if 195 <= r <= 225 and abs(r - g) < 6 and abs(g - b) < 6:
            n += 1
    return n

x0, x1 = int(W * 0.34), int(W * 0.97)
border_rows = [y for y in range(200, H) if row_border_score(y, x0, x1) > ((x1 - x0) // 2) * 0.8]
print('border-ish rows:', border_rows[:10], '...', border_rows[-6:] if len(border_rows) > 6 else '')

# 文本框是第二组连续的边框行：取其中最靠上的一段
groups = []
cur = None
for y in border_rows:
    if cur is None:
        cur = [y, y]
    elif y - cur[1] <= 2:
        cur[1] = y
    else:
        groups.append(tuple(cur)); cur = [y, y]
if cur:
    groups.append(tuple(cur))
print('groups:', groups)

if len(groups) >= 2:
    box_top, box_bottom = groups[1][0], groups[1][1]
    # 找框内第一行文字（暗像素）
    def has_text(y):
        n = 0
        for x in range(x0, x1):
            r, g, b = px[x, y]
            if r < 120 and g < 120 and b < 120:
                n += 1
        return n > 8
    text_rows = [y for y in range(box_top + 2, box_bottom - 1) if has_text(y)]
    print('box: top=%d bottom=%d height=%d' % (box_top, box_bottom, box_bottom - box_top))
    if text_rows:
        print('first text row = %d -> top gap = %d px (= %.1f DIP @2x)' % (
            text_rows[0], text_rows[0] - box_top, (text_rows[0] - box_top) / 2.0))
        print('last  text row = %d -> bottom gap = %d px' % (text_rows[-1], box_bottom - text_rows[-1]))
    else:
        print('no text found inside box')

crop = (x0 - 40, groups[1][0] - 30 if len(groups) >= 2 else 200, x1 + 10, groups[1][1] + 30 if len(groups) >= 2 else 800)
im.crop(crop).save(r'D:\contribute\fusion_window\artifacts\frames_ime\memo_top_gap_after.png')
print('crop saved', crop)