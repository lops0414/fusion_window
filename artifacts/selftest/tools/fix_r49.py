import io
import re

p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

# 找到 R49 标题，把其后内容替换为精简版（原文件超 65536 字节被截断）
idx = t.find('## R49 —')
assert idx > 0, 'R49 not found'
tail = """
## R49 — 构建产物**禁止弹"打开文件 - 安全警告 / 无法验证发布者"**

- 症状：Explorer 双击 `build\\Release\\*.exe` 弹「打开文件 - 安全警告：无法验证发布者」；
  取消则 `ShellExecute` 返回 1223，程序不启动。已核实**不是** UAC/提权 API、**不是** SmartScreen 蓝框、
  也**没有** MOTW（`dir /r`/`Get-Item -Stream *` 均为空），exe 未签名、manifest 为 asInvoker。
- 判定：该弹窗出现即本项目回归，必须处理；**禁止**安装自签根证书/信任发布者来绕过（会在桌面弹证书警告，
  已明确否决），也禁止改 `requestedExecutionLevel`。
- 仓库侧：构建后跑 `tools/strip_zone.ps1`（删除并复核 `Zone.Identifier`），自检一律用 CreateProcess 直启；
  若仍弹，报告里必须给：签名状态、`dir /r` 输出、Windows 版本、以及机器侧"基于声誉的保护"设置
  （该项需管理员，仓库不改系统设置，只能上报）。
- 验收：`tools/strip_zone.ps1` 打印 `remaining=0` 且退出 0；双击任一 exe 不再弹窗；`& $exe` 能起窗口、关窗 <2s。
"""
t = t[:idx] + tail.lstrip('\n')
out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
open(p, 'wb').write(out)
print('R49 rewritten, size =', len(out))