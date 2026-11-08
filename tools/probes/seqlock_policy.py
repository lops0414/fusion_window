import re

p = r'D:\contribute\fusion_window\docs\THREADING.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

# 1) 替换"三档"小节：去掉 atomic<shared_ptr>，改成 seqlock 双缓冲 + 明确同步原语选择
start = t.find('## 2. 属性：改成无锁原子槽')
end = t.find('## 3. 哪些地方仍然需要顺序化')
assert start > 0 and end > start
new_s2 = """## 2. 属性：无锁原子槽（**不用 `atomic<shared_ptr>`**）

目标语义（用户视角）：任意线程 `p = v`，无锁、无阻塞、无"只能在某线程"的限定。

### 2.1 存储分档（按字节数与平凡性选，不许多引入锁）

| T | 存储 | 写 | 读 |
| --- | --- | --- | --- |
| ≤ 8 字节且 trivially copyable（`bool`/`int`/`float`/枚举/句柄） | `std::atomic<T>` | `store(release)` + 原子置脏 | `load(acquire)` |
| > 8 字节或非平凡（`D2D1_RECT_F` 16B、`std::wstring`、结构体） | **seqlock + 双槽预分配**：`std::atomic<uint64_t> seq_` + 两个 `T` 槽 | `seq_` 递增到奇数 → 写非活动槽（预分配，不分配新内存）→ `seq_` 递增到偶数（release） | 循环：`s1=seq_.load(acquire)`；若奇数重试；读槽；`s2=seq_.load(acquire)`；`s1==s2` 则成功，否则重试 |

为什么不给非平凡值用 `std::atomic<std::shared_ptr<const T>>`：

- MSVC 的 `atomic<shared_ptr>` 是**基于锁**的实现，`is_lock_free()` 为 false ——
  换上去只是把 mutex 藏起来，属性路径依然不是无锁，还多一次引用计数。
- 16 字节的 `std::atomic<T>`（如 `D2D1_RECT_F`）在 MSVC 上同样**不保证** lock-free
  （只保证 ≤8 字节），别拿 `is_lock_free()` 赌运气。
- seqlock 双槽：写方只是一次预分配槽的赋值 + 两次原子自增；读方零分配、零引用计数、
  零系统调用，失败就重试（重试次数可测，正常 <2 次）。
- **禁止**出现的替代：`atomic<shared_ptr>`（内部锁）、mutex 保护属性、每写一次分配新对象。

### 2.2 同步原语的选择顺序（从轻到重，越往后越要写清理由）

1. `std::atomic`（首选；≤8 字节）；
2. **seqlock / 双缓冲 + 原子索引**（大对象、快照语义）；
3. `std::binary_semaphore` / `std::counting_semaphore`（**只**用于"必须真的挂起等待"的场景，
   底层是 `WaitOnAddress`/futex，重量远小于 mutex + 条件变量）；
4. `std::mutex` / `std::shared_mutex` / `condition_variable`（**最后手段**，
   只允许出现在：文档文本 `textMutex_`（R23 单副本要求）、TSF `callMutex_`。
   用一次必须在注释里写明"为什么不能用 1/2/3"）。

### 2.3 脏位与回调

- 脏位是原子的：`std::atomic<bool> dirty_`，写属性 `store(true, release)`；
  渲染线程每帧 `exchange(false, acq_rel)`，多线程重复置脏幂等。
- `onDirty` 回调不得在持有任何同步原语时执行；需要"只通知一次"用原子 CAS 闸门，不许上锁。
- `Mutate()` 这类读-改-写：≤8 字节用 CAS 循环；大对象用 seqlock 的"读-校验-重试"。
- 同一属性被两线程同时写 = **最后完成发布（seq/store）的那个生效**，写死在文档里。

"""
t = t[:start] + new_s2 + t[end:]

# 2) §8.1 改成 seqlock 口径
old81_start = t.find('### 8.1 ')
old81_end = t.find('### 8.2 ')
assert old81_start > 0 and old81_end > old81_start
new81 = """### 8.1 seqlock 双槽的读侧重试成本，会不会顶穿 3ms

判据要数字，不许感觉：

- **读侧**：渲染线程每帧读属性次数 × 每次读的原子 load 数（seqlock 读是 2 次 `seq_` load）
  → 每帧读侧总成本必须 **≤ 0.1ms**；`peakMs` 相对基线（1.32~1.80ms）涨幅 **≤ 0.15ms**。
- **重试**：实测读者重试次数 p50/p99/max（写方是短赋值，正常 <2 次）；
  若 p99 重试 >4 次，说明写太频繁或槽太大，必须分批/降频，而不是加重试上限。
- **写侧**：单线程连续写 p50/p99（ns）；4 线程争抢同一属性时 p99 与 seq 冲突率。
- **禁止**：`atomic<shared_ptr>`（MSVC 上是锁实现）、16B `atomic<T>`（不保证 lock-free）、
  mutex 保护属性。任何"为了省事退回锁"的方案直接否决。

"""
t = t[:old81_start] + new81 + t[old81_end:]

out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('THREADING.md -> seqlock / semaphore')

# 3) R27：替换 non-trivial 存储口径
p2 = r'D:\contribute\fusion_window\AGENTS.md'
raw2 = open(p2, 'rb').read()
bom2 = raw2.startswith(b'\xef\xbb\xbf')
t2 = (raw2[3:] if bom2 else raw2).decode('utf-8')
crlf2 = '\r\n' in t2
if crlf2:
    t2 = t2.replace('\r\n', '\n')
old = """- **属性路径必须无锁**：`Property<T>` 的读写用**原子变量**（POD 用 `std::atomic<T>`，
  `std::wstring` 这类非平凡值用 `std::atomic<std::shared_ptr<const T>>`），
  写 = 一次原子 store + 原子置脏位；用户任意线程 `widget.text = L"..."` /
  `widget.accentColor = c` 就是正确用法，**不许**要求"先 Post 到 UI 线程"，
  也**不许**用 mutex 保护属性。`Mutate()` 这类读-改-写用 CAS 循环，不上锁。"""
new = """- **属性路径必须无锁，且不许用 `atomic<shared_ptr>`**：≤8 字节的 POD 用 `std::atomic<T>`；
  >8 字节或非平凡值（`D2D1_RECT_F`、`std::wstring`、结构）用 **seqlock + 预分配双槽**
  （`std::atomic<uint64_t> seq_` + 两个槽，写奇数→赋值→写偶数，读 `s1`→读槽→`s2` 相等才成功）。
  理由：MSVC 的 `atomic<shared_ptr>` 是**锁实现**（`is_lock_free()==false`），
  16B 的 `atomic<T>` 也不保证 lock-free —— 换上去只是把锁藏起来。
  写 = 原子 store / seq 发布 + 原子置脏位；用户任意线程 `widget.text = L"..."` /
  `widget.accentColor = c` 就是正确用法，**不许**要求"先 Post 到 UI 线程"，
  也**不许**用 mutex 保护属性。`Mutate()` 读-改-写用 CAS 或 seqlock 重试，不上锁。
- **同步原语按重量选**，越往后越要写理由：
  `std::atomic` → seqlock/双缓冲 → `std::binary_semaphore`/`counting_semaphore`
  （只用于必须真的挂起等待的场景，底层 `WaitOnAddress`，比 mutex+条件变量轻得多）→
  `std::mutex`/`shared_mutex`/`condition_variable`（**最后手段**，只允许 `textMutex_`(R23) 与
  TSF `callMutex_`，且注释里必须写明为什么不能用前三档）。"""
assert t2.count(old) == 1, t2.count(old)
t2 = t2.replace(old, new)
out2 = t2.replace('\n', '\r\n') if crlf2 else t2
open(p2, 'wb').write((b'\xef\xbb\xbf' if bom2 else b'') + out2.encode('utf-8'))
print('R27 -> seqlock / semaphore order')