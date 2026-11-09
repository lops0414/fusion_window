# 动画 API 代码评审（`6f5c243` → `7592509`）

> 范围：`animation.hpp`、`detail/animation_backend.hpp`、`platform/ui_window.hpp`、`concurrency.hpp`、
> `ui_component.hpp`/`scene_graph.hpp`/`host.hpp`/`button.hpp`、`animation_test.cpp` 与 trace/perf。
> 结论：**打回（P0-1..4、R15-1）**。a1e4f88 的 P0-A/B 已在 `e50c6ef` 闭环（Bind 换槽代际 + 令牌最后发布 +
> 有界 Unbind + 持久 owner/代际墓碑 + Detached `Abandon`）；9d2 的 R15 探针与帧率修复本身通过，但覆盖不全、
> 两处新并发问题未修。P0-1 冻结、多关键帧、kForever 仍保持通过。

## 0. 红线核对

| # | 红线 | 判定 | 证据 |
|---|---|---|---|
| 1 | 真 UIAnimation：一动画一 storyboard、每帧只 Update+GetValue | **通过** | 一条 storyboard；每帧一次 `UpdateAt`；无 `std::this_thread`/手算插值。 |
| 2 | 写回只经 `Property`、帧首 commit 前 | **通过** | `PropertyAccess::Writer`；`PumpAnimations` 在 facade `CommitFrame` 前。 |
| 3 | 帧尾派发、先摘表、finished 恰好一次 | **通过（基础）** | EndDraw 后 `DispatchFrameEnd`；Pump 先 reap；`FinishTrack` 守卫。 |
| 4 | 生命周期/唤醒 | **部分** | 令牌/代际/持久墓碑已闭环；`Submit` 清队列与 2ms 超时仍有问题（P0-1/P0-2）。 |
| 5 | R15 命中同帧 | **探针通过/覆盖不全** | `x/width/translate/scale/static` 全过、`violations=0`、`rebuilds=1`；无 rotate 探针，控件覆盖见 R15-1。 |
| 6 | R1 `over=0` | **部分** | `peakMs 0.421/0.646`、`intervalPeak 17.99/18.00`、标准 1148×695；仅 12 帧、Pump 不在 `phases`、无 wallPeak。 |
| 7 | reverse/cancel | **通过** | trace `before==first`；`frozen` 3 帧一致。 |

## 1. 9d2 复核（`7592509`）

1. **`ScopedTimerResolution` 成对性/副作用 —— 通过，但范围描述与功耗有疑。** 对象是 `RenderThreadMain` 的
   函数级局部量，线程返回/异常栈展开都析构；`timeBeginPeriod(1)` 失败时 `active_=false`、不会错误 `timeEndPeriod`。
   `Run()` 先 `join`，即 `timeEndPeriod` 在 Run 返回前执行。问题：`timeBeginPeriod` 是**进程/系统级**而非
   "scoped to render thread"（注释不准确），所有 gallery/demo/测试在渲染线程存活期间都被拉到 1ms 定时器；
   空闲静态窗口也保持高分辨率，功耗/其它 `Sleep` 定时被影响，且失败无日志。建议：动画/有帧时开、空闲
   （如 1–2s 无帧）关，或改用高分辨率可等待定时器；gallery/demo 必须重跑标准出口（本提交只更新了 anim 日志）。
2. **帧内 Notify 修复 —— 不丢绘制，但会吞掉外部唤醒一帧。** `needsFrames` 时用 `waitSignal = wake.Capture()`
   （wait 时刻）而非 top-of-loop signal：本帧属性 setter 的 Notify 被吸收，不再 ~1000fps 空转；代价是本帧工作期间
   到达的外部 Notify（输入/Post）也被吸收，下一轮要等满 16ms 超时才处理 → 动画中输入延迟最多一帧。
   `pace-summary frames=19 min=16.160 avg=17.443 peak=18.272 over25ms=0` 证明节拍正常；建议区分 self/external
   （self 序号或 host 只在帧内抑制自己的 Notify），并补一条"动画中输入 p99 延迟"。
3. **`VisualBounds` 作为命中 AABB —— 可接受（仅粗筛），但旋转/覆盖必须标注。** AABB 是变换后矩形包围盒，
   对旋转**只大不小**；`HitTest` 基类用 `InverseVisualPoint` 精确判定，因此不会因 AABB 产生假命中，只会让
   四叉树多返回候选。问题：`combo_box`/`menu_bar` 的 `HitTest` override 没有走逆变换；R15 探针没有 rotate；
   `visual_.scale==0` 时 `1/scale` 产生 inf/nan，需 epsilon 钳制。必须把"VisualBounds 只做索引、不得用于裁剪/点击
   判定"写进契约，并补 rotate 探针与 AABB 误差上界（45° 时约 1.41×，仅影响候选数）。
4. **其它控件的 pressed/click 本地坐标 —— 大量遗漏，R15 未闭环。** 只有 `button.hpp` 改成 `LocalPoint`；
   `caption_button`、`checkbox`、`radio_button`、`switch_toggle`、`toggle_button`、`image_button`、
   `expandable_note`、`tabs`、`combo_box`、`list_box`、`menu_bar`、`scroll_bar`、`slider`、`table`、`text_input`
   仍在 `OnPointerUp/OnPointerDown/UpdateValue` 里直接 `PointInRect(bounds_, point)`（`grep` 可复现）。
   这些控件一旦被 `animate` 的 translate/scale/rotate 覆盖，就会出现"命中到了、抬手不触发"。
   建议：指针派发前统一把点转成组件本地坐标，或至少给上述每条路径加 `LocalPoint`；R15-1 必须清零后再宣称 R15 通过。
5. **遗留/新问题见 §2。** 9d2 把 R15 从"未做"推进到"探针通过"，但"控件全覆盖"仍缺；本节点评不改变
   P0-1 冻结/多关键帧/帧尾派发的通过结论。

## 2. 仍阻断（P0）

- **P0-1 `Submit` 在 worker 线程清全局队列。** Push 后令牌不符时调 `DiscardPendingRequests()`（`Pop` 两队列）；
   此时 render 线程可能正在 `Pump` 消费同一个 MPSC，worker 成为第二个消费者；还可能把**新宿主**已入队的请求清掉。
   应只丢弃自己那条（或只让场景线程清队列），并加 `consumer` 断言。
- **P0-2 `Unbind` 2ms 超时后仍析构宿主。** `ClearFrameRequest` 超时只计数并继续；若回调已通过令牌复查并进入
   `request(context)`，宿主仍可能在回调期间析构 → UAF（`unbindTimeouts` 应恒 0 只是证据，不是保证）。
   需要独立生命周期令牌/延迟释放，或让回调不再触碰 `UiHost*`。
- **P0-3 `StartRequest` 无活跃上限。** `Submit` 的 `active_` 可能陈旧：250 active + 16 queued 可在 Pump 冲到 266；
   `kMaxSlots=256` 同时是上限，仍需在 `StartRequest` 拒绝。
- **P0-4 回调终态/占位丢失。** `RegisterFinishCallback` 不检查 `state>=2`；Rejected/瞬时完成事件若已 dispatch，
   注册者永远收不到；占位后 `ready` 未发布时事件被消费即永久丢；4 槽满静默、`Connection` 为空。
- **R15-1 控件/override 覆盖**（§1.4）：R15 规则要求所有动画元素，不是只有 Button。

## 3. P1

1. `Schedule(now+delay)` 仍偏离定稿 `Schedule(now)`；`schedulingResult` 未查；完成仍按 elapsed，未查 storyboard 状态。
2. `progress()/finished()` 方法 vs docs 的 `a.progress`/`a.finished`；默认构造句柄空指针。
3. `current` 在调用线程读 Property（cell-backed R4 竞争）；只读属性未拒；`CubicBezier` 静默近似。
4. `iterations=0/2.5` 仍 clamp/ceil；测试只覆盖 `iterations=1`。
5. R1 证据：`anim_perf.log` 仅 12 帧、`peakMs=0.421/0.646`，Pump 的 32 track 采样/写回不在 `phases`，
   且无 `wallPeakMs`；`intervalPeak=17.99/18.00` 已回到 60fps 量级，但仍需 ≥120 帧 + Pump p99 才能定论。
6. gallery/demo 未随 1ms 定时器/Notify 改动重跑标准出口；`timeBeginPeriod` 失败无日志。

## 4. 结论

- **打回：P0-1、P0-2、P0-3、P0-4、R15-1。** R15 探针（x/width/translate/scale/static）、帧率 16–18ms、
  `rebuilds=1`/`violations=0` 本身通过；P0-1 冻结与多关键帧继续通过。
- 先修：**P0-1（只让场景线程清队列/只丢自己的请求）+ P0-2（回调生命周期令牌替代 2ms 超时）**；
  随后 P0-3、P0-4；R15-1 与 rotate 探针在 M2 前清零。