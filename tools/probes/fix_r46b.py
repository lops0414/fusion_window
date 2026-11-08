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

old = """5. **原有动画演示不得丢**：v1 里会动的至少包括 ① 左栏"UIAnimation 硬件加速"进度条
   （`hooks.onFrame` 驱动 `progress.value`）、② 标题/菜单淡入淡出、③ 卡片 hover 过渡。
   迁移后每一条都必须仍然在动；**"变静态"算回归**，用 R45 的数值 trace 或两点像素差证明在动。"""
new = """5. **原有动画演示不得丢——指的是"我们自己的 `ui::ProgressBar` 控件"**（用户明确更正：
   不是左栏原生面板里那条）：demo 场景里那条 **"UIAnimation bridge 0%"** 的进度条必须**在动**：
   `hooks.onFrame` 每帧写 `progress.value`（0 → 1 循环，或往返），
   显示百分比文字与填充条同步变化。**填充条停在 0% / 文字一直不变 = 回归**。
   其它会动的还有 ② 标题/菜单淡入淡出、③ 卡片 hover 过渡。
   证明方式按 R45：`progress.value` 的数值 trace（至少两个不同值且单调变化），
   或同一位置两点像素差；**只截一张图不算证据**。"""
assert t.count(old) == 1
t = t.replace(old, new)

old2 = """  e) 进度条在 2 秒内出现至少两个不同值（trace 或像素差）。"""
new2 = """  e) `ui::ProgressBar`（"UIAnimation bridge"）在 2 秒内 `progress.value` 出现至少两个不同值
     （R45 数值 trace），且填充条宽度/百分比文字随之变化（两点像素差）。"""
assert t.count(old2) == 1
t = t.replace(old2, new2)

write(p, t, bom, crlf)
print('R46 item 5 corrected (library ProgressBar)')