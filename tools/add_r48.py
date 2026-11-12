import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')

r48 = """
## R48 — 静止帧必须**零重绘**（红线）：无输入、无动画时 draw/present/rebuilds 增量必须为 0

- **事故**：`ui_gallery` 静止（鼠标不动、无动画）仍持续重绘，CPU 空转；这是不可逾越的红线。
- **定义**：注入/交互结束后 **2s 稳定期**，再观察 **3s**，该窗口内：
  `drawDelta=0`、`presentDelta=0`、`rebuildsDelta=0`、`dirtyFrames=0`；只允许诊断浮层自身的显示（可关）。
- **允许的例外（必须显式）**：
  1. 正在播放的动画（`Skeleton` shimmer、Toast 进出、显式 `animate`）；
  2. 焦点在 `TextInput` 且有**光标闪烁**（仅该控件区域重绘）；
  3. 显式 `alwaysVisible` 的调试 HUD。
  除此之外任何"常驻 tick"都是缺陷：`WantsHostFrameTick`/`IsAnimating` 只允许在**真的有动画/脏**时返回 true。
- **必须定位**：先量 `drawDelta`，再二分 `WantsHostFrameTick` 的返回者（ScrollBar/Lane/TreeView/控件动画槽）；
  禁止用"关掉动画/砍功能"过验收。
- **验收**：`artifacts/selftest/idle_redraw.txt`：
  `idle_redraw window=3s drawDelta=0 presentDelta=0 rebuildsDelta=0 dirtyFrames=0 pass=1`；
  另给一段 3s 诊断日志（帧号不连续/计数不变即可证明）。
"""

if '## R48 —' not in t:
    t = t.rstrip('\n') + '\n' + r48
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R48 added, bytes =', len(t.encode('utf-8')))