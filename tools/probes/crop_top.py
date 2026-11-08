from PIL import Image

src = r'D:\contribute\fusion_window\artifacts\frames_ime\memo_top_now.png'
im = Image.open(src).convert('RGB')
ox, oy = 7, 29          # 客户区在窗口截图内的偏移（无边框窗口的估计值）
box = (370, 200, 1423, 400)
crop = (ox + box[0] - 30, oy + box[1] - 40, ox + box[2] + 20, oy + box[3] + 20)
im.crop(crop).save(r'D:\contribute\fusion_window\artifacts\frames_ime\memo_top_gap_after.png')
print('crop', crop, 'size', im.size)
print('保存 memo_top_gap_after.png')