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

r49 = """
## R49 — 构建产物**禁止弹出"打开文件 - 安全警告 / 无法验证发布者"**（禁止装证书绕过）

- **症状**：Explorer 双击 `build\\Release\\*.exe` 弹「打开文件 - 安全警告：无法验证发布者」，
  点"取消"则程序根本不启动（`ShellExecute` 返回 `ERROR_CANCELLED = 1223`）。
  这不是 UAC、不是提权 API、也不是 SmartScreen 的全屏蓝框；是 **Attachment Manager 的"未知发布者"确认**。
- **判定**：该弹窗一出现，就是本项目的回归，**必须修**，不许当"环境问题"绕过去。
- **禁止**：用"安装自签根证书 / 信任发布者"的方式绕过（会在用户桌面弹证书安装警告，已明确否决）；
  也不许把 `requestedExecutionLevel` 改成 `requireAdministrator` 之类去换弹窗。
- **仓库侧修复（必须做）**：
  1. 构建后跑 `tools/strip_zone.ps1`：删除 `build` 下所有 exe/dll 的 `Zone.Identifier` 流并复核为 0；
  2. 自检/探针一律用 **CreateProcess**（`& $exe` / `Start-Process -WindowStyle Normal` 的直启）而不是
     "模拟资源管理器双击"的 ShellExecute 路径来跑被测程序；
  3. 若 strip 后仍弹，必须在报告里给出：文件是否签名（`Get-AuthenticodeSignature`）、
     `Get-Item -Stream *` 与 `dir /r` 的实际输出、Windows 版本，以及机器侧的"基于声誉的保护"设置
     （该项需要管理员，仓库不改系统设置，只能上报）。
- **验收**：`tools/strip_zone.ps1` 退出码 0 且打印 `remaining=0`；双击任一 `build\\Release\\*.exe`
  不再出现安全警告；`& $exe` 能起窗口；关窗 <2s。
"""

if '## R49 —' not in t:
    t = t.rstrip('\n') + '\n' + r49
    write(p, t, bom, crlf)
    print('R49 added')