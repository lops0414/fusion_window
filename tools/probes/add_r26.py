p = 'AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

section = """
## R26 — 测试脚本**禁止**改被测窗口的大小 / 位置 / 最大化状态

- 自检、压测、探针、截图脚本一律**不许**调用 `SetWindowPos` 带 `cx/cy`、`MoveWindow`、
  `ShowWindow(SW_MAXIMIZE / SW_RESTORE)`。窗口就按它自己启动时的大小跑。
- 为什么这条会踩：PowerShell 默认**不感知 DPI**，脚本里 `SetWindowPos(h, 0, 40, 40, 1500, 940, ...)`
  在 200% 缩放的开销显示器上会变成 **3000×1880 物理像素**——用户看到的就是"每次测试都把窗口放大"。
  修法不是"改成小一点的数"，而是**根本不传尺寸**：
  `SetWindowPos(h, IntPtr.Zero, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER)`。
- 允许的窗口操作只有两类：
  1. `SetForegroundWindow`（截图 / 前台门禁需要）——且必须先验证
     `GetForegroundWindow() == hwnd`，否则**放弃截图**，不许去抓用户桌面上别的窗口；
  2. `PostMessage(WM_CLOSE)` 优雅关闭。
- 截图只截**窗口矩形**（`GetWindowRect` + `CopyFromScreen` 该矩形），
  不许整屏抓图（会抓到用户正在用的其它程序）。
- 确实需要特定客户区尺寸来验证布局时：在**应用侧**用环境变量在创建时指定，
  或者在报告里明确说明"这一项需要 X×Y"，不许脚本在运行中改窗口尺寸。
- 自查（`artifacts/` 下 pip 到 `SetWindowPos` 的行必须全是上面那个带 `SWP_NOSIZE|SWP_NOMOVE` 的形式）：
  `Get-ChildItem artifacts -Recurse -Include *.ps1 | Select-String -Pattern 'SetWindowPos|MoveWindow|SW_MAXIMIZE'`
"""

t = t.rstrip('\n') + '\n' + section
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('R26 added')

# 把已经改好的脚本再自查一遍
import glob
import re
bad = []
for f in glob.glob(r'D:\contribute\fusion_window\artifacts\**\*.ps1', recursive=True):
    txt = open(f, 'rb').read().decode('utf-8', errors='replace')
    for n, line in enumerate(txt.split('\n'), 1):
        if re.search(r'SetWindowPos|MoveWindow|SW_MAXIMIZE', line):
            if 'SWP_NOSIZE' not in line and 'SWP_NOMOVE' not in line and '0x0001 -bor 0x0002' not in line:
                bad.append('%s:%d %s' % (f.rsplit('\\', 1)[-1], n, line.strip()[:100]))
print('remaining resize calls:', bad if bad else 'none')