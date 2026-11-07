# 线程模型：属性无锁原子 + 任意线程操作 GUI

> 状态：架构前提（AGENTS.md R27）。任何"仅 GUI 线程可碰控件"的设计一律否决。

## 0. 一句话

**用户在任何线程写 `widget.text = L"..."` / `widget.accentColor = c` 就是正确用法**。
属性是**无锁原子槽**，写 = 一次原子 store + 置脏位，读 = 一次原子 load（或快照）。
不存在"要先 Post 到 UI 线程"这种前置条件。

## 1. 为什么这是基底（现状证据）

| 位置 | 事实 |
| --- | --- |
| `include/ui/components/text_input.hpp` | 渲染线程读、TSF 线程写同一份 `text_`，零拷贝（R23）；`ApplyPendingHostEditsNow()` 在 TSF 线程落地外部编辑 |
| `include/platform/text_service.hpp` | `callMutex_` 只序列化 **store 调用**；`RequestLock` 用锁队列在 TSF 线程授予会话 |
| `include/platform/ui_window.hpp` | `UiWindowLoop::wake`：UI 线程与渲染线程分离，任一方可唤醒另一方 |
| `include/ui/core/ui_component.hpp` | `Property<T>` / `ColorProperty` 已经带 `onDirty` 回调与 `MarkContentChanged()` —— 跨线程改值的"标脏"通路是现成的 |

**但当前实现不是线程安全的**：`Property<T>` 里就是裸 `T value_`
（`ui_component.hpp:567`），跨线程赋值是数据竞争。**这是要修的，不是要禁止的**。

## 2. 属性：改成无锁原子槽

目标语义（用户视角）：任意线程 `p = v`，无锁、无阻塞、无"只能在某线程"的限定。

实现分三档，按 `T` 选，不许多引入锁：

| T 类型 | 存储 | 写 | 读 |
| --- | --- | --- | --- |
| trivially copyable（`bool`/`int`/`float`/枚举/`D2D1_COLOR_F` 这类 POD） | `std::atomic<T>` | `store(release)` + 置脏 | `load(acquire)` |
| 大对象但可拷贝（`D2D1_RECT_F`、小结构） | `std::atomic<T>`（MSVC 上 16B 走 cmpxchg16b/锁前缀实现，仍无锁） | 同上 | 同上 |
| 非平凡（`std::wstring` 等） | `std::atomic<std::shared_ptr<const T>>`（C++20 原子 shared_ptr） | 新建 `shared_ptr`，一次原子 exchange | 原子 load 拿快照，引用计数保证生命周期 |

规则：

- **脏位是原子的**：`std::atomic<bool> dirty_`，写属性用 `dirty_.store(true, release)`；
  渲染线程每帧 `exchange(false)` 一次，多个线程重复置脏是幂等的。
- **`onDirty` 回调不得在持锁状态执行**（本来也没有锁），且允许在**写属性的那个线程**执行；
  需要"只通知一次"时用原子 compare-exchange 做一次性闸门，不许上锁。
- **`Mutate()`** 这类"读-改-写"操作若需要原子性，用 CAS 循环（POD）或
  `std::atomic<std::shared_ptr>` 的 `compare_exchange_weak` 重试（非平凡），
  **不许**为此引入 mutex。
- **同一属性被两线程同时写** = 最后完成 store 的那个生效（这就是原子写的自然语义），
  文档里写死这句话，不搞"未定义"。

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
  `TextInput::NotifyChanged` 目前在 `textMutex_` 内回调 = 已知缺陷，改到附近必须顺手修。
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