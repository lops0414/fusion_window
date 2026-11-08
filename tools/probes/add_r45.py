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

r45 = """
## R45 — 动画/插值类验收**必须用数值 trace**，不许只靠截图

- 本项目已经三次被"截图时间分辨率"坑过：① DPI 缩放抓错窗口；② 键盘焦点在原生子面板导致键无效；
  ③ 动画验收用 `PrintWindow` 抓 t0/t+80ms，而 `PrintWindow` 本身要 50–80ms，
  170ms 的动画在"第二帧"时早已结束，于是**有动画也会看起来像瞬变**。
- **判定标准**：动画是否真的在插值，必须给**数值序列**——在渲染路径里按环境变量开关打点，
  打印 slot 值逐帧变化（例如 `popupA: 0.005 → 0.16 → 0.55 → 0.80 → 0.91 → 1.000`）。
  出现**严格递增/递减的中间值**才算通过；只有 0/1 两个值就是瞬变。
- trace 代码：开环境变量才输出（R16：函数内静态流 + `utils::console`），**验完必须删除**，
  提交说明里写清 trace 文件名与序列。
- 截图仍要留（证明视觉结果），但**不能作为"动画生效"的唯一证据**；两者都要。
- 反例（不许再犯）：只贴两张截图说"t+80ms 已经变了所以有动画"；
  或只贴两张图说"t+80ms 没变化所以没动画"。
"""

if '## R45 —' not in t:
    t = t.rstrip('\n') + '\n' + r45
    write(p, t, bom, crlf)
    print('R45 added')