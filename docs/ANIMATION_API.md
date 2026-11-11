# 动画 API（**唯一规范 · v1 终稿**）

> 本文件是唯一权威 API 规范；评审与反方意见存档在
> `docs/reviews/ANIMATION_API_REVIEW.md`（非规范，冲突时以本文件为准）。
> 定稿依据：两轮双 agent 对撞 + 用户裁决（任意 `Property` 可动画 / 写 Property、否决 overlay / cancel 冻结）。


> 前提：**没有可动画白名单——凡是 `Property<T>` 都能动画/过渡**，可插值性由 `lerp` 概念决定；
> 布局几何（`bounds/x/y/preferred*/stretch/min-max`）同样可动画。
> 约束：AGENTS.md R1（每帧 <3ms）、R4（线程/属性）、R6（数值 trace）、R7、R9（`userOnFrame → CommitFrame → Sync/Render`）、
> **R15（命中必须跟动画后的几何）**、R13/R14。相关：`docs/FRAME_SCHEDULING.md`、`docs/API_DESIGN.md` §3、`docs/THREADING.md`。

## 0. 定位

唯一入口是 `animate(Property<T>&, keyframes, timing)`；facade 的
`widget.animate({ .opacity=…, .x=…, .preferredHeight=… }, …)` 只是把字段映射到若干 `Property<T>&` 的语法糖。
底层仍是 UIAnimation：一条动画一条 storyboard、`Schedule(NowSeconds())` 一次、每帧 `Update(now)+GetValue`；
值写回走属性 setter，帧首 `CommitFrame` 之后布局/渲染/命中，三者用同一份几何。

## 1. API 形状

### 1.1 通用层（唯一路径）

```cpp
template <typename T>
Animation animate(Property<T>& target, std::initializer_list<KeyframeOf<T>> keys, Timing timing = {});
template <typename T>
Animation animate_to(Property<T>& target, T value, Timing timing = {});   // 单关键帧简写
```

```cpp
ui::Animation a = ui::animate(bar.value, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
                              { .duration = 1.2, .easing = ui::Easing::EaseInOut });
a.OnFinish([](const ui::AnimationFinish&) { /* … */ });
```

`KeyframeOf<T>` = `{ float offset; T value; }`；时间单位**秒**（与 `AnimateSlot` 一致，避免 ms/秒两套基准）。

### 1.2 facade 糖（映射到 `Property<T>&`，不新建第二套语义）

```cpp
auto a = box.animate({ { .opacity = 0.0f, .translateY = 12.0f },
                       { .opacity = 1.0f, .translateY = 0.0f } },
                     { .duration = 0.18, .easing = ui::Easing::EaseOut, .delay = 0.05 });
auto b = card.animate({ { .preferredHeight = 0.0f }, { .preferredHeight = 96.0f } }, { .duration = 0.22 });
```

`Keyframe` 每个字段是 `std::optional`，**只映射到同名 `Property<T>`**：
`opacity/x/y/scale/rotate`、`bounds/translate`、`preferredWidth/Height/stretch/min-max`、`color/accentColor`、
`text/title/items/selected…`。一次调用可含多条车道，但**共享同一时间轴**（同 start/duration/delay），
返回一个句柄（1..N 条 track），`progress`/`OnFinish` 按整体算。

### 1.3 关键帧规则

1. 属性并集：各车道的时间轴只由出现它的帧定义。
2. 缺端点：车道首帧之前用 `animate()` 时该属性的**当前值**；末帧之后保持末值（受 `fill`）。
3. `offset` 单调不减、缺省均分；显式与缺省混用时先定显式再填空档。
4. 单关键帧 = "当前值→该值"（JS 里是空操作，UI 里这个语义才有用，**有意差异**）。
5. 同帧同字段重复、offset 逆序 → 编程错误，`aver::verify`。

### 1.4 timing

```cpp
struct Timing {
    double duration = 0.30;                  // 秒；<=0 = 瞬时（一帧写终值 + 完成）
    double delay = 0.0;                      // 秒，从"被帧首消费的那一帧"起算
    Easing easing = Easing::Linear;          // 结构体：Linear/EaseIn/EaseOut/EaseInOut/CubicBezier/Steps
    float iterations = 1.0f;                 // kForever = -1
    Direction direction = Direction::Normal; // Normal/Reverse/Alternate/AlternateReverse
    Fill fill = Fill::Forwards;              // 默认与 Web 不同（回弹几乎总是 bug）
    int priority = 0;                        // 容量紧张时降级顺序，越大越先保
};
```

- **iterations 现行语义（v2 api/2 实测口径）**：
  - `iterations > 0` 且为整数、`≤ 16` → 有限轮次（构建期展开；`direction=Alternate*` 按奇偶翻转）。
  - `iterations < 0`（`kForever`）→ **真无限**：`IUIAnimationStoryboard::RepeatBetweenKeyframes`
    （Win7 起就有；本机 SDK 10.0.26100 + `UI_ANIMATION_REPEAT_INDEFINITELY` 实测可用）。
    一个"周期" = Normal/Reverse 1 轮、Alternate* 2 轮；`finished` **永不**置真；
    `progress` 归一化到**当前轮** 0..1；`Animation::iterationsCompleted()` 每轮 +1。
    原生 repeat 不可用（或 `FUSION_ANIM_LOOP_MODE=rebuild` 强制）时，按周期边界
    `Schedule(边界时刻)` 原地重建 storyboard（`AnimationRuntime::LoopRebuilds()` 计数）。
  - `iterations == 0`、非整数（2.5）、`> 16`、无限 + `duration<=0` → 显式 `Rejected`（不静默 ceil/截断）。
- **无限循环上的控制语义**（有测试）：`finish()` 停在**当前轮**终值（写回该轮末关键帧值，
  `progress=1`、`Completed{byUser=1}`）；`cancel()` 冻结在调用前最后一次提交值（`Cancelled`）；
  `reverse()` 退出循环，从当前值沿**当前轮**原路回到本轮起点（时长 = 本轮已播放时长），
  结束后 `Completed`。删除 owner（`DetachOwner`）→ 冻结、`callbacks=0`、`ActiveCount` 归零，
  **不派发**终态回调。
- `Seek` 不做（§9）；`reverse()` **v1 必须有**（语义见 §1.6）。
- **句柄槽复用**：`AnimationRuntime` 只有 256 个句柄 slot；大量短动画（例如逐帧淡出）
  会轮转复用 slot，旧 `Animation` 句柄随之失效（`finished()` 变 true、`cancel()` 无效）。
  场景线程 `StepTrack` 会清理"slot 已被复用"的孤儿 track（Abandon + 结束并回收），
  保证 `ActiveCount()` 与句柄状态自洽、孤儿不再写 Property；需要长期循环的调用方应
  检测 `finished()` 并重新 `animate()`（`ui_lifecycle_test` 的 HUD 演示循环即此模式）。

### 1.5 句柄 / 分组

```cpp
class Animation {
public:
    Property<float> progress;   // 0..1，只读；无限循环时 = 当前轮时间比例
    Property<bool>  finished;
    Property<uint64_t> iterationsCompleted;   // 已完成轮次（无限循环持续递增）
    Connection OnFinish(std::function<void(const AnimationFinish&)>);
    void cancel();              // 冻结在当前提交值（不回底层值，见 §11 裁定 3）
    void finish();              // 有限：跳末值；无限：停当前轮终值（都 + 完成）
    void reverse();             // 反向：以当前值为起点、剩余时长跑反序关键帧（§6，非时间反演）
};
ui::AnimationGroup g = ui::AnimationGroup::Parallel();  // 或 ::Sequence()
g.add(a); g.add(b); g.OnFinish(...); g.cancel();
ui::AnimationGroup s = ui::stagger(buttons, kf, { .duration = 0.18, .each = 0.04 });
```

句柄值语义（`TrackSet` = `owner + 属性地址` 列表 + `Generation`），不持 `shared_ptr`（R4）。
**句柄析构不取消**（与 `Connection` 同一取舍：`animate(...).OnFinish(...)` 链式写法必须有效）。

## 2. 可插值性：由概念决定

```cpp
template <typename T> concept Lerpable = requires(const T& a, const T& b, float t) {
    { ui::Lerp(a, b, t) } -> std::same_as<T>;
};
```

| T | 处理 |
|---|---|
| `float`/`double` | 线性，1 个 variable |
| `int` | 插值后 `lround`，**只在整数值变化时写**（否则每帧 dirty） |
| `D2D1_POINT_2F`/`SIZE_F`/`RECT_F` | 逐分量 2/2/4 个 variable → **一次 `target = T{…}`** |
| `D2D1_COLOR_F` | RGBA 逐分量（线性）→ 一次写 |
| `bool`/枚举/`wstring`/`vector` | **阶跃**：offset 处跳变，段内保持前值，只在跳变帧写一次 |
| 其它自定义类型 | 用户提供 `Lerp`（ADL）→ 逐分量；否则**编译期** `static_assert` 拒绝（不是运行时白名单） |

阶跃语义：`offset=0` 立即生效；`0<o<1` 在 `t>=o*duration` 的第一帧生效；`fill=None` 结束后回起始值（一次写）。

## 3. 与现有机制的关系

### 3.1 写回路径（动画不是第三套赋值）

```
任意线程                       帧首（场景线程）                         渲染线程
animate(p,kf,t) ──MPSC──► 1) engine.Pump()：Update(now)，每 track GetValue
                             2) 组装 T（复合属性一次写）→ p = T{…}      ← 走属性 setter
                             3) CommitFrame()（WidgetCell → Property）
                             4) Arrange() → 命中索引 → 绘制（BeginDraw..EndDraw）
                             5) 帧尾（EndDraw 之后）：先摘表，再派发 finish/cancel/reverse 回调（锁外）
```

**帧尾派发（定稿）**：`EndDraw` 之后、下一轮消息派发之前。三条硬约束：
(a) 派发前先把已完成的 track **从活跃表摘除**（同一动画的 `finished` 只派一次，`OnFinish` 里再 cancel 也不会二次）；
(b) 不持任何锁；(c) 回调里允许 `animate()`/`reverse()`/写属性——这些写入按常规语义在**下一帧** commit 生效
（回调里不重入布局/绘制，也不在本轮 drain 里递归派发，新事件留到下一帧）。

- **复合属性同一帧只写一次**：车道内先收齐全部分量，再一次 `p = T{…}`；分量分别写会撕裂（x 新 y 旧 + 两次 dirty + 两次重录）。
- **去重**：写前与该车道 `lastWritten` 比较，相等则不写（`bounds` 亚像素抖动、`int`/阶跃通道不重复置脏）。
- **用户写优先**：用户写一个正在动画的属性 → setter 置 `epoch`，下一帧 Pump 检测到 → 该车道动画**自动 cancel**
  （不发 finish，记 `Cancelled{byUser}`），此后以用户值为准。无锁，无双重值。
- 视觉通道（`opacity/translate*/scale/rotate`）落 `UIComponent::visual_`，渲染统一施加（变换矩阵 + opacity layer）。

### 3.2 一动画一 storyboard

- 每车道一个 variable（`(owner, channel)` 复用，0 新建）；一次 `animate()` **建一条** storyboard
  （`AddKeyframeAtOffset` + `AddTransition(var, tr, keyframe)`），`Schedule(NowSeconds())` 与 `Update(now)` **同一时钟**。
  `Schedule(0)` 是错的（"过去"→ 裁剪/直接跳终值）；`Schedule` 返回值必须查 `SUCCEEDED` 与
  `UI_ANIMATION_SCHEDULING_SUCCEEDED/DEFERRED`，`INSUFFICIENT_PRIORITY` 要降级计数，不能当成功。
- **每帧 0 次 COM 对象创建**；只用绝对 `now` 推进（禁止 `startTime_/elapsed` 自算：Pause/变速/一帧多 tick 必漂）。
- easing：内置 4 种 → 原生 transition；`Steps(n)` → `CreateDiscreteTransition`；`CubicBezier` → ≤16 段 linear 近似
  （一次性成本，误差 ≤0.4%，容差 ±0.005）。`CreateCubicBezierTransition` 落地前查 SDK，有则切换。

### 3.3 帧首顺序（R9 不变）

`userOnFrame → engine.Pump() → CommitFrame() → Arrange/命中/Render(EndDraw) → 帧尾回调队列`。
`Pump` 必须在 `CommitFrame` 之前（否则本帧提交上一帧的值）；`UiHost::Render()` 里现有的
`animationSystem_.Update()` 移到 Pump，同帧只调一次。帧尾派发需要平台层在 `RenderFrame` 末尾
（`EndDraw` 之后）调一次 `engine.DispatchFrameEnd()`——没有这个调用点，回调会退化成"下一帧帧首"。

## 4. 几何动画与命中（R15）

### 4.1 允许，代价明确

每帧写 `Property` → setter 标脏 → `RequestLayout()` → 帧首 `Arrange()` 重排 → 渲染 + 命中索引。

| 阶段 | 静止基线 | 布局动画帧上限 |
|---|---|---|
| `animate`（Update+取样+写回） | ~0 | ≤0.15ms |
| `layout`（重排+命中索引） | 0.05–0.15ms | **≤0.8ms Release / ≤1.4ms Debug** |
| `engine`+`endDraw` | 0.6–1.7ms | 余量 |
| 整帧 | 0.63–0.85ms | <3.0ms，`over=0` |

超限降级（不静默）：连续 3 帧 `layout` 超上限 → 隔帧提交（30Hz，trace `anim: degrade=layout30`）；
再连续 3 帧超 → 冻结在最后提交值 + `Rejected` + 一行 `utils::console`。

### 4.2 布局动画期间静态段不能被整段重录

Column 重排会移动**所有后续兄弟**，它们的段 `recordedBounds` 全不匹配 → 现状每帧整段重录（3.18ms/帧的同一类坑）。
对策（沿用现有 `DrawStaticSegment.offset`，推广一步）：

1. 段内条目**宽高不变且 (dx,dy) 相同** → 整段平移重放（`offset` 从仅 y 推广到 (x,y)），**零重录**。
2. 段内 delta 不一致 → 按 delta **分组拆段**。
3. 宽高真变了（目标自身）→ 因 `HasActiveTrack()` 已被踢出静态段，逐帧直绘（`#5`），原段拆成前后两段。
4. 期望读数：布局动画帧 `segments` 重录 **0–1 次**，`ids` 只有目标控件 `#5`，不出现成片 `#2`。

### 4.3 连锁反应表

| 被动画属性 | 连锁 | 备注 |
|---|---|---|
| `preferredHeight` | 父 Column 重排 → 后续兄弟下移 → 父高变 → ScrollView `maxScrollY` 变 | 兄弟位移是纯平移，走 §4.2 |
| `preferredWidth` | Row 剩余宽度重分配 → 兄弟宽度变 → 换行 → 内容高变 → **二次重排** | 单帧最多一次二次重排，trace `layout: pass=2` |
| `stretch` | 同 `preferredWidth`，幅度更大 | 只建议短动画 |
| `bounds`/`x`/`y` | 仅对**非 layout-managed** 控件有效；被 `Arrange()` 覆盖时 trace `anim: overwritten-by-layout` 并一次警告 | 不静默 |
| `scrollOffset` | 不重排控件，走"卡片内整段平移" | 最便宜 |
| `contentHeight` | `maxScrollY` 变 → 滚动条尺寸/位置变 | 每帧只夹一次 `scrollOffset` |
| `visible`/`enabled`/`text` | 结构/内容级 + 命中索引重建 | 阶跃，不建议逐帧 |

**内容驱动高度**：`preferredHeight` 存储的是"显式值（0=未指定）"；动画写显式值，t=0 起点取**当前生效高度**
（显式值或内容高度）。动画期间挂起内容自适应（`TextInput` 多行、`ImageFrame` 比例），`fill` 后终值为 0 才退回。

### 4.4 命中必须跟动画后的几何（R15，硬规则）

1. **同源**：`HitTest/CursorAt/PopupHitTest` 用**本帧已提交**的 `bounds_` + `visual_`；渲染用哪帧，命中就用哪帧。
2. **索引失效**：每控件一个 `geometryVersion`（`bounds/x/y/preferred*/visual` 任一提交值发生变化就自增）；
   `Pump/CommitFrame` 尾部比较 → 变了就 `hitIndexDirty_ = true`；**`Arrange()` 之后、本帧绘制之前**强制
   `RebuildHitIndex()`。几何变化的帧禁止复用上一帧索引。
3. **变换命中**：`local = InverseVisual(point)`（平移 → 绕中心缩放 → 旋转的解析逆，不做通用矩阵求逆），
   再走原 `PointInRect(bounds_, local)` 与 `FillContainsPoint(local)`；可视区即命中区。
4. **指针捕获**：捕获者按**当前**几何判 move/up；几何变化不影响捕获关系。
5. **布局连锁**：`Arrange()` 一次重排后，被推动的父/兄弟同帧更新 bounds → 同帧进索引（R15-5）。
6. **禁止**：动画期间禁用命中、结束再恢复、静止/动画两套近似矩形。
7. **成本（计入 R1）**：只有"几何变化帧"才重建；命中索引重建 ≤200 控件时 ≤0.10ms，超过则只重建脏子树 +
   空间网格局部更新；逆变换每次命中 ≤16 次、单次 <1µs，可忽略。预算表 §7。

## 5. 线程契约矩阵（R4）

| 操作 | 允许线程 | 同步机制 | 最坏阻塞 |
|---|---|---|---|
| `animate(Property<T>&, kf, t)` | 任意（含 `Run()` 前） | 无锁 MPSC 入队（64）+ 原子请求帧 | 一次 CAS + 定长拷贝（kf≤32、车道≤16） |
| 读 `a.progress`/`a.finished` | 任意 | 原子 load | 一次原子操作 |
| `a.cancel()`/`finish()`/`reverse()` | 任意 | 原子 `fetch_or` + 请求帧 | 一次原子操作 |
| `OnFinish` 订阅/退订 | 任意 | 现有 `Signal`（原子槽表） | 一次原子操作 |
| `engine.Pump()`（建 storyboard/取样/写回） | 场景线程（单写者） | track 表不加锁 | 0 |
| 写回 `Property` | 场景线程（Pump/CommitFrame 内） | setter 既有契约 | 一次赋值 |
| 帧尾回调 | 场景线程（`EndDraw` 之后、下一轮消息之前；先摘表再派发） | 固定容量队列，派发不持锁 | 0（用户耗时自担） |
| 渲染/命中读 | 渲染线程 | 已提交裸值 | 0 |

`animate()` 不碰 COM（manager 非线程安全）：调用线程只写队列，建 storyboard 在帧首；
这是"任意线程可调"与"COM 单线程"的折中，比强制 `ui::Post` 少一次搬运动作。

## 6. 生命周期 / 取消 / 完成

- **目标不是裸指针**：track 存 `owner`（仅作身份）+ 属性 setter 拷贝；**不存 `Property*`、不解引用 owner**。
  销毁走 `DetachOwner(owner)`：相关 track → `Detached`，清 setter，之后不再写值。
- **自动取消**：`UIComponent` 析构 + `WidgetFacade::OnHostDestroyed()` 两处都调 `DetachOwner`
  （覆盖组件先死 / facade 先死 / 宿关闭）。`Detached` **不派发用户回调**，句柄只变 `finished = true`。
- **完成恰好一次**：五条路径（Completed/Cancelled/Replaced/Detached/Rejected）收敛到一个 `FinishOnce(reason)`；
  **帧尾派发前先把该 track 从活跃表摘除**，因此完成瞬间再 `cancel()`、`cancel()` 两次、`OnFinish` 里再 cancel，
  都只回调一次，且不会在派发过程中被再次触发。
- **取消 = 冻结**（裁定 3）：停在最后提交值，不回底层值、不复位。`finish()` 才写末值。
  将来要 JS 的 revert 语义用 `cancel({.revert=true})` 增补，v1 不做。
- **反向 `reverse()`（v1 必须有，语义是"等价实现"）**：不是时间反演（storyboard 不能倒放），而是
  **以当前已提交值为起点、把本车道仍剩余的关键帧反序展开、跑剩余时长**（`duration × (1-progress)`）的新动画，
  挂在同一个句柄上（`progress` 归零重算，`finished` 仍只在最终完成时派一次）。
  可多次调用 = 来回：每次都对"当前车道剩余关键帧"再反序。`cancel()` 仍冻结。
  与 JS 的差异（写清，避免当 bug）：不保留原 `currentTime` 轴（`progress` 会重置），
  且 easing 不是时间镜像（每段仍按原 easing 正向跑，只有对称 easing 才与 JS 视觉一致）。
- **替换**：同车道新动画顶掉旧的 → 旧的立刻停写、`Replaced`；新动画首帧起点 = 当前已提交值（= R7 反向从当前进度）。
- **回调重入**：回调里可 `animate()`/`reverse()`/`cancel()`（只入队/置位，下一帧生效）；
  **禁止**结构变更（`Add/Remove`），走 `ui::Post<E>`。

## 7. 性能上限（超限 `Rejected`，不 assert）

| 限制 | 值 | 理由 |
|---|---|---|
| 单次车道数 | 16（`Rect`/`ColorF` 各算 4） | 一条 storyboard 的 transition 数 |
| keyframe / 车道 | 32 | 创建成本 ∝ 段数 |
| storyboard 段数 `M×(K-1)×R` | ≤256 | 每段 3–10µs → 一次性 ≤2.5ms |
| 全局活跃 variable | 128 | `Update()` 成本 ∝ 活跃 variable 数（**与段数无关**） |
| 单帧新建车道 | 8 | 多出的排队到下一帧 |
| 同时动画控件 | 16 | 每个一次直绘（≤40µs Release） |
| 几何变化帧的命中索引重建 | ≤0.10ms/200 控件 | 见 §4.4-7；只重建脏子树 |

- 无活动 track：`engine.HasActive()` 一次原子 load，pump 早退；静止 `peakMs` 与基线差 ≤0.02ms。
- 帧唤醒：`NeedsContinuousRedraw() = NeedsRedraw() || HasRunningAnimations() || engine.HasActive() || HasPendingFrameTicks()`；
  第三项覆盖 delay/组等待（此时 manager 可能 IDLE）；隐藏页/滚出视区不计入。全部完成 → 计数归零 → `HybridWait(INFINITE)`。
- `reduced-motion`：`FUSION_REDUCED_MOTION=1` 或系统动画开关关闭 → 直接写终值 + 一帧内 `Completed`。

## 8. 验收口径（R6）

1. **数值 trace**：`FUSION_ANIM_TRACE=1`，每帧一行
   `anim: id=7 ch=opacity n=12 t=0.200 prog=0.412 v=0.812 target=1.000 status=running`，走 `utils::console`；
   ≥5 个严格单调中间值，末值 ±0.005。
2. **布局动画**：`preferredHeight` 0→96，兄弟 `y` 出现 ≥3 个严格递增中间值；目标控件只有 `#5`、`segments` 重录 ≤1/帧。
3. **R15 命中**：`x` 0→200 动画到 ~50% 时点**新**位置命中、点**旧**位置不命中；
   `preferredWidth` 动画中按新边缘判定；`translate/scale` 动画中命中点跟随；动画结束后与静止态同点为同一 id。
4. **反向从当前进度**：t≈50% 反向 → 首帧值 = 反向瞬间值（差 ≤0.01），此后单调反走。
5. **`reverse()`（v1 必测）**：正向跑到 50% 调 `reverse()` → 值单调回落且**不从 0 重启**；
   再调一次 `reverse()` → 重新朝终点走（可来回）；期间 `cancel()` 仍冻结。trace 里每次 `reverse`
   记一行 `anim: id=.. action=reverse from=0.42 to=0.00 dur=0.09`。
6. **取消冻结**：`cancel()` 后连续 3 帧读数完全相同（diff=0），且不再 `#5`。
7. **回调恰好一次**：覆盖"完成瞬间 cancel"、"cancel 两次"、"`OnFinish` 里再 cancel"，均为 1；`Detached` 为 0；
   回调里写属性/起动画 → 下一帧生效，`callbacksInsideDraw == 0`。
8. **`over=0`** 双配置，报 静止/滚动/切页/布局动画/命中重建 五组 `firstMs/peakMs/wallPeakMs/over`。
9. 关窗 <2s；`aver::verify` 不触发；demo 自带 `ProgressBar` 仍在动（R7）。

## 9. 不做 / 延后

| 项 | 理由 |
|---|---|
| `Seek(t)` / 运行期 `playbackRate` | storyboard 不支持 seek/变速；重建成本 = 一次完整创建 |
| `reverse()` 的**时间反演**语义（保留 currentTime、playbackRate=-1） | v1 的 `reverse()` 是等价实现（§6）；要真反演得自建采样时钟 |
| `OnUpdate` 每帧回调 | 等于把任意用户代码塞进 3ms；只读 `progress` |
| `composite: add/accumulate` | v1 只 replace；加法合成需多轨求和 |
| presentation overlay（B 的隔离方案） | v1 写 `Property`（裁定 2）；overlay 只作为未来性能优化，且必须先解决 R15 同帧一致 |
| 物理弹簧/SVG morph/逐字动画/滚动驱动/FLIP | 另一套模型 |
| `cancel({.revert=true})` / `co_await finished` | 语义增补，非 v1 |

## 10. 对参考初稿（`Untitled-3.md`）的取舍表

| # | 初稿 | 判定 | 理由 / 新方案 |
|---|---|---|---|
| 1 | `Schedule(0)` + `Update(elapsed)`（自算 startTime） | **否决** | 两套时间基准；UIAnimation 秒是全局绝对时间。改 `Schedule(NowSeconds())` + `Update(now)`（§3.2） |
| 2 | `TimeUnit=milliseconds` 却按秒调度 | **否决** | API 统一用秒，只在内部边界转换（§1.1） |
| 3 | 每段一 transition、每 channel 一 variable | **接受** | 正确；补上限 `M×(K-1)×R ≤256`；`Update()` 成本 ∝ variable 数、与段数无关（§7） |
| 4 | `iterations>1`/`Alternate` 标 TODO | **否决** | Manager2 原生 `RepeatBetweenKeyframes`；不可用则展开（R≤8）+ 双 storyboard 交叠（§1.4） |
| 5 | `Seek` 标 TODO | **接受延后** | 重建 storyboard 成本高，v1 不做（§9） |
| 6 | `CreateCubicBezierTransition` | **待验证** | 不确定存在；不可用走 ≤16 段 linear 近似，接口不变 |
| 7 | `shared_ptr<Backend>` + 最后句柄取消 | **否决（致命）** | 不保存句柄=语句结束就取消；且悬垂。句柄值语义、析构不取消（§1.5） |
| 8 | Backend 持 `void* propertyPtr`/控件裸指针 | **否决** | 悬垂。改 owner 身份 + setter 拷贝 + `DetachOwner`（§6） |
| 9 | `OnUpdate` 每帧回调 | **否决** | 用户代码进 3ms 预算；改只读 `progress` |
| 10 | `OnFinish` 在 Tick 内直接调 | **部分接受** | 改帧尾队列 + 快照遍历（避免遍历中改表） |
| 11 | 复合属性"先收集再一次 set" | **接受并加强** | 一条车道一次写、一次 dirty（§3.1） |
| 12 | `width/height` 可动画 | **接受（用户裁决）** | 我上一版"布局属性静态拒绝"**作废**（§4） |
| 13 | `rotate` 弧度、`Widget::Animate` 大写、`App::Animate(std::function)`、`fill` 默认 None、属性白名单 | **否决**（5 条） | 度制 / R29 小写动作 / `Property<T>&` 模板 / `Forwards` / 概念代替白名单 |
| 14 | 多动画同属性"后启动覆盖先启动" | **接受** | 细化为车道规则 + `Replaced` 回调（§6） |

## 11. B 评审回应表（`docs/ANIMATION_API_REVIEW.md`）

**已由需求方裁定，不再是开放问题（B 需同步修订红线）**：
(a) **布局通道不拒绝**——`bounds/x/y/preferred*/stretch/min-max` 全可动画，采纳本文 §4 的成本/降级/整段平移；
B 的成本论证保留为"约束与降级依据"，结论改掉。(b) **写 `Property`，不用 presentation overlay**——
overlay 会让渲染/命中与属性脱节，违反 R4 与 R15；overlay 只能进"延后优化"(§9)。
(c) **`cancel()` 冻结在当前值**（不回底层值），`finish()` 跳终值，验收=连续 3 帧同值。

| # | B 的条目 | 判定 | 修订后的条款 |
|---|---|---|---|
| B1 | 类型化 `track(prop, keys)` + 变参，无 `widget.animate(8 个 optional)` | **部分接受** | `Property<T>&` 即类型化 target（§1.1）；facade 糖保留（用户要求），但只做"字段→Property"映射，无第二套语义（§1.2） |
| B2 | 升级 Manager2/Interpolator2，每通道 1 transition，变量复用，每帧 1 次 Update | **接受** | 写入 §3.2/§7；落地前验证 SDK 代际，不可用则退回"每通道多段 transition"（上限不变） |
| B3 | 动画只写 overlay，不写用户 `Property` | **否决（裁定 b）** | 写 `Property`；`epoch` 检测用户写（§3.1）保留 |
| B4 | 布局几何 v1 静态拒绝 | **否决（裁定 a）** | §4 全节；`avg layout ≤0.8ms` + 降级 |
| B5 | 回调"下一帧帧首、`CommitFrame` 之前" | **驳回时机、接受约束** | 改**帧尾**（`EndDraw` 之后，父定稿）：不持锁、派发前先摘表、回调里可 `animate()`/写属性（下一帧生效）；`callbacksInsideDraw == 0` |
| B6 | `offset` 缺失用 underlying、`fill` 四相、`duration==0` 落终值 | **接受** | §1.3/§1.4 |
| B7 | `reverse()` = 时间反演；`cancel` 回 underlying | **否决其 reverse 语义、保留 reverse 能力** | v1 有 `reverse()`，但=以当前值起步、剩余时长反序关键帧（§6）；`cancel` 冻结（裁定 c） |
| B8 | 用户写动画通道 → 取消该 track（epoch） | **接受** | 写入 §3.1；记为 `Cancelled{byUser}`，不派发 finish |
| B9 | 动画值只 `MarkDirty`，**不** `MarkContentChanged`、**不** `RequestLayout` | **分档接受** | 视觉通道：只 `MarkDirty` + `#5` 直绘；布局通道：必须 `RequestLayout`（用户要求），走 §4 预算 |
| B10 | `Schedule` 返回值必须查 `INSUFFICIENT_PRIORITY/DEFERRED` | **接受** | 写入 §3.2，降级计数不静默 |
| B11 | `RepeatBetweenKeyframes` 原生循环 | **接受（优先）** | 可用则用；否则展开 + 双 storyboard（§1.4） |
| B12 | 隐藏/滚出视区暂停采样 + 自有 active 计数 | **接受** | 写入 §7 帧唤醒 |
| B13 | `animate()` 只能场景线程，其它线程必须 `ui::Post` | **否决** | R4：任意线程可写属性，`animate()` 只入队不碰 COM（§5），比 Post 少一次搬运 |
| B14 | 容量上限 + 按 `priority` 降级 + `truncated` 不静默 | **接受** | 写入 §7（含 `priority`） |
| B15 | tick 内只入队，`DrainEvents` 派发，`onUpdate` 不进 v1 | **接受** | §3.3/§6（派发时机按 B5 调整） |
| B16 | 复合属性一次 `ApplyAnimated(T)`，`writesPerPropertyPerFrame <= 1` | **接受** | §3.1，加自检计数 |
| B17 | owner token + generation，销毁前 `CancelForOwner` | **接受** | §6（`DetachOwner`），并覆盖 `OnHostDestroyed`/组件析构两处 |
| B18 | reduced-motion 走 SPI + `FUSION_CAPTURE_FREEZE` 固定步长 | **接受** | §7 |
| B19 | transform 与命中测试"进 v1 前先定契约" | **已定（R15）** | §4.4：逆变换命中 + `geometryVersion` 同帧失效 |
| B20 | 红线：单时钟/单 Update/单通道单写者；生命周期归宿主；无限动画不空转 | **接受** | §3.2/§5/§6/§7 |

**仍待收敛（不影响定稿，落地前定）**：
车道 = `Property` 地址（同一属性被两个 facade 视图共享时是否算同一车道）；
`Rect` 四分量 vs 语义分量（left/top/width/height）哪个更符合布局动画直觉；
`kForever` 双 storyboard 交界的取证方式（trace 要能看到第 R 轮与 R+1 轮无跳变）。

---

## 12. Transition（隐式过渡，api/3 落地版）

回答"怎么只用 animate？transition 呢？"：`animate()` 是**显式**播放一条关键帧序列；
`transition()` 是给属性配一条**隐式**规则——之后用户/业务直接写属性（`widget.opacity = 0.2f`）
就从当前值补间过去，不需要每次手写 keyframes。

### 12.1 API

```cpp
struct TransitionTiming { double duration = 0.18; double delay = 0.0; Easing easing = Easing::EaseOut; };

struct TransitionSpec {            // 设了哪个字段就为哪个属性开隐式过渡
    std::optional<TransitionTiming> opacity, x, y, width, height,
        translateX, translateY, scale, rotate, background, foreground;
};

// facade（WidgetFacade / 所有控件）
Transition widget.transition(const TransitionSpec&);                 // 语法糖：字段 → facade Property
template <typename T> Transition widget.transition(Property<T>&, TransitionTiming);  // 通用
void widget.clearTransition();      // 只清 spec，不动正在跑的过渡
void widget.transitionCancel();     // 停掉隐式过渡，值冻结在当前提交值

class Transition { bool Active() const; };   // 句柄：本次绑定到的通道是否还有过渡在跑
```

`width/height` 映射 `preferredWidth/preferredHeight`。`background/foreground` 没有统一的 facade
颜色通道，保留字段以固定 API；颜色过渡用 `transition(Property<D2D1_COLOR_F>&, timing)` 绑到具体
颜色属性（如 `TextBlock::accentColor`）。

### 12.2 语义（逐条）

1. **隐式过渡**：属性被**外部写**（用户代码/业务逻辑）时，不直接跳变，而是从**当前值**补间到新值；
2. **首次赋值不动画**：配置后**第一次**外部写视为初值（`primed` 状态，直落）；控件初始值与
   首次 commit 的 layout 写不经过 facade 写拦截器，天然不触发；
3. **中途改目标**：新写立即改写目标，从当前值重起一条过渡（旧过渡作废），值连续（首帧写当前值）；
4. **显式 `animate()` 优先**：`WidgetFacade::animate()` 先取消该属性的隐式过渡并暂停隐式接管，
   动画结束（Completed/Cancelled/Replaced）后恢复；
5. **动画自身写值不回环**：过渡与显式动画都只写 `PropertyAccess::Writer` 的**原始 setter**，
   不经过写拦截器 → 不会触发新的过渡；
6. **布局写不回环**：`Arrange()` 写的是 detail `Property`，不经过 facade 拦截器；
7. **cancel/freeze**：`transitionCancel()` 后值冻结（连续 3 帧同值）；`clearTransition()` 只清 spec；
8. **reduced-motion**：`AnimationRuntime::ReducedMotion()` 为真（`FUSION_REDUCED_MOTION=1` 或系统
   关闭动画）时直接落终值，不产生中间帧；
9. **同一属性同时只有一条隐式过渡**（每属性一个通道，新写替换旧过渡，不叠加）；
10. **线程**：`transition()` 配置任意线程可写（timing 用原子发布）；过渡在帧内采样（见 12.3）。

### 12.3 采样驱动（为什么不是"每个属性一条 animate"）

`AnimationRuntime` 单帧最多接收 16 个提交请求（`kMaxQueuedRequests`），100 个控件同时过渡时
逐属性 `animate` 会被**显式拒绝**（Rejected）。落地实现是一个进程级 `TransitionPump`：
一条无限循环动画当"帧钟"（每帧写一次 pulse），Pump 在 pulse 的写回调里按 wall clock 采样全部
活跃通道；没有活跃过渡时帧钟立即取消，窗口回到空闲。代价：100 个同时过渡只占 1 个动画槽。

### 12.4 线程契约

| 操作 | 允许线程 | 同步机制 | 最坏阻塞 |
|---|---|---|---|
| `transition()/clearTransition()/transitionCancel()` | 任意（首次绑定建议 UI 线程） | timing 原子发布 + Bind 自旋 | 一次 Bind |
| 属性外部写 | 任意 | 每属性 `starting` 原子标志串行化 | 一次 start（不重入，不持锁） |
| 采样（帧内 Pump） | 场景线程 | from/to seqlock 双槽 + 原子时间 | 0（不持锁） |
| `Transition::Active()` | 任意 | 原子 bool | 0 |

### 12.5 验收（`ui_transition_test`，真实窗口，结果写 `ui_transition_trace.txt`）

| 用例 | 判据 | 实测（Debug / Release） |
|---|---|---|
| opacity 1→0，200ms | 中间值 ≥3、总时长 180–230ms、终值精确 0 | 12 个中间值、219.4 / 221.5ms、0.000000 |
| 初始赋值不触发 | `Active()==false`、值=1 | pass |
| 中途改向（40% 时 0→1） | 相邻帧差 ≤0.08、终值 1 | continuous=1 |
| 显式 `animate()` 覆盖 | 隐式 `Active()==false`、显式终值胜出 | final=0.500000 |
| `transitionCancel` | 连续 3 帧同值 | frames=3 |
| reduced-motion | 无中间帧、直接落值 | intermediates=0 |
| 100 控件同时过渡 | `over=0`、关窗 <2s | over=0、22.2ms |
| 双配置 | Debug/Release exit=0 | 均 0 |

抑制回环的做法固定为两条：**内部写绕过写拦截器（原始 setter）** + **显式 animate 暂停隐式接管**；
两者都有上面的数值用例守着，不靠"应该不会递归"。