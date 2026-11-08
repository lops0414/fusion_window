from PIL import Image, ImageChops

a = Image.open(r'D:\contribute\fusion_window\artifacts\frames_ime\catalog_before_p13.png').convert('RGB')
b = Image.open(r'D:\contribute\fusion_window\artifacts\frames_ime\catalog_after_p13.png').convert('RGB')
d = ImageChops.difference(a, b)
w, h = d.size
px = d.load()
pts = [(x, y, px[x, y]) for y in range(h) for x in range(w) if px[x, y] != (0, 0, 0)]
print('count', len(pts), 'size', d.size)
for p in pts:
    print(p)