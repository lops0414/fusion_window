# 动画 API 代码评审（`6f5c243` → `a1e4f88`）

> 范围：`animation.hpp`、`detail/animation_backend.hpp`、`animation_test.cpp`、`host.hpp` 与 trace/perf。
> 结论：**打回（P0-A/B 未闭环）**。已通过：P0-1 动作帧冻结、P0-4 多轮总时长/接缝/kForever、Detached 基本
> 不发回调、唤醒令牌的安全侧（不悬垂）。未通过：`Unbind` 无界等待、墓碑一次性窗口、`Bind` 代际/令牌发布顺序、
> 回调终态丢失。R1 的 `anim_perf.log` 口径成立但样本/字段不足；R15 a-e 探针未做。

## 0. 红线核对

| # | 红线 | 判定 | 证据 |
|---|---|---|---|
| 1 | 真 UIAnimation：一动画一 storyboard、每帧只 Update+GetValue | **通过** | `BuildStoryboard` 一条；`Pump` 每帧一次 `UpdateAt`；无 `std::this_thread`/手算插值。 |
| 2 | 写回只经 `Property`、帧首 commit 前 | **通过** | `PropertyAccess::Writer` + `PumpAnimations` 在 facade `CommitFrame` 前。 |
| 3 | 帧尾派发、先摘表、finished 恰好一次 | **通过（基础路径）** | `EndDraw` 后 `DispatchFrameEnd`；`Pump` 先 reap；`FinishTrack` 守卫；Detached 不排队。 |
| 4 | 生命周期：销毁自动 cancel、无悬垂 | **打回** | 唤醒令牌防住悬垂，但 `Unbind` 自旋、`Bind` 不换槽代际、墓碑一次性，见 §2/§3。 |
| 5 | R15 几何命中同帧 | **实现已上/探针缺** | `c359e9b` 有 epoch + 逆变换；R15 a-e 坐标探针仍待补。 |
| 6 | R1：`over=0`、数字可信 | **部分** | `anim_perf.log` 标准 1148×695@200%、32 track：`peakMs 0.650/0.866`、`over=0`；`intervalPeak 31.7` 未进 over；仅 12 帧、缺 wallPeak/pump 分布。 |
| 7 | reverse 时间反演、cancel 冻结 | **通过** | `reverse before=0.9003 first=0.9003`、`cancel before=0.2341 first=0.2341`（Release/Debug）。 |

## 1. P0-A/B 复核（`a1e4f88`）

1. **`Unbind` 等 in-flight —— 安全通过，liveness 不通过。** `ClearFrameRequest` 先 `bindGeneration=0`、清 fn/context，
   再 `while (inFlight != 0) yield()`；`RequestFrame` 先取令牌、in-flight++、复查令牌、调用、--，所以宿主不会在
   回调期间析构（不悬垂）。但这是**无上限自旋**：若 `~UiHost` 落在 UI 线程，消息泵停；即使渲染线程，worker 被抢占/
   回调慢也会把关窗拖过 2s（R0/R4 最坏阻塞栏不能写"无界"）。必须改成有限等待 + 延迟释放，或让宿主回调持有
   独立生命周期令牌（回调只碰令牌对象，不碰 `UiHost*`），析构不阻塞。
2. **墓碑清理与并发 `Submit` —— 仍有窗口（打回）。** `Pump` 开头把所有 `tombstones_` `exchange(nullptr)` 清空；
   此后 worker 的 `Submit` 看到无墓碑 → 入队；下一帧 `Pump` 照常 `StartRequest`，死 owner 的 setter 被调用。
   `Tombstoned()` 只在 `Submit` 时查一次，不是持久记录；测试的 `detach-check` 与 `concurrentHits=4` 都没覆盖
   "Pump 清空后再提交"。另：`AddTombstone` 按地址哈希覆盖 32 格，碰撞会丢 owner；`Pump` 冻结 track 只查
   `deadOwners`（本帧摘下的），不查实时 `Tombstoned(track.owner)`，Pump 期间新落的墓碑 track 仍会被 `StepTrack` 写。
   必须：owner 用 `{id,generation}` 持久墓碑（或组件内 `detached` 原子标志），在 `StartRequest` 与 `StepTrack`
   各校验一次；墓碑不能在消费后立即消失。
3. **`ready` 发布与派发顺序 —— 顺序对，完整性不通过。** 注册：CAS 占 `callbackCount` → 写 `callbacks[i]` →
   `ready[i] store(release)`；派发：`generation → count acquire → ready acquire → 复查 generation → fn`，不会
   "先 count 后 fn"，并发 4/4 注册也成立。但：① 占位后、`ready` 发布前若该帧已 `DispatchFrameEnd`，事件被消费，
   该回调永久丢失（本帧 `continue`）；② `RegisterFinishCallback` 不检查 `state>=2`，`RejectSlot`/瞬时完成的事件
   若在注册前已派发，用户永远收不到；③ 4 槽满静默、`OnFinish` 仍返回空 `Connection`。
   必须：注册时发现终态立即补发；占位未 ready 的事件保留到下一帧；槽满计数。
4. **`intervalPeakMs` 排除理由 —— 对 `over` 成立，对"32 track 通过"不成立。** `over` 是
   `BeginDraw..EndDraw` CPU，`intervalPeak` 含 `HybridWait/Present`，排除进 CPU 预算是对的；31.666ms≈2 帧
   间隔说明 perf 段确实掉了一帧，不能只写 `intervalNote=HybridWait` 就当无事。`anim_perf.log` 只有 12 帧、
   未给 `wallPeakMs`/Present 分解，且 `peakMs` 来自 `phases`（Pump 在 `BeginDraw` 之前，不含 32 track 的
   `Update+GetValue+写回`）。必须补：Pump 段单独计时（32/64/128 track 的 p50/p99）+ `wallPeakMs` + ≥120 帧。
5. **是否还有 P0 未闭环 —— 有。** `Bind` 不给槽 `generation++`（旧句柄在下一宿主变回"未 finished"，可 `cancel`
   新槽）；`Bind` 先启令牌、`SetFrameRequest` 后才发布 fn/context（worker 可调到旧/空回调）；`Submit` 只在
   Push 前查令牌，Push 后 Unbind/Bind 可留下跨宿主旧请求；`StartRequest` 不校验 `kMaxActiveTracks`
   （250 active + 16 queued → 266）；Detached 只 `finished=true`，不 `Abandon` storyboard，manager 仍跑到
   时长结束（`HasRunningAnimations` 继续出帧）。

## 2. 仍阻断清单

- **P0-A1** `Unbind` 无界 `yield`（阻塞关窗/消息泵）。
- **P0-A2** `Bind` 不换槽代际 + 令牌先于 fn/context 发布 + `Submit` Push 后不复查令牌。
- **P0-B1** 墓碑一次性（Pump 清空后 Submit 复活）+ 哈希覆盖 + Pump 冻结不查实时墓碑。
- **P0-B2** Detached 不 `Abandon` storyboard（空转到时长结束）。
- **P0-C** `StartRequest` 无活跃上限校验（Submit 的 `active_` 可能陈旧）。
- **P0-D** 终态注册丢回调 / 占位未发布丢事件 / 4 槽静默。

## 3. P1（M2 前）

1. `Schedule(now+delay)` 仍偏离定稿 `Schedule(now)`；`UI_ANIMATION_SCHEDULING_RESULT` 未查。
2. 完成仍按 `elapsed/duration`，未查 storyboard `FINISHED/TRUNCATED`。
3. `progress()/finished()` 方法 vs docs 的 `a.progress`/`a.finished`，R4 禁 `Xxx()`；默认构造句柄空指针。
4. `current` 在调用线程读 `Property`（cell-backed 的 R4 竞争），应在 `Pump` 场景线程取。
5. 只读属性未拒；`CubicBezier` 静默落成 accelerate-decelerate。
6. `iterations=0`/`2.5` 仍 clamp/ceil（应 Rejected）；测试未覆盖 `3`/`Alternate`/`delay>0`/`kForever`。
7. 测试仍手动 `Instance().Pump()`，宿主 `CommitFrame` 随后又 Pump 一次（同帧双 `Update`）；Detached 回调已改为
   `state.ownedCallbacks` 并等 3 帧检查（已修），但没覆盖"Pump 清空墓碑后再 Submit"与"Bind 后旧句柄/旧请求"。
8. R15 a-e 探针（当前位置命中/起点不中/尺寸边缘/结束后一致）与 M2 的完整报告待补。

## 4. M1/M2 限制判定

> **不是硬伤**：多关键帧链式 `AddTransition` 已落地、`iterations` 有限轮已展开、`kForever` 已 Rejected；
> 剩余是 fractional/0 静默语义与测试覆盖，属实现修正。**但 P0-A/B 未闭环前不能进 M2 合并。**

## 5. 结论 / 先修两条

- **打回（P0-A1/A2、P0-B1/B2 必改）**；P0-C/D 次之。已稳住：一次 storyboard、`lastWritten` 冻结、多关键帧串行、
  接缝保末帧、Detached 不排队。
- 先修：**P0-A2（`Bind` 换代际 + 令牌最后发布 + Submit Push 后复查）** 与 **P0-B1（持久 owner 代际墓碑 +
  `StartRequest`/`StepTrack` 双校验）**；再修 P0-A1（有界等待）与 P0-B2（Abandon）。