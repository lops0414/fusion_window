"""逐帧差分时钟区域：输出宽事件帧号/宽度，并拼出事件前后的 crop。"""
import sys
from pathlib import Path
import numpy as np
from PIL import Image

frames_dir = Path(sys.argv[1])
out_dir = Path(sys.argv[2])
x0, y0, x1, y1 = (int(v) for v in sys.argv[3].split(','))
out_dir.mkdir(parents=True, exist_ok=True)
files = sorted(frames_dir.glob('*.png'))
prev = None
rows = []
prefix = files[0].name.split('_')[0] if files else 'f'
for f in files:
    im = np.asarray(Image.open(f).convert('RGB'))[y0:y1, x0:x1].astype(np.int16)
    if prev is not None:
        d = np.abs(im - prev).max(axis=2)
        ys, xs = np.where(d > 25)
        if xs.size:
            w = int(xs.max() - xs.min() + 1)
            rows.append((f.stem, w, int(xs.min()), int(xs.max()), int(ys.min()), int(ys.max()), int(xs.size)))
    prev = im

for r in rows:
    print('%s width=%d x=%d..%d y=%d..%d px=%d' % r)
wide = [r for r in rows if r[1] > 60]
print('SUMMARY frames=%d changes=%d wide=%d max=%d' % (len(files), len(rows), len(wide), max([r[1] for r in rows], default=0)))
# 宽事件前后各 4 帧拼图（4x2），时钟裁剪放大 2 倍。
for idx, r in enumerate(wide):
    n = int(r[0].split('_')[1])
    names = []
    for k in range(n - 4, n + 5):
        p = frames_dir / ('%s_%04d.png' % (prefix, k))
        if p.exists():
            names.append(p)
    if not names:
        continue
    tiles = []
    for p in names:
        crop = Image.open(p).convert('RGB').crop((x0, y0, x1, y1)).resize(((x1 - x0) * 2, (y1 - y0) * 2), Image.NEAREST)
        tiles.append(crop)
    w, h = tiles[0].size
    sheet = Image.new('RGB', (w * 3, h * 3), 'white')
    for i, t in enumerate(tiles[:9]):
        sheet.paste(t, ((i % 3) * w, (i // 3) * h))
    sheet.save(out_dir / ('wide_%s.png' % r[0]))