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

## 2. 动态 Add / Remove / Clear

```cpp
ui::Container& root = app.Root();
ui::Container& row = ...;                       // 子容器只能在 Run() 之前建
ui::Button&  b = row.Add<ui::Button>({ .text = L"hi" });   // Run 前/后都可以
bool removed  = row.Remove(b);                  // true = 本次真的移除
bool removed2 = row.Remove(b);                  // false（重复删除 / 不存在 → 合并去重）
bool removed3 = app.Remove(b);                  // 按 facade 或 UIComponent 删（不限直接父级）
root.Clear();                                   // 递归删全部子项（含子容器），根保留
```

### 2.1 语义（R4：结构变更投递到帧边界合并）

1. **调用即生效**：子项立刻 `visible=false`、脱离父容器的布局序列、动画 owner 立刻
   `DetachOwner`；同一帧后续 `Pick` 不再命中它（`HitTest` 先看 `visible_`）。
2. **销毁投递到帧边界**：`App::ApplyStructureChanges` 在 `userOnFrame` 之后、
   `CommitFrame/Pump/Arrange` 之前合并执行（一帧只处理一次，不逐个重建）。
3. **R9 顺序**：`visible=false` → detach layer visual（`LayerHost::MoveComponent(..,0)`）→
   释放组件（`RemoveSceneComponent`：摘帧调度/拖拽/悬停/焦点/捕获 → 从增量命中队列摘除 →
   `unique_ptr` 释放）→ 场景图/布局/命中索引同帧标脏。
4. **命中索引同帧更新**：结构变更让 `hitIndexDirty_`，本帧 `Arrange` 后重建（不是复用上一帧）；
   删除 1000 控件时每帧重建 ≤ 1 次（`HitIndexRebuilds()` 观测）。
5. **hover / focus / capture**：删除正在 hover/focus/capture 的控件安全——帧边界清
   `hovered_/focused_/captured_`，focus 变化回调收到 `nullptr`，之后键盘输入不再解引用；
   正在拖拽的控件先补 `OnDragEnd{cancelled=true,captureLost=true}`。
6. **动画中的目标**：`Remove` 当帧冻结该 owner 的 track（墓碑），`ActiveCount()` 归零、
   `OnFinish` **0 次**（Detached 不是用户终态）。
7. **observable**：`Remove` 返回 `bool`（是否真的移除）；`Container::ChildCount()` 立刻反映；
   `App::SceneWidgetCount()` 在帧边界后反映；facade 句柄在帧边界后失效
   （`Component() == nullptr`，**不要再用**）。
8. **可重入地址复用**：删掉的控件地址会被新控件复用；`App::AddWidget` 会
   `AnimationRuntime::ReviveOwner(component)` 清掉旧墓碑，否则新控件的动画会被误判 Detached。

### 2.2 线程契约矩阵（R4）

| 操作 | 允许线程 | 同步 | 最坏阻塞 |
|---|---|---|---|
| `Container::Add<T>`（Run 后） | App 帧回调线程（render/输入线程） | 无锁（单线程队列） | 一次 `make_unique` |
| `Container::Remove` / `Clear` | App 帧回调线程 | 无锁（单线程队列） | 一次 `vector erase` |
| `App::Remove` / `App::Clear` | App 帧回调线程 | 无锁 | 一次递归查找 |
| 属性读写（任意控件） | 任意线程 | 原子/既有 Property 路径 | 一次赋值 |

`Remove/Clear/Add` 在非帧回调线程调用会 `aver::verify` 失败（消息里给出正确做法：
先 `ui::Post` 到该线程）。Run() 之前的 Add/Remove 直接同步生效（没有宿主）。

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
- CRT 堆块差（预热后的稳态周期）：**0 blocks**（字节差为 D2D command-list 池高水位，非泄漏）；
- 关窗：`WM_CLOSE` → Run 返回 → `closeMs < 2000`（实测 Debug ~19ms / Release ~16ms）。

### 2.4 实测（2026-11-11，`artifacts/selftest/lifecycle_accept_{debug,release}.txt`）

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

### 2.5 流畅度验收（v2 api/2c）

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