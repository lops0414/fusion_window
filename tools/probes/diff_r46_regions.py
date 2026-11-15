import sys
import numpy as np
from PIL import Image

base_path = r'D:\contribute\fusion_window\artifacts\m1_visual\final\after_m1.png'
cur_path = r'D:\contribute\fusion_window\artifacts\m1_visual\5f2i\final_title_baseline.png'
out = r'D:\contribute\fusion_window\artifacts\m1_visual\5f2i'

base = np.asarray(Image.open(base_path).convert('RGB')).astype(np.int16)
cur = np.asarray(Image.open(cur_path).convert('RGB')).astype(np.int16)
print('base', base.shape, 'cur', cur.shape)

best = None
H, W = cur.shape[:2]
for ox in range(-8, 31):
    for oy in range(-8, 21):
        if ox < 0 or oy < 0 or ox + W > base.shape[1] or oy + H > base.shape[0]:
            continue
        bb = base[oy:oy+H:6, ox:ox+W:6]
        cc = cur[::6, ::6]
        d = np.abs(bb - cc).mean()
        if best is None or d < best[0]:
            best = (d, ox, oy)
mae, ox, oy = best
print(f'best client offset in base: ox={ox} oy={oy} coarse_mae={mae:.2f}')
dx, dy = ox, oy

# aligned diff in cur coordinates
bb = base[oy:oy+H, ox:ox+W]
diff = np.abs(bb - cur).max(axis=2)

mask = np.zeros((H, W), dtype=bool)
mask[:, :] = True
# dynamic diagnostics overlay (client coords per final/REPORT)
mask[62:97, 947:1831] = False
# dynamic progress bar (native panel) client coords per final/REPORT
mask[600:691, 20:401] = False
# shell / capture-method masks (documented in REGION_REPORT.md)
mask[0:2, :] = False                      # top frame edge (PrintWindow vs CopyFromScreen)
mask[0:14, 0:12] = False                  # top-left rounded corner
mask[0:14, W-12:W] = False                # top-right rounded corner
mask[15:42, 1650:1860] = False            # DWM three caption buttons (system-drawn, PrintWindow 1px offset)
mask[H-13:H, W-13:W] = False              # bottom-right rounded corner
mask[H-13:H, 0:12] = False                # bottom-left rounded corner
mask[640:690, 25:370] = False             # native UIAnimation progress fill (dynamic)
mask[855:895, 500:540] = False            # aim-radius slider knob hover fade (dynamic)

regions = [
    ('title/menu band', (0, 0, 1894, 55)),
    ('left native panel', (0, 56, 401, 1187)),
    ('left card (Command Surface)', (401, 56, 1170, 1187)),
    ('right card', (1170, 56, 1894, 1187)),
    ('left card top', (401, 56, 1170, 420)),
    ('left card bottom', (401, 420, 1170, 1187)),
    ('right card top (inputs)', (1170, 56, 1894, 520)),
    ('right card mid (list/telemetry)', (1170, 520, 1894, 980)),
    ('right card bottom', (1170, 980, 1894, 1187)),
]
report = []
for name, (x0, y0, x1, y1) in regions:
    sub = diff[y0:y1, x0:x1]
    m = mask[y0:y1, x0:x1]
    n24 = int(((sub > 24) & m).sum())
    n0 = int(((sub > 0) & m).sum())
    mx = int(sub[m].max()) if m.any() else 0
    report.append((name, n24, n0, mx))
    print(f'{name:36s} >24={n24:6d} >0={n0:6d} max={mx}')

full24 = int(((diff > 24) & mask).sum())
full0 = int(((diff > 0) & mask).sum())
print('TOTAL unmasked >24:', full24, ' (>0):', full0, ' pixels:', int(mask.sum()))
with open(out + r'\final_region_diff.txt', 'w', encoding='utf-8') as f:
    f.write(f'client offset ox={ox} oy={oy}\n')
    for r in report:
        f.write(f'{r[0]}\t>24={r[1]}\t>0={r[2]}\tmax={r[3]}\n')
    f.write(f'TOTAL >24={full24} >0={full0}\n')
vis = np.zeros((H, W, 3), dtype=np.uint8)
vis[..., 0] = np.where(diff > 24, 255, 0)
vis[..., 1] = np.where((diff > 0) & (diff <= 24), 255, 0)
Image.fromarray(vis).save(out + r'\final_region_diff.png')

# client crops for before/after per region
for name, (x0, y0, x1, y1) in regions:
    safe = name.replace('/', '_').replace(' ', '_').replace('(', '').replace(')', '')
    Image.fromarray(np.asarray(Image.open(base_path).convert('RGB'))[y0 + oy:y1 + oy, x0 + ox:x1 + ox]).save(out + f'\\region_{safe}_before.png')
    Image.fromarray(np.asarray(Image.open(cur_path).convert('RGB'))[y0:y1, x0:x1]).save(out + f'\\region_{safe}_after.png')
print('wrote final_region_diff.txt/png and region crops')


