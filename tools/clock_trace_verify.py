"""用 trace 标注的模板做像素级"实际显示值"识别（只比较 d0..d4，避开动画中的秒个位）。

输入：crops 目录、trace 文件、录屏起始墙钟时间、PTS 文件。
输出：稳定显示值序列；任何数值倒退都打印 BACKSTEP + 帧区间。
"""
import sys, glob, re, os, datetime
import numpy as np
from PIL import Image

crops = sys.argv[1]
trace = sys.argv[2]
start_wall = datetime.datetime.fromisoformat(sys.argv[3])
pts_file = sys.argv[4]
offset = float(sys.argv[5]) if len(sys.argv) > 5 else 0.25

# ---- trace: P 行给出"本帧提交后的 text" + 墙钟 ----
p_lines = []
pat = re.compile(r'^P (\d+) (\d\d:\d\d:\d\d\.\d+) t=.*?texts=(\d{6})')
for line in open(trace, encoding='utf-8', errors='ignore'):
    m = pat.match(line)
    if m:
        h, mi, s = m.group(2).split(':')
        sec = float(s)
        d = start_wall.replace(hour=int(h), minute=int(mi), second=0, microsecond=0) + datetime.timedelta(seconds=sec)
        p_lines.append((d.timestamp(), m.group(3)))
p_lines.sort()

def expected_at(t):
    lo, hi = 0, len(p_lines) - 1
    best = p_lines[0]
    for ts, text in p_lines:
        if ts <= t:
            best = (ts, text)
        else:
            break
    return best

# ---- 帧时间 = 起始墙钟 + offset + PTS ----
pts = [float(x.strip().rstrip(',')) for x in open(pts_file) if x.strip().rstrip(',')]
files = sorted(glob.glob(os.path.join(crops, 'c_*.png')))
n = min(len(pts), len(files))
imgs = []
for f in files[:n]:
    rgb = np.asarray(Image.open(f).convert('RGB')).astype(np.int16)
    imgs.append(rgb[:, 160:322])   # d0..d4 ink 区域
base = start_wall.timestamp() + offset
times = [base + p for p in pts[:n]]

# ---- 模板：远离变化点的帧，按 trace 文本分组取中位数 ----
tmpl = {}
for i in range(3, n - 3):
    exp = expected_at(times[i])[1][:5]
    if all(expected_at(times[j])[1][:5] == exp for j in range(i - 2, i + 3)):
        tmpl.setdefault(exp, []).append(imgs[i])
refs = {}
for k, v in tmpl.items():
    refs[k] = np.median(np.stack(v), axis=0)

keys = list(refs.keys())
refarr = np.stack([refs[k] for k in keys])  # K x H x W x 3
flat = refarr.reshape(len(keys), -1).astype(np.float32)

def classify(img):
    v = img.reshape(-1).astype(np.float32)
    d = ((flat - v) ** 2).mean(axis=1)
    idx = int(np.argmin(d))
    return keys[idx], float(d[idx])

vals = []
for i, img in enumerate(imgs):
    v, err = classify(img)
    vals.append((v, err))

# 启发式：误差 > 300 视为动画/不稳定帧（不判定）
runs = []
start = 0
for i in range(1, n):
    if vals[i][0] != vals[i - 1][0]:
        if i - start >= 2:
            runs.append((start, i - 1))
        start = i
if n - start >= 2:
    runs.append((start, n - 1))

print('frames=%d templates=%d' % (n, len(keys)))
prev = None
for s, e in runs:
    mid = (s + e) // 2
    v, err = vals[mid]
    tag = ''
    if prev is not None and v < prev:
        tag = ' BACKSTEP'
    print('frames %d..%d (%d) shown_d0d4=%s err=%.0f expected=%s%s' %
          (s + 1, e + 1, e - s + 1, v, err, expected_at(times[mid])[1][:5], tag))
    prev = v