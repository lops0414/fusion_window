p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

r20 = """
## R20 — 以 shadcn **PDF 设计稿为像素基准**，逐页 1:1（27 页清单见 `docs/SHADCN_PARITY_PAGES.md`）

- **基准源**：`docs/shadcn ui/pdf/@shadcn_ui - Design System (Community).pdf`（27 页，逻辑 1056×736）；
  `.fig` 只作风格参考（`canvas.fig` 二进制，不作像素基准）。
- **渲染**：必须用 LibreOffice Kit（`office-render` skill 的 node/cli 路径）以 144dpi 渲染参考页，
  产物放 `artifacts/shadcn_ref/`（gitignore），不许用第三方截图工具代替。
- **页面结构 1:1**：每页 = 大标题 + 一句描述 + 右上 `View docs` 按钮 + 分隔线 + 演示区；
  `ui_gallery` 的 "shadcn parity" 页按同一结构、同一逻辑画布（1056×736）逐页复刻。
- **逐页验收**（每页一行，缺一不可）：
  `page=NN component=... bbox_delta=0 color_delta=0 radius_delta=0 text_baseline_delta=0 diff_px=0 pass=1`；
  - `bbox_delta` ≤1px、颜色逐字节相等、圆角 4 点采样 ≤1px、文字基线 ≤1px（字形抗锯齿掩码可豁免）；
  - 演示区动态内容（如 Progress 60%）按固定值渲染后再比；
  - 任一页 `diff_px>0` 即整体不通过，不许"大部分过"。
- **顺序**：按 PDF 页码 1→27 推进；每完成一页（或一组）更新 `docs/SHADCN_PARITY_PAGES.md` 状态列，
  并在 `ui_gallery` parity 页显示 pass/fail 列表。
- **工具**：`tools/shadcn_parity.py`（裁剪 + diff + 输出上面的行格式）；参考图/截图/diff 图放
  `artifacts/shadcn_ref`、`artifacts/parity`（均 gitignore），文本结果放 `artifacts/selftest/`。
"""

if '## R20 —' not in t:
    t = t.rstrip('\n') + '\n' + r20
    out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
    open(p, 'wb').write(out)
    print('R20 added, bytes =', len(out))