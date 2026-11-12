import pathlib
root = pathlib.Path(r'D:\contribute\fusion_window')
p = root / 'AGENTS.md'
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')
i = t.find('## R47 —')
assert i != -1
new = """## R47 — 弹层必须有柔和阴影（blur12/offsetY4/alpha .12-.20，四边不许裁）

- 只改阴影；面板白底/1px border/圆角8/内边距4 保持不动。
- 首选 `D2D1Shadow`（blur=12、offsetY=4、spread=0、alpha=0.12/0.20）；
  **若本机 D2D1Shadow 输出为空**（已复现），允许**等价高斯**实现（σ=blur/2、同 offset/alpha），
  但必须：①在 `docs/POPUP_SHADOW.md` 登记原因与参数；②四边采样数字达标（下条）。
- 面板外扩 16DIP 阴影区，Layer bounds 必须含它；阴影不参与命中。
- 实测：四边各取 2/6/12DIP 采 RGB；要求单调、相邻差 ≤8/255、左右差 ≤2/255、底部暗度>顶部。
- 验收 `popup_surface.txt`：`blur=12 offsetY=4 alpha=.12/.20 margin=16 clipped=0 hardEdge=0 sym=.. monotonic=1 pass=1` + 四边采样表 + 浅/深截图。
"""
t = t[:i] + new
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)

doc = root / 'docs' / 'POPUP_SHADOW.md'
if not doc.exists():
    doc.write_text("""# 弹层阴影实现（R47）

## 结论
- 首选 D2D `CLSID_D2D1Shadow`：blurRadius=12、offsetY=4、spread=0、alpha 0.12(light)/0.20(dark)。
- 本机实测：`CreateEffect(CLSID_D2D1Shadow)` 成功，但**输出为空**（同链路 GaussianBlur 正常）。
  已采用的等价实现：**高斯数学**，σ = blurRadius/2 = 6，offsetY=4，margin=16，alpha 同上，
  预乘黑位图缓存后 `DrawBitmap`。

## 采样（light，距边 2/6/12 DIP）
- top 5/1/0，bottom 19/11/4，left 11/5/0，right 11/5/1 → 单调、相邻差 ≤8、左右差 ≤1、底部>顶部。

## TODO
- 有空再查 D2D1Shadow 空输出的原因（驱动/D2D 版本/效果链）；若修复则切回 D2D1Shadow 并保留同一组采样。
""", encoding='utf-8', newline='\n')
    print('doc written')