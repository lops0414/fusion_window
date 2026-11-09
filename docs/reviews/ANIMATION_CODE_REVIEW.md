# 动画 API M1/M2 代码评审（`6f5c243` → `e76ff28`）

> 范围：`include/ui/animation.hpp`、`include/ui/detail/animation_backend.hpp`、`src/animation_test.cpp`、
> `host.hpp`/`ui_window.hpp`/`app.hpp`/`ui_component.hpp`/`property.hpp`/`CMakeLists.txt` 与自检 trace。
> 结论：**需返工（P0 四项）**；架构方向已通过（一次 storyboard、每帧一次 `Update+GetValue`、Property 写回在
> `CommitFrame` 之前、帧尾在 `EndDraw` 之后且先摘表）。`9b (e76ff28)` 已解除多关键帧限制（链式串行成立），
> 但轮次时长/完成判据与 `kForever` 仍是错的；下面以 `9b` 为最新基准，`6f5c243` 遗留问题标注。

## 0. 红线核对

| # | 红线 | 判定 | 证据 |
|---|---|---|---|
| 1 | 真走 UIAnimation：一动画一 storyboard、只 Schedule 一次、每帧只 Update+GetValue | **通过（有保留）** | `BuildStoryboard` 每次 animate 建一条；`Pump` 每帧一次 `UpdateAt(now)`；`StepTrack` 只 `GetValue`；无 `std::this_thread`、无手算插值。保留：`Schedule(now+delay)` 偏离定稿 `Schedule(NowSeconds())`，且未查 `schedulingResult`。 |
| 2 | 写回只经 `Property`、帧首 commit 前 | **通过** | `PropertyAccess::Writer` 取 setter；`ShadowHost::CommitFrame` 先 `PumpAnimations()` 再 facade `CommitFrame()`；M1 单通道，无复合 set。 |
| 3 | 帧尾派发、先摘表、finished 恰好一次 | **部分通过** | `ui_window.hpp:877` 在 `EndDraw/ReportFrameDrawTime` 之后；`Pump` 先 `ReapFinishedTracks` 再帧尾 `DispatchFrameEnd`；正常路径 `FinishTrack` 有 `finished` 守卫。异常路径见 P0-3。 |
| 4 | 生命周期：销毁自动 cancel、无悬垂 | **失败** | 只在 `UiHost::~UiHost` 调 `Unbind`；无组件/owner 级 cancel，`write` 捕获 facade `this`；见 P0-2。 |
| 5 | R15 几何命中同帧 | **M2 必须** | 无 `geometryVersion`/hitIndex 失效；M1 已允许 `Property<float>`（含 `preferredHeight`/`x`），见 P1-4。 |
| 6 | R1：`over=0`、数字可信 | **部分** | gallery 标准尺寸 Release `1.88` / Debug `2.57`、`over=0`（selftest 文本）；无 `perf.log`；anim test 640×420、`peak=0.651/0.807`（9b），且 Pump 在 `phases` 之外，不能当动画成本证据。 |
| 7 | reverse 时间反演、cancel 冻结 | **失败** | 机制是反序重展开（不是假反演），但动作帧取值错，见 P0-1。 |

## 1. P0（不修会返工/可见回归）

### P0-1 `reverse()`/`cancel()` 在动作帧跳变（R7 + 冻结语义）

`StepTrack` 先 `UpdateAt(now)`，再处理 action；action 里用 `ReadVariable()`（**已推进到本帧**的 variable）作为
起点/冻结值，而用户上一帧看到的是 `lastWritten`（上一帧 GetValue）。trace 已证：

- reverse：`frame=10 v=0.9004` → `action=reverse` → `frame=11 v=0.9148`（首帧仍 +0.014，且是从 variable 新值起算）；
- cancel：`action=cancel frozen=0.3079` → `frame=24 v=0.381806`（+0.074，约 7% 量程）。
（`6f5c243` 同样：reverse 0.5252→0.6743、cancel 0.3123→0.387196。）

修法：action 帧用 `track.lastWritten`（或先把 variable `SetValue(lastWritten)` 再取样）作为 reverse 起点/cancel
冻结值；`reverse` 的 `played` 用与 `lastWritten` 同一采样时刻。自检必须新增判据：动作帧
`|v_after - v_before| <= 2×正常帧步长`（现在只判"之后 3 帧相等/单调"，跳变被漏过）。

### P0-2 生命周期：无 owner 级 cancel，`write` 捕获 facade；进程单例 `Bind` 互踩

- `Track::write` 是 `std::function`（`PropertyAccess::Writer` 拷贝的 facade setter，捕获 `this`）；控件/页销毁时
  `RemoveSceneComponentById`/`ClearSceneComponents` 不通知 runtime，下一帧仍写已析构对象 → UAF。
- `AnimationRuntime::Instance()` 是进程单例；第二个 `UiHost` 构造时 `Bind()` 会 `tracks_.clear()` 并改写 `system_`，
  多窗口/多宿主会互相停表。
- `AcquireSlot()`/`Animation::OnFinish()` 在任意线程对 `finishSignal` 做 `DisconnectAll/Connect`，而帧尾 `Emit` 会
  拷贝 `std::vector` 槽表（`events.hpp`），这是真实数据竞争。

修法：track 只存 `ownerToken{id,generation}` + 类型化 channel，不存 facade setter 的裸捕获；组件销毁路径统一
`CancelForOwner(token)`（在释放前、不发回调）；runtime 改 per-host（或引用计数 Bind）；finish 订阅/回收改成
"场景线程独占 + 队列投递"，或给 `Signal` 做真正的无锁槽。

### P0-3 控制面：`animate()` 不唤醒帧；入队失败的句柄永远 `finished=false`

- `Submit()` 只入队，不请求帧；`NeedsContinuousRedraw()` 只看 `HasActive()`（Pump 后才有 track）。空闲窗口里从
  工作线程 `animate()` 后没有下一帧，动画永远不开始（`animation_test` 用 `hooks.wantsFrame` 掩盖了这一点）。
  修法：host 绑定 `AnimationRuntime` 的 wake 回调（`RequestFrame`），或把 pending 计数纳入 `NeedsContinuousRedraw`。
- `requests_` 满时 `Submit` 只压一个 `Rejected` 事件，**不置 slot.state**；`FinishedOf()` 只读 state → 返回 false
  永远。事件队列（64）满时连事件也丢。修法：失败路径先原子置终态（`state=2, progress=1`）再尝试入队，并加
  `anim: rejected=N dropped=N` 计数。
- `kMaxSlots=64` 是环形复用，但 `tracks_` 无上限；>64 并发时槽/generation 被复用，旧 track 仍写值、旧句柄谎报
  finished，`StartRequest` 也不校验 `request.generation`。修法：活跃 track 上限（定稿 64）+ 满则 Rejected；
  `StartRequest`/`StepTrack` 校验 generation。

### P0-4 多轮展开的**时长与完成判据**错，`kForever` 静默近似

`9b` 在 `ExpandKeyframes` 里展开 `iterations`（rounds=clamp(ceil(iterations),1,8)），但 `track.duration` 仍是
**单轮** `timing.duration`，`StepTrack` 用 `progress = elapsed/track.duration`、`progress>=1` 即 `Completed`：
实际关键帧跨度是 `rounds×duration`，**第一轮结束就 finished + 写 `finalValue`（末轮值）→ 中途跳终值**；剩余
storyboard 还在 manager 里跑，没人采样，`HasRunningAnimations` 继续出帧。`kForever` 被压成 4 轮（不是无限、
不是 Rejected）；`iterations=0` 被 clamp 成 1 轮；`1.5` 被 `ceil` 成 2 轮。全部无日志。
修法：`track.duration = timing.duration × rounds`（或在 StepTrack 里用总时长），finish 判据按总时长；
`kForever`/fractional/0 在原生 repeat 到位前一律 `Rejected` 并计数。测试必须覆盖 `iterations=3`（总时长
0.9s）与 `kForever`，现在只测 `iterations=1`，掩盖了这个问题。
另：轮次接缝的去重是"同刻后者胜"，会丢掉上一轮末关键帧：`{0,a}{1,b}` 展开成 `(0,a)(D,b)(D,a)(2D,b)` 后
去重为 `(0,a)(D,a)(2D,b)` → **第一轮 a→a 不动**，b 只在第二轮末出现。Alternate 因接缝同值不受影响；
普通多轮必须改成"末帧保留 + 下一轮从首帧重新起一段"（或用 `Storyboard2` keyframe 分段）。

## 2. P1（不阻塞 M1，但 M2 前必须处理）

1. **`Schedule(now+delay)`**：定稿要求 `Schedule(NowSeconds())`（delay 进时间轴）。现实现 delay 同时在
   `Schedule` 与 `StepTrack`，虽自洽但偏离契约；且 `Schedule` 的 `UI_ANIMATION_SCHEDULING_RESULT`
   （`INSUFFICIENT_PRIORITY/DEFERRED`）未查，被挤掉时会"按墙钟走完、值不动、最后跳终值"。
2. **完成判据按 elapsed，不按 storyboard 状态**：`progress>=1` 直接 `Completed`；DEFERRED/TRUNCATED 时
   `finished` 提前、值靠 `FinishTrack` 写终值掩盖。应查 `GetStatus`（FINISHED/TRUNCATED）再完成，TRUNCATED 记
   `truncated=true`。
3. **`progress()/finished()` 是方法**：可接受（`ui::Property` 不可拷贝，值语义句柄做不了数据成员），但
   `docs/ANIMATION_API.md` 写的是 `a.progress`/`a.finished`，R4 也禁止 `Xxx()` 形式的状态访问；必须统一
   （建议 `a.state().finished` 或只读视图）。另 `Animation` 默认构造后调用两方法会空指针解引用（`state_==null`）。
4. **R15**：M1 的 `animate(Property<float>&)` 覆盖 `preferredHeight`/`x`/`y` 等布局量；当前无 `geometryVersion`、
   无 hitIndex 同帧失效。M1 要么在文档/类型上排除布局 float（做不到就 Rejected），要么把 M2 的 R15 提前。
5. **`current` 在调用线程读取**（`static_cast<T>(target)`）：cell-backed 属性的底层值由场景线程写，任意线程读
   违 R4；应在 `Pump` 用 `PropertyAccess::Reader` 在场景线程取起点。
6. **只读属性未拒**：`PropertyAccess::Writable` 已有但没用；`animate` 一个无 setter 的属性会"完成但无效果"。
7. **`Easing::CubicBezier` 静默落成 accelerate-decelerate**，trace 无 `note`；M1 应 Rejected 或至少打日志。
8. **证据**：无 `perf.log`；gallery 只有 selftest 文本（Release `peakMs=1.88/over=0`，Debug `2.57/over=0`），
   动画 test 640×420 且 Pump 在 `phases` 之外；需补 2296×1390@200% 静止/滚动/切页 + 32 并发 track 的
   `pumpMs/over`，以及关窗 <2s 的实测行。

## 3. M1 限制判定（必答）

> **M1 的"≤2 关键帧 / 无循环 / 无 Alternate"本身不是阻塞 JS-like API 的硬伤**（分阶段可接受）；
> 但"接受后静默忽略/近似"是硬伤。`9b` 已证明 `>2 关键帧` 不需要等 Storyboard2。

- **>2 关键帧：已解决，不是硬伤。** 同一 `IUIAnimationVariable` 上顺序 `AddTransition(variable, transition)`
  在 v1 storyboard 里天然串行（9b trace：`{0,0}{0.5,0.9}{1,1}` 在 50% 处精确停在 0.900，`keyframeSerial=1`），
  一条 storyboard、每帧仍只 `Update+GetValue`；"需要 Storyboard2 keyframe API"的理由不成立。已落地，保留。
- **`iterations>1` / `Alternate`：** 构建期展开可行，但 9b 只改了关键帧、没改总时长/完成判据（P0-4），
  等于"动画只跑第一轮就结束"；`kForever` 的 4 轮近似必须删掉。要么按总时长修正并补 `iterations=3` 测试，
  要么在 M2 前明确 Rejected。
- **结论：** 可以继续 M2；M1/M2 合入前必须修 P0-4（总时长/finish/`kForever`），并把测试从 `iterations=1`
  扩到 `3`/`kForever` 的 Rejected 路径。

## 4. 结论 / 先修两条

- **可继续做 M2，但 M1 需返工（P0×4）**；已通过的部分不要回退：一次 storyboard、每帧一次 `UpdateAt`、
  只 `GetValue`、Property 写回在 `CommitFrame` 前、帧尾在 `EndDraw` 后且先摘表。
- **先修：P0-1（reverse/cancel 动作帧跳变，trace 已证）与 P0-2（生命周期 UAF / 单例 Bind 互踩 / Signal 竞态）。**
  随后 P0-3（唤醒、Rejected 终态、活跃上限/代际校验）、P0-4（多轮总时长/finish、`kForever` 不得近似）。