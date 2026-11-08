p = 'AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

section = """
## R24 — 多行输入框一律**自顶向下**排版，末尾不许预留空白

- 多行 `TextInput` 的文本从内容视区**上沿**开始往下排：第一行的行顶 =
  内容视区 `top`（= 外框 − 该边边框宽 − 该边 padding）。**不许**贴底、不许垂直居中、
  不许为了"填满固定高度"去下移内容或拉伸行距。
- 内容不足一屏时，文字下面剩余的空间是控件固定高度本身，属于正常外观；
  反过来把内容下移（把空白堆到上方）就是**错误**，实测被判定不合格。
- 内容超过一屏时只允许**最小幅度上滚**，且滚动上限必须是
  `maxScrollY = max(0, 内容高度 − 视区高度)`：
  **禁止** `+ 一整行`／`+ EstimateLineHeight()` 这类预留——那会让文档末尾能滚过头，
  文字下面空出一整行（曾实测 18.85px ≈ 1.1 行、文档中部 51.87px ≈ 3.1 行）。
- 锚点必须继续跟光标走（多行分片窗口按锚点切），不许为了"少滚一点"把锚点改成
  只在滚轮时更新：那样巨量文本下光标会被判在窗口外（`caretVis=0`，压测 L 阶段红）。
- 验收（每次动输入框滚动都要重跑）：
  1. dump `scrollY == maxScrollY`、`caretVis=1`、正文最后一行的底边贴视区下沿（gap ≈ 0）；
  2. `artifacts/selftest/torture_input.ps1` 12 阶段全绿（`caretVis=0` 即 FAIL）；
  3. 跑完这些输入测试后 **关窗口必须正常退出**：标题栏不许出现"未响应"，
     进程要在 2 秒内结束。测试脚本一律先 `WM_CLOSE` 再按需兜底 kill，
     不许直接 kill 了事——那会把关闭路径的挂起掩盖掉。
- 依据与读数：`docs/TEXT_INPUT.md`「多行输入的竖直滚动偏移」、提交 `b5cf87a` 的实测数字。
"""

anchor = '\n## R23 —'
assert t.count(anchor) == 1, t.count(anchor)
# 追加到 R23 之后（文件末尾即 R23 段之后，但目录约定段在最后；直接追加到文件末尾）
t = t.rstrip('\n') + '\n' + section
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('AGENTS.md R24 added')