# 渲染循环：要不要画、何时醒、画多久

这份文档只讲一件事：**渲染线程每轮循环到底在回答哪几个问题**，以及每个问题背后
哪个函数说了算。搞混它们，就会出现"该闪的不闪"（第二十条）或"没动画却 60fps 空转"
（第十三条/第十五条）这类问题。

对应代码：`include/platform/ui_window.hpp` 的 `Run()`（循环主体，约 890–980 行）、
`include/ui/core/host.hpp` 的 `NeedsContinuousRedraw()` / `NeedsRedraw()` /
`HasPendingFrameTicks()` / `NextScheduledFrame()`、`include/ui/core/concurrency.hpp` 的
`FutexEvent`。

---

## 0. 三个问题，别混为一谈

| 问题 | 谁回答 | 输出 |
|---|---|---|
| ① 这一帧要不要画？ | `shouldDraw`（`ui_window` 局部变量） | 画 / 不画 |
| ② 不画的时候睡多久？ | `NextScheduledFrame()` + 三档规则 | `WaitOnAddress` 的超时 |
| ③ 一帧画多久？ | `BeginDraw..EndDraw` 的线程 CPU 时间 | R15 的 `peakMs` / `over` |

问题 ① 和 ② 常被混着说，但它们的数据来源完全不同：
① 看的是"**此刻**有没有人要求出帧"（一堆布尔值），
② 看的是"**未来**最近一个到点时刻"（一张有序表）。
为 caret 让 ① 恒真，会拖整机进 60fps；只改 ② 而不改 ①，到点了也不会画——
第二十条就是这么踩出来的。

---

## 1. 循环骨架与线程模型

```cpp
while (!quit) {
    const LONG signal = state.wake.Capture();          // 先取序号，再干活（防丢唤醒）
    while (state.commands.pop(cmd)) DispatchCommand(state, cmd);
    if (resizedThisPass) ResizeSwapChain(state);
    if (state.hooks.onFrame) state.hooks.onFrame(*state.host);

    const bool animating = host->NeedsContinuousRedraw() || hooks.wantsFrame();
    const bool shouldDraw = animating || resizedThisPass
        || redrawRequested.exchange(false) || resizePending;
    if (shouldDraw) RenderFrame(state);

    state.wake.HybridWait(signal, spinUs, timeout);      // 见 §4
}
```

线程分工（与 demo 一致）：

- **UI 线程**：纯消息泵。只同步做两类事——系统要求立即回答的消息
  （`WM_NCHITTEST` / `WM_NCCALCSIZE` 等），以及"窗口线程专属"的系统调用（插入符）。
- **渲染线程**：拥有 `UiHost` 与全部 GPU 资源。排空命令 → 需要时画一帧 → `Present` → 等唤醒。
- **两线程的唯一通路**：`FutexEvent`（`Notify` / `Capture` / `HybridWait`）+ 命令队列。
  场景与组件的读写都在渲染线程，UI 线程只 `PostCommand`；唯一例外是自检钩子
  （`FocusComponentForTest`），它走的是真实聚焦链路，不是伪造输入。

---

## 2. 问题①：这一帧要不要画

```cpp
bool NeedsContinuousRedraw() const {
    return NeedsRedraw() || animationSystem_.HasRunningAnimations() || HasPendingFrameTicks();
}
```

| 分量 | 回答什么 | 典型来源 |
|---|---|---|
| `NeedsRedraw()` | 有脏区/几何变化/缓存脏了，**内容变了** | 悬停、点击、布局变化、滚动 |
| `HasRunningAnimations()` | Windows UIAnimation 里**有补间在跑** | 悬停淡入、展开、进度条、tabs 指示条 |
| `HasPendingFrameTicks()` | 有组件**按自己的时间轴**要帧（非补间驱动） | caret 闪烁相位、Spinner、滚动条淡出、chips 惯性 |

前两个不看单个控件（一个是全局脏标志，一个是 UIAnimation 管理器状态），第三个必须逐个问
——它是**派生状态**而不是事件，见 §3.6。注意 `||` 是短路的：**只要前两项有一个为真
（有脏区、或有补间在跑），第三项根本不会被调用**。这一点决定了它的真实成本（§3.3）。

---

## 3. `HasPendingFrameTicks()` 到底在干什么

### 3.1 定义

```cpp
// host.hpp
bool HasPendingFrameTicks() const {
    for (const auto& component : components_) {
        if (component && component->Visible()
            && ComponentPaintsInViewport(*component)
            && component->WantsFrameTick()) {
            return true;          // 任意一个组件说"我还要下一帧"，这一帧就得画
        }
    }
    return false;
}
```

`UIComponent::WantsFrameTick()` 默认是 `IsAnimating()`，但有 7 个控件覆写它：

| 控件 | 什么时候返 true（照抄实现里的条件） | 为什么脏区顶不了 |
|---|---|---|
| `TextInput` | caret 翻转时刻已到 / 补间在跑 / 横纵滚动受显 / 拖动自动滚 | caret 相位是时间函数，不点鼠标也会变 |
| `ProgressBar` | `IsDynamic()` | 值由宿主每帧推进，没有外部事件 |
| `ChipStrip` | `IsAnimating()` / 横向滚动受显 / 滚动条不透明度 > 0.01 / 滚动条悬停·拖动 | 淡出与惯性都在逐帧变 |
| `ComboBox` | `IsAnimating()` / `HasOpenPopup()` / 弹层滚动受显 / 弹层滚动条状态 | 展开进度逐帧变 |
| `ImageFrame` | `IsAnimating()` / 横纵滚动受显 / 滚动条待淡出 | 同上 |
| `ListBox` | `IsAnimating()` / 滚动受显 / 滚动条不透明度·悬停·拖动 | 行高亮补间逐帧变 |
| `ScrollArea` | `IsAnimating()` / 滚动受显 / 滚动条不透明度·悬停·拖动 | 滚动条淡出逐帧变 |

关键点：**视区剔除在这里做**。`Visible() && ComponentPaintsInViewport()` 先判断，
否则一个滚出屏幕的 Spinner 就能让窗口永远 60fps（第十五条）。

### 3.2 谁在依赖它

只有一处调用：`NeedsContinuousRedraw()`（`host.hpp:1373`）。而
`NeedsContinuousRedraw()` 被渲染循环用来同时决定**要不要画**和**睡多久**
（`ui_window.hpp:929`、`:958`）。

也就是说：**它不是"诊断用"的查询，而是整条"停帧/续帧"逻辑的输入**。
把它改错，表现就是"停不下来"或"该动的不动"，而不是某个数字难看。

### 3.3 代价（实测）

自检里加了一条探针（`FUSION_GALLERY_SELFTEST=1`，一次性，20k 次调用）：

```
Release: gallery: frame-tick scan components=156 nsPerCall=178.3 ops=20000
Debug:   gallery: frame-tick scan components=156 nsPerCall=1379.0 ops=20000
```

- 场景里 156 个组件（画廊 17 页全在 `components_` 里，隐藏页也要过一遍 `Visible()`），
  单次 `NeedsContinuousRedraw()` = **约 0.18–0.26µs**（Release，多次取样 178–256ns）。
- 60fps 下就是 0.26µs × 60 ≈ **16µs/秒**，占一个核约 0.002%。
- Debug 没内联，同一探针 1.4–4.5µs/次（机器负载不同差三倍），量级仍是微秒，
  不改变"这个扫描不是瓶颈、去掉它要动一遍各控件不划算"的结论。
- 复杂度是 O(组件数)：每个组件一次 `Visible()` + 一次视区判断 + 至多一次虚调用，
  `TextInput::WantsFrameTick()` 还会拿一次 `shared_lock`。

**它不是每帧都跑。** 因为 `||` 短路，走到 `HasPendingFrameTicks()` 的前提是
"没有脏区、也没有补间在跑"——也就是**正要决定睡多久**的那一刻。真在 60fps 画动画的
那段时间，前两项为真，这里一次都不进。而且一旦有控件要帧，通常在前几个组件就命中返回，
比全扫更低。所以：

| 口径 | 数字 | 占什么的比例 |
|---|---|---|
| 单次全扫（156 组件） | 0.18–0.26µs | 一帧 1.23ms 的 0.02% |
| 假设每秒全扫 60 次 | 11–16µs/秒 | 单核 0.001–0.002% |

**它不在 R15 的 3ms 预算里。** 预算是 `BeginDraw()..EndDraw()`，而这一问发生在
`BeginDraw()` 之前。正因为它藏在预算之外、"看起来不慢"，才单独加了这条探针，
而不是靠"峰值没超"下结论。

对比：同一份代码里，若把"什么时候醒"也做成遍历（第一版就是），那是每轮循环再来一次
同样量级的扫描，而"到点事件"通常只有 0~1 个——这就是改用有序表的动机（§4.2）。

### 3.4 什么时候它会变成瓶颈

风险轴不是 n，而是**"取锁的谓词 × n"**：

- `TextInput::WantsFrameTick()` 会拿一次 `shared_lock(textMutex_)`
  （`text_input.hpp:405`），而 UI 线程写文本时拿的是写锁。
- 现在一页里输入框只有个位数，所以没事；如果哪天出现"几百个输入框"的页面
  （表格每行一个），或者 UI 线程频繁持写锁，这里就从 0.2µs 级跳到几十 µs 级，
  并且会变成两个线程的争锁点——那时它才真的会咬预算。
- 纯 n 的线性不足以构成风险：5,000 个组件 ≈ 6µs/次，相对 3ms 仍是 0.2%。

换句话说：**要担心的是"每个组件的谓词要不要加锁/做重活"，不是"组件有多少"**。
新增控件时若 `WantsFrameTick()` 里要碰锁或做重活，请先看这条。

### 3.5 为什么保留遍历（以及"要去掉该怎么做"）

要去掉这个扫描只有两条路，各有代价：

1. **把状态变成事件**：每个覆写者在自己状态翻转时通知宿主
   （`OnFrameTickWanted(this)` / `OnFrameTickIdle(this)`），宿主维护一张有序索引，
   常态查询 O(1)/O(log n)。代价是 7 个控件里**每条会改变这些状态的分支**
   （悬停、拖动、滚动受显、补间完成、失焦、弹层开关、`IsDynamic()` 翻转）都要接一条边，
   漏一条就是"该动的不动"（画面冻住）或"永远不停"（空转烧电），而这类故障只在特定
   交互序列下复现，测试覆盖成本高。收益是 11–16µs/秒。

2. **从动画侧推导**：宿主本来就有 `HasRunningAnimations()`，能覆盖
   `IsAnimating()` 那一部分。但覆盖不了非动画需求：滚动条淡出到 0 之前、
   悬停/拖动标志、弹层状态、`ProgressBar::IsDynamic()`——这些正是 §3.1 表里
   "为什么脏区顶不了"那一列的内容。

当前判断：**保留遍历，把它量出来**（§3.3–3.4），并在新增控件时守
"谓词别加锁、别做重活"这条。真要换，正确顺序是：先给每个覆写点补自检
（现有自检覆盖 caret 闪烁与焦点相位），再上索引，别直接动。

> 2026-11 试过一版"绘制时顺带汇总 + 入睡前全量核对"的 O(1) 缓存位方案：
> 常态查询确实变 O(1)，但需要额外一条"核对"路径兜底，且缓存失效点不好证明，
> 最终没有采用。记在这里，避免下次再从零想一遍。

### 3.6 为什么它只能是一个扫描

这是本节最容易被问的问题："为什么不能查一次表？"

因为 `WantsFrameTick()` 是**派生状态**，不是事件：

```cpp
// 条件全部来自组件私有成员
focused_ && (caretOpacityAnimation_.IsAnimating() || now >= nextCaretBlinkToggle_)
    || IsAnimating() || HorizontalScrollRevealActive() || VerticalScrollRevealActive()
    || dragAutoScrollDir_ != 0
```

- 宿主看不见这些成员（`private`），也就无法预先知道谁会变；
- 没有任何"我刚想要帧 / 我刚不想要帧"的通知边——组件状态变化只会在宿主这边留下
  **两个**副作用：置脏（`MarkDirty`）或叫醒（`RequestFrame`）。而"想要帧"这件事
  恰恰可以在**不脏**的情况下成立（caret 到点、`IsDynamic()` 的进度条），
  所以脏区信号覆盖不了它；
- 谓词里还带着**宿主侧**的过滤条件（`Visible()`、`ComponentPaintsInViewport()`），
  这两项也只存在于宿主，组件自己算不出来；
- 值每帧都可能变（caret 到点、淡出归零、拖动结束），所以"算一次记住"不成立。

三条合起来就是：**要回答"∃ 组件满足 P"，而 P 的输入散落在各组件私有状态里、
没有变更通知、且含宿主侧过滤——除了逐个问，没有别的做法**。这不涉及物理约束，
是"谓词派生 + 无事件边"这两个设计选择的直接后果。要改，就是 §3.5 那两条路。

---

## 4. 问题②：不画的时候睡多久

### 4.1 三档

```cpp
int waitSpinUs = 1500;
DWORD waitTimeoutMs = INFINITE;
if (needsFrames) {                       // ① 说的"现在就要画"
    waitSpinUs = 500;  waitTimeoutMs = 16;
} else if (auto deadline = host->NextScheduledFrame()) {
    waitSpinUs = 200;                    // ② 睡到最近一个"到点事件"
    waitTimeoutMs = clamp(deadline - now, 1ms, 1000ms);
}
state.wake.HybridWait(signal, waitSpinUs, waitTimeoutMs);
```

- 有补间/脏区 → 16ms 一帧（UIAnimation 的补间必须连续采样，这不是"轮询找活"）；
- 只有到点事件 → 睡到那一刻（caret 翻转就是这类）；
- 都没有 → `INFINITE`，等 `Notify`。

**睡多久与输入响应性无关**：`HybridWait` 是 `WaitOnAddress` + 超时，输入/paint/场景改动
带来的 `Notify` 会立刻唤醒；超时只是"没人叫醒时多久兜底醒一次"。

### 4.2 到点事件用有序表，不遍历组件

组件状态变化时自己登记（推送模型）：

```cpp
void PublishCaretDeadline() {
    if (!frameScheduler_) return;
    if (focused_) frameScheduler_->ScheduleFrameAt(this, nextCaretBlinkToggle_);
    else          frameScheduler_->CancelFrameAt(this);
}
```

宿主侧：

```cpp
std::multimap<std::chrono::steady_clock::time_point, const UIComponent*> schedule_;
std::unordered_map<const UIComponent*, std::chrono::steady_clock::time_point> deadlineOf_;  // 反查
mutable std::mutex scheduleMutex_;
```

| 操作 | 复杂度 | 说明 |
|---|---|---|
| `ScheduleFrameAt` | O(log n) | 反查旧 key → `equal_range` 删除 → 插入；时刻没变直接返回 |
| `CancelFrameAt` | O(log n) | 同上，只删 |
| `NextScheduledFrame` | O(1) | `schedule_.begin()` 就是最小 key；顺手清陈旧条目 |

用 `multimap` 而不是 `map<time_point, X>`：同一时刻可能有多个组件到期，
`begin()` 天然是重复 key 中的第一个。

### 4.3 锁与生命周期（三条硬约束）

1. **锁序固定** `textMutex_ → scheduleMutex_`。`OnFocus` / `ResetCaretBlink` 持文本锁时登记；
   反方向不存在：`NextScheduledFrame` 持调度锁时**不回调组件逻辑**，只读
   `Visible()` / `Bounds()` 这类无锁字段。
2. **查询是 const**，所以 `schedule_` / `deadlineOf_` 都是 `mutable`。
3. **删除组件前先摘表**：`RemoveSceneComponentById` 逐个 `CancelFrameAt`，
   `ClearSceneComponents` 整表清空。漏了就是野指针解引用——下次唤醒直接崩。

---

## 5. 问题③：一帧画多久

不在这份文档范围里，见 `docs/RENDER_CACHE.md` §八之二（预算 3ms、`peakMs`/`over` 口径、
首帧单列）。这里只强调一点：R15 的计时是 `BeginDraw..EndDraw` 的线程 CPU 时间，
**不含** 上面这些调度开销，也不含 `Present` 的垂直同步——所以"调度是不是够省"要靠
§3.3 这种单独测量，不能拿 `peakMs` 当证据。

---

## 6. 自检怎么覆盖这三件事

`FUSION_GALLERY_SELFTEST=1` 里各有一条：

| 日志行 | 覆盖 | 判据 |
|---|---|---|
| `caret blink frames=… toggles=…` | ② + ①：聚焦后空转 2s，caret 是否真的在翻 | `toggles >= 3`，`frames >= 8`（实测 Release 26–27 帧 / 3 次，Debug 19–21 帧 / 3–4 次） |
| `caret blink schedule focused=1 afterBlur=0` | 4.2/4.3：登记与撤销、不残留 | 两值必须精确相等 |
| `frame-tick scan components=156 nsPerCall=178.3` | §3.3 的代价 | 只报数，不判定 |
| `FUSION_ANIM_PROBE=1` 的 `probe: frame …` | 补间仍然逐帧推进 | 值单调走向 target |

---

## 7. 三条容易踩的边界

1. **"聚焦"不等于"要帧"**：caret 亮着的 530ms 里什么都不用画。让 `WantsFrameTick()`
   在聚焦期间恒真 = 整机 60fps 空转（第二十条的中间版本，实测 64 帧/2s vs 现在 18–28 帧）。
2. **视区外的动画必须剔**：`HasPendingFrameTicks` 的 `ComponentPaintsInViewport` 不是优化，
   是正确性——否则滚出屏幕的 Spinner 让窗口永不停帧（第十五条）。
3. **静态层控件不要逐帧 `WantsFrameTick()`**：静态层的逐帧直画只能靠整段重录实现，
   一真就每帧重录整段（第十六条）。逐帧变化的控件必须 `IsDynamic() == true`。
---

## 8. 帧节拍：动画只有 ~31fps，以及 1ms 定时器（2026-11 实测）

**症状**：动画期间连续 20 帧的 `onFrame` 间隔稳定在 **30.0–31.8ms**（≈31fps）。
拆分后 `loop`（onFrame→Present 返回）只有 0.6–0.9ms，其余 **~30ms 全睡在 `HybridWait`**：
不是绘制慢，是**调度把每一帧多睡了一个系统 tick**。

**根因**：`HybridWait(signal, 500µs, 16ms)` 最终调用 `WaitOnAddress(..., 16ms)`。
Windows 的相对超时按系统定时器 tick（默认 **15.625ms**）**向上取整**：16ms 被凑成 **31.25ms**，
所以 16ms 的帧间隔实际变成 ~31ms。进程没有调用 `timeBeginPeriod(1)`。

**改法**（`ui/core/concurrency.hpp` + `platform/ui_window.hpp`）：

```cpp
// concurrency.hpp：作用域内把系统定时器分辨率提到 1ms
class ScopedTimerResolution {
    ScopedTimerResolution()  { active_ = timeBeginPeriod(1) == TIMERR_NOERROR; }
    ~ScopedTimerResolution() { if (active_) timeEndPeriod(1); }
};

// ui_window.hpp：渲染线程入口（整个 RenderThreadMain 生命周期，早退路径由 RAII 兜底）
inline void RenderThreadMain() {
    fusion::core::ScopedTimerResolution timerResolution;   // timeBeginPeriod 在这里
    ...
}
```

- **begin/end 范围**：`timeBeginPeriod(1)/timeEndPeriod(1)` 都在渲染线程内、成对出现；
  `timeBeginPeriod` 是**进程级**（不是线程级）效果，所以 gallery/demo/所有用同一 `RenderThreadMain`
  的程序都一起受益；这也解释了为什么它不在某个 app 的 `Run()` 里单独调用。
- **`Run()` 返回时**：渲染线程已 `join`，`RenderThreadMain` 返回 → `ScopedTimerResolution`
  析构 → `timeEndPeriod(1)` 已经执行；**不需要**在 `Run()` 返回处再补一次，重复调用会打破配对。
- 若 `timeBeginPeriod` 失败：`Active()==false`，静默回落到系统默认分辨率（行为=修复前），
  `Trace("render thread: timerResolution=...")` 会记录，便于现场确认。

**第二处调度问题（顺带修掉）**：动画帧里属性 setter/`RequestRedraw` 会在**本帧内部**
`Notify()`，而循环用的是"本轮开头捕获的序号"等 `HybridWait`，于是每一帧都被自己的通知叫醒，
布局动画实际空转 ~1000fps（实测 `preferredWidth` 0.3s 动画跑了 372 帧）。
修法：**animating 帧用"等待时刻"重新捕获的序号**做 expected（本帧内部通知不算唤醒），
空闲帧仍用循环顶部的序号（工作期间的外部通知不丢）。

**证据**（`ui_animation_test`，Release/Debug 同）：

```
修复前：anim: pace i=5 dt=31.282ms loop=0.860 wait=30.422   （20 帧全部 30–32ms）
修复后：anim: pace-summary frames=19 min=16.160 avg=17.443 peak=18.272 over25ms=0
        perf.log: intervalPeakMs=17.8–18.0（约 58–60Hz），over=0
```

**注意口径**：`intervalPeakMs` 是帧间隔（含 `HybridWait`/Present 等待），
**不进** R1 的 `over`；3ms 预算仍只看 `BeginDraw..EndDraw` 的线程 CPU。
