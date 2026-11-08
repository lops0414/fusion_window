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

r34 = """
## R34 — **禁止任何"打开文件 - 安全警告"弹窗**：测试 exe 只从 `build\\` 启动

- 事故：从 `v1src\\build\\Release\\`、`.worktree-*\\`、`artifacts\\tmp\\` 直接启动刚构建出来的
  `fusion_window.exe`，Windows 弹出「打开文件 - 安全警告 / 无法验证发布者」挡住用户桌面。
  （已核查：这些 exe **没有** `Zone.Identifier` 流，所以不是 MOTW，是"新目录 + 未签名 exe"触发。）
- **只允许从 `build\\Release\\*.exe` 与 `build\\Debug\\*.exe` 启动**（这两个目录的 exe 从未弹过）。
  任何其它目录构建出来的 exe（worktree / v1src / artifacts/tmp / 网络路径）**一律不许直接启动**。
- 需要跑别的构建产物（例如 v1 基线）时，**先把它复制进 `build\\Release\\`**（例如
  `fusion_window_v1.exe`），再从该目录启动；复制前后都 `Get-Item -Stream *` 确认没有 `Zone.Identifier`。
- 一旦出现安全警告弹窗：**立刻关闭弹窗、停止该验证项、如实上报**，不许反复尝试、不许留着弹窗挡住用户。
  换方案（例如用仓库内既有截图 + v1 源码常量核对）比强行跑一个会弹窗的 exe 正确。
- 判定：任何一次出现该弹窗，视为该步验收失败（不是"环境问题"）。
"""

if '## R34 —' not in t:
    t = t.rstrip('\n') + '\n' + r34
    write(p, t, bom, crlf)
    print('R34 added')