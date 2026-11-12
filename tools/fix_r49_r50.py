import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')

i = t.find('## R49 —')
assert i != -1
new49 = """## R49 — demo 两条红线：左栏 Win32 经典面板、DWM 三键

- **事故**：改动后 `ui_demo` 左栏原生面板消失、System 三键不见。
- **不可逾越**：
  1. 左栏 Win32 经典控件面板必须可见可交互（不是 planned/占位/空卡）；
  2. `WindowFrame::System` 的 DWM 三键（最小化/最大化/关闭）必须存在、可点（R14），不许被我们的控件盖住。
- **demo 允许持续重绘**：左栏进度条本身要驱动动画，**不得**把 demo 纳入 R48/R50 的静止零重绘断言。
- 验收：`artifacts/selftest/demo_regress.txt`：
  `demo leftPanel=1 dwmButtons=1 maxRestore=1 minimize=1 close=0 pass=1` + 整窗截图。
"""

r50 = """
## R50 — 非 demo 窗口必须过"静止零重绘"探针

- 除 `ui_demo`（进度条常驻动画，标 `exempt=animation`）外，所有 `ui_*_test` / `ui_gallery` 必须支持 `--idle N`：
  静置 2s 后统计 N 秒 `framesDelta/drawDelta/presentDelta`，全 0 才 exit 0。
- `tools/idle_audit.py` 逐个跑 `--idle 3`，输出 `artifacts/selftest/idle_audit.txt`：
  `idle_audit apps=N pass=N fail=0 exempt=demo`；任何非豁免 app `drawDelta>0` 即整体失败。
- **禁止**场景层局部清脏当修复；根因必须在框架/组件层修（Popup lane 渲染后清账已修、
  `WantsFrameTick`/`IsAnimating` 只在真动画时真、持久 UIAnimation 必须能停、诊断 HUD 不得自请求帧）。
"""

j = t.find('## R50 —')
assert j != -1
t = t[:i] + new49 + r50
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)