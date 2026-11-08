import os
from PIL import Image

root = r'D:\contribute\fusion_window\artifacts\frames_ime'
box = (330, 235, 1110, 470)
for tag in ('before', 'after2'):
    p = os.path.join(root, 'memo_gap_%s.png' % tag)
    im = Image.open(p)
    im.crop(box).save(os.path.join(root, 'memo_gap_%s_crop.png' % tag))
    print(tag, im.size)

a = Image.open(os.path.join(root, 'memo_gap_before_crop.png'))
b = Image.open(os.path.join(root, 'memo_gap_after2_crop.png'))
w = max(a.width, b.width)
pad = 16
canvas = Image.new('RGB', (w, a.height + b.height + pad * 3), (255, 255, 255))
canvas.paste(a, (0, pad))
canvas.paste(b, (0, pad * 2 + a.height))
out = os.path.join(root, 'memo_gap_ab.png')
canvas.save(out)
print('saved', out, canvas.size)