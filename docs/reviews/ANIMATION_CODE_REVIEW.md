# 动画 API M1 代码评审（`6f5c243`）

> 范围：`include/ui/animation.hpp`、`include/ui/detail/animation_backend.hpp`、`src/animation_test.cpp`、
> `host.hpp`/`ui_window.hpp`/`app.hpp`/`ui_component.hpp`/`property.hpp`/`CMakeLists.txt` 与自检 trace。
> 结论：**需返工（P0 四项）**；架构方向已通过（一次 storyboard、每帧一次 `Update+GetValue`、Property 写回在
> `CommitFrame` 之前、帧尾在 `EndDraw` 之后且先摘表）。工作区有未提交 WIP（多关键帧链式 / iterations 展开），
> 本文以 `6f5c243` 为准；WIP 里 `kForever→4 轮` 的近似不得提交。

## 0. 红线核对

| # | 红线 | 判定 | 证据 |
|---|---|---|---|
| 1 | 真走 UIAnimation：一动画一 storyboard、只 Schedule 一次、每帧只 Update+GetValue | **通过（有保留）** | `BuildStoryboard` 每次 animate 建一条；`Pump` 每帧一次 `UpdateAt(now)`；`StepTrack` 只 `GetValue`；无 `std::this_thread`、无手算插值。保留：`Schedule(now+delay)` 偏离定稿 `Schedule(NowSeconds())`，且未查 `schedulingResult`。 |
| 2 | 写回只经 `Property`、帧首 commit 前 | **通过** | `PropertyAccess::Writer` 取 setter；`ShadowHost::CommitFrame` 先 `PumpAnimations()` 再 facade `CommitFrame()`；M1 单通道，无复合 set。 |
| 3 | 帧尾派发、先摘表、finished 恰好一次 | **部分通过** | `ui_window.hpp:877` 在 `EndDraw/ReportFrameDrawTime` 之后；`Pump` 先 `ReapFinishedTracks` 再帧尾 `DispatchFrameEnd`；正常路径 `FinishTrack` 有 `finished` 守卫。异常路径见 P0-3。 |
| 4 | 生命周期：销毁自动 cancel、无悬垂 | **失败** | 只在 `UiHost::~UiHost` 调 `Unbind`；无组件/owner 级 cancel，`write` 捕获 facade `this`；见 P0-2。 |
| 5 | R15 几何命中同帧 | **M2 必须** | 无 `geometryVersion`/hitIndex 失效；M1 已允许 `Property<float>`（含 `preferredHeight`/`x`），见 P1-4。 |
| 6 | R1：`over=0`、数字可信 | **部分** | gallery 标准尺寸 Release `1.88` / Debug `2.57`、`over=0`（selftest 文本）；无 `perf.log`；anim test 640×420、`peak=0.780/0.868`，且 Pump 在 `phases` 之外，不能当动画成本证据。 |
| 7 | reverse 时间反演、cancel 冻结 | **失败** | 机制是反序重展开（不是假反演），但动作帧取值错，见 P0-1。 |

## 1. P0（不修会返工/可见回归）

### P0-1 `reverse()`/`cancel()` 在动作帧跳变（R7 + 冻结语义）

`StepTrack` 先 `UpdateAt(now)`，再处理 action；action 里用 `ReadVariable()`（**已推进到本帧**的 variable）作为
起点/冻结值，而用户上一帧看到的是 `lastWritten`（上一帧 GetValue）。trace 已证：

- reverse：`frame=10 v=0.5252` → `action=reverse` → `frame=11 v=0.6743`（首帧 +0.149，约 28% 量程）；
- cancel：`action=cancel frozen=0.3123` → `frame=24 v=0.387196`（+0.075）。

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

### P0-4 M1 合同：`iterations>1`/`Alternate` 被静默忽略（不是 Rejected）

`Timing.iterations` 没有进 `AnimationRequest`，`StartRequest` 也不读；`Alternate` 在 `ExpandKeyframes` 中未处理
（只有 Reverse/AlternateReverse）→ 用户写 `iterations=5` / `Alternate` 得到"一次 Normal"，无事件、无日志。
这与定稿"超额一律 Rejected"直接冲突，比"不支持"更糟（用户以为生效）。
修法：M1 入口对 `iterations>1 || direction==Alternate/AlternateReverse || kForever` 明确 `Rejected`；或按 §3 实现。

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

> **M1 的"≤2 关键帧 / 无循环 / 无 Alternate"本身不是阻塞 JS-like API 的硬伤**（分阶段可接受）。
> 但"接受后静默忽略"是硬伤；且 `>2 关键帧` 不需要等 Storyboard2。

- **>2 关键帧：不是硬伤，应直接补。** 同一 `IUIAnimationVariable` 上顺序 `AddTransition(variable, transition)`
  在 v1 storyboard 里会按序串接（前段结束才启动后段），一条 storyboard、每帧仍只 `Update+GetValue`。A 的工作区
  WIP 已用 `{0,0}{0.5,0.9}{1,1}` 证明串行（25–35% 处值 ≈0.59，非线性 0.3），所以"多关键帧需要 Storyboard2"的
  理由不成立；M2 甚至 M1 补丁都应先做这个。实现时把 `track.duration` 改为**总时长**、`progress/finish` 按总时长算。
- **`iterations>1` / `Alternate`：** 有限轮次可在构建期展开（R≤8），但必须同时改总时长与完成判据；`kForever`
  必须用 Manager2 的 `RepeatBetweenKeyframes`（或双 storyboard 交叠），**不能"4 轮近似"**（WIP 现状）；M1 不实现就
  `Rejected`，不许静默。
- **结论：** 可以继续 M2，但 M1 合入前必须把"限额 → Rejected"做成可观测契约；多关键帧链式串接建议提前到 M1 补丁。

## 4. 结论 / 先修两条

- **可继续做 M2，但 M1 需返工（P0×4）**；已通过的部分不要回退：一次 storyboard、每帧一次 `UpdateAt`、
  只 `GetValue`、Property 写回在 `CommitFrame` 前、帧尾在 `EndDraw` 后且先摘表。
- **先修：P0-1（reverse/cancel 动作帧跳变，trace 已证）与 P0-2（生命周期 UAF / 单例 Bind 互踩 / Signal 竞态）。**
  随后 P0-3（唤醒、Rejected 终态、活跃上限/代际校验）、P0-4（iterations/Alternate 显式 Rejected）。