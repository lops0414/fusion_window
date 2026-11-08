import os
from PIL import Image

root = r'D:\contribute\fusion_window\artifacts\frames_ime'
# 窗口放在 (40,40)，客户区左上角在窗口内的偏移（实测非客户区边框）
client_in_window = (7, 29)
box = (370, 248, 1474, 360)          # dump 里的 box= 字段，与截图同一像素尺度
pad = 26
x0 = client_in_window[0] + box[0] - pad
y0 = client_in_window[1] + box[1] - pad - 30
x1 = client_in_window[0] + box[2] + pad
y1 = client_in_window[1] + box[3] + pad
print('crop box', x0, y0, x1, y1)

for tag in ('b2', 'a3'):
    im = Image.open(os.path.join(root, 'memo_gap_%s.png' % tag))
    print(tag, im.size)
    im.crop((x0, y0, x1, y1)).save(os.path.join(root, 'gap_%s_crop.png' % tag))

a = Image.open(os.path.join(root, 'gap_b2_crop.png'))
b = Image.open(os.path.join(root, 'gap_a3_crop.png'))
w = max(a.width, b.width)
gap = 18
canvas = Image.new('RGB', (w, a.height + b.height + gap * 3), (250, 250, 250))
canvas.paste(a, (0, gap))
canvas.paste(b, (0, gap * 2 + a.height))
out = os.path.join(root, 'memo_gap_ab.png')
canvas.save(out)
print('saved', out, canvas.size)