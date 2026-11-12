import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')
assert '## R48' not in t, 'R48 already present'
add = """
## R48 — 静止帧零重绘（红线，demo 除外）

- 非 demo 窗口：交互结束静置 2s 后，观察 3s：`drawDelta=0 presentDelta=0 rebuildsDelta=0 dirtyFrames=0`。
- 例外：正在播放的动画、TextInput 光标闪烁（仅该控件）、显式 alwaysVisible HUD、**ui_demo（进度条常驻动画）**。
- 定位：先量 drawDelta，再二分 `WantsHostFrameTick`/`IsAnimating`；禁止关动画/砍功能过验收。
- 验收 `idle_redraw.txt`：`window=3s drawDelta=0 presentDelta=0 rebuildsDelta=0 dirtyFrames=0 pass=1` + 3s 日志。

## R49 — demo 两条红线：左栏 Win32 经典面板、DWM 三键

- **事故**：改动后 `ui_demo` 左栏原生面板消失、System 三键不见。
- **不可逾越**：
  1. 左栏 Win32 经典控件面板必须可见可交互（不是 planned/占位/空卡）；
  2. `WindowFrame::System` 的 DWM 三键（最小化/最大化/关闭）必须存在、可点（R14），不许被我们的控件盖住。
- **demo 允许持续重绘**：左栏进度条本身要驱动动画，**不得**把 demo 纳入静止零重绘断言。
- 验收：`artifacts/selftest/demo_regress.txt`：
  `demo leftPanel=1 dwmButtons=1 maxRestore=1 minimize=1 close=0 pass=1` + 整窗截图。

## R50 — 非 demo 窗口必须过"静止零重绘"探针

- 除 `ui_demo`（`exempt=animation`）外，所有 `ui_*_test` / `ui_gallery` 必须支持 `--idle N`：
  静置 2s 后统计 N 秒 `framesDelta/drawDelta/presentDelta`，全 0 才 exit 0。
- `tools/idle_audit.py` 逐个跑 `--idle 3`，输出 `artifacts/selftest/idle_audit.txt`：
  `idle_audit apps=N pass=N fail=0 exempt=demo`；任何非豁免 app `drawDelta>0` 即失败。
- 禁止场景层局部清脏当修复；根因在框架/组件层（Popup lane 渲染后清账已修、
  `WantsFrameTick`/`IsAnimating` 只在真动画时真、持久 UIAnimation 必须能停、诊断 HUD 不得自请求帧）。
"""
t = t.rstrip('\n') + '\n' + add
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)