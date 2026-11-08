from PIL import Image

src = r'D:\contribute\fusion_window\artifacts\frames_ime\memo_focus_now.png'
im = Image.open(src).convert('RGB')
W, H = im.size
ox, oy, scale = 7, 29, 2
box = (370, 248, 1423, 360)
x0 = ox + int(box[0] * scale)
y0 = oy + int(box[1] * scale)
x1 = ox + int(box[2] * scale)
y1 = oy + int(box[3] * scale)
crop = im.crop((max(0, x0 - 30), max(0, y0 - 30), min(W, x1 + 20), min(H, y1 + 30)))
crop.save(r'D:\contribute\fusion_window\artifacts\frames_ime\memo_focus_crop.png')
print('crop size', crop.size, 'from', (x0, y0, x1, y1), 'image', (W, H))

# 沿输入框左边框水平扫一条线，量边框带宽（非白像素连续段）
px = im.load()
def dark(c):
    r, g, b = c
    return r < 245 or g < 245 or b < 245

probe_y = y0 + 120
runs = []
cur = None
for x in range(max(0, x0 - 12), min(W, x0 + 40)):
    d = dark(px[x, probe_y])
    if d:
        if cur is None:
            cur = [x, x]
        else:
            cur[1] = x
    else:
        if cur is not None:
            runs.append(tuple(cur)); cur = None
if cur:
    runs.append(tuple(cur))
print('left-edge dark runs at y=%d: %s' % (probe_y, runs))