# 四叉树命中索引（QuadtreeHitIndex）—— 架构、重建时机、瓶颈与演进

> 代码：`include/ui/core/scene_graph.hpp`（`QuadtreeHitIndex`）+ `include/ui/core/host.hpp`（重建时机/计数）。
> 相关规则：R1（每帧 <3ms）、R4（属性无锁）、R15（命中必须跟动画后几何同帧）。
> 本文取代早先的 `HIT_INDEX_PERF.md`，作为唯一说明。

## 1. 职责与边界

- 给鼠标/触摸/命中查询提供"这个点最上层是谁"的快速答案，避免每次 O(n) 遍历所有控件。
- 只做**粗筛**（AABB + 空间划分 + Z 剪枝）；精确判定交给 `UIComponent::HitTest(factory, point)`（含逆变换）。
- 索引是**纯读结构**，由场景线程在帧内构建/更新；与属性系统（`Property`/`WidgetCell`）解耦，不参与渲染。

## 2. 数据结构

```cpp
struct Entry {              // 快照条目（只追加，从不改写）
    UIComponent* component;
    D2D1_RECT_F bounds;     // = component->VisualBounds()（R15：变换后 AABB，非本地 bounds）
    int zIndex;
};
struct Node {               // 不可变快照节点；children/itemBegin 指向同一槽位数组的下标
    D2D1_RECT_F bounds;          // 节点覆盖范围
    D2D1_RECT_F subtreeBounds;   // 子树内所有条目 AABB 并集（快照构建时精确重算）
    std::array<int,4> children;  // 象限子节点下标（-1 = 无）
    int itemBegin, itemCount;    // 指向 entries 数组里本节点的条目段（z 降序）
    int depth, subtreeCount, subtreeMaxZ;
    int subtreeNodes, subtreeEntries;  // 路径复制 copiedNodes/totalNodes 诊断
};
struct Config { int maxItems = 8; int maxDepth = 6; float minCellExtent = 24.0f; };
```

快照本身是 `HitSnapshot { const Node* nodes; const Entry* entries; int root; int nodeCount; int entryCount;
rootBounds; Config config; uint64_t gen; memory_resource* arena; int slot; }`；节点/条目/快照对象都追加在
K=4 个固定槽位的 `std::pmr::monotonic_buffer_resource` 上（每槽 4MB，上游 `null_memory_resource`）。

**自动配置**（每次 `Rebuild` 重算）：
- `minCellExtent` = 所有控件最小边长的下界（夹在 18..max(width,height)）；
- `maxItems` ≈ `sqrt(n)` 夹在 [4,16]；
- `maxDepth` 由"面积目标"和"数量容量"两种估算取较大再夹到 [2,10]。

**空间划分**：`ChildSlotForBounds` 只在条目 AABB **完全落入**某个子象限时才下放，跨中线就留在当前节点；读路径按几何包含关系下探（见 §4、§12），不再依赖 morton 量化。

## 3. 构建（`Rebuild`）

```
Rebuild(components, viewport):
  Clear()
  active = { c | Visible && Enabled && ZIndex>0 && bounds 有效 }
  rootBounds_ = 视口 ∪ 所有控件 bounds，再向四周扩 padding = max(96, 35%*extent)
  config_ = ComputeConfig(active, rootBounds_)
  nodes_ = [root]
  for c in active: Insert(c, MakeEntry(c))
```

`Insert`：从根开始，若条目能完全落入某子象限且未到 `maxDepth` → 下沉；节点 `items.size() >= maxItems` 时 `EnsureChildren` + `Redistribute`（把可下放的条目分发到子节点）；`items` 按 z **降序**插入（`InsertItemSorted`），同时沿路径累加 `subtreeCount/subtreeMaxZ/subtreeBounds`。

**特点**：一次全量构建 O(n log n) 级别；节点数 ≈ `2n` 量级（`nodes_.reserve(n*2)`）；构建完 `rootBounds_` 保证包含当前视口，后续 `ContainsBounds(viewport)` 可用于判断"要不要重建"。

## 4. 查询

- `QueryTopHit(point)`：从根按几何包含关系 DFS（点落在分界线上时多个子节点都要看），每层跳过 `subtreeCount<=0`、`subtreeMaxZ<=bestZ`、点不在 `subtreeBounds`/`bounds` 的节点；节点的 `items` 按 z 降序，遇到 `zIndex<=bestZ` 提前 break；候选先判 AABB，再 `component->HitTest` 精确判定。
- `GatherCandidates(point, out)`：同一路径收集所有 AABB 命中的候选（给需要"多候选/穿透"的场景）。
- 精确性：`HitTest` 基类对带 `translate/scale/rotate` 的控件做**解析逆变换**再判本地 bounds；子类 override（menu/combo 等）必须同样用本地坐标（R15-1 正在统一）。

## 5. 重建时机（重点）

| 触发 | 代码位置 | 粒度 | 说明 |
| --- | --- | --- | --- |
| 结构增删 / 布局尺寸脏 | `Arrange()` 内 `RebuildHitIndex()`（`host.hpp:2510`） | **全量** | 控件集合或尺寸变化，索引范围/配置都可能变 |
| 仅位置/尺寸变化（挪动） | `pendingHitIndexUpdates_` + `FlushHitIndexUpdates()` → `Upsert()` | **增量（单条）** | 不重建树：移除旧条目 + 重新插入，O(depth) |
| **动画/布局改了几何** | `geometryEpoch` 变化 → 帧首 `Arrange()` 后、绘制前（`host.hpp:1758`） | **全量，单帧最多 1 次** | R15：渲染用哪帧几何，命中就用哪帧；`hitIndexRebuiltThisFrame_` 防同帧重复 |
| 视口变化且超出 `rootBounds_` | `UpdateViewport`（`host.hpp:1672`） | 全量 | 树的空间范围不再覆盖视口 |
| 诊断浮层视口变化 | `SyncViewport` | 全量（按需） | 浮层也是可命中组件 |
| Z 序变化 | `zOrderDirty_` → 重建/重插 | 全量/重排 | `items` 按 z 排序，z 变了必须重排 |
| 老宿主兜底路径 | `host.hpp:752`（`hooks.buildHost` 且本帧未重建） | 全量 | 兼容路径，防止补间停在原地 |

**不是每帧重建**：静止帧 `rebuilds=0`；几何变化帧 `rebuilds=1`（9d2 探针实测）；`HitIndexRebuilds()` 暴露计数供验收。

## 6. 不变量与约束

1. 只有 `Visible && Enabled && ZIndex>0` 的控件进索引（`IsHittable`）；
2. `rootBounds_` 必须包含视口（否则 `ContainsBounds` 失败 → 触发重建）；
3. 条目 bounds 用 **`VisualBounds()`（变换后 AABB）**，不是本地 bounds——否则移出静态区域的动画控件查不到；
4. 插入时的 z 排序与查询的 `bestZ` 剪枝必须一致，否则会漏掉上层控件；
5. **单写者、多读者**：只有场景线程发布新快照（写）；查询只能读**已发布的只读快照**，绝不读正在构建的树。
   当前实现是单线程串行（查询与发布在同一线程）；§9 的并行化以「原子换根 + 只读快照」为前提，**不是**对同一棵树原地打补丁；
6. 帧内"Arrange 已重建"时，几何 epoch 分支只记账不重建（实测从 2 次/帧降到 1 次）。

## 7. 性能现状（实测）

- 9d2：`peakMs=0.421 / 0.646`（Release/Debug，32 track，含 Pump），`over=0`；
- 命中索引重建：200 控件量级 ≤0.10ms；几何动画帧 `rebuilds=1`、静止 `0`；
- 查询：O(depth) 节点下降 + 候选数 × `HitTest`；典型场景个位数候选。

## 8. 瓶颈与痛点

1. **全量重建 O(n log n)**：结构/视口/几何帧都可能全量；几十万控件时线性上升。
2. **`maxItems=8` 的根堆积**：大量控件跨中线（尤其全宽 band/背景）时无法下放，根节点 `items` 变长，查询退化为线性扫描。
3. **z 排序插入 O(k)**：同节点条目多时每次插入都要线性找位置；批量更新更糟。
4. **`entries_` 哈希 + 节点 vector 重建**：全量时分配/拷贝明显。
5. **单线程**：构建与查询同线程，大场景重建吃帧预算；无并行、无异步。
6. **AABB 精度**：旋转/缩放后 AABB 只大不小，粗筛可能多进候选（精确判定仍正确）。
7. **增量只覆盖"单条移动"**：批量移动（布局动画推动兄弟）走的是几何 epoch 全量，而不是批量增量。
8. **子类 `HitTest` 不统一**：menu/combo/scroll_bar 等仍有用 `PointInRect(bounds_)` 的，R15-1 未闭环。

## 9. 演进路线

### 阶段 A：真增量（收益确定，先做）
- 节点级 `dirty` + 路径更新；`Upsert` 批量合并，按 Morton 排序顺序插入；
- 节点**分裂/合并**：`items > maxItems` 分裂、子树空则回收（固定池，不做 GC）；
- `subtreeBounds` 只扩不缩 + 定期压缩，避免每次删除全路径重算；
- 批量移动走"多 Upsert + 一次 Flush"，不再触发全量。

### 阶段 B：读写并行 = **路径复制 + 原子换根**（semaphore 管快照，不做 GC/RCU）

> 修正上一版的模型错误：**「按 nodeIndex 原地写回补丁」天然要求查询与写回串行**，那不是读写并行。
> 要做到「读者读的同时写者在改」，树必须是**不可变节点 + 路径复制**，发布只做**一次原子换根**。

#### B.1 数据模型（不可变节点）

- `Node` 构建后**不再修改**（items/children/subtree* 都是常量）；更新 = 从根到脏叶**复制路径上的节点**，
  未触及的子树**共享**（指针复用），成本 O(depth × 脏路径数)，与原地写回同阶；
- 每个节点带 `nodeGen`（所属发布代际）；读者拿到的快照内部自洽（见 B.3）；
- **进度**：`hit/1` 已交付「固定快照槽 + 原子换根 + 读端 pin」的 MVP，`Publish()` 仍是整树
  深拷贝；`hit/2` 已把深拷贝替换为路径复制（不可变节点 + 只复制脏路径 + 未触及子树共享，
  `copiedNodes/totalNodes` 计入 `HitIndexStats()`）；`hit/4` 已加 1 个 worker（jthread +
  counting_semaphore）：动画/布局几何帧仍**同步**路径复制当帧换根（R15），结构大改/批量移动
  （>512 控件或 >256 条脏）投递异步构建，worker 在自己私有的 pmr 槽构建后整段拷入主索引空闲
  槽并按 gen CAS 发布（被同步发布抢先则丢弃重试），`FUSION_HITINDEX_SYNC=1` 可强制全同步；
- 更新分两档（与「是否异步」解耦）：
  - **小改动**（单条/少量 Upsert、动画帧）：**同步**路径复制 + 换根，当帧生效（R15 不允许落后一帧）；
  - **大改动**（批量搬迁、增删、结构/视口变化）：worker **异步**做路径复制，产出新根，帧界换根；
    整树重建只保留给「rootBounds 不再包含视口 / 配置需重算 / 增删比例过大」。

#### B.2 发布：原子换根（唯一写点）

```cpp
struct Snapshot { const Node* root; D2D1_RECT_F rootBounds; Config config; uint64_t gen; Arena* arena; };
std::atomic<const Snapshot*> published_;   // 只存指针；release 发布、acquire 读取
```

- 场景线程：`newRoot = PathCopy(oldRoot, dirtyPaths...)` → 构造 `Snapshot`（指向新根 + 所属 arena）→
  `published_.store(newSnapshot, release)`；**这是唯一的原子写**；
- 读取端：`const Snapshot* s = published_.load(acquire);` 之后 `s->root` 与整棵子树**不可变**，
  查询期间不受写者影响——读写真并行成立；
- 每个快照的 `gen` 单调递增，读者可回报 `lastSeenGen` 用于诊断「命中用了哪一代」。

#### B.3 内存：固定 arena 环 + semaphore，不做逐对象回收

> **实现约束（用户拍板）**：不要自研 arena/内存池，统一用 **`std::pmr`**：
> 每个快照槽 = 一个 `std::pmr::monotonic_buffer_resource`（绑定固定大小缓冲，耗尽即失败，不向系统无限要内存），
> 节点/条目容器用 `std::pmr::vector` / `std::pmr::unordered_map` 并传入该 resource；
> compaction = `resource->release()` 后重建；K 个 resource 由 `freeArenas(K)` 管归属。
> 下文出现的 "arena" 一律指 **pmr resource**，不是自研分配器。

- **K 个 arena**（K=4），`freeArenas(K)` 计数信号量保护归属：写者 `Wait(freeArenas,0)` 拿一个 arena 建新节点；
  读者用完后 `Release(freeArenas)`；
- 读者取快照：`AcquireSnapshotForRead()` 取 tokens（按快照归属 arena 计数），查询结束归还；
- **arena 不逐对象释放、不 reset 正在被引用的块**：背包式单调追加，`arenaBytes` 计入诊断；
- 只有当 **K 个 token 全部被写者拿走**（说明没有读者）时才允许**整块 compaction**：深拷贝当前根到新 arena、重置旧 arena
  ——这是一次微停顿（µs 级），不是 GC；若拿不到 token 就跳过本帧的 compaction，不影响正确性；
- 这样既没有 `atomic<shared_ptr>`、没有引用计数、没有 epoch/RCU 延迟回收，也没有「补丁原地写」的读写竞争。

#### B.4 收尾

- 快照 `Snapshot` 对象本身来自固定池（K 个），随 arena 一起复用；
- 窗口关闭/场景清空：`Quiesce()` 拿满 K 个 token（此时无读者）→ 释放全部 arena → 重建空根；
- 若某帧 `freeArenas` 拿不到（读者长期持有），写者**跳过异步发布**（记录 `asyncSkipped`），当帧继续用旧快照。

#### B.5 验收（真读写并行）

- 8 个读线程持续 `QueryTopHit` + 1 个写线程每帧路径复制换根：无崩溃、无 TSan 报告、查询结果始终自洽；
- 路径复制成本：`copiedNodes / totalNodes` 应 ≈ O(depth×脏路径)/n，远小于 1；
- `gen` 单调、`arenaBytes` 有上限告警、`compactions` 计数可见；
- 随机 1 万点查询与暴力遍历 100% 一致（含旋转/缩放控件）。

### 阶段 C：并行查询与退化场景
- 查询端只读快照、零分配（线程局部 scratch）；
- 均匀分布退化场景再评估网格/BVH（先量化再换，不提前优化）。

### 阶段 D：可观测性
- 计数：`hitIndexRebuilds_`、`upserts`、`flushBatches`、`nodeSplits`、`nodeMerges`、`asyncSkips`、`queryCandidates`；
- 超预算自报：`ids` 里区分"重建/查询/精确 HitTest"三段耗时。

## 10. 验收口径

- 静止帧 `rebuilds=0`；动画/布局帧 `rebuilds=1`；不出现"每帧 2 次"；
- 10 万控件：增量移动 1 万控件 ≤1ms；异步重建不阻塞帧；
- 随机 1 万点查询结果与"暴力遍历 + 同样 HitTest"**100% 一致**（含旋转/缩放控件）；
- 64 目标动画：`peakMs/over=0` 不退化；
- R15：动画 50% 时点当前位置命中、点旧位置不中（已由 `r15.hitprobe` 探针覆盖）。

## 11. 常见坑

1. 用本地 `bounds_` 而不是 `VisualBounds()` 入索引 → 动画控件点不到（R15 事故）；
2. 几何变化帧不失效索引 → 命中落后一帧；
3. 同帧重复重建（Arrange 一次 + epoch 一次）→ 白烧 0.1ms，用 `hitIndexRebuiltThisFrame_` 去重；
4. 子类 `HitTest` 不做逆变换 → 旋转后命中偏；
5. `subtreeMaxZ` 更新不随删除下降 → 剪枝失效（当前只扩不缩，需定期压缩）；
6. `items` 的 z 排序与 `bestZ` 剪枝不一致 → 漏命中。

## 12. 病例：旧版 morton 分界线漏命中（hit/2 修复）

- **症状**：旧实现（`v2(hit/1)` 之前的单树版）用 `MortonKey(point)` + `ChildSlotForMorton`
  只下降一个象限。随机点与「暴力遍历 + 同一个 `HitTest`」对拍时，500/2000/10000 控件分别有
  130/353/44 个点命中结果不一致（本仓库 `ui_hitindex_concurrency_test` 的 `old_mismatch`），
  表现是"点在控件内，索引却返回 nullptr（或返回更低 z 的控件）"。
- **根因**：morton 量化用 `scale = 2^mortonDepth - 1` 再把归一化坐标四舍五入到格子，而
  `ChildBounds` 是按二分中点对半切；两者格宽不等，点靠近象限分界线时会被舍入到**另一侧**
  的子节点。单路径下降不会回看兄弟节点，被舍入到错误一侧就直接 break → 该子树里的条目
  永远查不到。控件 AABB 恰好压在中线左侧时也会中招。
- **新实现如何避免**：读路径不再用 morton 选子节点，改为按几何包含关系 DFS：只有
  `PointInRect(child.bounds, point)` 且 `RectContains(child.subtreeBounds, point)` 的子节点
  才入栈；点精确落在分界线上时两个（或四个）子节点都包含该点，全部入栈。常规点仍是
  O(depth) 单路径；得分界点由访问上限兜底（超过 2048 个节点直接全树扫描，保证不漏）。
  修复后同一份 1 万点对拍 `new_mismatch=0`（`hit/2` 验收）。