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
struct Entry {              // 每个可命中控件一条
    D2D1_RECT_F bounds;     // = component->VisualBounds()（R15：变换后 AABB，非本地 bounds）
    int zIndex;
    int nodeIndex;          // 所属叶/节点
    bool active;            // Visible && Enabled && ZIndex>0
};
struct Node {
    D2D1_RECT_F bounds;          // 节点覆盖范围
    D2D1_RECT_F subtreeBounds;   // 子树内所有条目 AABB 并集（"只扩不缩"）
    std::array<int,4> children;  // 象限子节点（-1 = 无）
    std::vector<UIComponent*> items;  // 按 z 降序
    int parent, depth;
    int subtreeMaxZ;             // 子树最大 z（剪枝用）
    int subtreeCount;            // 子树条目数（剪枝用）
    uint64_t mortonPrefix;
};
struct Config { int maxItems = 8; int maxDepth = 6; float minCellExtent = 24.0f; };
```

**自动配置**（每次 `Rebuild` 重算）：
- `minCellExtent` = 所有控件最小边长的下界（夹在 18..max(width,height)）；
- `maxItems` ≈ `sqrt(n)` 夹在 [4,16]；
- `maxDepth` 由"面积目标"和"数量容量"两种估算取较大再夹到 [2,10]，`mortonDepth_` 同步。

**Morton 键**：把点归一化到 `rootBounds_`，按 `mortonDepth_` 量化，`Part1By1` 交织 x/y；`ChildSlotForMorton` 取对应 2bit 决定下降哪一象限。插入则用 `ChildSlotForBounds`（条目完全落在某象限才下放，跨中线就留在当前节点）。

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

- `QueryTopHit(point)`：根 → 逐层只走"点所在象限"；每层跳过 `subtreeCount<=0`、`subtreeMaxZ<=bestZ`、点不在 `subtreeBounds` 的节点；节点的 `items` 按 z 降序，遇到 `zIndex<=bestZ` 提前 break；候选先判 AABB，再 `component->HitTest` 精确判定。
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
5. 构建/更新只在**场景线程**帧内进行；查询可在输入线程/渲染线程读同一结构（目前单线程串行，见 §9）；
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

### 阶段 B：异步 **与** 增量组合（semaphore 同步，不做 GC/RCU）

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