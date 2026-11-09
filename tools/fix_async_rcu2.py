p = r'D:\contribute\fusion_window\docs\HIT_TEST_QUADTREE.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

# 1) 修正 §6 不变量 5（原文与"补丁原地写回"冲突）
old5 = "5. 构建/更新只在**场景线程**帧内进行；查询可在输入线程/渲染线程读同一结构（目前单线程串行，见 §9）；"
new5 = "5. **单写者、多读者**：只有场景线程发布新快照（写）；查询只能读**已发布的只读快照**，绝不读正在构建的树。\n   当前实现是单线程串行（查询与发布在同一线程），§9 的并行化以"原子换根 + 只读快照"为前提，**不是**对同一棵树原地打补丁；"
assert t.count(old5) == 1
t = t.replace(old5, new5)

# 2) 重写阶段 B：持久化路径复制 + 原子换根
start = t.index('### 阶段 B')
end = t.index('### 阶段 C')
newB = """### 阶段 B：读写并行 = **路径复制 + 原子换根**（semaphore 管快照，不做 GC/RCU）

> 修正上一版的模型错误：**"按 `nodeIndex` 原地写回补丁"天然要求查询与写回串行**，那不是读写并行。
> 要做到"读者读的同时写者在改"，树必须是**不可变节点 + 路径复制**，发布只做**一次原子换根**。

#### B.1 数据模型（不可变节点）

- `Node` 构建后**不再修改**（items/children/subtree* 都是常量）；更新 = 从根到脏叶**复制路径上的节点**，
  未触及的子树**共享**（指针复用），成本 O(depth × 脏路径数)，与原地写回同阶；
- 每个节点带 `nodeGen`（所属发布代际）；读者拿到的快照内部自洽（见 B.3）；
- 更新分两档（与"是否异步"解耦）：
  - **小改动**（单条/少量 Upsert、动画帧）：**同步**路径复制 + 换根，当帧生效（R15 不允许落后一帧）；
  - **大改动**（批量搬迁、增删、结构/视口变化）：worker **异步**做路径复制，产出新根，帧界换根；
    整树重建只保留给"rootBounds 不再包含视口 / 配置需重算 / 增删比例过大"。

#### B.2 发布：原子换根（唯一写点）

```cpp
struct Snapshot { const Node* root; D2D1_RECT_F rootBounds; Config config; uint64_t gen; Arena* arena; };
std::atomic<const Snapshot*> published_;   // 只存指针；release 发布、acquire 读取
```

- 场景线程：`newRoot = PathCopyPath(oldRoot, dirtyPaths...)` → 构造 `Snapshot`（指向新根 + 所属 arena）→
  `published_.store(newSnapshot, release)`；**这是唯一的原子写**；
- 读取端：`const Snapshot* s = published_.load(acquire);` 之后 `s->root` 与整棵子树**不可变**，
  查询期间不受写者影响——读写真并行成立；
- 每个快照的 `gen` 单调递增，读者可回报 `lastSeenGen` 用于诊断"命中用了哪一代"。

#### B.3 内存：固定 arena 环 + semaphore，不做逐对象回收

- **K 个 arena**（K=4），`freeArenas(K)` 计数信号量保护归属：写者 `Wait(freeArenas,0)` 拿一个 arena 建新节点；
  读者用完后 `Release(freeArenas)`；
- 读者取快照：`AcquireSnapshotForRead()` 取 tokens（按快照归属 arena 计数），查询结束归还；
- **arena 不逐对象释放、不 reset 正在被引用的块**：背包式单调追加，`arenaBytes` 计入诊断；
- 只有当 **K 个 token 全部被写者拿走**（说明没有读者）时才允许**整块 compaction**：深拷贝当前根到新 arena、重置旧 arena
  ——这是一次微停顿（µs 级），不是 GC；若拿不到 token 就跳过本帧的 compaction，不影响正确性；
- 这样既没有 `atomic<shared_ptr>`、没有引用计数、没有 epoch/RCU 延迟回收，也没有"补丁原地写"的读写竞争。

#### B.4 收尾

- 快照 `Snapshot` 对象本身来自固定池（K 个），随 arena 一起复用；
- 窗口关闭/场景清空：`Quiesce()` 拿满 K 个 token（此时无读者）→ 释放全部 arena → 重建空根；
- 若某帧 `freeArenas` 拿不到（读者长期持有），写者**跳过异步发布**（记录 `asyncSkipped`），当帧继续用旧快照。

#### B.5 验收（真读写并行）

- 8 个读线程持续 `QueryTopHit` + 1 个写线程每帧路径复制换根：无崩溃、无 TSan 报告、查询结果始终自洽；
- 路径复制成本：`copiedNodes / totalNodes` 应 ≈ O(depth×脏路径)/n，远小于 1；
- `gen` 单调、`arenaBytes` 有上限告警、`compactions` 计数可见；
- 随机 1 万点查询与暴力遍历 100% 一致（含旋转/缩放控件）。

"""
t = t[:start] + newB + t[end:]
open(p, 'w', encoding='utf-8', newline='\n').write(t)
print('stage B rewritten: immutable nodes + atomic root swap + arena ring')