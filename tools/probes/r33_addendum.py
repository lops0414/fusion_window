import os


def read(p):
    raw = open(p, 'rb').read()
    bom = raw.startswith(b'\xef\xbb\xbf')
    t = (raw[3:] if bom else raw).decode('utf-8')
    crlf = '\r\n' in t
    return (t.replace('\r\n', '\n') if crlf else t), bom, crlf


def write(p, t, bom, crlf):
    out = t.replace('\n', '\r\n') if crlf else t
    open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.to_bytes if False else (b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))


p = r'D:\contribute\fusion_window\AGENTS.md'
t, bom, crlf = read(p)

add = """
### R33 附则：允许掩码的两类区域（其余一律算失败）

1. **运行期动态内容**（诊断浮层的数字、动画/进度条的当前值、caret 闪烁相位、时间戳）：
   允许掩码，但必须同时证明**几何完全一致**（bbox、圆角、背景、字体、标签文字一致），
   附未掩码的放大对比图，报告里写掩码 bbox 与像素数，且掩码区域不计入分母。
2. **窗口外壳**（DWM 圆角/边框/阴影，即 `GetWindowRect - GetClientRect` 映射出的外环）：
   允许掩码，但必须满足：
   - 掩码 = 客户区之外的区域，最多外扩 **8 物理像素**；
   - 环内像素数必须 ≤ `(窗口宽 + 窗口高) × 2 × 8`（防止把客户区裁进"外壳"）；
   - 报告里给出外壳 bbox、像素数，并**另附"仅客户区"的裁剪对比图**，其结构差异必须为 0。

**除此之外没有任何豁免**：客户区内的 1px 偏移、字体差、宽度差、圆角差，一律算失败。
"""

if 'R33 附则' not in t:
    t = t.rstrip('\n') + '\n' + add
    write(p, t, bom, crlf)
    print('R33 addendum added')
else:
    print('already')