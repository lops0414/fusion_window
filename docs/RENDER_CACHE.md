# 渲染缓存与 Dirty redraws

右上角那块浮层显示的就是本文说的东西：

```
Dirty redraws 3 / 37   draw 0.80ms cpu 0.63ms  max 1.79ms
            ↑   ↑
            │   └─ 本帧**可能被看到**的组件数（视区外的条目不算，静态段按可见条目数计）
            └───── 本帧**重新生成过绘制内容**的组件数（缓存重录 + `#5` 动画直绘）
```

> ⚠️ **它只统计"控件缓存重录"。** 命令列表重录、命令重放、D2D 光栅化
> 都不在这个数里。所以 `0 / 37` 完全可能是 3.5ms 的一帧。
> 遇到"读数很干净但帧很慢"，直接看
> [PERF_PITFALLS.md](PERF_PITFALLS.md)，那里按症状列了二十条坑和定位流程；

浮层 Release 也显示（要贴每帧耗时的证据），每个数字的含义见第八节之二。
`FUSION_DIRTY_TRACE` 那份逐帧日志才是 Debug 专用的，见第八节。

## 一、两种绘制路径

每个控件每帧只会走其中一条：

| 路径 | 判定 | 每帧做什么 | 代价 |
|---|---|---|---|
| 静态段 | `IsDrawTimeDynamic() == false`（= 非动态 **且** 自报支持缓存渲染） | 整段一次性录进 `ID2D1CommandList`，之后 `DrawImage` 重放 | 一次重放 |
| 动态控件 | `IsDynamic() == true` | 单独一次 `RenderCached` | 一次 `DrawImage`（缓存有效时）|

静态段把**连续的**非动态控件合并成一张命令列表。段里任何一个控件需要刷新，
整段重录——所以段里塞进「其实每帧都在变」的控件会放大代价。

`IsDynamic()` 为 true 不等于每帧重录：缓存有效时只是把缓存的图再画一次，
不涨 `Dirty redraws`。只有 `cacheDirty_` 被置起来才会真重录。

两个例外要记住：

- **自报不可缓存**的控件（`SupportsCachedRendering() == false`）即使 `IsDynamic()` 为
  false 也走动态层——`IsDrawTimeDynamic()` 就是这两个条件的或。
- `WantsFrameTick()` 为真、正在逐帧改动画的控件，每帧**直接画**一遍，原因码记 `#5`，
  **会计入分子**，但不动缓存图（缓存里那份还是旧的，有效时照用）。

## 二、缓存是**局部坐标**的

每个控件的 `renderCache_` 按**控件自身坐标**录制（录制时把原点平移到 `bounds` 左上角），
重放时再平移回当前 `bounds` 原点。

这一条是整套性能的基础：**控件只是被挪了位置，不需要重录缓存**。
滚动、切页、重新布局的绝大部分开销都因此消失。

由此推出的两条规则：

1. `bounds` 变化只置 `dirty_`（这一帧要重画），**不置** `cacheDirty_`。
2. 只有**尺寸**变化才让缓存失效——`NeedsCacheRefresh()` 比较
   `cacheWidth_/cacheHeight_` 与当前宽高。

> 曾经这里是「绝对坐标录制 + 任何 bounds 变化都置 cacheDirty_」，
> 结果一次滚动就让整页控件重录（实测 29/37），切页同理。

## 二之二、滚动：整段平移重放，不重录

控件自己不动缓存还不够——静态段是一整块命令列表，控件挪了位置，
整段的内容就整体错位。

所以每一段还记着两件事：**录制时所属卡片的滚动量**和**每个控件当时的 bounds**。
滚动时按差值整段平移重放：

```cpp
offset.y = std::round(segment.recordedScroll - clipOwner->ScrollOffset());
// 平移用变换矩阵；不要给 DrawImage 传偏移量（见 §八之四的实测对比）
D2D1_MATRIX_3X2_F previous{};
context->GetTransform(&previous);
context->SetTransform(D2D1::Matrix3x2F::Translation(0.0f, offset.y) * previous);
context->DrawImage(segment.commandList);
context->SetTransform(previous);
```

两个细节都是实测踩出来的：

- **偏移必须取整**。分数偏移会让文字发虚，还会让 D2D 走重采样路径。
- **不许给 `DrawImage` 传偏移**，哪怕配 `NEAREST_NEIGHBOR`。传偏移时 D2D 把命令列表
  当**图像**处理（中间表面 + 采样合成），实测 1.42ms 对变换矩阵的 0.86ms。
  当年用"整数偏移 + NEAREST"把 3.18ms 压到 2.2ms，后来换成变换矩阵才进 1ms 级；
  现在滚动帧是 0.86–1.42ms（见 §八之二），`Dirty redraws` 是 0。

只有「整段恰好按滚动量平移」才允许重放。判定在 `SegmentNeedsRebuild()`：
逐个核对控件当前位置 == 录制位置 − 滚动差值，横向必须完全一致；
对不上（布局真的变了）就老老实实重录。

重放之后要给段里的控件补一次 `AcknowledgeDraw()`，
否则它们因为"被挪了位置"而挂着的 `dirty_` 会让宿主以为还有东西要画，每帧空转。

## 三、三个标志位

- `dirty_`：这一帧要重画（但缓存内容可能还有效，只是位置变了）。
- `cacheDirty_`：**缓存内容本身失效**，必须重录。
- `contentChanged_`：内容变了（不是纯动画）。配合 `IsOnlyAnimating()` 用：
  纯动画的帧不去重建缓存，动画结束后再重建一次。

## 四、`SupportsCachedRendering()` 的坑

返回 false 的控件**永远不会生成 `renderCache_`**。这带来两个连锁反应，
之前都踩过：

1. `NeedsCacheRefresh()` 不能写成 `cacheDirty_ || !renderCache_`。
   对这类控件 `!renderCache_` 恒真，于是它所在的静态段**每帧都被判定为脏**，
   整段重录，比每帧直接画一次还贵。

   ```cpp
   if (!SupportsCachedRendering()) {
       return cacheDirty_;   // 对这类控件，"要刷新" 只等于 "内容变了"
   }
   ```

2. `RenderCached()` 的返回值不能是 `cacheDirty_ || !renderCache_`。
   那个返回值会累加进 `Dirty redraws`，恒真就意味着浮层读数**永远至少等于
   这类控件的个数**，把真正的 churn 埋掉。但它也不能只等于 `cacheDirty_`：
   动画直绘（`WantsFrameTick()`，例如进度条的三角波、输入框的焦点态）每帧
   都重新生成命令，只认 `cacheDirty_` 会得到"有动画却 0 次重绘"。

   ```cpp
   const bool frameTick = WantsFrameTick();
   const bool redrew = frameTick || cacheDirty_;   // 这一帧到底重画没重画
   lastRebuildReason_ = frameTick ? 5 : 1;         // 5=动画 frame-tick 直绘
   ```

## 五、`IsDynamic()` 别图省事写 true

组件的 `IsDynamic()` 恒 true 是历史遗留写法（几乎每个控件都这么写）。
后果是它每帧都要走一次 `RenderCached`，哪怕没有焦点、没有动画、没有悬停。

已修的三个：

- `TextInput`：`focused_ || WantsFrameTick()`。没聚焦的输入框没有 caret 要闪，
  内容变化由 `MarkContentChanged()` 触发重录，不需要每帧。
- `ProgressBar`：只有「动画在跑」或「最终值还没画出去」才动态。后者靠
  `lastDrawnProgress_` 记上一帧画的值——动画停在 1.0 时若最后一帧画的是 0.98，
  还得再要一帧。
- `ScrollArea` / `TextBlock`：本来就带条件。

新写控件时先问一句：**静止时这个控件有东西在变吗？** 没有就别返回 true。

## 六、切页：显隐，不要删除重建

宿主级隐藏用 `UIComponent::SetOwnerHidden()`，不要直接用 `visible` 属性：
`Arrange()` 每帧都会把卡片里的控件强行设为可见（单列模式要藏左卡），
属性层面的隐藏会被下一帧覆盖。

- `Visible()` = `visible_ && !ownerHidden_`，两个维度分开。
- `UiHost::SetSceneComponentVisible(id, visible)` 走的就是 `ownerHidden`，
  并顺手把布局/渲染顺序/命中索引标脏。
- **重新显示不置 `cacheDirty_`**：只要 `bounds` 没变，缓存直接重放。
- **隐藏也不该无条件置脏**：只有控件真的处在悬停/按下/聚焦状态（或动画未归零）
  才需要重置交互状态并重录；没交互过的控件被隐藏时，缓存原样留着。
  这一条早期写成无条件 `MarkContentChanged()`，结果每页被隐藏一次就把整页
  缓存作废、预热全白做——详见 [PERF_PITFALLS.md](PERF_PITFALLS.md) 第 2 条。

画廊那 17 个页面就是这么做的：每页内容只构建一次，切页只切显隐。

### 预热：第一帧之前就把所有页面画一遍

只做显隐还不够：一个页面第一次被显示时，它的控件还没画过、没有缓存，
只能各录一次——这就是"首次访问某页 8/15、9/16"的来源。

所以加了一组宿主钩子，窗口层在第一帧之前循环调用：

```cpp
virtual bool WarmupPending() const;   // 还有没有要预热的东西
virtual bool PrepareWarmupPass();     // 切到下一个单元并标脏
virtual void FinishWarmup();          // 恢复成用户该看到的那个界面
```

窗口层在 `RenderFrame()` 里把这些帧画完但**不 Present**，所以用户看不到
中间页闪过；代价是一次性启动时间（17 页约 0.2–0.4s），
换来之后**每次切页都是 0 次重录**。

画廊的实现就是 `ShowPage(0..16)` 各走一遍再 `ShowPage(0)` 收尾。

> 预热能成立的前提是「隐藏不作废缓存」（见上一节）。这个前提被破坏过一次，
> 表现就是"预热明明跑了，首次切页还是重录 8–10 个控件"。
> 看到成片的 `#3`/`#4` 原因码先查这里。

## 七、布局必须幂等

`ArrangeCard` 以前每次都先按「不预留滚动条」排一遍，再按「预留」排回来。
净结果没变，但每个控件都经历了一次 `bounds` 变化——**一次切页正好两次多余的重排**，
缓存整片作废。现在改成从上一帧的预留状态出发，稳定状态下只排一遍。

排查这类问题的办法：`FUSION_DIRTY_TRACE` 打开后，每次卡片重排都会比对
每个子控件的位置，变了就写一行 `arrange <id> <旧> -> <新>`。
正常情况下这个文件里**不应该有 arrange 行**。

## 八、诊断：`FUSION_DIRTY_TRACE`

```
set FUSION_DIRTY_TRACE=D:\tmp\dirty.txt
```

每帧写入（数字变化时才落盘，避免刷屏）：

```
5/37 gallery.nav.search~1 gallery.page.16.progress~2
```

写盘**走 `utils::console` 的异步队列**（调用点持有函数内静态 `std::ofstream`，
`utils::console(stream, ...)` 只入队；新版 `console.hpp` 没有 `async_log_file` 了），
不在渲染线程里同步 `fopen`/`fwrite`——那样本身就会把 3ms 预算吃光，
测出来的数字也就不可信了。代价是强杀进程可能丢掉队尾几行，
取证时正常关窗（或等 1 秒再杀）即可。

前面是「重建数/渲染数」，后面是本帧真正重录了缓存的控件 id
（来自 `AddSceneComponent` 时写进 `UIComponent::SetDebugId` 的场景 id），
`~` 后面是重录原因（共五个，定义在 `ui_component.hpp:902-904`）：`1`=不可缓存控件内容变了，`2`=缓存脏（悬停/按下/动画），`3`=还没有缓存图，`4`=尺寸变了，`5`=动画 frame-tick 直绘。

再加一个 `FUSION_DIRTY_TRACE_ALL=1` 就**每帧都写**，用来回答
「这个控件是不是每帧都在重绘」——只看折叠后的输出是看不出来的。

### 实测基线

静止（17 页画廊，逐页采样）：**全部 0 / N**。

滚动（滚轮来回滚，内容确实位移）：**0 / 37**，不重录。
耗时峰值见下面第八节之二。

切页：**全部 0 / N**（首次访问也是 0，靠的是预热）。

## 八之二、每帧绘制耗时：预算 3ms
`Dirty redraws` 只回答"重画了多少"，不回答"这一帧花了多久"。所以另外统计：

```
Dirty redraws 0 / 37   draw 1.13ms cpu 0.92ms  max 2.38ms
```

- `draw` 是墙钟，`cpu` 是这一帧里本线程真正烧掉的 CPU 时间
  （`QueryThreadCycleTime` 差值，用 `QueryPerformanceCounter` 标定一次）。
- **预算看 `cpu`**：墙钟里混着线程被系统抢占的时间。
  实测抓到过"重建数 0、段重录 0、内容与上一帧完全一样却 3.15ms"的帧——
  那是抢占，不是绘制成本。两个数都显示，谁也不藏。
- 计时区间是 `BeginDraw()` 到 `EndDraw()`，不含 `Present` 的垂直同步等待。
- `UiHost::kFrameDrawBudgetMs = 3.0`。超了就变红，`OverBudgetFrameCount()`
  也会涨；画廊自检把它当失败条件，超一帧就 `FAIL reason=draw-over-budget`。
- **首帧单独算**（`FirstFrameCpuMs()`）：那是进程里第一次真正执行 D2D 绘制、
  建管线编译着色器，属于启动开销而不是循环开销。不计入预算，但也不隐瞒。
- 超预算的帧会通过 `SetDrawBudgetViolationCallback` 自报现场：耗时、重录数、渲染数、
  段重录数、段耗时、以及重录了哪些控件（带原因码）。
  阶段耗时**不在这个回调里**，另外从 `LastFramePhases()` 取，五个字段：
  `anim` / `layout` / `engine` / `diagnostics` / `endDraw`——`endDraw` 是
  每层 `context->EndDraw()`（含 surface 提交）前后取线程 CPU 时间累加得来的，
  窗口层把它作为第三实参传给 `ReportFrameDrawTime()`（本机 Release 实测 0.21ms）。
  没有这套就只能对着"重建数 0"瞎猜。

> `GetThreadTimes` 别用：它的精度只有一个时钟刻度（这台机器实测 ~15.6ms），
> 测 1ms 级的帧只会得到 0 或者 15.62。

实测（Release，2296×1390 客户端、DPI 200%，自检连跑 3 次）：

| 场景 | cpu | 墙钟 |
|---|---|---|
| 静止（含悬停在卡片上） | 0.63–0.85ms | 0.6–1.0ms |
| 滚动中 | 0.86–1.42ms | 1.4–2.0ms |
| 切页（首次/回访） | 1.5–1.9ms | 1.6–2.3ms |
| 自检全程峰值 | **1.70–1.93ms** | 1.7–2.1ms |

Debug 版慢 1.5–2 倍，自检峰值 **2.47–2.58ms**，同样在预算内。
两个配置都过，没有"只报 Release"的余地。

## 八之三、切页为什么也能是 0 次段重录

一趟页面切过去，可见集合变了，段的"条目序列"就变了。如果每切一次就
`CreateCommandList` 重录一遍，一页 30 个控件就是 2–3ms——之前超预算的
元凶就是它，而它**不计入** `Dirty redraws`，读数上完全看不出来。

所以现在多给一个容器：`archivedSegments_`。这一帧没用上的整段（换页造成的）
转存进去；切回来时按"条目序列完全相同"取回，仍然要过一遍
`SegmentNeedsRebuild()` 校验（内容变过就重录）。上限 64 段，够 17 页来回切。

> 顺带修了一个隐藏 bug：复用上一帧的段时只拷了 `commandList`，
> 没拷 `recordedBounds` / `recordedScroll`，于是 `SegmentNeedsRebuild()`
> 以为位置全变了，**每帧重录一次整段**。它同样不计入 `Dirty redraws`，
> 只有段计时（`lastFrameSegmentMs_`）能抓到。现在整段连元数据一起拷。

## 八之四、滚动平移：别给 `DrawImage` 传偏移量

命令列表是按页面坐标录的，滚动时整段平移重放。**平移必须用变换矩阵**：

```cpp
context->GetTransform(&previous);
context->SetTransform(Matrix3x2F::Translation(offset.x, offset.y) * previous);
context->DrawImage(segment.commandList);          // 对
context->SetTransform(previous);

context->DrawImage(segment.commandList, offset, D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR);  // 错
```

传偏移量的写法会让 D2D 把命令列表当成"图像"处理——走中间表面 + 采样合成，
等于每帧把整段光栅化一次。实测同一页、同一次滚动手势：

| 写法 | 每帧 CPU | 说明 |
|---|---|---|
| `DrawImage(cmd, offset, NEAREST)` | 1.42ms | 差值全在 `EndDraw` 里 |
| `DrawImage(cmd, offset)`（默认插值） | 1.42ms | 一样贵 |
| `SetTransform(平移)` + `DrawImage(cmd)` | **0.86ms** | 与静止帧持平 |

注意这只是"命令已经在缓存里"的两种重放方式的差别，**不是**要不要缓存的问题。
命令列表缓存是对的，错的是给它套了一个图像的偏移参数。

## 八之五、诊断浮层也要省

浮层每帧都画，但重排字符串 + 建 `IDWriteTextLayout` 在 Debug 下要 0.2ms 左右，
白扔在诊断自己身上。现在的规则：

- 计数（`Dirty redraws N / M`）一变就立刻刷新——那是用户要看的真相；
- 超预算立刻刷新并把数字标红；
- 其余情况最多 150ms 刷一次，毫秒数看趋势足够了；
- 布局对象缓存复用（`diagnosticsLayout_`），文字没变就不重建。

## 九、写新控件时的自查

- 静态内容 → `IsDynamic()` 返回 false，让它进静态段。
- 要每帧变的东西（光标闪烁、进度动画）→ 才返回 true。
- 不要自己缓存位图；`renderCache_` 由基类统一管。
- 绘制一律用 `bounds_` 里的绝对坐标，基类负责平移，
  **不要**自己去读 `context->GetTransform()` 手动加偏移。
- 不要依赖"每帧都会被重画"。静态段的命令列表可能整段被平移重放，
  控件自己的缓存在滚动、切页时都不会重录——内容变了必须走
  `MarkContentChanged()` / `MarkCacheDirty()`，只 `MarkDirty()` 是画不出来的。

## 十、坑：Render() 里 SetTransform 后写死 Identity（第 5c 步）

- 症状：某个动态控件之后的兄弟控件整体消失/错位；ColumnLayout trace 里 idx/bounds/visible 全对，卡片也没裁。
- 根因：Spinner::Render / TextInput 的静态层回放调用 context->SetTransform(...) 后把变换写死成
  Matrix3x2F::Identity()，覆盖了宿主为整张卡片/滚动设置的环境变换；后续兄弟控件于是按错误变换绘制。
- 改法：先 context->GetTransform(&previous) 保存，局部变换画完再 context->SetTransform(previous)；
  **Identity 不是“恢复”**。
- 证据：include/ui/components/primitives/spinner.hpp、include/ui/components/inputs/text_input.hpp；smoke step5c_spinner_mid.png。
- 待办：即使修好变换泄漏，把 Spinner 放在列表中间时后续兄弟仍然不可见（step5c_spinner_mid.png），
  说明静态段在动态控件之后的拆分/裁剪还有第二处问题，需在 5c 继续定位（不是 Column 布局问题）。

## 十一、坑：两套 ID2D1Factory 并用，整帧 D2DERR_WRONG_FACTORY（第 5c 步）

- 症状：Spinner 在列表中间时，**它之后的静态段整段不显示**（A/B/Spinner 在，C/D 消失）；
  命令列表都在、都重放了、`DrawImage` 也调了，但段内容就是不上屏。Spinner 的弧也只有淡轨道、
  accent 弧画不出来。把 Spinner 移到列表末尾则一切正常，把动态度量控件换成普通矩形也正常。
- 定位（关键读数）：`EndDraw()` 每帧都返回 `0x88990012` = **D2DERR_WRONG_FACTORY**
  （"一起使用的对象必须来自同一个工厂实例"）。D2D 在出错的那一帧把**其后的绘制命令整批丢弃**，
  于是错误点之后的任务（含静态段）全部消失。只看 `rebuilds/segments/ids` 完全看不出来。
- 根因：`platform/ui_window.hpp::CreateDeviceResources()` 用 `D2D1CreateFactory(SINGLE_THREADED)`
  自建了一个工厂来建 `ID2D1Device`/`ID2D1DeviceContext`；而 `ui::App(AppOptions)` 为了先建 facade，
  又调了一次 `D2D1CreateFactory(MULTI_THREADED)` 给控件用。`Spinner::arc_` 是**第二个工厂**建的
  `ID2D1PathGeometry`，却画在**第一个工厂**的上下文上 → `DrawGeometry` 触发 D2DERR_WRONG_FACTORY。
  画廊没这个 bug，因为 `GalleryScene` 直接用 `graphics.d2dFactory`（窗口那一份）。
- 改法：**一个窗口只允许一个 D2D 工厂实例**。`UiWindowHooks::d2dFactory` 允许 App 注入自己的
  控件工厂，`CreateDeviceResources()` 优先使用它；`App(AppOptions)` 把 `widgetContext_.d2dFactory`
  传进去。`Spinner::EnsureArc()` 增加 `aver::verify`：几何工厂必须等于 `context->GetFactory()`。
  不要用"把 Spinner 挪到末尾"或"每帧重录"绕开——那是掩盖。
- 证据：`ui_seg_repro` 修前/修后截图 `artifacts/frames_ime/step5c_seg_before_now.png` /
  `step5c_seg_after.png`；`EndDraw hr=0x88990012` 取自 FUSION_SEG_TRACE 探针；smoke part2
  `step5c_smoke_p2_after.png`（Spinner 在中间，Switch/Table/Tabs/TextBlock/TextInput/Toggle 全在）。