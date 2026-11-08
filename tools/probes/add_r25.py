p = 'AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

section = """
## R25 — 测试一律跑在专用**虚拟桌面**上，不许占用用户当前桌面

- 凡是会**弹窗、抢焦点、移动鼠标、发键盘消息、切页、截图**的自动化测试
  （画廊自检、压测、各种探针），一律先切到一块专门的虚拟桌面再跑。
  工具：`artifacts/selftest/shared/TestDesktop.ps1`（`Enter-TestDesktop` / `Switch-ToTestDesktop` /
  `Move-WindowToTestDesktop` / `Exit-TestDesktop`）。
- **只建一次**：测试桌面的 GUID 记在 `artifacts/tmp/test_desktop.json`。
  marker 存在就复用；**禁止**每次跑都新建，也禁止为了"干净"再建第二块。
  用户自己删掉了那块桌面时，marker 失效才允许重建。
- 跑完必须 `Exit-TestDesktop` **切回用户原来的桌面**（原桌面 GUID 在 Enter 时记下），
  测试窗口可以留在测试桌面上，也可以优雅关闭；**不许**用 `kill` 收尾（见 R24 §3）。
- 禁止在用户当前桌面上调用 `SetCursorPos` / `mouse_event` / `keybd_event`——
  那是最直接的"影响用户玩电脑"。测试脚本入口自检：没进测试桌面就别发输入。
- 唯一例外：用户明确要求"在我眼前复现"，并且脚本显式带 `-OnCurrentDesktop`，
  且必须在动手前说清楚会抢鼠标键盘。
- 依据：用户明确要求（"跑测试不要在我当前桌面上，放虚拟桌面上去，没有就建一个，
  不要重复建"）。脚本示例：

  ```powershell
  . "$PSScriptRoot\\..\\shared\\TestDesktop.ps1"
  $desk = Enter-TestDesktop
  try {
      $p = Start-Process -FilePath $exe -PassThru
      ... 测试 ...
      Switch-ToTestDesktop -Hwnd $hwnd -State $desk | Out-Null
  } finally {
      Exit-TestDesktop $desk
  }
  ```
"""

t = t.rstrip('\n') + '\n' + section
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('R25 added')