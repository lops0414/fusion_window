import sys

from PIL import Image, ImageChops

PAIRS = [
    (r'D:\contribute\fusion_window\artifacts\frames_ime\catalog_before_p0.png',
     r'D:\contribute\fusion_window\artifacts\frames_ime\catalog_after_p0.png', 0),
    (r'D:\contribute\fusion_window\artifacts\frames_ime\catalog_before_p13.png',
     r'D:\contribute\fusion_window\artifacts\frames_ime\catalog_after_p13.png', 13),
]
# 右上角 "Dirty redraws … draw X.XXms …" 是每帧刷新的计时浮层，两次运行的
# 数字必然不同；它不是页面内容，比对时排除顶部这一条（客户区 y < OVERLAY_H）。
OVERLAY_H = 38

failed = False
for before_path, after_path, page in PAIRS:
    before = Image.open(before_path).convert('RGB')
    after = Image.open(after_path).convert('RGB')
    if before.size != after.size:
        print(f'p{page}: SIZE MISMATCH {before.size} vs {after.size}')
        failed = True
        continue
    w, h = before.size
    body_b = before.crop((0, OVERLAY_H, w, h))
    body_a = after.crop((0, OVERLAY_H, w, h))
    diff = ImageChops.difference(body_b, body_a)
    bbox = diff.getbbox()
    # 逐像素判定：任一通道差 > 0 即算差异
    gray = diff.convert('L')
    hist = gray.histogram()
    diff_pixels = sum(hist[1:])
    total = (h - OVERLAY_H) * w
    print(f'p{page}: size={w}x{h} compared_rows={h - OVERLAY_H} '
          f'diff_pixels={diff_pixels} total={total} '
          f'ratio={diff_pixels / total * 100:.6f}% bbox={bbox}')
    if diff_pixels:
        failed = True
        out = rf'D:\contribute\fusion_window\artifacts\frames_ime\catalog_diff_p{page}.png'
        # 放大差异：非零处涂红
        mask = gray.point(lambda v: 255 if v else 0)
        red = Image.new('RGB', body_a.size, (255, 0, 0))
        vis = body_a.copy()
        vis.paste(red, (0, 0), mask)
        vis.save(out)
        print('  diff image ->', out)
        if bbox:
            crop = after.crop((bbox[0], bbox[1] + OVERLAY_H, bbox[2], bbox[3] + OVERLAY_H))
            crop_path = rf'D:\contribute\fusion_window\artifacts\frames_ime\catalog_diffcrop_p{page}.png'
            crop.save(crop_path)
            print('  diff region crop ->', crop_path)

# 附：含浮层的整图差异，说明非零来自计时文字
for before_path, after_path, page in PAIRS:
    before = Image.open(before_path).convert('RGB')
    after = Image.open(after_path).convert('RGB')
    gray = ImageChops.difference(before, after).convert('L')
    hist = gray.histogram()
    print(f'p{page}: full_image_diff_pixels={sum(hist[1:])} '
          f'(ratio={sum(hist[1:]) / (before.size[0] * before.size[1]) * 100:.6f}%) include_overlay')

sys.exit(1 if failed else 0)