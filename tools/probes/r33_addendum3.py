import os


def read(p):
    raw = open(p, 'rb').read()
    bom = raw.startswith(b'\xef\xbb\xbf')
    t = (raw[3:] if bom else raw).decode('utf-8')
    crlf = '\r\n' in t
    return (t.replace('\r\n', '\n') if crlf else t), bom, crlf


def write(p, t, bom, crlf):
    out = t.replace('\n', '\r\n') if crlf else t
    open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))


p = r'D:\contribute\fusion_window\AGENTS.md'
t, bom, crlf = read(p)

add = """
### R33 附则二：基线必须是 v1 构建，diff 必须逐区域列 bbox

- **基线不许用中间阶段的截图**（例如某次迁移后的 `step3_demo.png`）——那就把"已经丢的东西"当成标准，
  diff 当然是 0。基线只能用 **v1（`0cb699c`）构建出来的真实窗口**截图，同机、同 DPI、默认窗口尺寸。
- **diff 结论必须逐区域列出**：每个卡片、每个控件区块一个 bbox + 差异像素数 + 结论
  （例如"右卡 Layout family 区：0"、"左侧原生面板：0"）。**全局百分比不能作为结论**——
  一整块控件缺失只占 0.0015% 也能"通过"，这是实际上发生过的漏检。
- 报告里必须附**每块区域的 before/after 裁剪图**（不是一张整窗拼图），否则视为没有取证。
- 任何"这块区域本来就不该有"的判断，必须回 v1 源码/截图核对，不许用推理。
"""

if 'R33 附则二' not in t:
    t = t.rstrip('\n') + '\n' + add
    write(p, t, bom, crlf)
    print('R33 addendum 2 added')
else:
    print('already')