from PIL import Image

src = r'D:\contribute\fusion_window\artifacts\frames_ime\memo_focus_now.png'
im = Image.open(src).convert('RGB')
W, H = im.size
im.crop((700, 500, min(W, 1500), 820)).save(
    r'D:\contribute\fusion_window\artifacts\frames_ime\memo_focus_crop.png')
print('crop saved, image', (W, H))

px = im.load()
ox, oy, scale = 7, 29, 2
box_left = ox + 370 * scale
box_top = oy + 248 * scale

def band(y, x_from, x_to, thr):
    runs, cur = [], None
    for x in range(x_from, x_to):
        r, g, b = px[x, y]
        d = (r < thr and g < thr and b < thr)
        if d:
            cur = [x, x] if cur is None else [cur[0], x]
        else:
            if cur: runs.append(tuple(cur)); cur = None
    if cur: runs.append(tuple(cur))
    return runs

for thr in (200, 170, 140):
    print('thr=%d left-edge runs @y=%d: %s' % (thr, box_top + 120,
          band(box_top + 120, box_left - 16, box_left + 40, thr)))
print('box_left(physical) =', box_left, 'box_top =', box_top)