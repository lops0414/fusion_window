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

add = """
### R28 附则：**不许以"上下文耗尽"为由换人**，先 `/compact` 压缩后继续

- 子代理报"上下文耗尽/需要重启"时，**先要求它 `/compact` 压缩上下文再继续**。
  用户的判断是准的：多数情况根本没耗尽，换人只会丢掉已建立的上下文、浪费 token、命中失效。
- 只有**真正的**失败才允许换人：进程崩溃/被终止、工具不可用、会话无法恢复。
  报"耗尽"时必须同时给出：当前 HEAD、"已经完成/未完成"清单、以及一次 `/compact` 后仍失败的证据。
- 复用一个会话的收益是复利：它记得踩过的坑、验收基线、被否过的方案。换人 = 从零重建 = 更慢更贵。
- 验收：出现"N 步换了 M 个 agent"时，必须有 `/compact` 尝试记录与真正失败的原因，否则视为违规。
"""

if 'R28 附则' not in t:
    t = t.rstrip('\n') + '\n' + add
    write(p, t, bom, crlf)
    print('R28 addendum added')
else:
    print('already')