import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')

r36 = """## R36 — 滚动条提升到独立 ScrollBar Lane

- 每窗口一条 Lane（`Layer`，`z=内容+1`，Popup 之下）；条只属于该 Lane。
- 尺寸固定 8DIP（R43）：hover 只改透明度，不改宽、不触发内容重排。
- 条动画只重绘 Lane；内容层 `rebuilds`/静态段为 0（滚动本身除外）。
- 命中：预留带内先命中 Lane（`SizeWE/NS`），带外 1px 命中内容行。
- 生命周期 `scrollbar lane detach → layer release`；无条不建 Lane。
- 验收 `scrollbar_layer.txt`：`lane=1 z=content+1 hoverRebuilds=0 over=0 pass=1` + 命中 row id。

"""
i = t.find('## R36 —'); j = t.find('## R37 —')
assert i != -1 and j != -1
t = t[:i] + r36 + t[j:]

r50 = """
## R50 — 所有用例窗口都必须过"静止零重绘"探针（不只 gallery）

- 任何 `ui_*_test` / `ui_demo` / `ui_gallery` 必须支持 `--idle N`：跑完场景后静置 2s，
  再统计 N 秒内 `framesDelta/drawDelta/presentDelta`，打印并 exit（0 = 全 0）。
- `tools/idle_audit.py` 逐个跑全部 exe 的 `--idle 3`，输出 `artifacts/selftest/idle_audit.txt`：
  `idle_audit apps=N pass=N fail=0`；任何 app `drawDelta>0` 即整体失败。
- **禁止**在场景层"局部清脏"当修复（gallery 的 `AcknowledgeClosedPopups` 只是止血）；
  根因必须在**框架/组件**层修：Popup lane 渲染后清账（已修）、`WantsFrameTick`/`IsAnimating` 只在真动画时真、
  持久 UIAnimation 必须能停、诊断 HUD 不得自请求帧。
- 例外仅 R48 三类，且必须在报告里标 `exempt=caret|animation|hud`。
"""

if '## R50 —' not in t:
    t = t.rstrip('\n') + '\n' + r50
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)