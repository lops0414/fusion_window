# 线程模型：属性无锁原子 + 任意线程操作 GUI

> 状态：架构前提（AGENTS.md R27）。任何"仅 GUI 线程可碰控件"的设计一律否决。

## 0. 一句话

**用户在任何线程写 `widget.text = L"..."` / `widget.accentColor = c` 就是正确用法**。
属性是**无锁原子槽**，写 = 一次原子 store + 置脏位，读 = 一次原子 load（或快照）。
不存在"要先 Post 到 UI 线程"这种前置条件。

## 1. 为什么这是基底（现状证据）

| 位置 | 事实 |
| --- | --- |
| `include/ui/components/inputs/text_input.hpp` | 渲染线程读、TSF 线程写同一份 `text_`，零拷贝（R23）；`ApplyPendingHostEditsNow()` 在 TSF 线程落地外部编辑 |
| `include/platform/text_service.hpp` | `callMutex_` 只序列化 **store 调用**；`RequestLock` 用锁队列在 TSF 线程授予会话 |
| `include/platform/ui_window.hpp` | `UiWindowLoop::wake`：UI 线程与渲染线程分离，任一方可唤醒另一方 |
| `include/ui/core/ui_component.hpp` | `Property<T>` / `ColorProperty` 已经带 `onDirty` 回调与 `MarkContentChanged()` —— 跨线程改值的"标脏"通路是现成的 |

**但当前实现不是线程安全的**：`Property<T>` 里就是裸 `T value_`
（`ui_component.hpp:567`），跨线程赋值是数据竞争。**这是要修的，不是要禁止的**。

## 2. 属性：无锁原子槽（**不用 `atomic<shared_ptr>`**）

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

## 3. 哪些地方仍然需要顺序化（且不在属性路径上）

只有两类，且都必须给出最坏阻塞量级：

1. **结构变更**（`Add` / `Remove` 控件）：不是属性，改的是树的形状。
   做法是"投递到帧边界合并"（入队 O(1)，帧首重建一次结构快照），
   断言用 `aver::verify`，**不要**让用户在调用线程等重排完成。
2. **文档文本**（`TextInput::text_`）：R23 要求**只有一份文本**、渲染线程不得等 TSF。
   这块保留 `textMutex_` 读写锁（渲染线程的等待是"一次读写替换"的量级，不是整帧、不是往返），
   因为"锁-free 还要零拷贝"在文本上做不到。**不许**为了"消灭锁"给文本加第二份副本（R23 明确否决）。

## 4. 线程契约矩阵（API 必须逐行填满）

| 操作 | 允许线程 | 同步机制 | 最坏阻塞 |
| --- | --- | --- | --- |
| 读属性 | 任意 | 原子 load / 快照 load | 一次原子操作 |
| 写属性 | 任意 | 原子 store + 原子置脏 | 一次原子操作 |
| 读文本 | 任意 | `shared_lock(textMutex_)` | 一次读写替换量级 |
| 写文本（区间） | 任意 | `textMutex_` 独占 | O(改动) 替换，禁止整篇拷贝 |
| `Add`/`Remove` 控件 | 任意 | 投递到帧边界 | 入队 O(1)；重排在帧首做 |
| 订阅 / 退订 | 任意 | 订阅表原子化（无锁链表或原子数组） | 一次原子操作 |
| 布局 / 尺寸查询 | 任意 | 读已提交快照 | 一次快照拷贝 |
| 回调执行 | 触发事件的那个线程 | 不持任何锁 | 0 |

反模式：`// 只能在 UI 线程调用`、引入"GUI 线程"概念并全员 Post、
用 mutex 保护属性、为"避免竞争"禁止跨线程写属性、在属性路径上等帧边界。

## 5. 回调

- 默认在**触发线程**执行（TSF 通知→TSF 线程，外部线程改属性→外部线程）。
- **不持锁**：任何锁/脏位闸门都要在调用户回调前放开。
  `TextInput::NotifyChanged` 已在 5d 修掉：编辑在 `EditScope` 内完成，作用域结束先解锁、
  再把**有界变更** `TextChange{start, removedLength, insertedLength, inserted≤64}` 派发出去；
  回调里可以 `LockRead()` / 读 `text` 属性，不会自锁。**不复制全文**（R23）：需要全文的
  订阅者自己 `LockRead()`。
- 跨线程派发是**显式**的：`ui::Post<Event>(widget, args...)`（默认投到帧线程）。
- 回调里允许做重活（因为不持锁），代价由用户承担，不许反过来要求框架把回调搬走。

## 6. 与 3ms 帧预算

- 属性写只允许"原子 store + 原子置脏"，**禁止**在写方触发重排/重建命令列表。
- 渲染线程每帧只做 `dirty.exchange(false)`；跨线程多次写自然合并成一次重绘。
- 结构变更在帧首一次性合并；帧内遍历用快照，不持锁。
- 每加一条跨线程路径，都要能回答："渲染线程在这条路径上的最坏等待是多少纳秒"。

## 7. 验证

1. 线程归属/顺序用 `aver::verify` 断言，不许用注释表达。
2. 压测：两线程(或 4 线程)同时写不同控件属性、同一控件同一属性，固定轮次，
   不触发断言；期间帧预算 `over=0`（Release + Debug）。
3. TSan 不可用（MSVC），改用"高频往返 + 断言 + 夜间长跑"替代，结果写进 `artifacts/`。
4. 行为定义写死：同属性竞争写 = 最后完成的 store 生效。

## 8. 终审必查项（用户点名的"重中之重"）

任何 API 方案到我这里终审，下面两条是**一票否决项**，没有"看起来还行"的余地。

### 8.1 seqlock 双槽的读侧重试成本，会不会顶穿 3ms

判据要数字，不许感觉：

- **读侧**：渲染线程每帧读属性次数 × 每次读的原子 load 数（seqlock 读是 2 次 `seq_` load）
  → 每帧读侧总成本必须 **≤ 0.1ms**；`peakMs` 相对基线（1.32~1.80ms）涨幅 **≤ 0.15ms**。
- **重试**：实测读者重试次数 p50/p99/max（写方是短赋值，正常 <2 次）；
  若 p99 重试 >4 次，说明写太频繁或槽太大，必须分批/降频，而不是加重试上限。
- **写侧**：单线程连续写 p50/p99（ns）；4 线程争抢同一属性时 p99 与 seq 冲突率。
- **禁止**：`atomic<shared_ptr>`（MSVC 上是锁实现）、16B `atomic<T>`（不保证 lock-free）、
  mutex 保护属性。任何"为了省事退回锁"的方案直接否决。

### 8.2 `Add`/`Remove` 投递到帧边界会不会把 17 页画廊自检弄红

现有 gallery 是**静态构建**（`AddPage(id, component, height, focusable)` 一次性搭好 17 页），
自检会做：17 页切页 × 真实滚轮 × 前台门禁 × caret 校验 × 绘制预算。
把结构变更改成"入队 + 帧首合并"后，必须逐条确认没有被打破：

- 首帧：入队后**第一帧**就要能画出内容（不许出现"第一帧空白/少一个控件"），
  且首帧耗时仍单独记账（`FirstFrameCpuMs`），不计入预算但也不许拿它抵消超预算帧。
- 焦点链：新增控件若声明 `focusable`，Tab 顺序、`focusFails=0`、`imeFocus=true` 必须不变。
- 静态段缓存：结构变更应只让**受影响段**重录，不许整页重录。
  如果自检日志的 `ids` 里出现大量 `#3`（压根没缓存）/`#4`（尺寸变了），就是没做好。
- 切页：`page=N ... ok=true` 全绿；`peakMs` 不超过基线（Release ≤ 1.93ms / Debug ≤ 2.58ms）；
  `over=0`、`failures=0`。
- 撤销/删除控件：延迟销毁必须保证"回调批次结束前不析构"，且析构发生在**没有持锁**的地方；
  否则又会踩到 R23 那条"渲染线程不许等"。
- 多线程压测：一个线程疯狂 `Add/Remove`、另一个线程读布局快照、渲染线程照常出帧，
  固定轮次不触发 `aver::verify`，`over=0`。
