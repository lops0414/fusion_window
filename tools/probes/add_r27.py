p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

section = """
## R27 — 多线程跨线程操作 GUI 是本项目的**基底与特点**，不许妥协

- 这套 UI 从第一天起就允许**任意线程**操作控件（TSF 线程写文本、渲染线程读、
  外部线程改属性）。任何设计/重构/API 提案，只要把模型收缩成"仅 GUI 线程可碰控件"，
  **直接否决**，不接受"先单线程、以后再说"。
- 现状证据（改之前先读一遍再动嘴）：`text_input.hpp` 的 `textMutex_` 与
  `ApplyPendingHostEditsNow()`、`text_service.hpp` 的 `callMutex_` 与锁队列、
  `ui_window.hpp` 的 `UiWindowLoop::wake`、`host.hpp` 属性 setter 里的
  `MarkContentChanged()`。详见 `docs/THREADING.md`。
- 任何对外 API 都必须给出**线程契约矩阵**（操作 × 允许线程 × 同步点 × 最坏阻塞）。
  缺这一项的 API 文档视为设计不完整，不许进实现。
- 回调**不持任何 GUI 锁**：调用用户回调之前必须释放控件锁/`textMutex_`/订阅表锁。
  `TextInput::NotifyChanged` 目前在 `textMutex_` 内回调，属于已知缺陷，改到它附近时必须顺手改成锁外派发。
- 跨线程投递必须是**显式 API**（`ui::Post<Event>`），不许逼用户自己 `PostMessage`，
  也不许偷偷把同步语义换成"投给 UI 线程异步执行"而让调用方看不见。
- 与 R15/R23 的关系：跨线程写只允许"改数据 + 置脏"，**禁止**在调用线程重排/重建命令列表；
  渲染线程对锁的等待只允许一次读写替换的量级（R23 原文）。
- 反模式（见到就打回）：引入"GUI 线程"概念并全员 `Post`；一把全局锁保护整棵树；
  为"避免竞争"禁止跨线程订阅；把回调强行搬到渲染线程再声称线程安全；
  在文档里回避线程契约矩阵。
- 验证：线程归属用 `aver::verify` 断言；多线程压测（同时改不同控件 / 同一控件同一属性）
  固定轮次不触发断言且 `over=0`；Release/Debug 自检全绿。
"""

t = t.rstrip('\n') + '\n' + section
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('R27 added')

# README 索引补 THREADING.md
p2 = r'D:\contribute\fusion_window\docs\README.md'
raw2 = open(p2, 'rb').read()
bom2 = raw2.startswith(b'\xef\xbb\xbf')
t2 = (raw2[3:] if bom2 else raw2).decode('utf-8')
crlf2 = '\r\n' in t2
if crlf2:
    t2 = t2.replace('\r\n', '\n')
if 'THREADING.md' not in t2:
    lines = t2.split('\n')
    idx = next(i for i, l in enumerate(lines) if l.startswith('| [TEXT_INPUT.md]'))
    lines.insert(idx, '| [THREADING.md](THREADING.md) | 线程模型：**多线程跨线程操作 GUI 是基底**、线程契约矩阵、回调线程规则、反模式 |')
    t2 = '\n'.join(lines)
    out2 = t2.replace('\n', '\r\n') if crlf2 else t2
    open(p2, 'wb').write((b'\xef\xbb\xbf' if bom2 else b'') + out2.encode('utf-8'))
    print('README indexed')
else:
    print('README already indexed')