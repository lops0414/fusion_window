import os

p = r'D:\contribute\fusion_window\docs\PERF_PITFALLS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

entry = """
## N. `DwmExtendFrameIntoClientArea(margins=0)` 在 System 窗口上白白改掉 DWM 合成路径

- **症状**：Debug 画廊自检 `peakMs` 从 2.10~2.34 掉到 2.62~2.85（`over=0` 但已贴近 3ms 预算）；
  Release 也涨 0.2ms 左右，肉眼看不出差别，只有数字在抖。
- **根因**：为了"统一 frame 样式"，`ui::App` 在 `WindowFrame::System`（有边框）窗口上也调了
  `DwmExtendFrameIntoClientArea(margins = {0,0,0,0})`。margins 全 0 并不等于"什么都不做"——
  DWM 会把该窗口从"经典非客户区合成"切到"扩展边框合成"路径，整窗合成多一层，
  每帧成本上去，Debug 下被放大。
- **改法**：只有 `extendIntoClientArea == true` 时才调用；`System` 且未要求扩展时**一次都不调**。
  这条要在 `platform/dwm.hpp::ApplyFrameStyle()` 里用状态比较做幂等（已是目标值就不重复调 DWM）。
- **证据**：改成"仅 extend=true 才调"后 Debug 自检 `peakMs` 回到 2.43、Release 1.38，
  `over=0`；`build` 双配置全绿。提交 `1cda053`（v2(3b/6)）。
- **顺带**：任何 `DwmSetWindowAttribute` 都有类似副作用（深色模式会换一套系统绘制路径），
  所以 `ApplyFrameStyle` 必须"值没变就不调"，而不是每次 `app.frame = ...` 全量重放。
"""

if 'DwmExtendFrameIntoClientArea(margins=0)' not in t:
    t = t.rstrip('\n') + '\n' + entry
    out = t.replace('\n', '\r\n') if crlf else t
    open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
    print('PERF_PITFALLS: DwmExtend margins=0 entry added')
else:
    print('already present')