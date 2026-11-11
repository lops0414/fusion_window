# 动态增删（Container::Remove / Clear）+ 无限循环生命周期

v2 api/2 新增的两项能力：`iterations=kForever` 真无限循环、运行时 `Add/Remove/Clear`。
验收 target：`ui_lifecycle_test`（真实窗口、真实帧边界、真实动画）。

## 1. 无限循环 iterations

| iterations | 语义 | 实现 |
|---|---|---|
| `>0` 整数且 `<=16` | 有限轮次 | 构建期展开，`Alternate*` 按奇偶翻转 |
| `<0`（`kForever`） | **真无限** | `IUIAnimationStoryboard::RepeatBetweenKeyframes(kf0,kf1,-1)` |
| `0` / 非整数 / `>16` / 无限+`duration<=0` | 显式 `Rejected` | `RejectedCount()` + 一次终态事件，不静默 |

- `finished` 在无限循环下**永不**置真；`progress` 归一化为**当前轮** 0..1；
  `Animation::iterationsCompleted()` 每轮递增（`Property<uint64_t>`）。
- 无限循环的原子操作：
  - `finish()`：停在**当前轮**终值（写回该轮末关键帧值），`progress=1`，
    `Completed{byUser=1}`；
  - `cancel()`：冻结在调用前最后一次提交值，`Cancelled{byUser=1}`；
  - `reverse()`：退出循环，从当前值沿当前轮原路回到本轮起点（时长 = 已播放时长），
    结束后 `Completed`；
  - `DetachOwner`（控件删除/析构）：冻结 track、`callbacks=0`、`ActiveCount` 归零，
    不派发终态回调。
- fallback：原生 repeat 不可用时按周期边界 `Schedule(边界)` 重建（`LoopRebuilds()` 计数）；
  `FUSION_ANIM_LOOP_MODE=rebuild` 可强制走该路径做对照。实测 rebuild 路径 10s：
  602 帧、4 次回绕、worstStepRatio=1.000、peak 0.807ms（与本机 native repeat 一致）。
- 线程契约与其它动画一致：`animate/cancel/finish/reverse/OnFinish` 任意线程（原子置位），
  值写回/采样在场景线程帧首 `Pump()`。

验收（`ui_lifecycle_test`，60s）：`finished=false` 恒成立；相邻帧值差 ≤ 本帧时间线推进量
× 1.5（按 progress 增量而不是墙钟，卡顿帧不算跳变）；`iterationsCompleted` 与 progress
回绕同步单调递增。

## 2. 动态 Add / Remove / Clear

```cpp
ui::Container& root = app.Root();
ui::Container& row = ...;                       // 子容器只能在 Run() 之前建
ui::Button&  b = row.Add<ui::Button>({ .text = L"hi" });   // Run 前/后都可以
bool removed  = row.Remove(b);                  // true = 本次真的移除
bool removed2 = row.Remove(b);                  // false（重复删除 / 不存在 → 合并去重）
bool removed3 = app.Remove(b);                  // 按 facade 或 UIComponent 删（不限直接父级）
root.Clear();                                   // 递归删全部子项（含子容器），根保留
```

### 2.1 语义（R4：结构变更投递到帧边界合并）

1. **调用即生效**：子项立刻 `visible=false`、脱离父容器的布局序列、动画 owner 立刻
   `DetachOwner`；同一帧后续 `Pick` 不再命中它（`HitTest` 先看 `visible_`）。
2. **销毁投递到帧边界**：`App::ApplyStructureChanges` 在 `userOnFrame` 之后、
   `CommitFrame/Pump/Arrange` 之前合并执行（一帧只处理一次，不逐个重建）。
3. **R9 顺序**：`visible=false` → detach layer visual（`LayerHost::MoveComponent(..,0)`）→
   释放组件（`RemoveSceneComponent`：摘帧调度/拖拽/悬停/焦点/捕获 → 从增量命中队列摘除 →
   `unique_ptr` 释放）→ 场景图/布局/命中索引同帧标脏。
4. **命中索引同帧更新**：结构变更让 `hitIndexDirty_`，本帧 `Arrange` 后重建（不是复用上一帧）；
   删除 1000 控件时每帧重建 ≤ 1 次（`HitIndexRebuilds()` 观测）。
5. **hover / focus / capture**：删除正在 hover/focus/capture 的控件安全——帧边界清
   `hovered_/focused_/captured_`，focus 变化回调收到 `nullptr`，之后键盘输入不再解引用；
   正在拖拽的控件先补 `OnDragEnd{cancelled=true,captureLost=true}`。
6. **动画中的目标**：`Remove` 当帧冻结该 owner 的 track（墓碑），`ActiveCount()` 归零、
   `OnFinish` **0 次**（Detached 不是用户终态）。
7. **observable**：`Remove` 返回 `bool`（是否真的移除）；`Container::ChildCount()` 立刻反映；
   `App::SceneWidgetCount()` 在帧边界后反映；facade 句柄在帧边界后失效
   （`Component() == nullptr`，**不要再用**）。
8. **可重入地址复用**：删掉的控件地址会被新控件复用；`App::AddWidget` 会
   `AnimationRuntime::ReviveOwner(component)` 清掉旧墓碑，否则新控件的动画会被误判 Detached。

### 2.2 线程契约矩阵（R4）

| 操作 | 允许线程 | 同步 | 最坏阻塞 |
|---|---|---|---|
| `Container::Add<T>`（Run 后） | App 帧回调线程（render/输入线程） | 无锁（单线程队列） | 一次 `make_unique` |
| `Container::Remove` / `Clear` | App 帧回调线程 | 无锁（单线程队列） | 一次 `vector erase` |
| `App::Remove` / `App::Clear` | App 帧回调线程 | 无锁 | 一次递归查找 |
| 属性读写（任意控件） | 任意线程 | 原子/既有 Property 路径 | 一次赋值 |

`Remove/Clear/Add` 在非帧回调线程调用会 `aver::verify` 失败（消息里给出正确做法：
先 `ui::Post` 到该线程）。Run() 之前的 Add/Remove 直接同步生效（没有宿主）。

### 2.3 验收（`ui_lifecycle_test`）

真实窗口 + 可视化：顶部 HUD（`iterationsCompleted/finished/value/live/removed/activeTracks/over/frame`）、
无限循环进度条、25 行 × 40 列彩色方块网格（运行时 Add 1000，删除前先 opacity 淡出）、
底部 PASS/FAIL。断言与可视化在同一进程/同一帧回调里。

```
运行中（1000 方块满格）: artifacts/lifecycle/running.png
删除后（grid=0、底部 PASS）: artifacts/lifecycle/after.png
```

- 无限循环 60s：`finished=false`、值连续、`iterationsCompleted` 递增；
- Add 1000（每帧 100，运行时）→ 每帧 Remove 10（先 0.15s fade 再销毁）→ 0：
  `ChildCount=0`、`SceneWidgetCount=0`、宿主组件数回基线、命中每帧重建 ≤1；
- 删除 hover/capture/focus 控件不崩；删除后键盘输入安全；动画 owner `ActiveCount=0`、
  `callbacks=0`；
- CRT 堆块差（预热后的稳态周期）：**0 blocks**（字节差为 D2D command-list 池高水位，非泄漏）；
- 关窗：`WM_CLOSE` → Run 返回 → `closeMs < 2000`（实测 Debug ~19ms / Release ~16ms）。

### 2.4 实测（2026-11-11，`artifacts/selftest/lifecycle_accept_{debug,release}.txt`）

| 项 | Debug | Release |
|---|---|---|
| 无限循环帧数 / 60s | 3455 | 3471 |
| 轮次回绕 / iterationsCompleted | 29 / 29 | 29 / 29 |
| worstStepRatio（≤1.5） | 1.000 | 1.000 |
| loopPeakMs（<3.0） | 0.952 | 0.599 |
| Add 1000 → Remove 10/帧 | 100 帧，rebuild ≤1/帧，rebuildSum 97 | 95 |
| Remove 当帧不可命中 | 1000/1000 | 1000/1000 |
| 删除 hover/capture/focus | 1/1/1 | 1/1/1 |
| 动画 owner 删除 ActiveCount / callbacks | 0 / 0 | 0 / 0 |
| CRT 堆块差（稳态周期） | 0 blocks | 跳过（Release 无接口） |
| 关窗 closeMs | 18.8ms | 16.1ms |
| 进程退出码 | 0 | 0 |

截图（`artifacts/lifecycle/`，不进 git）：`running.png`（1000 方块满格 + HUD 实时值）、
`after.png`（删除完成 + 底部 PASS）。