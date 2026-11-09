p = r'D:\contribute\fusion_window\docs\HIT_TEST_QUADTREE.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')
start = t.index('### 阶段 B')
end = t.index('### 阶段 C')
new = """### 阶段 B：异步 **与** 增量组合（semaphore 同步，不做 GC/RCU）

> 纠正早先方案的一个错误：把"异步"和"全量重建"绑定。异步只是**执行器**，工作单元可以是
> "整树重建"，也可以是"若干脏子树的补丁"；绝大多数时候应该是后者。

#### B.1 工作单元分级（按改动规模选粒度，不是按是否异步选）

| 改动 | 粒度 | 执行方式 |
| --- | --- | --- |
| 单个/少量控件移动（动画、hover、拖动） | **单条 `Upsert`**（O(depth)） | **同步**，当帧完成——R15 要求命中不落后一帧，这类绝不允许异步等待 |
| 中等批量（≤ `kSyncOpBudget`，如 32 条，或脏子树条目 ≤ 256） | **脏子树补丁** | 同步应用（成本已很小），不进异步队列 |
| 大规模批量移动/增删（几百~几万条） | **脏子树补丁（多块）** | 异步：worker 只重算脏子树，发布补丁，帧界应用 |
| 结构/配置/视口变化导致树形不成立（rootBounds 不再包含视口、maxDepth 需重算、增删比例过大） | **整树重建** | 异步（或同步兜底）；**这是唯一需要全量的情形** |

#### B.2 增量补丁模型（避免整树替换）

- **脏标记**：`Upsert/Remove/Insert` 命中的叶节点与路径上的祖先打 `dirty`，并累加 `dirtyEntryCount`；
- **补丁 = 脏子树的局部结果**：`struct NodePatch { int nodeIndex; std::vector<UIComponent*> items; int subtreeCount; int subtreeMaxZ; D2D1_RECT_F subtreeBounds; uint32_t nodeGen; }`；
  只包含"重算后与当前不同"的节点；父节点只在 `subtree*` 聚合值变化时进补丁；
- **应用点**：帧首（`Arrange()` 之后、命中查询之前）一次性应用补丁：按 `nodeIndex` 写回 items 与聚合值，O(脏节点数)，
  不触碰未脏节点——**不存在"整树替换/整树拷贝"**；
- **代际防陈旧**：每节点 `nodeGen`；worker 读取时的 `nodeGen` 与补丁一致才应用，否则丢该补丁并按最新状态重算；
- **新增/删除节点**：节点对象来自**固定池**（每槽一个 arena），槽由 semaphore 归还后整块 reset——**不是逐对象 GC**；
- **不变量**：应用补丁的帧，命中查询必须看到补丁后的树（R15），因此补丁应用在查询之前、绘制之前。

#### B.3 双槽与 semaphore 的用途（只保护"发布"，不承担回收）

- 双槽不是"每次换整棵树"，而是**补丁缓冲区**的双缓冲：worker 写 `back` 槽的补丁列表，场景线程从 `front` 取；
- `freeSlots(2)` + 每槽 `ready`：worker `Wait(freeSlots,0)` 拿空槽 → 写补丁 → `Release(ready)`；场景线程帧首 `Wait(ready,0)`
  有就取走补丁、`Release(freeSlots)`；取不到就本帧不应用（下一帧再取），**绝不阻塞渲染线程**；
- 补丁应用后场景线程调用 `Release(freeSlots)` 归还槽——旧槽里只有补丁数组，**没有对象生命周期问题**，不需要引用计数/epoch/RCU；
- 明确禁止：`atomic<shared_ptr>`、逐对象延迟回收、GC。

#### B.4 调度与预算

- worker 1–2 个；每帧允许开工的任务数用信号量计数（例如每帧最多 2 个补丁任务），单任务切片 ≤1ms；
- 若本帧同步操作数超过 `kSyncOpBudget`，把剩余批次**合并成一个补丁任务**投给 worker，而不是退化全量；
- **动画/布局改几何的帧永远走同步增量**：异步补丁只用于"结构大改/批量搬迁/视口变化"，避免命中落后；
- 异步补丁未及时应用时，查询照旧用当前（旧的、但自洽的）树，并记录 `asyncPending`，不影响正确性，只影响"新旧"。

#### B.5 验收

- 1 万控件批量移动：同步预算内直接完成；超预算时生成 ≤ 脏节点数的补丁，**应用耗时 O(脏节点)**（给 `patchedNodes/totalNodes` 比例，应远小于 1）；
- 不出现"某次异步 = 全量替换"的日志；只有结构/配置/视口变化才出现 `fullRebuild=1`；
- 随机 1 万点查询与暴力遍历 100% 一致；
- 补丁陈旧丢弃计数 `stalePatches` 可观测，且不影响最终一致性（下一帧重算）。

"""
t = t[:start] + new + t[end:]
open(p, 'w', encoding='utf-8', newline='\n').write(t)
print('stage B rewritten: async + incremental patches')