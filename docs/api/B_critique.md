# B 方案对抗性批判（A v2 终审）

> 评审对象：`docs/api/A_draft.md`（871 行，v2）。
> 终审前提：`AGENTS.md` R27 新版 + `docs/THREADING.md`（已更新）——多线程跨线程操作 GUI 是基底；
> 属性路径无锁；**禁止 `std::atomic<std::shared_ptr<const T>>`（MSVC 上是锁）与 16B `atomic<T>`**；
> ≤8B POD 用 `atomic<T>`，>8B/非平凡用 **seqlock + 预分配双槽**。
> 本次只评审：未改源码、未编译、未运行程序。所有结论都可回溯到仓库行号或公开实现事实。
>
> **结论先行：A 不过（现稿直接违反新 R27，且读侧测量点缺 8 项）；B 现稿不过，
> 但按 §2.2 的 3 条框架约束改完后，可以做到「几乎不动自检、17 页全绿」。**

---

## 0. 两项裁定

| 项 | 裁定 | 一句话 |
|---|---|---|
| **A. 属性槽读侧成本 vs 3ms** | **不过** | 平均成本在 24 控件/页下只有 5–50µs，判据现实中；但现稿仍全文使用 `atomic<shared_ptr>`（违反新 R27）、把 16B 颜色当第一档、没有多写者 seqlock 方案、没有读者重试/尾部测量。**不改这四点不许进实现。** |
| **B. Pending 结构变更 vs 17 页自检** | **现稿不过；补齐 3 条框架义务后可过** | 200ms 节拍掩盖了 Pending（不是 A 说的「Pending-aware 改造」起作用）；真正会红的是：① Push 不唤醒场景线程；② warmup 的 17 趟在 64 op/帧预算下把缓存录成空（首帧/首访全 `#3`）；③ 切页后同一拍读 `RightCardScrollOffset()` 的 `scroll-not-reset`。这三条都不是自检本身的问题。 |

---

## 1. A 的裁定与理由

### 1.1 先把「读侧」算成数，而不是口号

A 稿 §6.1/6.5 只写了「每帧对每个 widget `dirty.exchange(false)`，只对脏的重录」，没有量化读侧；
而读侧的真实集合**不是**「24 控件 × 17 页全读一遍」。按现有渲染路径分场景：

| 场景 | 真正读属性的控件 | 估算读次数/帧 | seqlock 读成本（2×seq load + 值拷贝） |
|---|---|---|---|
| 静止 | 缓存命中，`Render()` 不执行；只有 `SupportsCachedRendering()==false` 的 TextInput/ProgressBar/Spinner + caret | 10–50 | <2µs |
| 滚动 | 缓存重放，仅 scroll offset / 可见性 | <10 | <1µs |
| 切页（缓存命中，现状） | 只改可见集合 + 滚动归零，重录 0 | <20 | <2µs |
| 冷页/首访（warmup 失效） | 该页 7–30 个 widget 全部重录（标题/摘要/控件/代码块） | 60–600 | 5–30µs（含 wstring 拷贝） |
| 并发写（8 worker 60Hz） | 每帧只有被写脏的那几个 widget 重录 | 20–200 | 1–10µs |
| 静态段重建（尺寸变化） | 整页重录 | 100–800 | 10–50µs |

估算公式（评审要求必须写成可执行式）：

```
读侧每帧成本 ≈ Σ_场景 [ 重录控件数 × 每控件属性读次数 × (2×seq_load + 值拷贝 + 重试次数×重试成本) ]
             + 未缓存控件数 × 每帧固定读次数
```

按 `seq_load ≈ 5–10ns`、`wstring/TextStyle 拷贝 20–200ns` 估：
**24 控件/页、单页 7–30 widget、60Hz 下，读侧 <0.05ms，`peakMs` 增量 <0.05ms，判据（≤0.1ms / ≤0.15ms）在平均意义上成立**。
所以 A 稿「会不会顶穿 3ms」的答案不是「会」，而是**「判据测不到真正的风险」**（见 1.2）。

### 1.2 真正顶穿 3ms 的是尾部，不是平均

1. **写者持奇数 seq 时被抢占**：seqlock 读者只能自旋/重试。一个 worker 在 `seq_` 奇数区间被 OS 换出，
   渲染线程会在 `BeginDraw()..EndDraw()` 里空转，**这段 CPU 时间按 R15 口径直接计入帧耗时**。
   按 8 worker × 60Hz × 每次写临界区 100ns 估，写临界区总占比约 `8×100ns/16.7ms ≈ 5e-5`；
   但一旦命中，单次可能是 10ms 级。这不是「p99 重试 >4 才处理」能覆盖的，必须**有界重试 + 回退**。
2. **wstring/TextStyle 的 seqlock 是 O(N) 拷贝**：A 稿的 `Get()` 语义是「原子 load 拿快照」，
   换到 seqlock 后每读一次就复制一次整个值。`TextStyle` 含两个 `std::wstring`（`ui_component.hpp:222-234`），
   不是平凡类型；`TextBlock` 的长代码块、`Button` 的文本会在冷页/首访帧被整体复制。
   现状靠 warmup 让切页命中缓存、R15 的 1.5–1.9ms 基线里**不含**这些拷贝；
   一旦 warmup 失效（见 §2），拷贝就会和本来就最贵的切页帧重叠。
3. **`D2D1_COLOR_F` 是 16 字节**（4×float），A 稿把它放在「1) trivially copyable」档
   （`A_draft.md:359-363`）是分类错误：按新 R27 它属于 >8B 档，**每个颜色读都是 seqlock**。
   按钮一次 `Render` 会读/拷贝 accent、surface、outline、textStyle.color 等多个 16B 值，
   24 个控件里颜色是最高频属性——A 的「POD 档」在这里根本不适用。
4. **seqlock 对非平凡 payload 不是「重试」而是 UB/崩溃风险**：读者 `s1` 之后、`s2` 之前读到的
   可能是正在被 `assign` 的 `wstring`（指针/长度已更新、旧缓冲区已释放）。校验失败时读者**已经解引用过**
   那个值了。POD 撕裂无害；`wstring`/`TextStyle` 会访问已释放内存。见 §3.2 的硬约束。
5. **多写者没有方案**：新 R27 要求「同一属性两线程同时写 = 最后完成者生效」。两槽 seqlock 的前提是
   **写者互斥**；`seq_.fetch_add` 不是写者锁。两个写者同时进入「奇数」阶段会各自写不同槽再各自加偶数，
   读者可能读到从未存在过的混合值，且 `s1==s2` 仍成立。A 稿全文没有写者 ticket/CAS 的只言片语。

### 1.3 方案缺失的测量点（缺一项就不许进实现）

1. `static_assert`/`is_always_lock_free`：对每个属性类型在 **Release+Debug** 编译期断言；
   `D2D1_COLOR_F`/`D2D1_RECT_F`/`TextStyle` 必须走 seqlock，`atomic<shared_ptr>` 必须被编译期禁止（不能只靠 review）。
2. **每帧按档计数**：`atomic` 读次数、seqlock 读次数、`wstring/TextStyle` 拷贝字节数、单次最大拷贝字节数。
   没有这个数，`peakMs` 涨了也无法归因到「属性读」还是「D2D 其他部分」。
3. **读者重试直方图**：每属性 `s1!=s2` 次数 p50/p99/max，以及**单次读最大重试次数**；
   新 R27 说「正常 <2 次」，但没给不达标时怎么处理——A 稿必须给出「>N 次回退到上一份已提交值」的语义。
4. **写者临界区时长直方图**（奇数区间持续时间）p50/p99/max；以及「写者被抢占时读者已等了多久」的计数器。
5. **多写者冲突**：4 线程写同一属性固定轮次，断言最终值 ∈ 最后一次写集合，且读者读到的文本 hash 永远等于某个
   合法提交值（不能只断言「没崩」）。
6. **句柄/遍历成本**：每帧 `shared_ptr<WidgetCore>` 拷贝次数、每帧原子引用计数加减次数。
   A 稿 §2.4 只说 `SceneHost` 持 `map<WidgetId, shared_ptr<WidgetCore>>`，**没有规定帧内遍历用裸指针/引用、不出句柄**。
   若 `Alive()`/`State()` 都按值传句柄、每属性读又经 `WidgetHandle`，几次乘法就会把预算吃掉一半。
   必须写死：**帧内遍历只用 `WidgetCore*`/`const WidgetCore&`，句柄只在用户 API 边界出现**。
7. **每帧堆分配/释放计数**：seqlock 的 `wstring` 读若按值返回会分配；若最后一个引用/旧值在渲染线程释放，
   还要把 `free()` 算进帧 CPU。渲染线程每帧分配数必须为 0（或给出上限与证据）。
8. **基线 A/B**：同场景、同编译开关，把 `Property` 保持普通字段 vs 换成 seqlock，各跑静止/滚动/切页
   Release+Debug，报 `peakMs` 差值与 `over`；A 稿只给了「新增并发写场景」，没有这个对照。

另外，A 稿 §5.2 的
`aver::verify(ButtonCore::accent.is_lock_free(), ...)` 在新前提下**会直接 abort**
（16B atomic 在 MSVC 上不保证 lock-free），这条断言本身就是要删/改的。

### 1.4 判据现实性与「先砍哪一档」

- **现实**：按 24 控件/页、单页 7–30 widget、60Hz，读侧 ≤0.1ms 是宽松的（估算 5–50µs）。
  真正的约束是 `peakMs`：Release 峰值 1.70–1.93ms，余量 1.07ms；Debug 峰值 2.30–2.58ms，余量只有 0.42ms。
  所以 **Debug + 切页帧** 是唯一会被 0.15ms 判据抓住的组合，A 稿必须按「场景 × 配置」报，不能只报总峰值。
- **不达标时先砍哪档**（与 A §8.1 的备选对应）：
  1. **先砍「非平凡值的逐帧读」**：`wstring/TextStyle` 不在渲染线程读，改为「帧首提交 + 渲染端只读场景自有值」
     （即 THREADING §8.1 的备选 2）。这把读侧原子数降到 0，也顺手消灭尾部自旋。
  2. **再砍 16B 颜色/矩形的读侧原子槽**：颜色在 `Render()` 里本来就是拷成局部 `const D2D1_COLOR_F` 用的
     （`switch_toggle.hpp:58-60`、`tabs.hpp:64`），改成 per-widget 的帧首快照即可，不需要每读一次 seqlock。
  3. **最后保留** ≤8B 标量（bool/int/float/枚举）的 `atomic<T>`：这部分是真无锁、真便宜，别动。
- **对 A §8.1 两个备选的评价**：
  - **双缓冲索引**（`atomic<uint32_t> index_`）：适合 16B POD；但**多写者仍要分配/回收槽**，
    任意线程写、任意长度 `wstring` 时槽数无法有界，最终还是要 seqlock 或 hazard；只适合颜色/矩形，不适合文本。
  - **帧首快照**：最适合本项目。写方只把「最新意图」交给 per-widget 单槽（写方 CAS ticket 序列化），
    场景线程在帧首统一应用；渲染端读的是场景线程独占的普通字段，**零原子、零重试、零尾部**。
    代价是一帧可见延迟与一次提交拷贝，这正好落在 `App::OnFrame`/提交点语义内，也不违反 R27。
  **建议把「帧首快照」升为主方案，seqlock 只作为写侧交接的实现细节**，而不是让渲染线程直接 seqlock 读。

### 1.5 A 稿中「必须改」的硬错（逐条）

1. `atomic<shared_ptr>` 仍在 §2.4、§4.2、§4.3、§4.5、§9 R11、§5.2 等出现 → 与新 R27 正面冲突；**全文替换为 seqlock/双槽或帧首提交**。
2. `D2D1_COLOR_F` 归入 ≤8B/POD 档（§4.2 注释与正文）→ 分类错误，16B。
3. `ButtonCore::accent.is_lock_free()` 断言（§5.2）→ 新前提下会 abort。
4. §6.2「新增控件首次显示走 warmup」→ 现有 warmup 是**一次性**的（`host.hpp:1740-1749`、`ui_window.hpp:708-718`），启动后新增控件没有 warmup 通路。
5. §8.1「首次访问时同步 `FlushSceneForTest()`」→ 让窗口线程等场景线程，违反自己定的「调用线程从不等待场景线程」，且可能与消息泵死锁；删掉。
6. §2.2 说事件负载「栈上，回调期间有效」，但 §4.4 的 `DeliverTo`/`Post` 会排队 → 排队期间 `TextInput& sender` 悬垂；事件必须携带 `WidgetHandle`/weak 引用，并在派发前检查 `Alive()`。
7. `Post` 签名是 `void`（§4.4），§3.5.5 却说「Post 到已停止的 executor 返回 false」→ 二选一，改成 `bool`。

---

## 2. B 的裁定（对着真实代码）

### 2.1 事实核对

| 问题 | 真实代码 | 结论 |
|---|---|---|
| ① 页面控件何时构造？ | `ShowPage()` 里 `if (!pageBuilt_[page]) BuildPageContents(index)`（`gallery_scene.hpp:93-95`）——**懒构建**；但 `PrepareWarmupPass()` 在首帧前对 0..16 逐页 `ShowPage`（`:124-131`，`ui_window.hpp:708-718`），所以**全部 17 页在首帧呈现前就构造完了**。`THREADING.md` §8.2 的「静态构建，一次性搭好 17 页」是错的；A §8.1 的「首次访问时构建」只对了一半，漏了 warmup 就是首次访问。 | 页构造发生在 warmup，不在自检里。 |
| ② 切页后立刻读 `widgets=N`/`focusFails`/`caretValid` 会读到 Pending 吗？ | 自检每页走 3 拍 × 200ms（`gallery.cpp:922`、`:1074-1119`）：第 1 拍 `ShowPage`，第 2 拍（+200ms）`RunFocusContractCheck`/`PageComponentCount`，第 3 拍（+400ms）断言。只要 `SceneInbox::Push` 会 `RequestRedraw`，Pending 在 16ms 内就 `Live`，**200ms 足够**。不会误判。 | 不会；前提是 Push 唤醒（见下）。 |
| ③ warmup 与首帧？ | warmup 在 `RenderFrame()` 的计时起点之前（`ui_window.hpp:707-718` 对 `:720`），且每趟 `PrepareWarmupPass()` 后立刻 `DrawLayer`。若 `Add` 只入队、本趟不提交，**每页都录不到缓存**；`FinishWarmup` 回第 0 页，第一个呈现帧就是 `#3`。之后每页首访再各重建一帧。 | 会；正是 A 没算到的点。 |
| ④ 自检要不要改？ | 唯一同拍同步读是 `ShowPage(1); const float afterSwitch = RightCardScrollOffset();`（`gallery.cpp:1010-1016`）。若切页的滚动归零改成投递 op，这里必读旧值 → `scroll-not-reset` 红。其余断言都在 +200ms/+400ms，不需要 Pending-aware。 | 最多改这一处；不需要 `FlushSceneForTest`。 |

### 2.2 明确判断：**能不能不动自检就让 17 页全绿？**

**能——但不是因为 Pending 被「正确处理」，而是因为自检的 200ms 节拍远大于一帧。**
前提是 A 的实现补上 3 条框架义务（缺一条就会红，且第一条会先把 `widgets=0`/`focusFails` 弄红）：

1. **`SceneInbox::Push` 必须唤醒渲染线程**（`RequestRedraw`）。现有 `SetSceneComponentVisible` 末尾专门
   `RequestFrame()`，注释写明「渲染线程可能睡在 HybridWait 上，不叫醒新页要等下一次输入」（`host.hpp:1197-1200`）。
   `Add` 走新 inbox 后，这段唤醒语义必须等价迁移；否则 200ms 后控件仍是 `Pending`，首访页 `widgets=0` → `ok=false`。
2. **warmup 的每一趟必须在 `DrawLayer` 之前 drain inbox + 提交 + 布局**，且不能受 `kStructureOpsPerFrame=64`
   截断（单页 7–30 个控件，一页内可一次提交完；17 页的 warmup 不应被 64/帧切成跨帧）。
   否则 17 页缓存全空，首帧和 17 次首访都会出现 `#3`；`over` 可能仍为 0（3ms 有余量），但 `peakMs` 基线必破。
3. **切页的滚动归零必须是同步可见的属性写**（`atomic<float>` 或 seqlock/提交后立即读回），不能是投递 op；
   否则 `scroll-not-reset` 必红、且 `RightCardScrollOffset()` 是跨线程普通 float 读（现有代码已经是隐患）。

只要这三条成立，**自检一行都不用改**：
`pages=17`、`widgets>=4`、`focusFails=0`、`caretValid`、`page=N ok=true` 全部不受 Pending 影响；
`PageComponentCount()` 甚至在 Pending 期间也应返回逻辑 id 数（`pageIds_` 是逻辑集合，`gallery_scene.hpp:61-63`），
这属于新 `Catalog` 的实现义务，不是测试改造。

**反过来，按 A 现稿的两条建议做反而会坏：**
- 「自检改成 Pending-aware + 每步 drain」：把测试耦合进场景调度，且 `FlushSceneForTest` 要求窗口线程等场景线程，
  违反「调用线程从不等待场景线程」（§3.2 / R27），还可能和 TSF 消息泵互锁。
- 「首次访问同步 FlushSceneForTest（仅测试/构建期）」：生产代码里留一条测试专用阻塞路径，等于给 R23 开后门；
  自检与压测分开跑的前提也会被这条路径改变时序。

---

## 3. 逐条「问题 → 后果 → 修法」（按严重度）

### S0-1 `atomic<shared_ptr>` 仍在全文（A §2.4/§4.2/§4.3/§4.5/§9 R11/§5.2）
- **后果**：MSVC `atomic<shared_ptr>` 内部是锁（`is_lock_free()==false`；[Raymond Chen 的实现说明](https://devblogs.microsoft.com/oldnewthing/20241219-00/?p=110663)），
  换上去只是把锁藏进属性路径，直接违反新 R27；读侧还多两次引用计数 RMW。
- **修法**：全文删除该类型；>8B/非平凡走 seqlock/双槽或帧首提交；在头文件里加
  `static_assert(!std::is_same_v<Slot, std::atomic<std::shared_ptr<...>>>)` 级别的编译期禁令。

### S0-2 seqlock 双槽在「多写者 + wstring」上不成立
- **后果**：两写者同时进奇数区 → 读者读到从未存在的混合值且 `s1==s2`；`wstring` 槽被 `assign` 时旧缓冲区释放，
  读者在 `s2` 校验前已经解引用 → UAF/崩溃，不是「重试一次」。
  另：`STYLE` 的 `TextStyle` 含两个 `wstring`（`ui_component.hpp:222-234`），不能直接放进 seqlock 槽。
- **修法**：
  a) 写侧加 **per-property CAS ticket / `atomic_flag`**（只序列化写者，不阻塞读者），并写死「写者被抢占时的最坏等待」；
  b) 槽 payload 必须是**稳定地址、固定容量、不 relocate** 的 POD 缓冲（如 `wchar_t buf[N] + atomic<uint32_t> len`），
     不能放 `std::wstring`/`TextStyle` 本体；公开 API 再把缓冲拷成 `wstring`；
  c) 长度超限必须**明确失败**（`aver::verify` 或返回错误），不能悄悄 realloc；
  d) 读者**有界重试**（如 2 次），失败回退到上一份已提交快照并计数；绝不允许无界自旋。

### S0-3 `Property<T>` 的引用语义无法 seqlock 化
- **后果**：`Get()` 返回 `const T&`（`ui_component.hpp:586`），`ValueRef()` 返回 `T&`（`:590`），
  `x_.ValueRef() = bounds.left`（`:862-863`、`:1315-1316`）和 150+ 处 `.Get()` 都绑定引用。
  seqlock 只能「读到本地副本」，不能返回指向双槽的引用；改 `Get()` 为按值返回会改动 24 个控件的 Render/布局/动画，
  `ValueRef` 直接没有合法实现（写引用期间 writer 会覆盖）。
- **修法**：不要直接替换 `Property<T>`。采用「两层」：`WidgetCore` 的写侧槽只服务公开 API；
  场景线程在帧首把值 push 进现有的 `Property<T>`（`Property` 仍只在场景线程读写，保持 `const T&` 与 `ValueRef`）；
  渲染端继续读 plain `Property`。公开的 `widget.Text()` 读 `WidgetCore` 的副本（按值），并在文档里承认「读自己刚写的值 = 核心槽，不是渲染值」。
  这一条是 §4「半路走不通」的核心，展开见下。

### S0-4 B：warmup 与 64 op/帧预算冲突，且 Push 不唤醒
- **后果**：见 §2.1 ③；首帧/首访全 `#3`，17 页自检的 `peakMs` 基线破，Debug 下可能 `over>0`。
- **修法**：见 §2.2 的 3 条；warmup 是框架内部路径，允许「一次性提交 17 页」而不是走常规 64 op 预算；
  常规帧的 64 op 预算从第一帧之后才开始生效。

### S1-5 `SignalHub` 延迟回收无界 / 自毁 / 控件死亡
- **后果**：
  1. 「退订只置 cancelled，节点延迟回收」没有说**谁、何时**回收。若靠 hazard/epoch，一个长时间运行的高频 `On/Disconnect`
     压测（A §5.3 自己列了）会让 tombstone 无界增长；派发还要遍历全部死节点（O(#历史订阅)），
     直接吃输入/帧预算。A §6.4 的「订阅数通常 <10」说的是每控件活跃数，不是历史节点数。
  2. 回调正在执行时控件被 `Remove()`：core 由句柄续命，hub 不一定死；回调参数里的 `TextInput& sender` 可能已悬垂。
  3. `Connection` 在自身回调内析构：token 的 `shared_ptr` 归零，hub 节点 `weak_ptr` 过期；若回收线程同时摘链，
     派发循环手里的 `next` 可能被释放（无 hazard 的经典 UAF）。
- **修法**：每控件固定容量原子槽数组（如 8/16 个 `{atomic<SlotToken*>}` + 世代号），满则返回无效 `Connection` 并
  `aver::verify`；退订 CAS 清槽、**槽位立即复用**，禁止无限链表；派发前把下一节点指针固定/加读者计数；
  回调内自毁 = 置 cancelled，派发继续用已固定的 `next`；事件参数一律 `WidgetHandle` 而非 `T&`。

### S1-6 `WidgetHandle` / facade 在 `Dead` 之后
- **后果**：A §5.1 写「之后的属性写/Add 同 id 一律丢弃**或新建 id**」——「或」不是语义，是实现没想清楚。
  facade setter 返回 `Derived&`，没有错误通道：写 Dead 是静默丢弃、断言、还是写进 Dead core？
  `TextInput::SetText` 的 `EditTicket` 只有 `Queued/Applied/DroppedComposing/Cancelled`，**没有 `Dead`**。
  更严重：`Add` 返回 `Derived&`、facade 由 App 注册表持有，`Remove()` 后这个引用是否悬垂没有定义；
  事件里的 `TextInput& sender` 同样。
- **修法**：写死「Dead 后属性写 = 原子写进 core 但不提交、不置脏、不回调；`Alive()==false`；`SetText` 返回 `Cancelled`
  （或新增 `Dead`）；`Bounds()` 为空」。facade 生命周期要么与 App 同寿（内存随 Add 增长，需上限），
  要么 `Clear()` 后句柄失效且文档禁止保存 `T&`；事件/命令只携带 `WidgetHandle`。

### S1-7 回调线程与 `Executor`/`Post` 语义
- **后果**：`Click` 在输入线程（现状即场景线程），`TextChanged` 在 TSF/窗口线程；用户共享状态默认会 race，
  A 只说「用 `DeliverTo`」。但 `DeliverTo(executor)` 的 executor 从哪来（App 提供 Scene/Window 两个，用户可自建）没说清；
  `Executor::Post` 若在「当前就在该 executor 线程」时内联执行，会引入重入（回调里再 Post 同一事件）；
  若总是排队，则同一触发线程上的 `Click` 顺序可能变。`Post` 的返回类型还与 §3.5.5 矛盾。
- **修法**：写死 `Executor::Post` 的两种模式（`IsCurrentThread()` 时内联 vs 强制排队二选一）、FIFO 边界、
  停止后的返回 false；`Post` 改 `bool`；明确 `WindowExecutor` = 窗口/TSF 线程、`SceneExecutor` = 渲染线程，
  并给出 `ui::Post<Event>(widget, args...)` 在事件已死时的丢弃规则。

### S1-8 `WithText(visitor)` 把用户代码放进 `textMutex_`
- **后果**：visitor 在 `shared_lock` 内执行，直接违反 R27「调用用户回调之前必须释放 `textMutex_`」的字面要求；
  visitor 里再调 `Text()`/`Revision()`/`IsComposing()` 会对同一 `std::shared_mutex` 递归取共享锁（MSVC SRWLock 下可死锁）；
  visitor 长 → TSF 写者等（`shared_mutex` 写者优先，后续读也会被挡）；A 用「文档要求短」把风险转嫁给用户。
- **修法**：v1 删掉 `WithText`，改为显式 `CopyText(std::wstring& out)`（返回是否成功，明确 O(N) 用户选择）
  + `AppendTextTo(out)`；若坚持保留 `WithText`，必须：只在非 TSF/非渲染线程允许、visitor 内禁止任何同控件 API、
  加 debug 时长断言（如 >1ms 即 `aver`），并在 R27 里作为「临界区 visitor」单独豁免（需要用户按 R14 签字）。

### S2-9 迁移 6 步的可执行性
- **后果**：
  - 第 1 步「只加文件、旧源一行不改」不成立：`App` 要能跑就需要 SceneHost/主题/事件/`RunUiWindow` 包装，
    `ui_hello` 的验收是「手动跑」，不符合 R23「证据」要求；CMake 也要加 target。
  - 第 3 步「Home + Basic input 两页用新 core 重写」：一个窗口只有一个 `UiHost`（`buildHost` 返回一个 host，
    `gallery.cpp:882-884`）。新 `App` 若自己建窗口就是两个窗口；若共用，A §2.7 的「同一个 SceneHost 同时容纳
    `RawAdd` + facade」意味着要改 `host.hpp` 内部，不是「两页切回旧 builder」这种局部回滚。
  - 第 4 步改 `TextInput::NotifyChanged` 为锁外派发，会同时改变**旧 gallery** 的 `onChanged_` 语义
    （A 自己的 Q8 也承认），所以第 4 步的回滚边界不是「留 `RunUiWindow` 旧包装」就能覆盖的。
  - 第 5 步删 `GalleryHost` 后，自检用的 `MaxFrameDrawMs/OverBudgetFrameCount/FirstFrameCpuMs/LastFramePhases/
    RenderedFrameCount/ScheduledFrameCountForTest/RunFocusContractCheck/FocusOrder/RightCardScrollOffset/
    PageComponentCount/FindPageComponent` 以及 `dynamic_cast<detail::TextInput*>` + `SetTextForTest` 等
    **没有在新 `App` API 里逐一列出**。A §2.5 只写了「自检改为对 Catalog 与 `App::Diagnostics()` 取数」。
- **修法**：第 1 步改成「App 可运行的最小竖切（1 个窗口、1 个按钮、1 个回调）+ 自动化 smoke」；
  第 3 步明确「facade 借用现有 `UiHost` 的 `SceneHost` 适配器」的构造方式与回滚开关；
  第 4 步把 NotifyChanged 的改动拆成独立 commit 并双跑 gallery/demo；
  第 5 步先冻结 `App::Diagnostics()` 的字段表（把上述 14 个测试钩子逐项列名），再加 `detail::SceneAccess` 逃生口；
  每步的「17 页全绿」要说明是**旧 gallery** 还是**新 App gallery**——第 1/3/4 步只是旧 gallery 全绿，证明不了新 API。

### S2-10 `App::Add` 之后没有 warmup，首访 `#3`
- **后果**：A §7.5 写「首帧/新页：Warmup 自动」，但现有 warmup 是一次性的（`warmupFinished_`），
  运行期 `Add` 的新页/新控件没有预录通路，第一次显示会在预算帧里重建。
- **修法**：要么删掉「新页自动 warmup」的承诺，要么在 `SceneInbox` 提交后提供「首次绘制前录制」的内部 pass
  （录制不计入 `BeginDraw..EndDraw`，但要单独记 `WarmupCpuMs`，不许藏）。R15 要求首帧单独记账，这一条也应同样记账。

### S2-11 `Bounds()` / 滚动 offset 的跨线程读
- **后果**：`Bounds()` 承诺「任意线程读最近布局」，但布局是场景线程写 `D2D1_RECT_F`；现有 `RightCardScrollOffset()`
  是普通 float 读（`host.hpp:1725`），自检就在窗口线程读。A 没有说这两个值用 atomic/seqlock 还是快照。
- **修法**：布局结果发布成 per-widget `BoundsSnapshot`（16B，seqlock 或帧首双槽），读方按值；
  滚动 offset 用 `atomic<float>`（≤8B）。否则新 API 一边承诺「任意线程读」，一边留普通字段。

### S2-12 事件负载与示例
- **后果**：`[[nodiscard]] Connection On(...)`（§4.4）但 §1.1 的 `ok.OnClick([&]{...});`、`quit.OnClick(...)` 丢弃返回值；
  按 RAII，临时 `Connection` 立即析构 → 退订 → 按钮点击无效。若编译器把 `[[nodiscard]]` 当错误，示例直接编译失败。
- **修法**：示例必须 `auto c = ...` 或用 `ScopedConnection` 存到成员；或者让 `OnClick` 把连接存进控件并返回 `void`
  （但那样 `Disconnect` 语义要重写）。二选一，不能两头都要。

### S2-13 `SceneInbox` 的实现选择被留成「benchmark 决定」
- **后果**：无锁 MPSC 的节点回收/ABA 是高风险工程；`mutex+deque` 又会被 R27 的「属性路径不许锁」误伤（其实结构路径允许）。
  A 把选择推给实现期，等于把最大的不确定性留给第 3 步。
- **修法**：v1 直接选 `mutex + deque`（结构路径允许，入队 O(1)、最坏阻塞一次短临界区），
  并把「为什么不用无锁 MPSC」写在注释里；等有 8 线程 Add 的实测再换。别让 benchmark 阻塞迁移。

### S2-14 `Remove` 的析构时机与 `Connection`
- **后果**：「第 N 帧 Dead、第 N+1 帧析构」+「回调批次结束前不析构」两条没有统一到同一条时间线；
  若 `Connection` 的 token 在 core 析构后仍被派发方 `weak.lock()`，只是不回调；但已排进 executor 的回调会带悬垂 `sender`。
- **修法**：定义「控件死亡 → 从所有 executor 队列里按 `WidgetId` 惰性丢弃（派发时检查 `Alive()`）」，
  事件只带 `WidgetId/WidgetHandle`；`Remove` 后第 N+1 帧统一回收，回收线程 = 场景线程，且断言不在 `BeginDraw..EndDraw` 内。

---

## 4. 最可能「实现到一半发现走不通」的一处，以及替代路线

**位置：把 `Property<T>` 直接换成 seqlock/双槽原子槽（A §4.2 + §9 R1 的选项 A/B 之间）。**

为什么走到一半会卡死：

- `Property<T>::Get()` 返回 `const T&`（`ui_component.hpp:586`），`ValueRef()` 返回 `T&`（`:590`），
  布局代码直接 `x_.ValueRef() = bounds.left`（`:862-863`、`:1315-1316`）。seqlock 读只能产出本地副本，
  不能产出引用；写引用则等于把「正在被另一个线程写的槽」暴露给调用方。
- 因此「把 `Property` 内部换成 seqlock」只有两条路：
  (a) 全量改成按值 `Get()` 并删除 `ValueRef` → 24 个控件 + 布局 + 动画 + 文本缓存全部改签名，
      等于 A §9 R1 的选项 B（无状态渲染器），工作量和 3ms 回归风险都远超 6 步迁移的预算；
  (b) 保留引用 → 必须保证渲染线程独占 `Property`，那就回到「两层」，seqlock 只在外层 core。
- A 稿没有在二者之间做选择，`ButtonCore` 是凭空多出来的一层，和现有 `Property` 的关系（谁 push、何时 push、
  `Get()` 读哪一层、`OnDirty` 在哪个线程触发）全部缺失。实现到第 3 步「Button/TextBlock/TextInput 三个 facade 走新路径」时，
  第一个 `button.text` 的 `Render()` 就会撞上「`text_.Get()` 返回 `const wstring&`，而 writer 在另一线程」的死结。

**替代路线（建议直接写进 v3）：**

```
用户线程                         场景线程（渲染）
--------                         ----------------
w.text = L"..."                 每帧提交点：
  → WidgetCore.text 写侧槽         drain dirty → 把 core 值 push 进 detail::Property（普通字段）
    (seqlock 双槽 / CAS ticket)    → MarkContentChanged（普通 bool，场景线程独占）
  → dirty.store(true)             → 正常 Render 读 Property::Get()（const T&，零原子）
读 w.Text() → core 的按值快照
```

- 渲染端对 `Property` 的读**仍是零原子、零重试、零拷贝以外的开销**，`Get()`/`ValueRef` 一行不改；
- 写侧仍满足 R27：任意线程、一次 seqlock 发布 + 置脏，不等帧、不上锁；
- 代价是「写后到可见」有下一提交点的一帧延迟（与 `Add` 的 Pending 语义同构），必须写进线程契约矩阵；
- 需要在 core 里保存一份可读副本供 `widget.Text()`，这份副本用 seqlock 单写者 + 有界重试；
- `D2D1_COLOR_F`/`D2D1_RECT_F` 若走 core，同理由场景线程在提交点推入 `Property`；渲染端不再直接 seqlock 读。

这条路把「读侧开销」从「每帧 N 次 seqlock」降到「每帧 0 次」，同时保住了 `Property` 的引用 API 与 24 个控件零改动，
是唯一同时满足 R27、R15、迁移成本的组合。

---

## 5. 如果只能保留 70%，砍哪 30%

**保留（70%）**

1. `App` 门面 + `Run/Quit/OnClose` + `Root/Add` + 24 控件 facade 的**最小类型表**（§1、§2.1）；
2. ≤8B POD 的 `atomic<T>` 属性槽 + 原子脏位（真无锁、真便宜）；
3. 结构变更 `SceneInbox`（v1 用 `mutex+deque`）+ `Pending→Live→Dead` + 帧首一次提交/一次布局；
4. 文本侧：`TextChanged` 移出 `textMutex_`、事件不带全文、`WithText` 的替代（`CopyText`）；
5. 线程契约矩阵（操作 × 线程 × 同步 × 最坏阻塞）——这是 R27 的硬门槛，不能砍；
6. `ui_hello` + `Catalog` 抽取 + 迁移第 1/2 步；
7. 诊断：`peakMs/over/phases/ids` 与 `FirstFrameCpuMs` 的现有口径。

**砍掉（30%）**

1. **`atomic<shared_ptr>`/seqlock 直接承载渲染线程读**：砍掉「渲染线程每帧 seqlock」这层，改为 §4 的两层 + 提交点 push。
   这是最大的一块，也是风险最高的一块。
2. **通用 `DeliverTo` + 自定义 `Executor` + `Post` 多目标**：v1 只留「默认触发线程回调」+ 一个 `Post` 到场景线程；
   需要串行的用户自己在回调里用 `App::SceneExecutor()` 投递。少一套执行器生命周期与停机语义。
3. **无锁 `SignalHub`**：改成每 widget 固定 8 槽原子数组（满则 `aver::verify`/返回空连接），
   砍掉 hazard/epoch 回收——这是内存增长与 UAF 的主要来源。
4. **第 3 步「新旧两套路径同窗口混排」**：改成新 API 只做独立的 `ui_hello`/`catalog` target，
   旧 `gallery` 一行不改；等新 gallery 整体替换时再切。这一步砍掉后，迁移的「每步可回滚」才是真的。
5. **`WithText`**：v1 删掉，用显式 `CopyText`；保留它等于把 `textMutex_` 借给用户，R27 的「回调不持锁」永远说不清。
6. **`Batch`/跨控件一致性/事务**：本来 v1 就不提供（A §5.1 已承认），从 API 面彻底移除，避免用户误解。

---

## 6. 附：A 稿与真实代码/新前提不符的清单（实现前逐条修）

| # | 位置 | 问题 | 处理 |
|---|---|---|---|
| 1 | A §2.4/§4.2/§4.3/§4.5/§9 R11/§5.2 | `atomic<shared_ptr>` 仍在使用 | 全文删除，换 seqlock/两层提交 |
| 2 | A §4.2 注释 | `D2D1_COLOR_F` 当作 ≤8B POD | 16B，按新 R27 走 seqlock/快照 |
| 3 | A §5.2 | `accent.is_lock_free()` 断言 | 新前提下会 abort，删除 |
| 4 | A §8.1 | 「17 页只在首次访问时构建」 | 真实是 warmup 首帧前全部构建（`gallery_scene.hpp:93-95,124-131`） |
| 5 | `THREADING.md` §8.2 | 「静态构建，一次性搭好 17 页」 | 改为「懒构建 + warmup 全量遍历」 |
| 6 | A §6.2 / §7.5 | 「新增控件首次显示走 warmup / App 自动」 | 现有 warmup 一次性，运行期无通路 |
| 7 | A §2.2 vs §4.4 | 事件「栈上有效」但 `Post`/`DeliverTo` 排队 | 事件只带 `WidgetHandle`，派发前查 `Alive()` |
| 8 | A §1.1 vs §4.4 | `[[nodiscard]] On` 被示例丢弃 | 示例改 `auto c =` 或控件内持有连接 |
| 9 | A §3.5.5 vs §4.4 | `Post` 返回 false 但签名 `void` | 改 `bool` |
| 10 | A §8.1 | `FlushSceneForTest` 同步等场景线程 | 删掉；自检 200ms 节拍已足够 |
| 11 | A §3.2 | 「Add 立即返回 Pending」但未说 Push 唤醒 | 补 `RequestRedraw`，对齐 `host.hpp:1197-1200` |
| 12 | A §2.6/§8.1 | 自检的 14 个 `UiHost` 测试钩子没有新 API 归属 | 在 §2.6 显式列出 `App::Diagnostics()`/`detail::SceneAccess` 对应表 |