p = r'D:\contribute\fusion_window\docs\HIT_INDEX_PERF.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')
start = t.index('### 3.2 ')
end = t.index('### 3.3 ')
new = """### 3.2 异步重建（多线程，semaphore 同步，不做 GC/RCU）
- **固定双槽**：两个 `HitIndexSlot`（各自 `nodes/entries/rootBounds/generation/ready`），**不做对象回收/GC**；
- **计数信号量** `freeSlots(2)` + 每槽一个 `ready` 信号量：
  - worker：`WaitForSingleObject(freeSlots, 0)` 拿到空槽 → 构建 → 写 `generation` → `ReleaseSemaphore(ready)`
    （拿不到空槽就跳过本帧，不阻塞渲染线程）；
  - 场景线程：帧首 `WaitForSingleObject(ready, 0)` 有就 **交换当前槽**，把旧槽 `ReleaseSemaphore(freeSlots)`
    （旧槽只在**本帧之后再无人读**时归还——因此归还点是固定的"帧首交换"，不引入引用计数/延迟回收）；
  - 读端在本帧内**持有**槽引用（句柄/索引），帧尾统一归还，保证读期间槽不被重建覆盖；
- worker 数量 1–2；单帧预算切片（≤1ms）用 `semaphore` 计数控制"本帧允许开工几个任务"；
- **禁止 `atomic<shared_ptr>`**、禁止任何形式的 GC/RCU/epoch 回收——槽是**固定资源**，靠 semaphore 数量约束，不靠生命周期管理；
- **R15 约束不变**：动画/布局改几何的帧**不能等异步**，仍走同步增量 `Upsert`；异步只用于结构大改/视口变化后的非紧急刷新。
"""
t = t[:start] + new + t[end:]
open(p, 'w', encoding='utf-8', newline='\n').write(t)
print('3.2 rewritten: semaphore double-slot, no GC/RCU')