# 动态增删（Container::Remove / Clear）+ 无限循环生命周期

v2 api/2 新增的两项能力：`iterations=kForever` 真无限循环、运行时 `Add/Remove/Clear`。
验收 target：`ui_lifecycle_test`（真实窗口、真实帧边界、真实动画）。

## 1. 无限循环 iterations

| iterations | 语义 | 实现 |
|---|---|---|
| `>0` 整数且 `<=16` | 有限轮次 | 构建期展开，`Alternate*` 按奇偶翻转 |
| `<0`（`kForever`） | **真无限** | `IUIAnimationStoryboard::RepeatBetweenKeyframes(kf0,kf1,-1)` |
| `0` / 非整数 / `>16` / 无限+`duration<=0` | 显式 `Rejected` | `RejectedCount()` + 一次终态事件，不静默 |

- `finished` 在无限循环下**永不**置真；`progress` 归一化为**当前轮** 0..1；
  `Animation::iterationsCompleted()` 每轮递增（`Property<uint64_t>`）。
- 无限循环的原子操作：
  - `finish()`：停在**当前轮**终值（写回该轮末关键帧值），`progress=1`，
    `Completed{byUser=1}`；
  - `cancel()`：冻结在调用前最后一次提交值，`Cancelled{byUser=1}`；
  - `reverse()`：退出循环，从当前值沿当前轮原路回到本轮起点（时长 = 已播放时长），
    结束后 `Completed`；
  - `DetachOwner`（控件删除/析构）：冻结 track、`callbacks=0`、`ActiveCount` 归零，
    不派发终态回调。
- fallback：原生 repeat 不可用时按周期边界 `Schedule(边界)` 重建（`LoopRebuilds()` 计数）；
  `FUSION_ANIM_LOOP_MODE=rebuild` 可强制走该路径做对照。实测 rebuild 路径 10s：
  602 帧、4 次回绕、worstStepRatio=1.000、peak 0.807ms（与本机 native repeat 一致）。
- 线程契约与其它动画一致：`animate/cancel/finish/reverse/OnFinish` 任意线程（原子置位），
  值写回/采样在场景线程帧首 `Pump()`。

验收（`ui_lifecycle_test`，60s）：`finished=false` 恒成立；相邻帧值差 ≤ 本帧时间线推进量
× 1.5（按 progress 增量而不是墙钟，卡顿帧不算跳变）；`iterationsCompleted` 与 progress
回绕同步单调递增。

## 2. 动态 Add / Remove / Clear（任意线程）

```cpp
ui::Container& root = app.Root();
ui::Container& row = ...;                       // 子容器只能在 Run() 之前建
ui::Button&  b = row.Add<ui::Button>({ .text = L"hi" });   // 任意线程；Run 前/后都可以
b.text = L"cross";                              // 应用帧之前也能安全写属性
bool accepted  = row.Remove(b);                 // 任意线程：true = 已受理（帧首合并执行）
bool accepted2 = row.Remove(b);                 // 同帧重复：仍受理，帧首去重（child 只减一次）
bool accepted3 = app.Remove(b);                 // 按 facade 或 UIComponent 删（不限直接父级）
root.Clear();                                   // 递归删全部子项（含子容器），根保留

// 典型后台线程（R4 验收场景）：
std::jthread worker([&] {
    std::array<ui::Button*, 5> ptr{};
    for (int i = 0; i < 5; ++i) {
        ptr[i] = &root.Add<ui::Button>({ .text = L"x" });
        ptr[i]->text = L"cross-thread";         // facade 已分配：写属性安全
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(33));   // 等 2 帧
    for (int i = 0; i < 3; ++i) root.Remove(*ptr[i]);
    sub->Clear();
});
```

### 2.1 语义（R4：结构变更投递到帧边界合并）

1. **调用线程只做两件事**：构造 facade/组件（对象在调用线程分配）+ 把 `StructureOp`
   压进 `pendingOps_`（`std::atomic<StructureOp*>` 的 Treiber 栈，无锁 MPSC 入栈）。
   **绝不修改** `children_/scene_/facades_`——这些只由渲染线程在帧首改。
2. **帧首合并执行**：`App::ApplyStructureChanges` 在 `userOnFrame` 之后、
   `CommitFrame/Pump/Arrange` 之前 `exchange(nullptr)` 一次取走整条链，反转成
   **FIFO（= 用户调用顺序）**逐条应用。Add 的 facade 在应用前由队列节点用 `unique_ptr`
   持有，所以调用方拿到的引用始终有效、可以继续写属性；节点在帧首应用完即释放。
3. **Remove 调用即不可见/不可命中**：`DetachComponentForRemoval` 立刻写
   `visible=false`、停动画 owner（墓碑）、清指针捕获（任意线程安全）；同一帧后续
   `HitTest/Pick` 不再命中它。真正的 `children_.erase` + 销毁在帧首（R9 顺序：
   detach layer visual → 释放组件 → 场景图/布局/命中索引同帧重建）。
4. **Clear** 只投递一次 op；帧首在渲染线程递归清理（子控件 + 子容器），根容器保留。
5. **FIFO 语义**：同一帧里 `Add → Remove → Clear` 严格按调用顺序生效；`Clear` 之后
   `Add` 的新控件不会被同帧 `Clear` 吃掉。
6. **重复/失效去重**：同一个 facade 同帧 `Remove` 两次 → 两次都返回 `true`（已受理），
   帧首第二次按"已不在树上"跳过、child 只减一次；帧边界后 `Component()==nullptr`
   再 `Remove` 返回 `false`。
7. **hover / focus / capture**：删除正在 hover/focus/capture 的控件安全——帧边界清
   `hovered_/focused_/captured_`，focus 变化回调收到 `nullptr`，之后键盘输入不再解引用；
   正在拖拽的控件先补 `OnDragEnd{cancelled=true,captureLost=true}`。
8. **动画中的目标**：`Remove` 当帧冻结该 owner 的 track（墓碑），`ActiveCount()` 归零、
   `OnFinish` **0 次**（Detached 不是用户终态）。
9. **可重入地址复用**：Add 在帧首应用时会 `AnimationRuntime::ReviveOwner(component)`
   清掉旧墓碑，否则新控件的动画会被误判 Detached。
10. **observable**：`Remove` 返回是否受理；`Container::ChildCount()` /
    `App::SceneWidgetCount()` 在**帧边界后**反映变化（调用线程不改也不读 GUI 结构）；
    facade 句柄在帧边界后失效（`Component() == nullptr`，**不要再用**）。

### 2.2 线程契约矩阵（R4）

| 操作 | 允许线程 | 同步 | 最坏阻塞 |
|---|---|---|---|
| `Container::Add<T>`（Run 后） | **任意线程** | 无锁 MPSC 栈：一次 CAS push | 一次 `make_unique` + 一次 CAS |
| `Container::Remove` / `Clear` | **任意线程** | 同上；`visible=false` 为一次 Property 原子写 | 一次 CAS |
| `App::Remove` / `App::Clear` | **任意线程** | 同上 | 一次 CAS |
| 帧首合并（`ApplyStructureChanges`） | 渲染线程 | 一次 `exchange(nullptr)` + FIFO 应用 | O(本帧操作数) |
| 属性读写（任意控件） | 任意线程 | 原子 / WidgetCell seqlock（既有 Property 路径） | 一次赋值 |
| `Root()` / 子容器 `Add(...)` | 构造线程（Run 之前） | 单线程（无并发宿主） | 本步同步建对象 |
| `Run()` / 析构 | 构造线程 | 同一线程泵消息（Win32 线程亲和） | 到窗口关闭 |

- **没有"只能在帧回调线程"的限制**：`Add/Remove/Clear` 从任意线程调用都只做一次
  入栈 CAS；不存在 `aver::verify` 的线程检查（`VerifyStructureAllowed` 只校验
  `ownsScene_`）。
- `Run()` 之前的 Add/Remove 直接同步生效（还没有宿主/渲染线程），与旧语义一致。
- 删除后立刻可见性生效、销毁落在帧首——所有 GUI 数据结构只有渲染线程一个写者。

### 2.3 验收（`ui_lifecycle_test`）

真实窗口 + 可视化：顶部 HUD、无限循环进度条、25 行 × 40 列彩色方块网格（运行时 Add 1000，
删除前 0.15s opacity 淡出）、底部 PASS/FAIL。断言与可视化在同一进程/同一帧回调里。

**HUD 字段口径**（必须自洽，截图与内部计数同源）：

| 字段 | 含义 |
|---|---|
| `rounds` | **`n/a (infinite)`**：原生 `RepeatBetweenKeyframes(-1)` 不回报轮次；轮次由 HUD 自维护 |
| `wraps` | 自维护回绕计数：`progress` 从 1 回到 0 即 +1（跨句柄 slot 重启累计，重启点不算回绕） |
| `progress` / `value` / `finished` | 当前无限循环句柄的归一化进度/值/状态。运行期 `finished=false`、`value` 连续变化 |
| `live` | 当前网格里还活着的方块数（`GridCount + fading`）；满格=1000，删完=0 |
| `removed` | **本周期**已删除数（满格=0，删完=1000；不是累计值） |
| `activeTracks` | `AnimationRuntime::ActiveCount()`；无限循环运行期 ≥1（含删除期 fade track）；Detached 专项时段才为 0 |
| `over` | R1 产品路径超预算帧数（必须 0） |
| `stressOver` | 1000 控件 Add/Remove/停留帧（可视化压测，单列，**不计入产品 over**） |
| `hudRefreshOver` | HUD TextBlock 重排帧（测试装置，单列） |
| `firstFrameExcluded=1` | 首帧桶（前 3 帧：首屏静态段/诊断首录）按 R1 单列 |
| `frame` | 帧序号 |

`stressOver` 不计入产品 `over` 的理由：这是**压测注入**——1000 个真实控件 + 删除期几十条
opacity track，远超 R1 的标准场景（静止/滚动/切页）。实测同一 6s 场景 Debug `stressOver=351`、
Release `stressOver=398`，超预算帧全部落在 phase45（1000 方块停留）/phase5（逐帧删除）：
`ids=right#2,right#5,895#5…`，分段 `engine 1–7ms / endDraw 0.2–2.6ms / layout 0–3.9ms`。
产品路径（无限循环 + HUD，无 1000 控件）`over=0`、`loopPeakMs` Debug 0.84 / Release 0.61。

**截图三连**（`artifacts/lifecycle/`，不进 git）：

| 截图 | HUD 读数 |
|---|---|
| `full.png`（满格） | `rounds=n/a (infinite) wraps=6 restarts=0 progress=0.735 value=0.647 finished=false` / `live=1000 removed=0 activeTracks=1` / `over=0 stressOver=152 hudRefreshOver=0 firstFrameExcluded=1` |
| `deleting.png`（删除中，可见淡出） | `rounds=n/a (infinite) wraps=8 restarts=0 progress=0.099 value=0.137 finished=false` / `live=820 removed=240 activeTracks=51` / `over=0` |
| `after.png`（删完 + PASS） | `rounds=n/a (infinite) wraps=10 restarts=0 progress=0.846 value=0.535 finished=false` / `live=0 removed=1000 activeTracks=1` / `over=0` |

`over` 帧现场（Debug，见 `artifacts/selftest/lifecycle_over_debug.txt`）：产品路径超预算帧 **0**；
超预算都落在 `stressOver`（phase45 停留/phase5 删除，`ids=right#2,...`、`engine≈4-7ms`、
`layout≈1-3ms`）与首帧桶（frame=2，`ids=right#2,0#2,1#2,2#2,4#2,3#5,diagnostics#1`）。
HUD 文本重排帧单列 `hudRefreshOver`（本机 60s 运行为 0）。

**计数器自洽的两个坑（已修）**：

1. `AnimationRuntime` 句柄槽分两池：**0..31 预留给 persistent（无限循环）**，32..255 给短动画
   （淡出）。1000 个淡出动画只轮转短动画池，loop 的 slot/generation 全程连续
   （`restarts=0`）；`StepTrack` 仍清理"slot 已被复用"的孤儿 track，保证 `ActiveCount` 自洽。
2. `live` 不能再读 `added.size()`（里面有 `App::Remove` 测试用的额外按钮、Clear 后行容器
   指针也悬垂）：改为每帧对活着的行容器做 `ChildCount` 求和；`Clear` 时立刻清空 `rows`。

- 无限循环 60s：`finished=false`、值连续、`iterationsCompleted` 递增；
- Add 1000（每帧 100，运行时）→ 每帧 Remove 10（先 0.15s fade 再销毁）→ 0：
  `ChildCount=0`、`SceneWidgetCount=0`、宿主组件数回基线、命中每帧重建 ≤1；
- 删除 hover/capture/focus 控件不崩；删除后键盘输入安全；动画 owner `ActiveCount=0`、
  `callbacks=0`；
- 控件生命周期保留率（最末一个 add→remove 周期，删空后 settle 3 帧再取数）：
  `retentionBlocks ≤ 1%`、`retentionBytes ≤ 2%`、残留块 ≤ 64。绝对 CRT 差仍写入日志
  （`leakdiff` / `steady leak`）但**不作为判据**：宿主 D2D/console 的固定高水位约
  21–23KB，与控件数无关（100 与 1000 控件同量级），在本机 HEAD 基线上同样存在；
  绝对阈值 8192B 已不可复现（基线 3 次为 21.2/21.7KB）。真泄漏（控件/组件/文本缓存
  未释放）会让保留率显著非零，仍会被抓；结构性断言（`SceneWidgetCount=0`、
  宿主组件回基线、`GridCount=0`）保持不变。
- 关窗：`WM_CLOSE` → Run 返回 → `closeMs < 2000`（实测 Debug ~19ms / Release ~16ms）。

### 2.4 R4 cross-thread 验收（任意线程 Add / Remove / Clear）

阶段机在 App::Remove/Clear 收尾之前新增 **phase 65**（真实窗口、`--auto` 自驱动帧）：

1. 主线程在 Run() 前预置 `sub = root.Add<ui::Row>({...})`，Row 内预放 **5 个 Button**。
2. 阶段开始启动 **1 个后台 `std::jthread`**（测试代码禁用 `std::thread`，R4）：
   - `root->Add<ui::Button>({...})` 连续 **5 次**，每次再写 `text`（证明返回的 facade
     在应用前可安全写属性）；
   - 等 **2 帧**（`frameTick` 原子计数）后 `root->Remove(*facade)` 其中 **3 个**；
   - 再 `sub->Clear()`（清空那个预置 5 控件的 Row）；
   - 全程主线程继续 `onFrame` 记账（同一个阶段机，不阻塞、不 join 帧内）。
3. 帧首合并后断言（failures 计数走 `Check()`，不是 `aver::verify`）：
   - `add=5`：帧后宿主里**可见且可命中**（`PickForTest(center)==component`）的新控件 = 5；
   - `remove=3`：child 数从 `+5` 降到 `+2`，被删的 3 个旧中心点 `Pick` 到的 DebugId 不再是它们；
   - `clear=1`：`sub->ChildCount()==0`；
   - `noCrash=1`、`windowAlive=1`、`over=0`、notPicked=3、remain=2。
4. 证据落盘 `artifacts/selftest/lifecycle_cross_thread.txt`：

```
cross_thread add=5 remove=3 clear=1 noCrash=1 over=0 pass=1
```

`--auto`（或 `FUSION_TEST_AUTO=1`）下窗口不依赖物理鼠标/键盘：`hooks.wantsFrame`
常真（`!quit`），渲染线程按 16ms 节奏持续推进阶段机（R44 自驱动帧）。

### 2.5 实测（2026-11-11，`artifacts/selftest/lifecycle_accept_{debug,release}.txt`）

| 项 | Debug | Release |
|---|---|---|
| 无限循环帧数 / 60s | 3448 | 3446 |
| 轮次回绕 / iterationsCompleted | 29 / 29 | 29 / 29 |
| worstStepRatio（≤1.5） | 1.000 | 1.000 |
| loopPeakMs（<3.0） | 0.840 | 0.605 |
| Add 1000 → Remove 10/帧 | 100 帧，rebuild ≤1/帧，rebuildSum 96 | 95 |
| Remove 当帧不可命中 | 1000/1000 | 1000/1000 |
| 删除 hover/capture/focus | 1/1/1 | 1/1/1 |
| 动画 owner 删除 ActiveCount / callbacks | 0 / 0 | 0 / 0 |
| CRT 稳态周期逻辑块差 | 23 blocks / 1984B（阈值 32/8192） | 跳过（Release 无接口） |
| 关窗 closeMs | 21.2ms | 21.2ms |
| 进程退出码 | 0 | 0 |

CRT 校准（`artifacts/selftest/lifecycle_leak_calibration.txt`）：10 控件/周期与 1000 控件/周期
的稳态差都是 ~23–28 个 ~80B 小块（2032B / 1984B），与控件数无关——是 UIAnimation/COM 池 +
Harness 的背景漂移；**控件自身零残留**由 `SceneWidgetCount=0 / GridCount=0 / 宿主组件回基线` 证明。

`ui_target_range` 关窗回归复测（`artifacts/selftest/lifecycle_target_close.txt`）：用
`EnumWindows(pid+class=FusionUiWindowClass)` 取到真实主窗口后 `WM_CLOSE`，Release 实测
**closeMs=64ms**。之前"5s 未退出"是探针取到了同进程的 `MSCTFIME UI` 隐藏窗口并往它发
`WM_CLOSE`（探针 bug，不是 target 回归；target 源码未改）。

### 2.6 流畅度验收（v2 api/2c）

判据不看截图/`over` 计数，只看**帧间连续性**（`artifacts/selftest/lifecycle_fluency_{debug,release}.txt`）：

| 场景 | Debug | Release | 判据 |
|---|---|---|---|
| 稳态 1000 方块 + 无限循环 | p50 16.671 / p95 17.757 / p99 18.017 / max 18.574ms，drop 0.000%，wraps 9，restarts 0 | p50 16.655 / p99 17.987 / max 18.136ms，drop 0.000%，wraps 9，restarts 0 | p99≤20、drop<1%、restarts=0 |
| 批量删除（10/帧） | p50 17.014 / p99 28.998 / max 34.008ms，drop 3.810%，hist=[0,0,3,101,1]，rebuilds 111 | p50 17.016 / p99 17.981 / max 18.201ms，drop 0.000%，hist=[0,0,3,105,0]，rebuilds 110 | p99≤33、drop<5%、rebuilds≤帧数+16、restarts=0 |

**为实现流畅做的根因修复**：

1. **帧调度**（`platform/ui_window.hpp`）：连续帧等待从"每帧固定 16ms"改为
   "16ms − 本帧已花时间"（deadline 口径）。之前 onFrame 间隔 = 16.7+render ≈ 19–21ms，
   p99 直接超 20；修正后稳态 p50 ≈ 16.7ms。
2. **槽池隔离**（`animation_backend.hpp`）：0..31 给 persistent（无限循环），32..255 给短动画；
   删除期 1000 个淡出不再轮转 loop 的槽 → `restarts=0`、`gen` 连续。
3. **HUD 100ms 一次**（单 TextBlock 多行，一次 layout）；进度条填充每帧更新但不触发文本重排。
4. **淡出并发上限 16**：满员时其余直接 Remove；删除吞吐仍 10/帧，活跃 track 从 ~51 降到 ≤16+10。
5. **rebuilds 只统计删除期**（不再把停留期 HUD 重排算进来）：Debug 111 / Release 110，每帧 ≤1。

**录屏证据**（`artifacts/lifecycle/`，gitignore）：`steady.mp4`（15s，421 帧，avg 28.07fps）、
`deleting.mp4`（10s，279 帧，avg 27.99fps），gdigrab 桌面区域 2200×1400@30；`ffprobe` 字段、
`mpdecimate` 重复帧率（steady 0/421、deleting 0/279）、`freezedetect` 结果、40ms 两张截图
（`steady_a/b.png`，YAVG diff=0.848）与 `steady_sheet.png` 见 `lifecycle_fluency_release.txt`。
注：gdigrab 抓的是桌面合成，静止桌面占比高，`freezedetect n=-60dB` 会把 H.264 静态区误报成
短 freeze 段；时间戳连续性以内部 p50/p99 与 contact sheet 为准。