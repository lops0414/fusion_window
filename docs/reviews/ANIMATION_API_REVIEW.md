# 动画 API 设计评审（反方记录，**非规范**）

> 本文是头脑风暴的评审存档：`§1 反方提案`已作废，`§2 反方意见`与`§3/§5 判定`作为决策依据保留。
> **唯一 API 规范是 `docs/ANIMATION_API.md`**；两者冲突时以规范为准。

> 范围：`UIAnimationSystem`/`AnimateSlot`、`WidgetCell` + 帧首 commit、facade `Property<T>`、`host.hpp` 帧循环。
> **仲裁前提（2026-11-09 用户拍板）**：任意 `Property` 皆可动画/过渡（含 `bounds/x/y/preferred*/stretch/min-max`）；
> v1 **必须写用户 `Property<T>`**（overlay 只作未来优化）；`cancel` = 冻结当前值、`finish` = 终值；
> 布局预算 Release ≤0.8ms / Debug ≤1.4ms，连续超限 30Hz→冻结；回调帧尾派发；动画改几何 → hitIndex 同帧失效（R15）。
> 判据：R1 <3ms、R4 线程、R6 数值 trace、R7 既有动画、R9 帧首顺序、R15 命中同步。

## 0. 结论

1. 对外 `ui::animate(ui::track(prop, keys), timing)`；一次一通道，多通道同 owner 用一个 storyboard；句柄是弱句柄。
2. 引擎升级 Manager2 家族：一次 `animate()` = 一个 storyboard；每通道一个 interpolator/transition；变量按
   (owner, channel) 复用；每帧**恰好一次** `Update(now)`。**绝不是每帧建 storyboard，也不是每个动画各 Update 一次。**
3. **v1 动画值写用户 `Property<T>`**：`CommitFrame()` 之后、`Arrange/Render` 之前一次写入并 commit；
   视觉/布局/命中读同一份 Property（R15）。presentation overlay 只作未来优化记录，不进 v1；布局通道享独立预算/配额（§5）。
4. 插值按类型：Lerp（float/Color/Point/Size/Rect）、Step（bool/enum/wstring/容器）、其余编译期拒绝（§5.5）；
   不再用"8 个 optional 字段猜目标"的 keyframe。
5. 回调一律**帧尾**（Render 之后、`BeginDraw` 之外、锁外）派发；tick 内只入队。线程矩阵见 §1.7。

## 1. 反方提案（已作废，仅存档）

### 1.1 API 形状

```cpp
struct Timing {
    std::chrono::milliseconds duration{180}, delay{0};
    double iterations = 1.0;                  // ui::kInfinity = 无限；只接受整数或无限
    Direction direction = Direction::Normal;  // Normal/Reverse/Alternate/AlternateReverse
    Fill fill = Fill::None;                   // None/Forwards/Backwards/Both
    Easing easing = EasingKind::EaseOutCubic; // 或 ui::cubicBezier(x1,y1,x2,y2)
    bool respectReducedMotion = true;
    int priority = 0;                          // 容量紧张时的降级顺序
};
class Animation {                             // 弱句柄：TrackId+generation；析构不取消、不拥有
public:
    void play(); void pause(); void reverse(); void finish(); void cancel();
    AnimationState state() const;             // 任意线程，原子快照
    double currentTimeMs() const;             // 任意线程
    void onFinish(std::function<void(const AnimationFinish&)>);
};
Animation animate(TrackSpec auto&&..., Timing = {});   // 所有 track 必须同一 owner
```

```cpp
auto a = ui::animate(ui::track(btn.accentColor, {
        { 0.0f, theme_.accentColor }, { 0.6f, ui::rgb(0xE5484D) }, { 1.0f, theme_.accentColor } }),
    { .duration = std::chrono::milliseconds(240), .easing = ui::cubicBezier(0.2f, 0.8f, 0.2f, 1.0f) });
a.onFinish([&](const ui::AnimationFinish& e) { if (e.reason == ui::FinishReason::Completed) status.text = L"done"; });
a.reverse();  a.cancel();
```

### 1.2 关键帧与时序模型

- offset 归一化：缺 0 用 underlying、缺 1 取末个显式值；同 offset 后者胜；offset 必须非降（违反 = `aver::verify`）。
  `duration == 0` = 本帧落终值；`iterations` 只接受整数或 `kInfinity`，半轮语义未定义，拒绝。
- 单轮：`active = now - start - delay`；`i = floor(active/D)`、`u = fmod(active,D)/D`；direction 在轮边界映射
  （Alternate 奇偶翻转）；段内 easing（与 WAAPI 一致按 keyframe 段）。`delay` 从"帧首消费那一帧"起算。
- fill：delay 期间 Backwards 取首帧；结束 Forwards 保持末帧、None 回底层；auto→Forwards（默认 Forwards，UI 回弹通常是 bug）。
- `reverse()` = **时间反演**：`τ∈[0,pD] → t = pD-τ`，采样原曲线（不是倒序关键帧再套 easing），起点 = 当前
  presented 值，时长 = 已播放段。`cancel()` = **冻结在当前值**（不回底层值）；`pause()` 同样冻结；`finish()` = 落终值；
  JS 的 revert 语义留 `cancel({.revert:true})` 未来增补，v1 不做（§5.8）。

### 1.3 easing

- 纯函数 `double Ease(double x)`，无状态（CPU 采样与 interpolator 共用，trace 可复现）。
- 预设 5 条 + `cubicBezier(x1,y1,x2,y2)`；x∈[0,1]、y 可越界；牛顿 ≤8 次 + 二分兜底；非法输入 `aver::verify`。
- **不进 v1**：spring/物理、`linear()` 采样点、`steps()`（离散写值另立设计）。

### 1.4 与 `Property` + 帧首 commit + `WidgetCell` 的接法

- `ChannelRegistry`：`&Property<T>` → 类型化 `{OwnerToken, PropertyRef, DirtyKind, Epoch&}`；facade 构造时注册，
  未注册属性 `animate()` 断言失败，不静默 no-op。**所有通道写用户 Property**：视觉写后只 `MarkAnimationDirty()`，
  布局写后 `MarkLayoutDirty()`，Step 通道写后 `MarkContentChanged()`。
- 帧首顺序（R9 固定序列只插两步，前后不变）：
  1. `userOnFrame`；2. `CommitFrame()`（WidgetCell → Property，用户写先落盘）；3. `Advance(now)`：一次 `Update`，
  采样 active+visible 通道，写 Property（每个复合属性一次写）；4. 几何版本 +1、命中索引失效（R15）；
  5. `Arrange()` → 绘制；6. **帧尾 `DrainEvents()`**（finish/cancel 回调，锁外）。
- 用户写正在动画的通道：setter 先 `epoch.fetch_add(1)`；`Advance` 发现 epoch 变了 → 该通道 `cancel()`（冻结当前值），
  本帧不写动画值，用户值（第 2 步已提交）生效。无锁、无双份值、无撕裂。
- 视觉动画中控件 `WantsFrameTick()==true` → #5 直绘，静态段不重录；结束时**一次** `MarkContentChanged()`，
  把冻结/终值写进缓存。布局动画的 `#4` 只允许出现在被动画子树，段重录 ≤1/帧（§5.3）。
- R15 同源：`Arrange`/`HitTest`/`Render` 都读同一份 Property；几何变化帧必须失效命中索引、算逆变换，
  不允许"渲染用动画值、命中用静态 bounds"。

### 1.5 与 Windows UIAnimation 的映射（一次 storyboard，不是每帧）

- **一次 `animate()` = 一个 `IUIAnimationStoryboard2`**，调度一次；每帧只 `Update(now)` + `GetValue` 采样，
  warmup 后零 COM 创建。变量挂通道/Property 上复用（值连续，天然满足"反向从当前进度"）。
- keyframes 交给**每通道一个 `IUIAnimationInterpolator2`**：1 个 transition 覆盖整条时间轴，有限 iterations/
  Alternate 在 interpolator 内算完（`GetDuration = delay + D × iterations`，delay 用 `[0,delay]` hold 段）；
  无限循环用 `Storyboard2::RepeatBetweenKeyframes(…, UI_ANIMATION_REPEAT_INDEFINITELY,
  UI_ANIMATION_REPEAT_MODE_ALTERNATE, …)`，不重建 storyboard。
- 时钟 `AnimationClock::NowSeconds()`：绝对、单调、可注入（`FUSION_CAPTURE_FREEZE` 固定步长），与 `Update` 同源。
  `Schedule(now, &sr)`（delay 已在时间轴内）必须检查 `UI_ANIMATION_SCHEDULING_RESULT`（`INSUFFICIENT_PRIORITY`/
  `DEFERRED` 不能当成功）；`manager_->Update(now)` 全 host 每帧一次；任何用"某动画 elapsed"喂全局 manager 的做法都错。

### 1.6 取消 / 反向 / 完成 / 循环 / 合成 / 销毁

- **单写者**：一个 channel 同时只有一个 track；新 track 在帧首（`Advance` 前）取消旧 track，从旧 presented 值起算。
  `Add/Accumulate` 不进 v1；同一调用多通道共享 storyboard/start，一个句柄统一控制。
- 句柄拷贝是别名，**最后一个句柄析构不取消**（JS 语义）；`animate(...).onFinish(...)` 必须有效。
- 完成恰好一次：只认 storyboard 状态（`GetStatus`/事件），`TRUNCATED → Completed(truncated=true)`；
  `FinishOnce(reason)` 收敛五条路径；`finished` 用原子发布。禁止"变量到 final 值"当完成判据（循环会误判）。
- 销毁：track 只持 `ownerToken{id,generation}` + channelId，不持 `Widget*/Property*/std::function` 捕获控件；
  `RemoveSceneComponentById`/`ClearSceneComponents`/`OnHostDestroyed`/App 关闭先 `CancelForOwner`，再释放组件；
  之后不派发任何用户回调，句柄 `valid()==false`，控制操作 no-op。
- 隐藏/滚出视区/层不可见：暂停采样并计入 culling，不计入"要帧"；空闲时**不调用** `Update`。

### 1.7 线程契约矩阵（R4）

| 操作 | 允许线程 | 同步 | 最坏阻塞 |
|---|---|---|---|
| `animate/play/pause/reverse/finish/cancel` | 场景线程（拥有 `UiHost` 的渲染线程）；其它线程 `ui::Post<AnimationCommand>` | 无锁；track 表场景线程独占；入口断言 `IsSceneThread()` | 入队 O(1) |
| `state()/currentTimeMs()` | 任意 | atomic load（帧首发布快照） | 一次原子读 |
| `Advance`（采样/写回） | 场景线程，帧首 | 单写者、无锁；复合属性一次写 | §1.8 预算 |
| 用户写被动画属性 | 任意（既有契约） | WidgetCell + `epoch.fetch_add` | 一次原子加 |
| finish/cancel 回调 | 场景线程，帧尾（Render 之后） | 固定容量队列（256，溢出计数丢弃），锁外 | 用户回调（不计 3ms，禁止阻塞/等锁） |
| presented 值（trace/自检） | 任意 | atomic 快照，仅测试 | 一次原子读 |

### 1.8 性能预算与验收（数值 trace）

- 容量：单次 ≤8 通道、≤32 keyframes；活跃视觉 track ≤64、视觉动画控件 ≤16；**布局 track ≤4**（§5.6）；
  每帧新启动 ≤8；超限按 priority 落终值 + 计数（`truncated`），不静默丢。
- 布局预算：`phases.layout` Release ≤0.80ms / Debug ≤1.40ms；连续 3 帧超限 → 布局降频 30Hz；再连续 3 帧超限 →
  **冻结**（停写、保持当前值、发 `Finished(Truncated)` 并停帧）；动画期间静态段重录 ≤1 帧/次。
- 判据（实现后实测填表）：`Advance` p99：32 通道 ≤0.10ms、128 通道 ≤0.30ms；`peakMs` 涨幅 ≤0.20ms；`over=0`；
  `storyboards/frame==0`、`variablesAfterWarmup==0`、`UpdateCalls/frame==1`、tick 内堆分配 ==0。
- trace（R6）：每帧 `anim: t=… id=… ch=… v=… state=…`；duration≥100ms 至少 3 个严格中间值；
  `|v_finish-target|≤1e-3`；reverse 相邻帧 `|Δv|≤2×正常步长`；cancel 后连续 3 帧值不变（冻结）；隐藏页 2s 出帧 ≤2；
  `callbacksInsideDraw==0`；`ids` 允许动画控件 `#5`、布局子树 `#4`，**成片 `#4`/`#2` 即失败**。

## 2. 反方意见：10 个最容易翻车的点

1. **绕过帧首 commit / 只写 overlay。**（错法：tick 中途写 Property、在 Render 里改、或只写 overlay 让布局/命中读不到
   ——违反 R15。）必须：帧首 `Advance` 一次写用户 Property，单写者、复合属性一次写；`Arrange/HitTest/Render` 读同一份。
2. **每次 `animate()` 新建 storyboard/变量。** 100 个入场 = 100 storyboard + 800 变量 + 4000 transitions，调度与
   Update 成本按对象增长。必须：变量复用、每通道 1 transition、每帧 1 次 Update、上限+降级+计数。
3. **线程竞争（R4）。** manager/变量非线程安全；click/worker 线程直接调 = 与 `Update` 竞争。必须：场景线程独占，
   其它线程 Post；帧路径零锁；用户写只走一次原子 epoch。
4. **反向/取消跳变。** `SetValue(final)` 或"丢 track 留中间值"都会闪。必须：reverse 时间反演；**cancel 冻结当前值**
   （不回底层）；finish 落终值；三者 trace 容差写进自检。
5. **与 hover/press 现有 slot 冲突。** `AnimateSlot` 也是同一 manager 的写者，两个 storyboard 抢一个变量会抖。
   必须：channel owner 表，同通道只能一个 track；`AnimateSlot` 收敛为 Property `float` 通道；R7 的 90–120/140–180ms 不被改。
6. **完成回调在 tick 内触发。** 用户回调阻塞就顶穿 3ms；回调里再 `Animate()` 会改正在遍历的容器。必须：tick 只入队，
   帧尾固定点派发，带 generation；`onUpdate` 这种每帧回调不进 v1。
7. **控件销毁后 storyboard 仍持有裸指针。** COM 变量不 UAF，但 `void*` 属性指针/捕获 facade 的 setter/待派发回调会。
   必须：owner token+generation、销毁前 `CancelForOwner`、丢弃事件、销毁顺序在 `detach visual` 前（R9）。
8. **无限循环让 `HasRunningAnimations` 永远为真。** 60fps 空转、隐藏页照烧。必须：自有 active 计数（排除
   paused/hidden/不可见层/视区外），`NeedsContinuousRedraw` 只看它，空闲不 `Update`。
9. **动画触发全树重排或静态段重录。** 普通 setter = `MarkContentChanged`+`RequestLayout`，每帧重录/重排必爆；
   layout-managed `bounds` 还会被 `Arrange` 覆盖（动画静默丢）。必须：动画写 Property 但走 quiet dirty
   （视觉只 `dirty_`、布局只 `MarkLayoutDirty`）；`bounds` 动画先一次性 `layoutManaged=false`；独立预算/配额/降级。
10. **语义空洞就开工。** fill/cancel/reduced-motion/容量/时间基准/**R15 命中同步**任何一项没定就会各自发挥。
    必须：`SPI_GETCLIENTAREAANIMATION`、`FUSION_CAPTURE_FREEZE`、几何版本+命中索引失效、trace 全覆盖。

## 3. 对参考初稿（`Untitled-3.md`）的判定

| # | 点 | 判定 | 可执行理由 |
|---|---|---|---|
| D1 | `Schedule(0)`、`Update(elapsed)` | 否决 | UIAnimation 秒是全局绝对时间；0 已过期→首帧直接完成；elapsed 喂全局会倒拨时钟，现有 hover/进度条一起坏。改 `Schedule(now,&sr)`（delay 编进时间轴）+ 每帧一次 `Update(now)`，并查 `schedulingResult`。 |
| D2 | 每段 1 transition、每 channel 1 变量 | 必须改 | `M×(N-1)` transitions/次调用，100 动画 = 数千对象；改变量复用 + 每通道 1 个 interpolator；设上限与降级。 |
| D3 | `iterations>1` 标 TODO | 否决 | 前提错：Storyboard2 有 `RepeatBetweenKeyframes`（含 `REPEAT_MODE_ALTERNATE`/无限）；先迁 Manager2，别在 v1 上返工。 |
| D4 | `shared_ptr<Backend>` + `void*` | 否决 | App 容器也持 shared_ptr →"最后句柄释放即取消"永不发生；属性指针/setter 捕获 facade → 切页/关窗 UAF；改 owner token+generation 的弱句柄。 |
| D5 | 回调在 `Tick` 内 | 否决 | 渲染线程同步跑用户回调 → 阻塞顶穿 3ms；回调里 `Animate()` 改正在遍历的 vector；改固定队列、**帧尾**派发。 |
| D6 | 分量写回/合成 | 必须改 | `ui::Property` 无 `Set()`；两次 setter = 两次 dirty；必须先采完复合属性再一次 `ApplyAnimated`，并写死"后启动覆盖先启动"。 |
| D7 | 漏 fill/cancel/reduced-motion/上限/slot 冲突 | 必须补 | 全是契约项，不补就会在实现阶段各自发挥；见 §5/§1.6。 |
| D8 | API 形状 | 否决 | `Property<float> opacity{1.0f}` 当前不编译；`ui/gfx/color.hpp`/`ColorF` 不存在；`Widget` 基类不存在；`App::Animate(ScalarTarget, 8-optional keyframes)` 目标歧义。 |

## 4. 与 JS Web Animations 的映射差异

| 维度 | JS WAAPI | 本项目约束 | 处置 |
|---|---|---|---|
| 时间 | ms double、可 seek、`currentTime` 可写 | `std::chrono::milliseconds`，UIAnimation 绝对秒 | 裁剪 seek/写 currentTime；换算集中一处 |
| 属性寻址 | CSS 字符串 / computed style | 类型化 `Property<T>` 地址 + ChannelRegistry | 裁剪字符串名；**补齐**类型化 track |
| 值/插值 | 任意可插值 CSS、transform 串 | Lerp/Step 概念，`D2D1_COLOR_F` 等 | 裁剪 transform 串；**补齐** Step 语义 |
| 合成 | replace/add/accumulate + effect stack | 单写者、每帧一次写 | 只留 replace；**补齐**"后启动覆盖"契约 |
| fill | none/forwards/backwards/both/auto | Property + underlying 快照 | **补齐**四相位；auto→forwards |
| 事件 | finish/cancel/remove，异步 | 帧尾队列、场景线程、无锁 | **补齐**队列+generation；禁 Render 内派发 |
| 线程 | 单线程事件循环 | 任意线程写属性、渲染线程、R4 | **补齐**矩阵+Post；禁跨线程调 manager |
| 生命周期 | GC，动画可脱离元素存活 | 控件/窗口销毁必须立即断链 | **补齐** owner token + `CancelForOwner` |
| 循环 | fractional/Infinity/Alternate | Storyboard2 原生 repeat + interpolator | 整数/无限/Alternate；**裁剪** fractional |
| 布局 | width/height/top/left 可动 | 每帧全树/子树 Arrange、3ms | **支持**：Release ≤0.8ms / Debug ≤1.4ms、30Hz→冻结、段重录 ≤1/帧、R15 命中（§5） |
| 命中 | transform 不改变 DOM 命中 | R15：命中必须与动画后几何同步 | **补齐**几何版本、逆变换、索引失效 |
| 其他 | scroll timelines/commitStyles/spring | 无 | 裁剪 |

## 5. 前提：任意 `Property` 可动画（用户 2026-11-09 拍板）

**判断：支持（有预算与降级）。** 任何属性都可以成为**动画目标**，v1 一律写用户 Property；"可动画"≠"每帧重排"：
插值模式、预算、降级按类别分（下表）。本文 §0-4 的"布局拒绝"已作废。

### 5.1 通道分类

| 类别 | 例子 | 插值 | 写哪里 | 每帧代价 |
|---|---|---|---|---|
| 视觉 | accentColor、alpha、progress、scrollbarAlpha | Lerp | 用户 Property（帧首 commit，quiet dirty） | 直绘该控件（#5） |
| 布局 | `bounds/x/y/preferred*/stretch/min-max`（凡 Property） | Lerp | 用户 Property（Arrange 前，`MarkLayoutDirty`） | 子树/全树 Arrange + 段重录 ≤1/帧 |
| 阶跃 | text、items、selected、visible、enabled、layer、zIndex | Step | 用户 Property，offset 边界写 | 结构变更按 R4 合并到帧首 |
| 禁止 | `TextInput::text`（R5 唯一副本，不是 Property）、`parent`、只读属性、临时 Property、含指针的 T | — | — | 编译期/运行期拒绝 |

- `bounds` 在 layout-managed 控件上是布局**输出**：动画开始帧先一次性 `layoutManaged=false`，否则被 `Arrange` 覆盖；
  冻结/结束后保持显式 bounds（语义写进文档，用户可显式恢复布局管理）。`preferred*/stretch/min-max` 是布局输入，不需要 detach。

### 5.2 R1 切分与降级

- `Arrange()` 在 `UiHost::Render()` 内、`BeginDraw..EndDraw` 之间（已核实 `ui_window.hpp:737/763/773`），**计入 3ms**。
- 切分：布局 Release ≤0.80ms / Debug ≤1.40ms（`phases.layout` 记账），动画总增量 Release ≤1.2ms / Debug ≤2.0ms，
  留 ≥1.8ms 给页面；超时帧必须报 `phases.layout`、`rebuilds`、`ids`。
- 降级（按顺序）：① 同帧新增布局 track ≤1；② 连续 3 帧 `phases.layout` 超预算 → **布局降频 30Hz**（每两帧提交一次
  布局值，中间帧几何不变，命中索引与渲染同帧一致）；③ 再连续 3 帧超限 → **冻结**：停写、保持当前值、
  发 `Finished(Truncated)`、释放 storyboard、停帧；④ 动画期间静态段重录 ≤1 帧/次（整段平移重放），禁止成片 `#4`。

### 5.3 静态段与 `ids`

- 纯位移（x/y）不重录：命令列表按局部坐标录制、`DrawRenderCache` 平移重放，**不出 #4**。
- 尺寸变化（preferredW/H、容器高）→ 该控件 `NeedsCacheRefresh` 命中 `#4`，其所在静态段整段重录。
- 要求：`#4` 只允许出现在被动画控件及其所在段；无关段成片 `#4` = 布局抖动传到全树 = 失败。做法：动画期间该子树
  排除静态段（`HasActiveLayoutTrack` → 直绘/单独段），重录用"整段平移"重放、**≤1 帧/次**；结束一次重排+一次重录（允许一帧 #2）。
- `ids` 预期：布局动画帧 = 被动画控件 `#4` + 其所在段 `#4`；其余段 `#2/#3` 为 0；`segments`/`rebuilds` 不随动画帧数线性增长。
- 禁止用 `MarkContentChanged()` 让全量段失效；布局脏只置 `kLayoutDirtySize`。

### 5.4 连锁重排 / 脏传播

- 现状 `MarkLayoutDirty` 是宿主级布尔，一次 `Arrange()` 全树 O(组件数)：布局成本 ∝ 控件总数，不 ∝ 动画数。
- 连锁重排表（估成本用，实现后按实测替换）：

| 动画属性 | 重排范围 | 额外代价 |
|---|---|---|
| 叶子 `preferredW/H` | 祖先链 + 兄弟 | 该子树 Arrange；本控件段 `#4` |
| 容器 `preferredW/H` | 整棵子树 | 子树 Arrange + 子段重录（≤1/帧） |
| `stretch/min/max` | 父级 + 兄弟 | 父级 Arrange；叶子缓存不变 |
| `x/y`（layout-managed） | 布局会覆盖 → 需 detach | detach 后 0 重排 |
| `bounds`（layout-managed） | 同上 | detach 后 0 重排，命中按新几何 |
| `TextBlock::text`（Step） | 行数变 → 祖先链 | 子树 Arrange + 段重录；≤4 帧/秒 |

- 二选一（必须先选）：(a) v1 实现 `ArrangeSubtree(root)`，size 变化只重排祖先链+子树（推荐，先在 1000 组件下量收益）；
  (b) 不做子树则布局动画限 30Hz、布局 track ≤2，并接受全树 Arrange（按 §5.2 降级）。
- 脏传播上限：同一帧布局脏只允许一个根（后到合并）；父子同时有布局 track → 拒绝嵌套（`aver::verify` 可诊断）。
- **R15**：几何变化帧必须 `geometryVersion++` + 命中索引失效（帧首、输入派发前重建）；带 translate/scale/rotate 的
  命中先用**逆变换**映射回本地坐标；指针捕获期间按当前几何继续；被推动的兄弟同帧更新命中。
  命中索引全量重建按"动画控件数 ≤16"计费，超了改"动画子树 live bounds 命中"而非全量重建。

### 5.5 `lerp` 概念：逐分量 / 阶跃 / 编译期拒绝

| T | 模式 | 规则 |
|---|---|---|
| float/double | Lerp | 直接 lerp；int 用 double 中间值、提交时 round（不许每帧截断成阶梯） |
| `D2D1_COLOR_F` | Lerp | 逐 r/g/b/a；sRGB 分量线性、alpha 线性；预乘只在 brush 处统一 |
| `D2D1_POINT_2F/SIZE_F/RECT_F` | Lerp | 逐分量；rect 先归一化再 lerp（left≤right） |
| bool/enum/指针 | Step | offset 边界整体替换；`visible/enabled/layer/zIndex` 只允许 Step 且结构变更走帧首 |
| `TextStyle` | 混合 | color/fontSize Lerp；weight/style/align/locale/fontFamily/underline **Step**；只改颜色也必须走独立 color 通道，否则每帧重建文本 |
| `std::wstring` | Step | 整体替换（hold 到下一 offset），不逐字符；`TextInput::text` 拒绝（R5）；`TextBlock::text` 允许但每步重排+重录 |
| vector/容器 | Step | 整体替换；>16 元素或含 wstring 的 >4 帧拒绝（tick 内零分配） |
| 自定义 T | 概念选择 | `Animatable<T>` 特化 Lerp 或 Step；都没有 → 编译期拒绝，不做运行期擦除猜 |

- `Property<std::wstring>` 阶跃语义：到 offset 整体换字符串并保持到下一个 offset；无交叉淡化；空串合法。

### 5.6 配额：布局动画单独 4 条车道

- 视觉 track ≤64 / 视觉动画控件 ≤16；**布局 track ≤4**（单独计数），同帧新增布局 track ≤1；总 track ≤68。
- 理由：布局 track 成本 = 全树/子树 Arrange + 段重录，比视觉直绘贵 1–2 个数量级；64 条布局 = 每帧 64 次全树必爆。
- 超限 → 新 track 直接落终值（`Rejected/Truncated` 计数），不排队、不静默丢。
- 配额不是常数：先测 2000 组件下 `Arrange` 与 `#4` 段重录，按 `floor(0.8ms/实测)`（Debug 用 1.4ms）反推；未测前用 2。
  30Hz 降级期间不再新增布局 track；冻结后释放 storyboard 并计入 `layoutTruncated`。

### 5.7 ScrollView / TextInput / 内容驱动高度

- `ScrollView.contentHeight` 由布局写、不是用户输入：动画它会被下一次 `Arrange` 覆盖 → **禁止**作为目标（读时断言）；
  内容高度过渡只能动子项 `preferredHeight`，并接受 `contentHeight` 每帧重算、滚动条 `scrollbarVisibility` 跟着跑。
- `scrollOffset` 可动画，但每帧 clamp 到 `[0,maxScrollY]`；滚轮/拖动/键盘写入 → cancel（用户输入优先）；
  结束时不得留越界值（否则下一帧 clamp 跳变）。
- `TextInput` 高度内容驱动：`preferredHeight=0` 表示 auto；动画 0→X→0 会在两端跳回内容高。规则：内容驱动控件的
  `preferredHeight` 动画必须先显式 pin 一个 `>0` 的基准（把 auto 切成固定高，语义变化写进文档）；`TextInput::text`
  不是 `Property`，仍禁止（R5）。

### 5.8 反向/取消冻结

- 语义（裁定）：`cancel()` = **冻结当前值**（不回底层），`finish()` = 跳终值；JS revert 留未来 `cancel({.revert:true})`，
  v1 不做。v1 写 Property，冻结值天然持久：缓存重录一次即稳定，不会"卡半程"。
- 冻结布局值同样是 Property 值；layout-managed `bounds` 的冻结必须保持 `layoutManaged=false`，否则下一帧 `Arrange`
  用旧布局覆盖（表现为 cancel 后跳一下）。`preferred*/x/y` 无此问题。
- 反向按 §1.2 时间反演，起点是当前已提交值；布局通道的动画值必须在同帧 `Arrange` **之前**提交。

## 6. 对 A 稿（`docs/ANIMATION_API.md`）的评审

**总评：需大改。3 否决 / 6 必须改 / 1 接受。** 方向对（不建第二套时钟、一动画一 storyboard、句柄值语义、
静态段排除），但入队失败/句柄生命周期、`visual_` 双路径与 Property 裁定冲突、iterations 展开段数爆炸三处
按原文实现会直接坏；A 的"布局拒绝"已被用户拍板推翻（§5）。

1. **`Schedule` 时间基准 —— 必须改。** A 写 `Schedule(now)`，但没定义 `now` 来源/单位/是否与 `Update` 同一次采样；
   delay 也没说落 Schedule 还是时间轴。必须：帧首先取一次 `now = clock.NowSeconds()`（绝对秒、单调、可注入），
   `Schedule(now,&sr)`（delay 编进 `[0,delay]` hold 段），同 `now` 喂 `Update(now)`；检查
   `UI_ANIMATION_SCHEDULING_RESULT`（`INSUFFICIENT_PRIORITY`/`DEFERRED` 不能当成功）；不要用 0 当 startTime 哨兵。
2. **一动画一 storyboard + 单例 manager —— 接受（附条件）。** 多 storyboard 由每帧一次 `Update(now)` 统一推进，不会互相
   "各自推进"；A 把 `UIAnimationSystem::Update()` 从 `Render()` 移到帧首 pump 是对的（现在它在 `BeginDraw..EndDraw` 里）。
   条件：删掉 `Render()` 里那次 Update、断言每帧 `UpdateCalls==1`、证明 `AnimateSlot`/ProgressBar 仍逐帧有值（R7）。
3. **MPSC 满时 `animate()` 返回什么 —— 否决。** A 只给容量 256，未定义满/关闭后的返回与句柄状态；静默丢动画会让调用方
   等一个永不 finished 的句柄。必须：入队失败返回 `Rejected` 句柄（`finished=true/Rejected`）并计数；`Run()` 前队列归 App
   而非 engine（A 允许 Run 前调用，但那时 engine 还不存在）；句柄不存 `Engine*`（App 关闭即悬垂），只存 `TrackId+generation`。
4. **`Property` 写回与 `CommitFrame` 顺序 —— 否决（有两套写路径 + 线程模型不明）。** 裁定 v1 必须写用户 Property；
   A 同时保留"动画只是 WidgetCell 的又一个写者"（§2.1）与"视觉值落 `UIComponent::visual_`"（§2.5），两套落点会让
   Render/命中/布局读到不同来源（R15）。必须统一：`CommitFrame()`（用户 cell）→ `Advance` 采样后写同一个 Property
   （quiet dirty）→ `Arrange/Render/HitTest` 读同一份；`visual_` 最多是渲染期只读派生。另：矩阵把 Pump 与渲染读列为
   两线程，非原子字段直接竞争；钉死"场景线程 == 拥有 `UiHost` 的渲染线程（UI 线程只 Post）"。用户写被动画通道 = cancel。
5. **`cancel()` 冻结值从哪来 —— 必须改（裁定冻结，但 A 的实现会丢值）。** A 的 cancel 只停止写值；视觉值在 `visual_`，
   动画结束控件回静态段重录后 `visual_` 不再施加（A 的 §2.5/§2.6），冻结值丢失；验收 §6.3 又要求 cancel 后不再 #5，自相矛盾。
   改法即第 4 条：值写 Property，冻结值随 Property 持久，缓存重录一次即稳定；`visual_` 不得再独立写。
6. **`finished` 恰好一次 —— 必须改。** "storyboard FINISHED 或变量到 final 且无 pending"不可靠：Alternate/循环会多次到
   final；TRUNCATED 也不按 FINISHED 处理。必须只认 storyboard 状态（`GetStatus`/事件），`TRUNCATED→Finished(truncated=true)`；
   五条路径收敛 `FinishOnce(reason)`（A 这点对）；`finished` 原子发布。
7. **回调派发点 —— 必须改。** A 说"帧尾派发"，但 §2.1 第 5 步是 pump 内、`CommitFrame` 之后**同步**执行，不是帧尾，
   也没有回调队列：回调阻塞顶住渲染线程，回调里 `cancel()/animate()` 改正在遍历的 track 表。必须：pump 只入队固定容量事件
   （溢出计数丢弃）；`DrainEvents` 在 **Render 之后（帧尾）、`BeginDraw` 之外**，generation 校验；用户写在回调里改的属性
   下一帧才 commit（接受一帧延迟）；关窗/Detach 先丢弃该 token 的事件再释放。
8. **weak 控件引用 —— 必须改。** `DetachComponent` 三路径覆盖对，但 track 用裸 `UIComponent*` 做键，地址复用（ABA）会让新控件
   收到旧动画的写；句柄 `Engine*` 在 App 关闭后悬垂。必须：`ownerToken{id,generation}` + 析构时清 cell 绑定；写前校验 generation；
   `Property` 写路径检测 detach → 不写不 assert，计数 `staleWrites==0`。
9. **上限（6/32/64）与 3ms —— 必须改。** A 表里 `≤40µs/控件`、`≤0.5µs/track` 无实测（违反 R0）；16×40µs=0.64ms 与
   "总增量 ≤0.9ms"也对不上；`PushLayer(opacity)` 不是标量 API（要走 `opacityBrush`），200% 大控件成本未测。必须：先 spike
   量 8/16/32 个真实控件的 `SetTransform(+layer)+DrawImage` 与 2000 组件 Arrange；配额由 `floor(预算/实测)` 反推；
   未测前用保守值（视觉控件 ≤8、布局 track ≤2），超限落终值+计数写进契约。
10. **`iterations>1` 展开段数 —— 否决。** "循环 100 轮只是创建期多 100 段"只按 1 通道算；32 keyframes×10 轮×6 通道
    = 1920 transitions/动画，64 动画 = 122,880 条，manager Update/调度必爆 3ms，与 A 的 64 上限直接矛盾；`iterations` 用
    float 还有"半轮"未定义。必须：有限轮次折进 interpolator 的 `GetDuration`（1 条 transition），无限/Alternate 用
    `Storyboard2::RepeatBetweenKeyframes`（0 个/轮新对象）；或总段数上限（每动画 ≤256、每 host ≤4096）并拒绝超限；
    `iterations` 只接受整数或 kForever。

## 7. 最终五条红线（按仲裁）

1. **值必须写用户 `Property<T>` 且帧首 commit**：`CommitFrame` 之后、`Arrange/Render` 之前一次写；视觉/布局/命中读同一份
   （R15）；overlay 最多是未来优化，不是 v1 的写路径。
2. **一动画一 storyboard，只 `Schedule(now)`**：delay 编进时间轴（`[0,delay]` hold）；每帧全 host 一次 `Update(now)`；
   每帧 0 次 storyboard/变量创建；检查 `UI_ANIMATION_SCHEDULING_RESULT`。
3. **回调帧尾派发 + 控件销毁自动 cancel**：tick 只入队；Render 之后、`BeginDraw` 之外、锁外派发；owner token+generation；
   关窗前丢弃事件；句柄不拥有、析构不取消。
4. **布局动画有预算与降级**：`phases.layout` Release ≤0.8ms / Debug ≤1.4ms；连续超限 30Hz→冻结（冻结必须发
   `Finished(Truncated)`、释放 storyboard、停帧）；静态段"整段平移"重录 ≤1 帧/次；连锁重排按 §5.4 表；布局 track ≤4。
5. **动画改变几何 → hitIndex 同帧失效（R15）**：几何版本号 + 帧首失效/重建；带 translate/scale/rotate 的命中用逆变换；
   指针捕获按当前几何；被推动的兄弟同帧更新；点击当前位置命中、旧位置不命中。

**保留意见（不推翻裁定，必须写进实现契约）**：
- `Schedule(now)` 与"delay 进时间轴"等价，但 trace 必须能区分 delay 期间的值（hold）与第 0 帧，否则 `firstMs` 对不上。
- 30Hz 降频期间布局值两帧才变一次，`currentTimeMs` 仍按真实时间走；必须保证 `finished` 判据不因此漂移（以 storyboard/
  时间轴为准，不以帧计数为准）。
- 冻结若只"停写"而不终结 track，会让 `finished` 永不为真、`HasRunningAnimations` 永真；冻结必须是终态并释放资源。