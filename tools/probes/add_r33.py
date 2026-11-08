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


root = r'D:\contribute\fusion_window'

# 1) AGENTS.md 追加 R33
p = os.path.join(root, 'AGENTS.md')
t, bom, crlf = read(p)
r33 = """
## R33 — 迁移必须**像素级一致**：有一点对不上就算失败

- 任何"把旧界面迁到新 API"的工作（demo/gallery/任何页面），验收标准是
  **功能可达 + 视觉像素级一致**，两者都要，缺一不可。**"看起来差不多"、"功能一样就行"一律不接受。**
- 判据用**机器 diff**，不用肉眼：
  1. 基线取**迁移前**的真实窗口截图（同机、同 DPI、**默认窗口尺寸**，R26：不许脚本改尺寸/位置；
     `demo` 用 `artifacts/frames_ime/step3_demo.png` 这一代）；
  2. 迁移后用同样方式截图，按窗口/标题栏锚点做**平移对齐**后逐像素 diff；
  3. 输出 `diff.png` + 按行分块的 bbox 与像素占比，逐块清零。
- **判定**：结构差异（控件位置、尺寸、圆角、描边、字号、行高、图标、诊断浮层、网格原点/间距）
  **必须为 0 像素**。任何非零块都算失败，必须定位到根因（`SurfaceStyle` / `Theme` 字号 / 布局 padding /
  `WM_SETICON` / 网格基准点 / 诊断开关…）并修到 0。
- **不设"抗锯齿豁免"的白名单**：若某块差异确实来自平台抗锯齿（例如 1px 边缘灰度），
  必须在 `diff` 报告里单独列出 bbox、像素数、根因，并**由审阅者逐条批准**；
  未批准的差异一律算失败。不许自己宣布"这是抗锯齿，可以忽略"。
- 迁移期间**不许**为了"看起来像"在应用里手绘补丁（那是把旧实现搬回来）；
  差异只能在库能力/主题/布局层面修。
- 基线截图与 diff 报告必须入库（`artifacts/`），提交信息里贴路径与像素数。
"""
if '## R33 —' not in t:
    t = t.rstrip('\n') + '\n' + r33
    write(p, t, bom, crlf)
    print('R33 added')

# 2) ARCHITECTURE_V2 §13.3 修正验收口径
p2 = os.path.join(root, 'docs', 'ARCHITECTURE_V2.md')
t2, bom2, crlf2 = read(p2)
note = """
> **验收口径修正（R33）**：M1 的等价性**不是**"功能可达即可"，而是
> **功能可达 + 视觉像素级一致**。任何结构差异（控件位置/尺寸/圆角/描边/字号/行高/图标/
> 诊断浮层/网格原点）必须 0 像素；抗锯齿级差异要逐条列出并由审阅者批准，不许自行豁免。
> 基线是迁移前的真实窗口截图（`artifacts/frames_ime/step3_demo.png` 这一代），
> 用默认窗口尺寸、机器 diff、按标题栏锚点对齐。
"""
if '验收口径修正（R33）' not in t2:
    t2 = t2.rstrip('\n') + '\n' + note
    write(p2, t2, bom2, crlf2)
    print('ARCHITECTURE_V2 corrected')