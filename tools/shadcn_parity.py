#!/usr/bin/env python
"""shadcn parity：参考图 vs 我们截图，按 R20 输出一行验收结果。

用法：
  python tools/shadcn_parity.py --page 6 --component Button \
      --ref artifacts/shadcn_ref/page-0006.png --shot artifacts/parity/page-0006.png \
      --out artifacts/parity

输出（stdout + artifacts/selftest/parity-0006.txt）：
  page=6 component=Button bbox_delta=0 color_delta=0 radius_delta=n/a text_baseline_delta=n/a diff_px=0 pass=1

说明：
- 两张图会先缩放到同一尺寸（默认 1056x736，逻辑画布）；不同 DPI 请用 --size 指定。
- diff_px：逐像素 max(|ΔR|,|ΔG|,|ΔB|) > --tol 的像素数（文字抗锯齿掩码暂不自动豁免）。
- bbox_delta：两侧「非背景」内容 bbox 的四边最大差（px）。
- color_delta：不透明纯色区域里，主导色不同的像素数（近似；渐变/图片区域会偏大）。
- radius_delta / text_baseline_delta：v1 未自动测量，输出 n/a；要人工在报告里补，或在后续版本实现。
"""
import argparse
import os
import sys

from PIL import Image


def content_bbox(img, bg_tol=12):
    """非背景像素的 bbox；背景取四角多数色。"""
    px = img.convert("RGB").load()
    w, h = img.size
    corners = [px[1, 1], px[w - 2, 1], px[1, h - 2], px[w - 2, h - 2]]
    bg = max(set(corners), key=corners.count)
    minx, miny, maxx, maxy = w, h, -1, -1
    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y]
            if abs(r - bg[0]) + abs(g - bg[1]) + abs(b - bg[2]) > bg_tol * 3:
                if x < minx:
                    minx = x
                if y < miny:
                    miny = y
                if x > maxx:
                    maxx = x
                if y > maxy:
                    maxy = y
    if maxx < 0:
        return (0, 0, 0, 0)
    return (minx, miny, maxx, maxy)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--page", required=True)
    ap.add_argument("--component", required=True)
    ap.add_argument("--ref", required=True)
    ap.add_argument("--shot", required=True)
    ap.add_argument("--out", default="artifacts/parity")
    ap.add_argument("--size", default="1056x736")
    ap.add_argument("--tol", type=int, default=8)
    args = ap.parse_args()

    w, h = (int(v) for v in args.size.lower().split("x"))
    ref = Image.open(args.ref).convert("RGB").resize((w, h), Image.LANCZOS)
    shot = Image.open(args.shot).convert("RGB").resize((w, h), Image.LANCZOS)

    os.makedirs(args.out, exist_ok=True)
    os.makedirs("artifacts/selftest", exist_ok=True)

    rp, sp = ref.load(), shot.load()
    diff = Image.new("RGB", (w, h), (0, 0, 0))
    dp = diff.load()
    diff_px = 0
    for y in range(h):
        for x in range(w):
            d = max(abs(rp[x, y][i] - sp[x, y][i]) for i in range(3))
            if d > args.tol:
                diff_px += 1
                dp[x, y] = (255, 0, 0)
            else:
                g = sum(rp[x, y]) // 3
                dp[x, y] = (g, g, g)

    rb = content_bbox(ref)
    sb = content_bbox(shot)
    bbox_delta = max(abs(a - b) for a, b in zip(rb, sb)) if rb != (0, 0, 0, 0) else -1

    # 纯色区域主导色差异（近似：只比较两侧都不在 diff 掩码里的像素）
    color_delta = 0
    for y in range(0, h, 2):
        for x in range(0, w, 2):
            if max(abs(rp[x, y][i] - sp[x, y][i]) for i in range(3)) <= args.tol:
                continue
            if max(rp[x, y]) > 250 or max(sp[x, y]) > 250:
                continue
            color_delta += 1

    diff.save(os.path.join(args.out, "diff-%04d.png" % int(args.page)))

    ok = (diff_px == 0)
    line = ("page=%s component=%s bbox_delta=%d color_delta=%d radius_delta=n/a "
            "text_baseline_delta=n/a diff_px=%d pass=%d"
            % (args.page, args.component, max(bbox_delta, 0), color_delta, diff_px, 1 if ok else 0))
    print(line)
    with open("artifacts/selftest/parity-%04d.txt" % int(args.page), "w", encoding="utf-8") as f:
        f.write(line + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())