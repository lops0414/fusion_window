# 四叉树命中索引：现状与并行化 TODO

## 1. 现状（`include/ui/core/scene_graph.hpp` `QuadtreeHitIndex`）

- **结构**：Morton 键四叉树，`config_.maxDepth` 封顶，节点带 `subtreeCount/subtreeMaxZ` 做空间+Z 剪枝；
  `QueryTopHit` 从根沿点所在 child 下降，命中候选按 z 从高到低，`UIComponent::HitTest` 做精确判定（含逆变换）。
- **单线程**：`Rebuild/Insert/Upsert` 全部在**场景线程**（`UiHost` 帧内）执行，没有 worker、没有异步。
- **构建时机**（不是每帧）：
  1. 结构/尺寸脏 → `Arrange()` 内 `RebuildHitIndex()`（全量）；
  2. 仅位置/尺寸变化 → `pendingHitIndexUpdates_` + `FlushHitIndexUpdates()` → `Upsert()`（**增量**，单控件 O(depth)）；
  3. `geometryEpoch` 变化（动画改了几何）→ 帧首 `Arrange()` 之后、绘制之前重建一次（R15，单帧最多 1 次）；
  4. 视口超出 `rootBounds_` → 重建。
- **实测**：静止帧 `rebuilds=0`；几何变化帧 `rebuilds=1`；9d2 `peakMs=0.421/0.646`、`over=0`。
- **查询复杂度**：O(depth) 节点下降 + 候选数 × `HitTest`；`GatherCandidates` 同路径。

## 2. 现在的瓶颈（何时会疼）

- 全量 `Rebuild` 是 **O(n log n) 插入 + vector 重建 + entries_ 哈希重建**，几十万控件或每次结构变化都全量才疼；
- 动画/布局每帧 `geometryEpoch` 变化时**只能全量重建一次**（现在是 1 次/帧，可接受，但目标是"只更新脏子树"）；
- 查询与构建同在场景线程：大场景下重建会占帧预算（当前 ≤0.1ms/200 控件，但 n 增大线性上升）。

## 3. TODO：增量 + 多线程异步（后期）

### 3.1 增量四叉树（先做，收益确定）
- 节点级 `dirty`：`Upsert/Remove` 只改路径上的 `subtreeCount/subtreeMaxZ/subtreeBounds`（已有基础），
  增加**子树重平衡**（节点 item 超阈值就分裂、低于阈值合并），避免"根节点堆积"；
- 批量帧：同帧多个 `Upsert` 合并成一次 `Flush`，按 Morton 排序后顺序插入，减少随机访问；
- 祖先 `subtreeBounds` 用"只扩不缩 + 定期压缩"策略，避免每次删除都全路径重算。

### 3.2 异步重建（多线程，semaphore 同步，不做 GC/RCU）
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
### 3.3 查询侧
- 多线程查询（命中测试在输入线程、hover 在渲染线程）可各自持有只读快照；
- `Pick`/`GatherCandidates` 保持无锁只读，禁止在查询路径上分配（预分配 scratch，线程局部）；
- 大场景可加 **BVH/网格** 替代四叉树的均匀分布退化场景（先量化，再换）。

### 3.4 验收口径（未来做时）
- 10 万控件：静止帧 `rebuilds=0`、增量移动 1 万控件 ≤1ms、异步重建不阻塞帧（帧尾回收）；
- 动画 64 目标：`rebuilds=1/帧`、`peakMs/over` 不退化；
- 命中正确性：随机 1 万点对比"暴力遍历"结果 100% 一致；
- 并发：构建/查询/回收三线程压测无崩溃、无 TSan 报告（若可用）。