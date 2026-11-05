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

前两个不看单个控件，第三个必须逐个问——见下一节。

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

对比：同一份代码里，若把"什么时候醒"也做成遍历（第一版就是），那是每轮循环再来一次
同样量级的扫描，而"到点事件"通常只有 0~1 个——这就是改用有序表的动机（§4.2）。

### 3.4 为什么这次没把它换成计数器

想做成 O(1) 只有一条路：每个覆写者在**自己的状态翻转时**维护一个全局计数，比如
`0 → 1` 时 `host->OnFrameTickWanted(this)`，`1 → 0` 时 `OnFrameTickIdle(this)`，
宿主只读计数是否非零。代价与风险：

- 7 个控件、每条会改变这些状态的分支（悬停、滚动、补间完成回调、失焦……）都要加一行；
- 漏一处就是"该动的不动"这种最难查的静默故障，而收益是 10.6µs/秒；
- 顺带还得处理锁：计数被渲染线程和其他线程同时改。

所以当前选择保留遍历，并把它**量出来**（§3.3）。真要换，正确顺序是：先给
`WantsFrameTick` 的每个覆写点补自检，再改计数器，别直接动。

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