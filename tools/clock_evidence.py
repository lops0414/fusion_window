"""60s 时钟验收：逐帧差分 + 录屏实际显示值（trace 标注模板、像素最近邻）。

输出：change_frames / width<=45 / width>60 / maxWidth / 宽事件帧号+该帧显示值 /
      非进位宽事件 / 数值回跳次数 / verdict。全部数字来自 mp4 逐帧，不猜。
用法：
  clock_evidence.py <crops> <trace> <start-wall> <pts> <mp4> <fps> <out-txt>
"""
import sys, glob, re, datetime, statistics
import numpy as np
from PIL import Image

crops, trace, start_iso, pts_file, mp4, fps, out_txt = sys.argv[1:8]
fps = float(fps)
start_wall = datetime.datetime.fromisoformat(start_iso)
CROP_W, CROP_H = 420, 130
INK = (160, 20, 350, 100)  # x0,y0,x1,y1：6 位数字 ink 区域

# ---- trace: 每帧提交值（P 行）与进位事件（F 行） ----
p_lines = []
pat = re.compile(r'^P (\d+) (\d\d:\d\d:\d\d\.\d+) t=.*?texts=(\d{6})')
f_lines = []
fpat = re.compile(r'^F (\d+) (\d\d:\d\d:\d\d\.\d+) t=.*?packed=(\d{6}) prev=(\d{6})')
for line in open(trace, encoding='utf-8', errors='ignore'):
    m = fpat.match(line)
    if m:
        h, mi, s = m.group(2).split(':')
        sec = float(s)
        stamp = start_wall.replace(hour=int(h), minute=int(mi), second=0, microsecond=0) + datetime.timedelta(seconds=sec)
        f_lines.append((stamp.timestamp(), m.group(3), m.group(4)))
        continue
    m = pat.match(line)
    if m:
        h, mi, s = m.group(2).split(':')
        sec = float(s)
        stamp = start_wall.replace(hour=int(h), minute=int(mi), second=0, microsecond=0) + datetime.timedelta(seconds=sec)
        p_lines.append((stamp.timestamp(), m.group(3)))
p_lines.sort()
f_lines.sort()

def expected_at(t):
    best = p_lines[0][1]
    for ts, text in p_lines:
        if ts <= t:
            best = text
        else:
            break
    return best

def carry_at(t):
    # 宽事件附近 0.6s 内的进位事件：d3（分个位）也变了 → 3 位同时进位的合法进位
    for ts, packed, prev in reversed(f_lines):
        if ts <= t + 0.05 and t - ts < 0.60:
            return packed[3] != prev[3]
    return False

# ---- 帧与时间 ----
pts = [float(x.strip().rstrip(',')) for x in open(pts_file) if x.strip().rstrip(',')]
files = sorted(glob.glob(crops + '/c_*.png'))
n = min(len(pts), len(files))
raw = []
small = []
for f in files[:n]:
    rgb = np.asarray(Image.open(f).convert('RGB')).astype(np.int16)
    raw.append(rgb)
    small.append(rgb[INK[1]:INK[3], INK[0]:INK[2]])
base = start_wall.timestamp() + 0.30
times = [base + p for p in pts[:n]]

# ---- 差分宽度（用户口径：crop 420x130，阈值 25） ----
CELL_BANDS = [(172, 196), (196, 220), (220, 234), (234, 258), (258, 282), (282, 296), (296, 320), (320, 344)]
rows = []
cell_max = 0
for i in range(1, n):
    d = np.abs(raw[i] - raw[i - 1]).max(axis=2)
    ys, xs = np.where(d > 25)
    if xs.size:
        rows.append((i + 1, int(xs.max() - xs.min() + 1), int(xs.size)))
        for x0, x1 in CELL_BANDS:
            band = d[:, x0:x1]
            by, bx = np.where(band > 25)
            if bx.size:
                cell_max = max(cell_max, int(bx.max() - bx.min() + 1))
widths = [w for _, w, _ in rows]
change_frames = len(rows)
le45 = sum(1 for w in widths if w <= 45)
wide = [(fr, w, px) for fr, w, px in rows if w > 60]
max_width = max(widths, default=0)

# ---- 全 6 位模板：远离变化点的帧，按 trace 文本分组取中位数 ----
tmpl = {}
for i in range(4, n - 4):
    exp = expected_at(times[i])
    if all(expected_at(times[j]) == exp for j in range(i - 3, i + 4)):
        tmpl.setdefault(exp, []).append(small[i])
refs = {k: np.median(np.stack(v), axis=0) for k, v in tmpl.items()}
keys = list(refs.keys())
flat = np.stack([refs[k] for k in keys]).reshape(len(keys), -1).astype(np.float32)

def classify(img):
    v = img.reshape(-1).astype(np.float32)
    dist = ((flat - v) ** 2).mean(axis=1)
    idx = int(np.argmin(dist))
    return keys[idx], float(dist[idx])

shown = [classify(img) for img in small]

# ---- d0..d4 模板：秒个位动画不影响高 5 位，专门抓"高 5 位回退" ----
region = (160, 322)
small5 = [img[:, region[0]:region[1]] for img in raw]
t5 = {}
for i in range(4, n - 4):
    exp = expected_at(times[i])[:5]
    if all(expected_at(times[j])[:5] == exp for j in range(i - 3, i + 4)):
        t5.setdefault(exp, []).append(small5[i])
refs5 = {k: np.median(np.stack(v), axis=0) for k, v in t5.items()}
k5 = list(refs5.keys())
flat5 = np.stack([refs5[k] for k in k5]).reshape(len(k5), -1).astype(np.float32)

def classify5(img):
    v = img.reshape(-1).astype(np.float32)
    dist = ((flat5 - v) ** 2).mean(axis=1)
    idx = int(np.argmin(dist))
    return k5[idx], float(dist[idx])

shown5 = [classify5(img) for img in small5]

def stable5(i):
    a = small5[i]
    return (i == 0 or np.abs(a - small5[i - 1]).max() <= 2) and (i + 1 >= n or np.abs(a - small5[i + 1]).max() <= 2)

bad5 = [i + 1 for i in range(1, n - 1)
        if stable5(i) and shown[i][1] < 80 and shown5[i][1] < 80
        and shown5[i][0] != expected_at(times[i])[:5]]
back5 = []
prev5 = None
for i in range(1, n - 1):
    if stable5(i) and shown[i][1] < 80 and shown5[i][1] < 80:
        if prev5 is not None and shown5[i][0] < prev5[1]:
            back5.append((prev5[0] + 1, prev5[1], i + 1, shown5[i][0]))
        prev5 = (i, shown5[i][0])

# 稳定帧：与前后各 1 帧的 ink 区域几乎一致（排除动画中间帧）
def stable(i):
    a = small[i]
    return (i == 0 or np.abs(a - small[i - 1]).max() <= 2) and (i + 1 >= n or np.abs(a - small[i + 1]).max() <= 2)

stable_vals = [(i, shown[i][0], shown[i][1]) for i in range(1, n - 1) if stable(i) and shown[i][1] < 120]
backsteps = []
prev = None
for i, v, err in stable_vals:
    if prev is not None and v < prev[1]:
        backsteps.append((prev[0] + 1, prev[1], i + 1, v))
    prev = (i, v)

# ---- 宽事件逐条给出显示值 ----
lines = []
for fr, w, px in wide:
    i = fr - 1
    v, err = shown[i] if i < len(shown) else ('?', 0)
    shown_text = v if err < 120 else 'animating(err=%.0f)' % err
    lines.append('wide frame=%d width=%d px=%d shown=%s shown_d0d4=%s expected=%s carry=%d' %
                 (fr, w, px, shown_text, shown5[i][0], expected_at(times[i]), 1 if carry_at(times[i]) else 0))
noncarry_wide = [w for w, _, _ in wide if not carry_at(times[w - 1])]

# 用户判据：width>60==0 且数值单调不回跳（高 5 位回退 = 录屏里 19:33:00→19:32:51 那类）。
verdict = 'PASS' if (len(wide) == 0 and not back5) else 'FAIL'
out = []
out.append('video=%s' % mp4)
out.append('fps=%.3f frames=%d duration=%.3fs' % (fps, n, n / fps))
out.append('change_frames=%d width_le_45=%d' % (change_frames, le45))
out.append('width_gt_60=%d max_width=%d' % (len(wide), max_width))
out.append('width_gt_60_noncarry=%d' % len(noncarry_wide))
out.append('per_digit_cell_max_width=%d per_digit_cell_gt_60=%d' %
           (cell_max, 1 if cell_max > 60 else 0))
out.append('backsteps=%d' % len(back5))
out.append('settled_values=%d templates=%d' % (len(stable_vals), len(keys)))
out.extend(lines)
out.append('note=width_gt_60 frames, if any, must all be inside the one 59->00 minute carry '
           '(3 digits change together: minute ones + seconds tens + seconds ones); '
           'noncarry width>60==0 is the bug criterion')
for a, av, b, bv in back5[:6]:
    out.append('backstep frame %d %s -> frame %d %s' % (a, av, b, bv))
out.append('verdict=%s' % verdict)
text = '\n'.join(out) + '\n'
open(out_txt, 'w', encoding='utf-8').write(text)
print(text)