p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

old = """- 任何对外 API 都必须给出**线程契约矩阵**（操作 × 允许线程 × 同步点 × 最坏阻塞）。
  缺这一项的 API 文档视为设计不完整，不许进实现。"""
new = """- **属性路径必须无锁**：`Property<T>` 的读写用**原子变量**（POD 用 `std::atomic<T>`，
  `std::wstring` 这类非平凡值用 `std::atomic<std::shared_ptr<const T>>`），
  写 = 一次原子 store + 原子置脏位；用户任意线程 `widget.text = L"..."` /
  `widget.accentColor = c` 就是正确用法，**不许**要求"先 Post 到 UI 线程"，
  也**不许**用 mutex 保护属性。`Mutate()` 这类读-改-写用 CAS 循环，不上锁。
  现状 `Property<T>` 里是裸 `T value_`（`ui_component.hpp:567`），跨线程赋值是数据竞争
  —— 这是**要修的技术债**，不是"禁止跨线程写"的理由。
- 只有两类允许顺序化，且都不在属性路径上：① 结构变更（`Add`/`Remove`）投递到帧边界合并
  （入队 O(1)，重排在帧首）；② 文档文本保留 `textMutex_`（R23：只允许一份文本、渲染线程不许等 TSF，
  在文本上做不到"无锁 + 零拷贝"）。其余一律原子。
- 任何对外 API 都必须给出**线程契约矩阵**（操作 × 允许线程 × 同步机制 × 最坏阻塞），
  同步机制一栏写"原子 load/store"，不许写"控件锁"。缺这一项的 API 文档视为设计不完整，不许进实现。"""
assert t.count(old) == 1, t.count(old)
t = t.replace(old, new)
out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('R27 -> atomics-first')