# 动画 API 代码评审（`6f5c243` → `b23a99a` / `2c68db4`）

> 范围：`animation.hpp`、`detail/animation_backend.hpp`、`animation_test.cpp`、`host.hpp`/`ui_window.hpp`/
> `ui_component.hpp`/`widgets.hpp` 与 trace。基线：架构方向通过（一次 storyboard、每帧一次 `UpdateAt`、
> 只 `GetValue`、Property 写回在 `CommitFrame` 前、帧尾在 `EndDraw` 后先摘表）。
> **P0-1 已修；P0-2/P0-3 部分修；新发现两处阻断（唤醒令牌悬垂、Detached 回调/TOCTOU）。**

## 0. 红线核对

| # | 红线 | 判定 | 证据 |
|---|---|---|---|
| 1 | 真 UIAnimation：一动画一 storyboard、每帧只 Update+GetValue | **通过（保留）** | `BuildStoryboard` 只建一条；`Pump` 每帧一次 `UpdateAt`；无 `std::this_thread`/手算插值。保留：`Schedule(now+delay)` 仍偏离定稿 `Schedule(now)`，`schedulingResult` 未查。 |
| 2 | 写回只经 `Property`、帧首 commit 前 | **通过** | `PropertyAccess::Writer` + `PumpAnimations` 在 facade `CommitFrame` 前；9c 视觉通道同样写 Property。 |
| 3 | 帧尾派发、先摘表、finished 恰好一次 | **部分** | 位置/摘表正确；但 `DetachOwner` 也 `QueueFinishEvent(Detached)`，帧尾会真的回调（P0-B）。 |
| 4 | 生命周期：销毁自动 cancel、无悬垂 | **部分** | owner 分区 + `DetachOwner` 已有；但唤醒 `frameRequest_` 未清、Detach 有 TOCTOU、析构期回调，见 P0-A/B。 |
| 5 | R15 几何命中同帧 | **M2 必须** | 仍无 `geometryVersion`/hitIndex 失效；9c 已上视觉变换，M2 不能拖。 |
| 6 | R1：`over=0`、数字可信 | **部分/待补** | gallery Release `1.88` / Debug `2.57`、`over=0`（selftest 文本）；anim test 640×420、`peak=1.992/1.484`，Pump 在 `phases` 之外；`anim_perf.log` 待补。 |
| 7 | reverse 时间反演、cancel 冻结 | **通过（P0-1 修）** | trace：`reverse before=0.9003 first=0.9003 ok=1`、`cancel before=0.2341 first=0.2341 ok=1`（Release/Debug 一致）。 |

## 1. P0 复核（`b23a99a` / `2c68db4`）

1. **`lastWritten` 冻结 —— 通过，但有一处边界。** `StepTrack` 先取 `before = hasWritten ? lastWritten : ReadVariable`，
   cancel/reverse 都用 `before`；reverse 内 `hasWritten=false` 后立刻 `WriteValue(current)` 再建 storyboard，首帧不再推进。
   trace 已证 `before==first`（0.9003/0.2341）。边界：`hasWritten==false`（如在首帧前 cancel）仍回落到
   `ReadVariable`（已被 `Update` 推进的变量），且 `ReadVariable` 失败会回 `lastWritten=0`；建议统一冻结到
   "调用时属性值"（`PropertyAccess::Reader`），不再读变量。
2. **`DetachOwner` 的"先摘队列再冻结" —— 不通过（TOCTOU + 析构期回调）。** 队列 drain/re-push 与并发
   `Submit` 之间没有栅栏：worker 在 drain 之后提交的请求仍会在下个 `Pump` `StartRequest`，owner 已死 → setter 悬垂。
   `DetachOwner` 还 `QueueFinishEvent(Detached)`，而 `DispatchFrameEnd` 对 Detached 一视同仁地 `Emit`，
   违反"Detached 不派发用户回调"；`animation_test` 只在 dispatch 前读 `callbacks=0`，且 lambda 捕获的局部
   `ownedCallbacks` 在块结束已失效（测试自身 UAF）。另外 `DetachOwner` 由 `~UIComponent` 触发（可能在非场景线程），
   它直接 `Pop/Push` MPSC 队列会变成第二个消费者；re-push 队列满还会静默丢掉**别的 owner** 的请求。
   必须：owner 墓碑（`ownerId+generation` 原子表）在 `StartRequest` 校验；Detached 事件不入用户回调队列；
   Detach 只做"标脏 + 停写"，不做 setter 写；析构钩子移出 `~UIComponent`（在 host 摘除控件前调），或至少断言场景线程。
3. **回调槽发布顺序 —— 方向对，注册端不通过。** `RegisterFinishCallback` 是
   `load(count, relaxed) → write fn[index] → store(count+1, release)`，派发端 `load(count, acquire) → 读 fn`，
   单写者下顺序正确（不会"先 count 后写 fn"）。但 `OnFinish` 任意线程：两个线程同时注册会读到同一个 index，
   互相覆盖、丢回调；且 `AcquireSlot` 的 `count=0` 可与之竞争。派发端先查 `generation` 再读 `count`，槽复用窗口内
   可能把旧事件派给新回调。4 槽满静默丢弃、`OnFinish` 返回空 `Connection`（无法退订）。
   必须：`index = callbackCount.fetch_add(1)` 并校验 <4；派发前 generation 复查（或回调表按 generation 换页）。
4. **`duration=keys.back().first` —— 通过。** keys 是"相对本次 start"的秒、delay 单独由
   `elapsed = now-(start+delay)` 扣掉；`Alternate` 末轮/接缝偏移仍以 `rounds×D` 收尾；接缝把上一轮末值移到
   `t-1e-6` 后，各段时长之和仍等于 `keys.back()`，与 `BuildStoryboard` 的链式段一致。遗留：`iterations=0` 被 clamp 成
   1 轮、`2.5` 被 ceil 成 3 轮（仍是静默改语义，应 Rejected）；测试只覆盖 `iterations=1`，没测 `3`/`Alternate`/`delay>0`。
5. **`RejectSlot` 后 `finished` —— 是可观察状态，但事件可能丢。** `RejectSlot` 原子置 `state=2`（`finished()` 读它，
   可持续到槽复用），并压 `Rejected` 事件；所以属性是"可观察"的一次性终态，不是一次性脉冲。但若事件先被
   `DispatchFrameEnd` 消费、用户随后才 `OnFinish`，回调永远收不到；`finishEvents_` 满时事件直接丢。
   必须：`RegisterFinishCallback` 发现 `state>=2` 时立即补发一次（帧尾队列内），并给事件溢出加计数。
   （另：`RejectSlot` 的 `progress=0`，语义上应写 1 或文档说明。）

## 2. 仍阻断（P0）

- **P0-A 唤醒令牌悬垂。** `SetFrameRequest([this]{...})` 在 host 析构后不清理（`Unbind` 只清 tracks/system），
  `Submit` 在任意线程仍可能调用它 → 悬垂 host；同时 `Unbind` 不清 `requests_`/`finishEvents_`，旧请求会在**下一个
  宿主**的 `Pump` 里 `StartRequest`（owner 已死）。必须：`Unbind` 清空两队列、把 `frameRequest_` 置空（并用原子
  函数指针/令牌，避免与 `Submit` 竞争 `std::function`）；唤醒前校验 host 存活。
- **P0-B Detach 语义/TOCTOU**（§1.2）：Detached 不得回调；owner 墓碑校验；Detach 移出 base 析构或断言场景线程。
- **P0-C 唤醒/上限细节。** `kMaxActiveTracks` 只在 `Submit` 用（可能陈旧的 `active_`）检查，`StartRequest` 不再校验；
  250 active + 16 queued 可在 `Pump` 冲到 266；`kMaxSlots=256` 与 active 上限相同，仍需 StartRequest 代际校验。
- **P0-D 回调注册并发**（§1.3）：`OnFinish` 任意线程不成立，必须原子占槽。

## 3. P1（M2 前）

1. `Schedule(now+delay)` + 未查 `UI_ANIMATION_SCHEDULING_RESULT`：被挤掉/延迟时会按墙钟走完、值不动、最后跳终值；
   定稿要求 `Schedule(now)`（delay 进时间轴）。
2. 完成仍按 `elapsed/duration`，未查 storyboard `FINISHED/TRUNCATED`；DEFERRED/TRUNCATED 下 `finished` 会提前。
3. `progress()/finished()` 是方法（`Property` 不可拷贝，可接受），但 docs 写 `a.progress`/`a.finished`，R4 也禁
   `Xxx()`；需统一（建议 `a.state().finished`）。默认构造的 `Animation` 调两方法会空指针。
4. R15：`animate(Property<float>&)` 覆盖布局 float（`preferredHeight`/`x`），当前无 geometryVersion/hitIndex 同帧失效；
   M2 必须，M1 若继续暴露布局 float 应标 Rejected。
5. `current` 仍在调用线程 `static_cast<T>(target)` 读取（cell-backed 属性的 R4 竞争），应在 `Pump` 场景线程取。
6. 只读属性未拒（`PropertyAccess::Writable` 未用）；`Easing::CubicBezier` 仍静默落成 accelerate-decelerate。
7. 测试自身：`case 7` 里手动 `Instance().Pump()`，随后宿主 `CommitFrame` 又 Pump 一次 → 同帧两次 `UpdateAt`；
   且 `ownedCallbacks` 是栈上局部、Detached 回调在块外触发（UAF）。测试必须改成"等下一帧再断言 callbacks"，
   并补 `iterations=3`/`Alternate`/`delay=50ms`/`RejectSlot`/`kForever` 用例。
8. R1：`anim_perf.log`（标准 1148×695 或 2296×1390@200%，32 track，静止/滚动/切页）**待补**；现有 640×420 不能定论。

## 4. M1/M2 限制判定

> **不是硬伤，可以继续 M2。** 多关键帧已用同变量链式 `AddTransition` 解决（9b/9c trace 串行成立），
> `iterations` 有限轮已展开，`kForever` 已显式 Rejected；剩余是"fractional/0 静默改语义"与"测试未覆盖"，
> 属于修实现而非 API 设计问题。M2 合入前必须清 P0-A/B/C/D；R15 不能继续拖。

## 5. 结论 / 先修两条

- **P0-1 通过；整体仍需返工（P0-A/B/C/D）。** 先修：**P0-A（唤醒令牌 + Unbind 队列清理）** 与
  **P0-B（Detached 不回调 + owner 墓碑/场景线程）**；随后 P0-C、P0-D。
- 已稳住不要回退：一次 storyboard、每帧一次 `UpdateAt`、`lastWritten` 冻结、多关键帧链式串行、接缝保末帧。