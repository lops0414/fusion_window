p = 'AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

section = """
## R28 — 不许反复新开子代理，一个工作流复用同一个

- **一个工作流只开一个子代理**，后续步骤一律用 `send_message` 复用同一个。
  它已经有仓库上下文、已经踩过的坑、已经验收过的步骤，新开等于把这些全丢掉重来。
- 只有三种情况允许新开，且必须在提交/回复里写明理由：
  1. 原 agent **已失败/被终止**，且 `send_message` 恢复不了（拿不到它的会话）；
  2. 两个任务**完全没有共享上下文**（例如"审计文档"与"改渲染路径"并行），
     并且它们是真正并行、不互相踩构建/窗口/TSF 的独立工作；
  3. 用户明确要求。
- 新开时必须写清楚：为什么不能复用、旧 agent 的最后结论是什么、新 agent 从哪个 HEAD 开始。
- **并发上限：同时最多 2 个**（主任务 1 个 + 独立调查 1 个）。
  同一件事严禁两个 agent 同时跑——会互相踩 `cmake --build`、抢窗口、抢 TSF（见 R22）。
- 复用时要**先同步最新状态**：当前 HEAD、已完成到第几步、约束/规则变了吗、验收数字基线是多少。
  不要假设它知道它没参与过的改动。
- 判据：如果一次任务里出现"第 N 步换了另一个 agent"，就必须在上面这些条件里对得上，
  否则视为违反本规则。
"""

t = t.rstrip('\n') + '\n' + section
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('R28 added')