# 性能踩坑清单（每一条都真踩过）

这份文档只记一件事：**怎么让一帧画在 3ms 以内**，以及那些
"读数很好看、其实每帧都在烧钱"的坑。

先记住这一轮最大的教训：

> `Dirty redraws N / M` 只统计"控件缓存重录"。
> **命令列表重录、命令重放、D2D 光栅化，全都不在里面。**
> 所以 `0 / 37` 完全可能是 3.5ms 的一帧。

下面每一条都是按"症状 → 根因 → 改法 → 证据"写的，照着抄不会错。

---

## 1. 复用静态段时只拷 `commandList`

**症状**：静止不动，`Dirty redraws 0 / 37`，可每帧还是 1ms 出头。
当时连 `segments=` 这个计数都还没有，等于**完全看不出来**；现在会看到
`segments=` 每帧都是 1 以上——那就是它。

**根因**：`UpdateStaticSegments()` 复用上一帧的段时，只搬了 `commandList`，
`recordedBounds` / `recordedScroll` 还停在默认值。于是
`SegmentNeedsRebuild()` 拿"当前坐标"和"零坐标"比，判定位置全变了，
**每帧都重录一遍整段**。这条开销不计入 `Dirty redraws`，只有
`lastFrameSegmentMs_`（日志里的 `segmentMs=`）能抓到。

**改法**：整段连元数据一起搬，不要手写字段拷贝：

```cpp
// 对
segment = std::move(previousSegments[candidate]);
// 错：只拷了半条命
segment.commandList = previousSegments[candidate].commandList;
```

**顺带**：匹配段不要按下标，按"条目序列（组件指针 + 裁剪归属）"比。
动静边界一变化下标就错位，按下标比会莫名其妙判成"不匹配"。

---

## 2. 隐藏控件时无条件 `MarkContentChanged()`

**症状**：预热明明跑过了，第一次切到某页还是要重录 8–10 个控件
（`ids=...#3` 或 `#4`），Release 3.1–3.2ms、Debug 3.5ms。

**根因**：`OnVisiblePropertyChanged()` 里无条件 `MarkContentChanged()`。
隐藏一次 → 整页缓存作废 → 预热完全白做（预热就是靠"每页先画一遍"）。

**改法**：只有真的需要重置时才作废：

```cpp
if (!visible_) {
    const bool needsReset = hovered_ || pressed_ || focused_
        || hoverAnimation_.Value() > 1e-3f
        || pressAnimation_.Value() > 1e-3f
        || focusAnimation_.Value() > 1e-3f;
    if (!needsReset) {
        return;                      // 没交互状态，缓存原样留着
    }
    ...重置状态...
    MarkContentChanged();            // 状态变了，缓存里的样子不再对
    return;
}
MarkDirty();                          // 重新显示：内容没变，只标脏
```

**验证**：悬停一个按钮 → 切页 → 切回来，按钮不能残留悬停态
（见 `artifacts/pic/hover_after_switch.png`）。

---

## 3. 给 `DrawImage` 传偏移量来做滚动平移

**症状**：滚动时每帧 1.4–1.5ms 涨到 3.0ms 以上；`rebuilds=0`、`segments=0`、
内容与上一帧完全一样，而日志里 `endDraw=2.0~2.6ms`。

**根因**：`DrawImage(commandList, offset, 插值模式)` 会让 D2D 把命令列表
当成**图像**处理——走中间表面 + 采样合成，等于每帧把整段光栅化一次。
插值选 `NEAREST_NEIGHBOR` 也一样贵，不是插值的问题。

**改法**：平移用变换矩阵，命令列表自身零偏移：

```cpp
// 对：命令按页面坐标录的，套个平移矩阵就是最直白的做法
D2D1_MATRIX_3X2_F previous{};
context->GetTransform(&previous);
context->SetTransform(D2D1::Matrix3x2F::Translation(offset.x, offset.y) * previous);
context->DrawImage(segment.commandList);
context->SetTransform(previous);

// 错：会被当成图像
context->DrawImage(segment.commandList, offset, D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
```

**证据**（Release，同一页、同一次滚动手势）：

| 写法 | 每帧 CPU |
|---|---|
| `DrawImage(cmd, offset, NEAREST)` | 1.42ms |
| `DrawImage(cmd, offset)`（默认插值） | 1.42ms |
| `SetTransform(平移)` + `DrawImage(cmd)` | **0.86ms** |

改完滚动帧和静止帧持平，`artifacts/pic/budget_final_scroll.png`。

---

## 4. 用 `GetThreadTimes` 量 1ms 级的帧

**症状**：`cpuMs` 永远是 0 或者 15.62 这种整齐得可疑的数字。

**根因**：线程/进程 CPU 时间只按时钟刻度更新，这台机器一个刻度约 15.6ms。
测 1ms 级的帧根本不够用。

**改法**：`QueryThreadCycleTime()` 取周期数，`QueryPerformanceCounter()`
标定一次"每毫秒多少周期"：

```cpp
static const double cyclesPerMs = [] {
    // 忙等约 4ms 标定一次，整个进程只做一次
    ...
    return static_cast<double>(endCycles - startCycles) / elapsedMs;
}();
```

它只累计"线程真正在跑"的周期，天然把被系统抢占的时间排除在外——
这正是我们要的口径。

**另一条**：墙钟同时记录并显示（`draw` 是墙钟、`cpu` 是 CPU 时间）。
实测抓到过"重建 0、段重录 0、内容与上一帧一样却 3.15ms"的墙钟帧，
那就是抢占，不是绘制成本。两个数都摆出来，谁也不藏。

---

## 5. 只按阶段计时，忘了 `EndDraw` 才是干活的地方

**症状**：阶段加起来只有 0.8ms，总耗时却是 3.4ms，看着像系统抢占。

**根因**：D2D 是延迟执行的。`Render()` 里只是把命令排进批次，
真正的光栅化大多发生在 `EndDraw()`。所以"阶段耗时"必须包含 `EndDraw`。

**改法**：每一层 `context->EndDraw()`（以及 DComp surface 的 `EndDraw()`）前后各取一次
线程 CPU 时间，累加后作为第三实参传给 `ReportFrameDrawTime(wall, cpu, endDrawCpu)`，
落到 `phases.endDraw` 单列。本机 Release 实测 **0.21ms**（`gallery: phases … endDraw=0.21`）。

> 曾经的坑：窗口层只传了两个实参，第三参吃默认值 0，于是 `endDraw` 永远是 `0.00`。
> 这比"没有这个字段"更坏——读表的人会得出"EndDraw 不花时间"的结论，
> 正好和本条根因相反。加字段的同时必须验证它真的有数。

**怎么读这些数**：

| 哪个字段大 | 说明什么 |
|---|---|
| `endDraw` | D2D 在执行批次：画得太多，或者把命令列表当图像用了（见第 3 条） |
| `engine` | 控件缓存重录 / 动态控件渲染 |
| `segments` + `segmentMs` | 静态段在重录（见第 1 条、第 6 条） |
| `layout` | 重新布局 + 重建命中索引 |
| `diag` | 诊断浮层自己花的钱（见第 7 条） |

---

## 6. 换页时整页重录（`archivedSegments_` 的意义）

**症状**：切页帧 `segments=3~4`、`segmentMs≈1ms`，页面上 30 个控件
重录一遍就是 2–3ms。

**根因**：换页后可见集合变了，段的"条目序列"也变了，于是每切一次就
`CreateCommandList` 重录一遍。同样不计入 `Dirty redraws`。

**改法**：这一帧没用上的整段转存进 `archivedSegments_`，切回来时按
"条目序列完全相同"取回，**仍然要过一遍 `SegmentNeedsRebuild()` 校验**
（内容变过就重录）。上限 64 段，够 17 页来回切。

---

## 7. 诊断浮层自己也要省

**症状**：`diag=0.2~0.4ms`，每帧白扔。

**根因**：每帧重排字符串 + 建 `IDWriteTextLayout`，Debug 下尤其贵。

**改法**：
- 计数一变立刻刷新（那是用户要看的真相），超预算立刻刷新并标红；
- 其余情况最多 150ms 刷一次，毫秒数看趋势足够了；
- `IDWriteTextLayout` 缓存复用（`diagnosticsLayout_`）。

---

## 8. 每帧重建裁剪归属 / 其他"每帧都跑一遍"的活

**症状**：Debug 静止帧也要 1.4ms。

**根因**：`RefreshComponentClipOwners()` 每帧对 37 个组件各做一次
`dynamic_cast` + 一次哈希插入；诊断还每帧重建 `wstringstream`。

**改法**：加 `NeedsRenderOrderRefresh()` 门控，只在可见集合/父级/弹层变化时刷。
记住一条：**凡是"每帧都跑"的循环，都要问自己凭什么是每帧。**

---

## 9. 指标会骗人：三个码要会用

超预算日志里的 `ids=` 带重录原因码：

| 码 | 含义 | 通常意味着 |
|---|---|---|
| `#1` | 不可缓存控件的内容变了 | 该控件每帧自绘（见第 8 条），属设计内；成片出现才查 |
| `#2` | 缓存脏（悬停/按下/动画） | 正常，交互导致 |
| `#3` | 压根没有缓存 | 预热没覆盖到，或控件不支持缓存渲染 |
| `#4` | 尺寸变了 | 缓存按尺寸录的，布局在反复改宽度（顺带查布局是否幂等） |
| `#5` | 动画 frame-tick 直绘 | **正常**：正在逐帧改动画的控件本来就该每帧重画（见第 8 条） |

看到 `#3`/`#4` 成片出现，基本就是"预热白做"或"布局不幂等"；
`#5` 成片出现只在"动画控件太多"时才值得查。

---

## 10. 在渲染线程/输入回调里同步写日志

**症状**：某个**打开日志**的版本比关日志慢一截；滚动时偶尔卡一下；
输入延迟肉眼可见。

**根因**：这些调用点大多每帧都跑（脏区追踪、滚动状态转储、IME 日志），
`std::ofstream` / `fopen_s + fwrite` / `std::cout <<` 都是同步 I/O，
一次落盘就是几十微秒到几毫秒，直接把 3ms 预算吃掉。

**改法**：控制台走 `utils::console(...)`（无锁栈 + 后台写线程，调用线程只入队）；
写文件先拿流再入队：

```cpp
// 函数内静态流：没设环境变量就是未打开的 one-time 构造，零开销、不碰文件系统
static std::ostream* stream = []() -> std::ostream* {
    static std::ofstream file = [] {
        const wchar_t* path = _wgetenv(L"FUSION_UI_TEST_DUMP");
        if (!path || !*path) {
            return std::ofstream{};
        }
        return std::ofstream(path, std::ios::binary | std::ios::app);
    }();
    return file.is_open() ? &file : nullptr;
}();
if (!stream) {
    return;
}
utils::console(*stream, "{}", line);   // 只入队，落盘在后台写线程
```

新版 `console.hpp` 是 MPMC 队列实现，**没有** `async_log_file` 了——别再引用它。

**注意**：异步写线程会丢尾巴——进程被硬杀（`Stop-Process -Force`）时，
队列里没写出去的几条就没了。看日志前先让它**优雅退出**（`CloseMainWindow()`）。

**规则原文**见 [AGENTS.md](../AGENTS.md) 的 R16，含一条可直接跑的自查命令。

---

## 11. 已知未解现象：失焦会话里的零星 3.3–3.6ms

**现象**：有一次手动会话（`git` 里 `focus=false`，窗口始终没拿到焦点）
出现 2 帧 3.33ms / 3.60ms，特征是：

```
frame=… rebuilds=0 rendered=37 segments=0 segmentMs=0.05
phases(anim=0.10 layout=0.00 engine=1.16 diag=0.24 endDraw=2.04)
```

零重录、零段重录、内容与前一帧完全相同，成本全在 `endDraw` 里。
之后 20 秒静止 soak、十几个交互 soak（滚动 + 切页 + 控件点击）都没能复现。

**当前判断**：跟窗口激活状态切换（DXGI 呈现路径变化、表面重建）有关，
与我们画的什么无关。**没有当成已修好**，先记在这里；以后再遇到同样的
指纹（`rebuilds=0 segments=0` 而 `endDraw` 很大），先查这一条，
别又从头猜一遍。

**后来的补充证据**（排查输入框问题时又撞上两次）：

- 一次 Debug 自检在 17 页扫完之后突然连超 13 帧，`cpuMs` 3.0–4.2，特征是
  `rebuilds=0 segments=0 rendered=37`、`endDraw=1.6–2.2`、`engine≈1.2`——
  和上面那条一模一样。**同一个二进制紧接着重跑两次：over=0，峰值 1.99/2.28。**
- 那次超预算紧跟在 `cmake --build` 之后（编译器 + 杀毒扫描正把磁盘压榨到顶）。
- 结论：这类成簇的超预算是**机器负载**投进来的，不是我们的绘制路径。
  排查顺序要反过来——先看"同期有没有编译/扫描在跑"，再怀疑代码。
  真要下结论，**同一个二进制至少跑两次**，单次结果不作数。

---

## 定位流程（照这个顺序走，别乱试）

1. 跑自检，看有没有 `draw over budget` 行；没有就看 `peakMs=` 离 3.00 还有多少。
2. 有超预算帧，先读 `phases` 五个数（`anim` / `layout` / `engine` / `diag` / `endDraw`）：
   - `endDraw` 大 → 第 3 条（命令列表当图像）或单纯画得太多；
   - `engine` 大 → 第 1/2/6 条（重录）；看 `ids=` 的原因码；
   - `layout` 大 → 布局在反复跑，查第 8 条与"布局幂等"；
   - `diag` 大 → 第 7 条。
3. `rebuilds=0 && segments=0 && endDraw` 大 → 先把墙钟和 CPU 时间对比，
   差得多就是抢占；差不多就落到第 11 条，别硬猜。
4. 改完必须三种场景都跑：静止 / 滚动 / 切页。自检已经内置
   （17 页切页 + 8 次真实滚轮，滚轮没生效会直接判 `scroll-not-swept`）。

## 复现命令

```powershell
# 画廊自检（切页 + 滚轮 + 控件点击，超一帧即失败）
$env:FUSION_GALLERY_SELFTEST = '1'
$env:FUSION_GALLERY_LOG = "$PWD\artifacts\log\gallery.txt"
Start-Process 'build\Release\ui_gallery.exe' -PassThru -Wait
```

看浮层：`Dirty redraws N / M   draw 墙钟ms cpu CPU ms  max 会话峰值`，
`cpu` 超预算时文字变红。

## 当前出口数字

| 配置 | 自检 firstMs | 峰值 cpu | 墙钟峰值 | 超预算帧 |
|---|---|---|---|---|
| Release | 1.42 | **1.76** | 1.79 | 0 |
| Debug | 1.62 | **2.30** | 2.30 | 0 |

分场景（Release）：静止 0.63–0.85ms（悬停在卡片上也是这个数）、
滚动 0.86–1.42ms（`Dirty redraws 0 / 37`）、切页 1.5–1.9ms。
20 秒静止 soak：0 超预算帧。

## 12. 悬停进出时控件内容整块"翻回旧文字"（静态段复用骗过了脏标记）

**症状**：多行输入框灌满文本、点框外失焦后，鼠标移入移出，画面可见明显闪烁。
`FUSION_UI_TEST_DUMP` 全程 `text=1508 / scrollY=536.021 / anchor=1353 / win=228 /
content=` **零变化**，`staticDirty` 三条件全 false——几何探针完全看不见问题。
120fps 逐帧录像（`-draw_mouse 0`）才暴露真相：459 帧里 **353 帧是注入前的旧文字**
（墨迹 3789）、106 帧是新文字（7065），**24 次来回翻转**，且翻转 bbox 只覆盖文字区
`28,37,457,175`，边框与相邻控件不动。

**根因**：控件的 `cacheDirty_` / `contentChanged_` 在**直接画**路径里被清掉，
而直接画 != 静态命令列表已重录。

```text
注入 text=1508 -> MarkContentChanged() -> cacheDirty_=true
悬停进入 -> TextInput IsDynamic() -> 宿主走 DrawDynamicControl
        -> RenderCached() 非缓存分支直接 Render() -> 旧代码在这里清 cacheDirty_
悬停离开 -> 宿主复用旧 StaticSegment
        -> SegmentNeedsRebuild() 查 NeedsCacheRefresh() 得到 false
        -> 重放注入前录制的旧 commandList（旧 text=76 的内容）
```

**改法**：把"清内容脏标记"从直接画分支挪到**静态段录完之后**。
`ui/core/ui_component.hpp` 新增 `AcknowledgeStaticRecording()`；
`ui/core/host.hpp` 的 `RebuildStaticSegment` 录完这一段后对所有 entry 调用它；
`RenderCached()` 的动态直画分支不再清 `cacheDirty_` / `contentChanged_`。
滚动条淡入淡出逻辑一行未动（用户明确要求保留该设计）。

**证据**：同一场景修前/修后各录一次，我用独立脚本数帧：
修前 459 帧、旧内容 353 帧、翻转 24 次；修后 427 帧、旧内容 **0** 帧、翻转 **0** 次、
墨迹恒定 7065。Release/Debug/gallery 三目标编译零错误。

## 十二条：调整窗口大小时画布闪烁（resize 每拖一格闪一次）

**症状**：拖动边框缩放窗口时，画布区域每个尺寸步长都闪一下黑/白；不拖不闪。
用户肉眼可辨，`gdigrab` 抓屏几乎抓不到（BitBlt 抓的是合成后的成品，一帧以内的
闪容易被漏掉或撕掉，所以"抓到 0 个空白帧"不能当作"没有闪烁"）。

**根因**：`platform/ui_window.hpp` 的 `ResizeSwapChain()` 里
`BuildLayers()` 每次 resize 都重建 DComp surface（`CreateSurface` → 空的），
并立刻 `SetContent(新 surface)` + `dcompDevice->Commit()`：
DWM 先合成出去的就是这张**空表面**（黑/透明），`RenderFrame()` 之后才把新内容
画进去。每拖一格就提交一次空表面，所以每格闪一次。

另有第二个必要条件：`WM_NCCALCSIZE` 里只投递 Resize 命令、**不等待**上屏。
基线 `main.cpp:1617-1621` 是 `g_ResizeDoneEvent.Capture()` → 投命令 →
`HybridWait(…, 1500, INFINITE)`，UI 线程阻塞到新尺寸第一帧 Present 完成。
移植时把这条等待删了（`src/demo.cpp` 的注释写明了"原来阻塞等待"）。

还要注意 `resizePending.exchange(false)` 之后再读 `resizePending` 一定是 false，
`shouldDraw` 必须单独记一个 `resizedThisPass`，否则交换链 ResizeBuffers 了却
不画不 Present。

**改法**：
1. `BuildLayers(state, /*commitVisuals=*/false)`：resize 路径不提交空表面，
   交给 `RenderFrame()` 末尾那次 `Commit()`（画完才提交）。
2. 恢复基线的等待语义：层提供 `CaptureResizeSignal()` / `WaitResizeDone()`，
   demo 在 `WM_NCCALCSIZE` 里投完命令后阻塞等待（1500ms 超时兜底，绝不永久挂住）。
3. `resizedThisPass` 参与 `shouldDraw`，保证 resize 一定跟着一帧绘制。

**证据**：真实拖拽 1920x1200 → 1650x1020，逐帧统计左上稳定区 std 无跌落、
空白帧 0；用户肉眼确认"已成功修复"。
**教训**：抓屏统计不能替代肉眼；闪一帧的东西要用更直接的手段（缩小范围高倍录制、
或直接看提交时序）验证。

### 修订（同日）——"有时卡顿"与等待上限

- 基线源码位置更正：通知点在 `main.cpp:1082-1090`（`Commit` → `Present` → `if (receivedResizeCmd) Notify`），
  等待点在 `main.cpp:1617-1621`（`HybridWait(expected, 1500, INFINITE)`）。
- 基线之所以"感觉不到卡"：它的渲染线程**连续出帧**，这个等待实际上只等一个正常帧；
  移植版每步要 `ResizeBuffers` + 重建全部 DComp surface，同样的 1500ms 等待会把整段
  重建成本串到 UI 线程上，于是拖动时偶发停顿。
- 改法：等待上限**封顶一帧（16ms）**。防闪不依赖等待，而依赖"新表面画完才 Commit"；
  封顶只是保住常见情况下的"新帧已上屏"，同时把最坏停顿锁死在一帧以内。
- 结论：**不要为了防闪去阻塞 UI 线程**；先让提交时机正确，再把等待当作可选保险。

### 修订（2026-12-02）—— 最终方案：三路握手 + 双缓冲 + DwmFlush（用户实测通过）

第十二条原来的改法（"新表面画完才 Commit"）不够。最终确认的根因是两段时序空隙，
**三步缺一不可**：

1. **握手（`RequestResizeAndWait`，三路覆盖）**：`customCaption` / `extendIntoClientArea` /
   **默认 System 窗口（DefWindowProc 之后、return 之前）**。UI 线程投 Resize 命令后，
   等 `appliedWidth/appliedHeight` **达到目标尺寸**（不是"信号变了"——信号可能来自
   WM_SIZE 投递的那条命令，不代表这次尺寸的帧已经画完）。
2. **双缓冲（每帧新建 `pendingSurface`，画完再切）**：resize 时新建一张新尺寸的表面，
   `SetContent` + `Commit` 之后才把 `virtualSurface` 换过去。
   直接 `virtualSurface->Resize()` 会清空正在显示的表面——DWM 在 Commit 前合成到的
   就是空白。
   **复用版（back 只建一次、之后 Resize 它）实测会重新闪**：交换后的尺寸跟踪一旦错位，
   back 就带着错误尺寸被画、被显示；不要为了省分配开销退回复用，除非重做尺寸跟踪并
   重新验证四个方向。
3. **`DwmFlush`（Commit 之后、放行 UI 线程之前）**：只 Commit 不够——窗口尺寸变化生效时
   DWM 手里可能还是旧尺寸的表面（表现为内容被拉伸/滞后一帧）。`DwmFlush()` 等 DWM 真正
   合成一次，UI 线程再返回，画面已经是新内容。在**渲染线程**调用，只在 resize 帧、
   窗口可见且非最小化时执行。

作用点：WM_NCCALCSIZE 的 customCaption / extendIntoClientArea / 最大化 / 默认 System 四个分支。

验证：用户实测「真不闪了」；`ui_gallery`/`ui_facade_size_test`/`ui_primitives_test` rc=0；
关窗探针 `readyMs=152.9 closeMs=60.4 exit=0 pass=1`；`fusion_window` 关窗 exit=0；
Release/Debug 各 44 exe。

### 排查路径（按时间顺序，给后来者少走弯路）

1. 先怀疑「提交时机」→ 补 WM_NCCALCSIZE 握手（只覆盖扩展帧/自绘标题栏）→ **仍闪**；
2. 发现普通 System 窗口走 `DefWindowProc`、绕过了握手 → 补默认分支 → 仍闪；
3. 把等待判据从「信号变了」改成「applied 尺寸达标」（WM_SIZE 的通知不代表这次尺寸画完）→ 仍闪；
4. 看 `virtualSurface->Resize()` 会清空正在显示的表面 → 双缓冲（每帧新建 pending）→ 明显改善，
   但快速拖动仍有残留；
5. 加 `DwmFlush`（Commit 后等 DWM 真正合成一次）→ **用户实测不闪**；
6. 想把 pending 改成复用（省分配）→ **重新闪**（交换后的尺寸跟踪错位）→ 回滚为每帧新建。

**教训**：这类问题不要只盯一个机制。三个环节（窗口线程、表面内容、DWM 合成）各有一个空窗，
缺一个就闪；光靠录屏统计（尤其多窗口遮挡时）很难定量，最终要靠「用户快速拖动 + 肉眼确认」。

## 十四条：外部时钟驱动的控件（进度条）必须自报「帧驱动源」

**现象**：gallery 的 ProgressBar 页，动态进度条（0–100%）不动，必须移动鼠标才重绘一下；
Spinner 却自己在转。

**根因**：宿主的进度条三角波在帧内 `progressAnimation_.ObserveValue(...)` 推进，
而 `NeedsContinuousRedraw()` 只看 AnimationRuntime / 补间引擎 / 帧调度表——不知道这个外部时钟。
于是：没有出帧请求 → onFrame 不跑 → 值不变 → 更不会请求下一帧（鸡生蛋）。
鼠标移动是输入事件，附带触发一次重绘，看起来才「动一下」。Spinner 走 AnimationRuntime，
`HasRunningAnimations()` 让宿主持续出帧，所以正常。

**修法**：`UIComponent::HasExternalFrameDriver()`（默认 false），带外部时钟的组件
（`ProgressBar` 在 `animation_ != nullptr` 时）返回 true；宿主每帧扫可见组件，存在就驱动
三角波并置 `dynamicProgressPresent_`，`NeedsContinuousRedraw()` 计入它。
静态页没有这类控件，标志为 false，**不破坏 R50 静止零重绘**。

**判据**：任何「值由帧内代码推进」的控件，都必须让宿主知道「我要下一帧」；
只写 `WantsFrameTick()` 不够（它本身要靠出帧才会被问到），要显式上报驱动源。

验证：ProgressBar 页间隔 2s 三张截图，动态条宽度 46 → 1105 → 755（在动）；
`ui_primitives_test` / `ui_gallery` rc=0。

## 十三条：进度条（及任何"自报不可缓存"控件）间歇闪空一帧

**症状**：鼠标在画布视区移动时，GPU 进度条"UIAnimation bridge N%"整块消失一帧，
下一帧恢复；鼠标不动时不出现。缩到条的中线一行看，缺失帧表现为该行深色填充
整段变亮（不是面积统计里那种含糊的"亮度变化"）。

**根因**：`ProgressBar` 声明了 `SupportsCachedRendering() == false`，但静态段切分
（`UpdateStaticSegments`）与绘制任务生成（`GenerateDrawTasks`）只看 `IsDynamic()`。
进度条的 `IsDynamic()` 在动画停/启的一瞬间会翻成 `false`，那一刻它被扫进静态段、
录成命令列表；随后几帧重放的是那帧的旧命令列表，于是整块消失一帧。

**改法**：加 `IsDrawTimeDynamic(component)` = `component.IsDynamic() ||
!component.SupportsCachedRendering()`，两处切分统一使用——自报不可缓存的控件
永远走动态绘制，绝不进静态段。

**证据**：120fps 录 348 帧，逐帧取填充段最长连续深色像素长度：修前面积统计
30/342 帧骤降；修后 min=247 / max=534 / 中位=395，骤降帧 **0**。

**教训**：`IsDynamic()` 是会随时间翻转的状态，不能用来做"结构性分组"的唯一依据；
结构性分组要用"组件能力"（能否缓存）判定，动态与否只决定"这一帧画不画"。

### 确认与复盘（用户实测通过后补记）

**现象**：鼠标在画布视区内移动时，"UIAnimation bridge N%" 这条 GPU 进度条整块
消失一帧、下一帧恢复；鼠标不动时不出现。

**根因（一句话）**：这是一个"自报不可缓存、却又被允许进静态段"的控件，在
`IsDynamic()` 短暂翻假的那一帧被录成静态命令列表，随后几帧重放的是那一帧的旧值。

拆开看是三个事实叠在一起：

1. `ui/components/primitives/progress_bar.hpp` 里 `SupportsCachedRendering()` 返回 `false`
   —— 作者本意就是"别缓存我，我每帧都要重画"；
2. 但静态段切分（`UpdateStaticSegments`）与绘制任务生成（`GenerateDrawTasks`）
   做结构性分组时**只看 `IsDynamic()`**，没看 `SupportsCachedRendering()`；
3. `ProgressBar::IsDynamic()` 的判定是
   `animation_->IsAnimating() || !NearlyEqual(lastDrawnProgress_, value)`，
   在动画**停/启交界**会短暂返回 `false`。就在那一帧，它被当成静态控件扫进静态段，
   `DrawImage(commandList)` 被录下来；之后几帧 `IsDynamic()` 又变回 `true`，
   但静态段里那份**旧的**命令列表仍在被重放，于是进度条显示的是过期快照，
   看上去就是"整块消失一帧"。

鼠标移动之所以是触发条件：悬停会让静态段判定为脏、触发重建，段内容一变，
这条错位路径就被走到；鼠标静止时脚本不重建，问题不显形。

**修法**：

```cpp
// 结构性分组只看"能力"，动态与否只决定"这一帧画不画"。
static bool IsDrawTimeDynamic(const UIComponent& component) {
    return component.IsDynamic() || !component.SupportsCachedRendering();
}
```

`UpdateStaticSegments` 与 `GenerateDrawTasks` 两处切分统一改用它：**自报不可缓存的
控件永远不进静态段**。

**证据**：
- 修前：120fps 区域录制，逐帧取进度条填充段最长连续深色像素长度，342 帧里
  30 帧骤降（最低只剩 20 个暗像素 ≈ 整块没了）；
- 修后：348 帧，min=247 / max=534 / 中位=395，**骤降帧 0**；
- 用户肉眼实测确认闪烁消失。

**通用教训**：凡是"能不能缓存"这类**结构性**属性，必须由 `SupportsCachedRendering()`
这类稳定能力位决定；`IsDynamic()` 是会随时间翻转的运行态，把它当分组依据，
就会在状态翻转的那一帧产生错位。这条对以后新增的任何自绘控件都适用。

## 第十四条：自检自己出错——"按键没派发"其实是两个自检缺陷

**症状**：画廊自检 17 页全部 `FAIL reason=keys-not-dispatched tab=false caret=true`，
`page=` 行里 `fg=false keys=false`，`failures=34/35`；Release 与 Debug 一致，
回退到修前提交也照样失败（排除"最近改动引入"）。

**根因一：进程拿不到前台，`SetForegroundWindow` 静默失败。**
自检是被 PowerShell `Start-Process` 被动拉起的，进程既没有前台权限、也没接收过
用户输入事件，`SetForegroundWindow` 会失败而且不报错。窗口没焦点 → 不触发
`WM_SETFOCUS` → TSF 不接管 → 注入的按键落空。

```cpp
// 借前台线程的输入状态，抢一次，再分离
DWORD foregroundThread = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
AttachThreadInput(selfThread, foregroundThread, TRUE);
SetForegroundWindow(hwnd); SetActiveWindow(hwnd); SetFocus(hwnd);
AttachThreadInput(selfThread, foregroundThread, FALSE);
```

抢不到就直接记 `FAIL reason=cannot-take-foreground` 并停，别让后面几十条断言
在错误前提下跑出一堆误导性结论。修完 `fg`/`focus`/`imeFocus` 全变 true，
失败数从 35 降到 17——说明另外一半失败也是它引起的。

**根因二（剩下那 17 条）：自检同步读状态，撞上渲染线程异步派发。**

```cpp
SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, lParam);   // 只是把 FrameCommand 入队
gallery->FocusedComponent();                       // 渲染线程还没处理，读到旧值
```

`DispatchCommand` 在**渲染线程**上才调用 `HandleKeyDown`，而 `SendMessageW`
把命令塞进队列就返回。自检紧接着读焦点，必然读到"还没处理"的状态。这不是产品
缺陷，是测试的竞态。

改法：发完按键轮询目标状态直到变化或超时，而不是立刻断言。

```cpp
const auto waitFor = [](auto&& pred, int timeoutMs) {
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    while (GetTickCount64() < deadline) { if (pred()) return true; Sleep(1); }
    return pred();
};
SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, lParam);
const bool tabHit = waitFor([&]{ return gallery->FocusedComponent() != before; }, 300);
```

`WM_CHAR` 打字符、`VK_LEFT` 移光标同样要等（它们也走 `HandleWin32Message` 队列）。

**证据（修后，本机 3072×1920 / DPI 200%）**：

| 配置 | 运行 | firstMs | peakMs | wallPeakMs | over | 结果 |
|---|---|---|---|---|---|---|
| Release | 1 | 0.79 | 2.40 | 2.41 | 0 | PASS，17 页 0 失败 |
| Release | 2 | 0.75 | 2.31 | 2.45 | 0 | PASS |
| Release | 3 | 0.70 | 1.63 | 1.67 | 0 | PASS |
| Debug | 1 | 2.06 | 2.98 | 2.87 | 0 | PASS |
| Debug | 2 | 1.59 | 2.36 | 2.35 | 0 | PASS |
| Debug | 3 | 1.74 | 2.82 | 2.62 | 0 | PASS |

页覆盖 0–16 全 17 页，`navItems=17`，`failures=0`。

**通用教训**：自检失败先怀疑自检。三条判别信号——
① 回退到"已知好"的提交仍然失败 → 环境或自检问题；
② 失败项里混着 `fg=false` 这类环境观测量 → 先把环境修对再看产品；
③ 往入队式异步架构里注入输入后**立刻**读状态 → 一定是竞态，
   要么等状态变化，要么等服务端回执，不能拿"读到的旧值"当结论。

## 第十五条：视区外的动画控件仍在重画，`Dirty redraws` 分子分母都失真

**症状**

画廊 Home 页静止时浮层读数为 `Dirty redraws 5 / 37`，`ids` 是
`nav.search~1 page.15.progress_static~1 page.16.progress~1 page.19.input~1 page.20.memo~1`
——这五个全是 `SupportsCachedRendering()==false` 的 TextInput / ProgressBar。
其中 `page.16.progress` 在卡片视口下方（`arrange` 里 y=766..816，卡片底 671），
根本看不见，却每帧都被算成"重绘"，而且屏幕内容并没有变化：窗口在空转。
滚到 Spinner 处才暴露出第二个问题：Spinner 明明每帧都在转，分子却是 1，
因为进度条的三角波被它顺带带着画了却不计数。

**根因（三层，都是"读数≠事实"）**

1. 动效 tick 没有标脏（`animationSystem_.Update()` / `ObserveValue` 只推进数值），
   所以不是 (a)"动画把组件标脏"。真正的浪费在绘制阶段：
   `IsDrawTimeDynamic()` 让不可缓存控件每帧进动态层，`RenderDynamicTask` 只
   `PushAxisAlignedClip` 让 D2D 在光栅化时丢弃图元，`Render()` 本身照样跑
   （文本排版、圆角矩形、几何一个不少），诊断也照样 +1。
2. 不可缓存控件的 `cacheDirty_` 只有 `AcknowledgeStaticRecording()` 会清，
   而它们永远进不了静态段 ⇒ 一旦 `MarkContentChanged()` 置真就永远为真，
   `RenderCached()` 永远返回 true、`NeedsRedraw()` 永远为真：宿主不停出帧、
   分子恒等于这几个控件的个数。分母 37 又是"场景全部组件"，把视区外的也数进去。
3. `ProgressBar` 的值由宿主每帧的三角波推进，但它从不 `WantsFrameTick()`：
   只有别的动画在跑时才顺带被画。别的动画一停，进度条就冻住；诊断分子也
   只算那个"主动要帧"的 Spinner，漏掉真实重绘的进度条。

**改法**

- `UiHost::ComponentPaintsInViewport()`：按 `viewport_` + 所属卡片 `Bounds()`
  做保守剔除（有弹层的一律不剔，避免 ComboBox 下拉被裁）。动态层任务在
  `RenderDynamicTask` 里先剔除：不画、不重录、**不进分母**；
  `AcknowledgeCulledDraw()` 只对不可缓存控件清 `cacheDirty_`（可缓存控件
  必须留着，滚回来要按它重录）。
- 分母改成"本帧真的可能被看到的组件数"：静态段逐条判视区（段结构不变，
  整段仍整体重放），动态任务只数未被剔除的。
- 分子改成"本帧真的重新生成过绘制内容/命令的组件数"：新增原因码
  `#5 = 动画 frame-tick 直绘`；不可缓存控件的 `redrew = WantsFrameTick() || cacheDirty_`。
- `ProgressBar::WantsFrameTick() = IsDynamic()`：动画自己驱动帧，不再靠别的控件带。
- 浮层追加 `detail=progress#5,spinner#5`（短名+原因码，最多 8 个，超出折成 `+N`）；
  字符串只在计数变化/超预算/150ms 节流点重建，动画/热路径不碰 I/O（R16）。
- 停帧后渲染线程会在 `HybridWait(INFINITE)` 上睡死：UI 线程直接改场景
  （自检的 `ShowPage`、`kWmGalleryPage`）当年必须显式 `RequestRedraw()`，
  否则命中索引还停在上一页——自检会报一堆 `focusFails`。现在这条缺口已从根上补了：
  `SetSceneComponentVisible → RequestFrame()` 会自动叫醒渲染线程
  （`RequestRedraw()` 是窗口层的 API，不在 `UiHost` 上，别写错层级）。
  旧唤醒缺口，不是剔除逻辑本身的问题。

**证据（本机 200% DPI，Release）**

| 场景 | 改前 | 改后 |
|---|---|---|
| Home 静止（无动画可见） | `5 / 37`，ids 含 4 个视区外控件 | `0 / 20`，无 detail |
| 滚到进度条+Spinner 可见 | `1 / 18`（只算 Spinner） | `2 / 18 detail=progress#5,spinner#5` |
| 滚到底（无动画可见） | — | `1 / 14 detail=card#2`（滚动条淡出结算帧） |
| 滚回顶部 | — | 内容正确、`1 / 20 detail=card#2`，再按无状态键后 `0 / 20` |

截图：`artifacts/pic/dirty_home_static_after.png`、
`dirty_scroll_mid_after.png`、`dirty_scroll_bottom_after.png`、
`dirty_scroll_back_after.png`；逐帧日志 `artifacts/log/dirty_all_mid.txt`
（连续 34 帧 `2/18 ... progress~5 spinner~5`）。

自检：Release `firstMs=0.49 peakMs=1.31 wallPeakMs=1.50 over=0 PASS`；
Debug `firstMs=1.24 peakMs=1.83 wallPeakMs=2.02 over=0 PASS`。

**教训**：`Dirty redraws` 的分子分母必须能各自独立回答两个问题——
"这一帧谁真的重画了"和"这一帧谁真的可能被看到"。只要分母里混着视区外的
控件、分子里漏掉动画直绘，读数就会同时骗过"停帧优化"和"动画是否在跑"。

## 第十六条：给静态控件加逐帧补间，等于每帧重录整个静态段

**症状**：给 `Table` 加行悬停补间（每行一个 0..1 动画槽，0.16s）后，
预想中补间期间每帧只直绘这一行。但如果 `Table` 仍留在静态层
（`IsDynamic()==false`），`SegmentNeedsRebuild()` 里的
`entry.component->WantsFrameTick()` 在补间期间**每帧**为真，于是
`RebuildStaticSegment()` 每帧重录整段命令列表——十六毫秒的稳帧没了，
`segments=` / `segmentMs=` 会明显变大，同一段里的其它静态控件也被连累重录
（和第十三条的"自报不可缓存却被扫进静态段"是同一条边界的两面）。

**根因**：静态层"能否重放"的判定包含 `WantsFrameTick()`，这本身是对的——
动画必须逐帧直画；但静态层的逐帧直画只能靠"整段重录"实现，代价随段长度增长。
所以逐帧补间的控件不能留在静态层。

**改法**：`Table` 覆写 `IsDynamic() const { return true; }`；悬停只在
"行号变化"那一次 `AnimateSlot(..., 0.16, 0.3, 0.3)`，`Render()` 读槽值算行底色
alpha，补间期间不再碰 `MarkCacheDirty()`。动态层的代价只是每帧多一次
单控件命令列表重放（`DrawImage`），可以忽略。

**证据**（`FUSION_ANIM_PROBE=1` 逐帧，Release，客户端 2296×1390 / DPI 200%）：
`Table` 悬停进入 n=0..5 全是 `detail=...table#5`，n=6 稳定帧
`detail=table#2`（整段/单控件缓存结算一次）；悬停退出同样 `table#5`×6 +
一次 `table#2`。同一轮自检 `peakMs=1.23–2.05 over=0 PASS`。

**教训**：逐帧补间的控件必须常驻动态层；静态层只放"内容与几何都不逐帧变"
的控件。`WantsFrameTick()` 一真，静态段就要整段重录——不是多画一条，
而是把整段重新录一遍。

## 第十七条：可展开诊断浮层如果做成"普通缓存控件"，补间会每帧 #2 并重录静态段

**症状**：想给右上角 `Dirty redraws` 浮层加"点箭头展开 detail="，最直觉的
写法是把它做成一个普通 `UIComponent`，靠 `MarkCacheDirty()` + 高度补间来
放大。结果展开/收起期间每帧诊断行都是 `diagnostics#2`，`segments=` 也从 0
变成非 0：补间只改了浮层自己的高度，却把同段的静态控件一起拖去重录。
浮层还常常挡不住点击：按钮和卡片的滚动条顶部重叠，点箭头变成拖滚动条。

**根因**：
- 缓存控件的 `NeedsCacheRefresh()` 只看 `cacheDirty_`/尺寸；补间每帧改
  `bounds` 或 `MarkCacheDirty()`，于是每帧重录；若它在静态层，
  `SegmentNeedsRebuild()` 里的 `WantsFrameTick()` 又会把整段拖下水。
- 命中测试如果绕过宿主的 `Pick`/`CursorAt` 另写一套矩形判断，z 序、
  owner-hidden、滚动条优先级都不在同一个决策里，必然出现"该点的没点到、
  不该穿透的穿透了"。

**改法**：
- 新增 `detail::DiagnosticsOverlay final : public UIComponent`，作为
  `SceneGraph::Lane::Floating` 组件挂进宿主；`IsDynamic()==true` 且
  `SupportsCachedRendering()==false`，展开补间走 `AnimateSlot(L"expand",
  0.14, 0.3, 0.3)`，补间帧是纯动态直绘。
- bounds 固定为"完全展开"的最大矩形，命中索引不随补间每帧改；实际可点区域
  由 `HitTest()` 收紧为"箭头按钮（收起态）/整块面板（展开态）"，摘要行不拦
  页面控件的点击。
- 箭头按钮与卡片滚动条顶部重叠时，`cardScrollTarget()` 先问浮层
  `HitTest()`，命中就返回 null，把点击让给浮层。
- 摘要与明细各用一条 `IDWriteTextLayout`，明细按展开高度裁剪并做透明度
  渐显；字符串/布局仍只在计数变化/超预算/150ms 节流点重建。

**证据**（`FUSION_DIAG_PROBE=1`，Release，200% DPI，日志
`artifacts/log/diag_probe.txt`）：展开帧
`expand=0.000/0.116/0.406/0.720/0.962 detail=diagnostics#5 segments=0`，
收起帧 `expand=1.000/0.884/0.585/0.263/0.032 detail=diagnostics#5
segments=0`；结算帧 `detail=` 为空、`segments=0`。全程没有 `#2`、没有静态段
重建。同一轮自检 Release `firstMs=0.45 peakMs=1.49 over=0 PASS`，
Debug `firstMs=1.07 peakMs=2.29 over=0 PASS`。

**教训**：诊断浮层本身也是控件；只要它逐帧改几何或状态，就必须按
"逐帧补间控件"对待——常驻动态层、不做缓存、命中测试必须走宿主同一套
`Pick`/`HitTest`，否则它会把 R15 的预算和点击行为一起拖坏。

### 补记（同日）：折叠态高度回归基线 16px

**症状**：浮层折叠态仍是基线的一倍高（`kCollapsedHeight = 32`），右端压住下方
卡片顶部；右侧箭头按钮 20×20，连 padding 一起把折叠高度撑得更高。

**根因**：浮层改成组件后，高度按"够放两行文字"取了 32px，而不是基线口径
`viewport_.top + 4 … + 20`（16px）；20px 按钮 + 上下 6px padding 本身就要求 32px。

**改法**：
- `kCollapsedHeight = 16`，展开高度仍 100，`kDetailTop = 16 + 4 = 20`；
- 按钮 `kToggleSize = 12`、`kToggleTopPadding = 2`（2 + 12 + 2 = 16），
  箭头点从 ±3/±4 缩到 ±2/±3、线宽 1.6 → 1.0；
- 摘要矩形回到基线 `top + 1`、高 14（等价于基线 `panel.bottom - panel.top - 2`）；
- 命中测试一行未改：收起态 `HitTest` 只认 `ToggleRect`，按钮缩小后点击范围同步缩小。

**证据**（Release，200% DPI，客户端 2296×1390）：
- 折叠态像素：上边框 y=7–8、下边框 y=39–40 → 几何 y=8…40 = 32 物理 px = 16 DIP；
  基线截图 `artifacts/pic/budget_final_overlay.png` 同为 7…40。面板下沿 40 < 卡片
  上沿 47，不遮挡；改前 32 DIP 时下沿到 y=72，压过卡片 25px。
- 展开截图 `artifacts/pic/overlay_expanded_detail.png`：`detail=sep1#5,diagnostics#5`；
  展开态几何 y=8…208（100 DIP），顶边与折叠态相同。
- `FUSION_DIAG_PROBE` 逐帧（`artifacts/log/diag_probe_16px.txt`）：展开帧 31–35
  与收起帧 62–65 全是 `detail=diagnostics#5 segments=0`；全文 `#2/#3/#4` 与
  `segments>0` 各 0 次。
- 自检（不置顶、直接 `Start-Process`）：Release 连跑 3 次 PASS，peak
  1.30/1.33/1.39ms；Debug 连跑 2 次 PASS，peak 2.25/2.49ms；全部 over=0。

**教训**：折叠态是"一行状态条"，不是"小面板"。高度、按钮、箭头、命中区是一组
数，必须先按基线把高度定死（16px），再让按钮/图标/文字去适配；反过来让按钮撑
高度，就会重演这次回归。

---

## 第十八条：窗口类带 `CS_HREDRAW/CS_VREDRAW`，resize 后 caption 三键整块消失

**症状**：demo 一次改 `x/y/w/h`（等价于拖顶边：移动 + 缩放同时发生）之后，
右上角最小化/最大化/关闭三键不再绘制；最小化再还原能恢复。最迷惑的是
`DwmGetWindowAttribute(DWMWA_CAPTION_BUTTON_BOUNDS)` 仍返回正确矩形，
`DWMWA_EXTENDED_FRAME_BOUNDS` / `DWMWA_CLOAKED` / `DWMWA_NCRENDERING_ENABLED`
也全正常，看起来像"DWM 几何没刷新"，但 `DwmExtendFrameIntoClientArea` 重设、
`SWP_FRAMECHANGED`、改 style、`WM_NCACTIVATE` 都救不回来。

**根因**：`platform/ui_window.hpp` 注册窗口类时用了
`wc.style = CS_HREDRAW | CS_VREDRAW`，而基线 demo 自己的 `WNDCLASSW` 是 0。
这两个类风格让系统在每次宽高变化时把**整个客户区**标脏；平台的 `WM_PAINT`
只 `ValidateRect` + `RequestRedraw`，不自己重绘（像素归 DComp/Present 管），
demo 又只在首帧把 caption 带刷黑（`s_isFirstPaint`）。于是 resize 后 caption
带的窗口表面被作废且没人补画，DWM 的透明三键失去合成底——表现为属性正常、
整块不画。`DwmExtendFrameIntoClientArea` 只改几何，改不了这张表面，所以无效。

**改法**：窗口类 `wc.style = 0`，与基线一致。平台的内容重绘本来就由
`WM_SIZE → Resize 命令 → ResizeBuffers → Present` 驱动，不需要类级重绘。

**证据**：
- 同一单次 `SetWindowPos(200,100,1920,1200) → (200,300,1400,900)`（x/y/w/h
  同变），修复前 3/3 `close=0`；修复后 8/8 `close=112`（右上角 60×46 深色
  像素计数，健康值 112–264）。
- 交叉实验：保留 `CS_*`、只把 demo 的 `WM_PAINT` 改成每次重刷 caption 黑底，
  3/3 也恢复 `close=112` → 证明是"类级标脏 + 没人重绘"，不是 DWM 几何。
- 恢复探针：三键消失后只有 `ShowWindow(SW_MINIMIZE)` + `SW_RESTORE` 能恢复
  （系统重建 NC 表面），其余 7 种重算手段全部 `close=0`，与"表面没画"一致。
- 真实鼠标拖顶边（窗口上移 100px、高度 +100）：修复后 5/5
  `close=112~250`，截图 `artifacts/pic/dragok_*_topdrag200.png`。

**教训**：DWM 属性只证明"几何算出来了"，不证明"画出来了"。三键消失先查
窗口类风格和 `WM_PAINT` 是否把 caption 带标脏又没重画，别一头扎进
`DwmExtendFrameIntoClientArea` 的调用时序。
---

## 第十九条：画廊切页不重置滚动进度，切过去是"空白页"

**症状**：画廊开屏在 Home 页用滚轮往下滚，再点左侧导航切到第二页
（Design guidance），右侧内容区**从半中间开始**——标题、页头、头几行控件
全都不见了，看起来像"这页是空的"。滚轮没滚过的话切页正常。

**根因**：`GalleryScene::ShowPage()` 只切场景组件的显隐，**没有动主内容卡片的
滚动偏移**。每页内容高度差别很大：上一页滚到 1500，新页总高只有 800，卡片
仍按 1500 平移，整页就被滚出可见区。`ScrollArea::RefreshContentMetrics()` 里
那句 `ApplyScrollOffset(scrollOffset_)` 只是把旧值重新夹到新的
`MaxScrollOffset()`，它不负责"归零"。

**改法**：

- `UiHost` 增 `ResetRightCardScroll()`（主内容卡片 `ApplyScrollOffset(0.0f)`；
  它会连带 `MarkCacheDirty()`，所以下一帧就是正确内容，不需要额外失效）。
- `GalleryScene::ShowPage()` 在真正换页（`currentPage_ != index`）之后调用它；
  同一页的重复 `ShowPage()` 提前返回，不重置，避免刷新当前页时把用户滚动位置弹回顶部。
- 画廊自检加一条检查：滚完一轮后真切一次页，打印
  `page-switch scroll reset before=… after=…`，`before > 1` 且 `after > 0.5`
  就算 `FAIL reason=scroll-not-reset`。

**证据**：

- 修复前：`artifacts/pic/gallery_page2_before.png`——Home 滚 8 格后点第二页，
  右侧第一行是 `Separator`，标题和页头被滚出视区。
- 修复后：`artifacts/pic/gallery_page2_after.png`——同样操作，右侧从
  `Design guidance` 标题开始。
- 自检（`FUSION_GALLERY_SELFTEST=1`）：`page-switch scroll reset before=36.0 after=0.0`，
  `failures=0`；Release `draw firstMs=0.53 peakMs=1.39 wallPeakMs=1.40 over=0`，
  Debug `peakMs=2.53 over=0`，两配置都在 3ms 预算内。
- 这两个截图是同一套脚本（移动光标到内容区滚 8 格 → 点导航第二项 → 截图），
  唯一差别是打没打这个补丁，所以"内容消失"就是滚动偏移没归零造成的。

## 第二十条：caret 闪烁只在 demo 成立，画廊里必须晃鼠标才闪

### 症状

- demo 的输入框聚焦后 caret 稳定翻转（约 530ms 一次）；
- 画廊里同样聚焦一个 `TextInput`，caret 亮着**不动**；在窗口里移动鼠标（哪怕不点击）
  它才跟着翻一下，鼠标一停又定住。
- 两个宿主用的是同一个 `TextInput`，代码完全一样，所以一开始没人往"宿主要不要帧"上想。

### 根因

caret 的翻转是"到点做动作"，但**"到点"之后谁叫下一帧？** 只有宿主。

`TextInput::WantsFrameTick()` 现在（修复前也是）这么写：

```cpp
const bool caretNeedsTick = focused_
    && (caretOpacityAnimation_.IsAnimating() || now >= nextCaretBlinkToggle_);
return caretNeedsTick || ...;
```

注意：**这个函数本身没错，修复时一行也没改。** 它的语义是对的——"翻转时刻到了我就要帧"。
错的是没人负责把下一帧叫醒。翻转完成后 `nextCaretBlinkToggle_` 被推到 530ms 之后，
这个表达式立刻变 **false**；
而 `ui_window` 的渲染线程正是拿它决定"要不要继续要帧"：

```cpp
const bool animating = host->NeedsContinuousRedraw();   // 内含 HasPendingFrameTicks()
state.wake.HybridWait(signal, animating ? 500 : 1500, animating ? 16 : INFINITE);
```

于是翻完一帧就睡到 `INFINITE`，下一帧只能等外部输入（鼠标移动 → 脏区 → `Notify`）。
demo 之所以正常：它有 Spinner / ProgressBar 这类恒定为动态的控件，一直在给
`HasPendingFrameTicks()` 供 true，把 bug 完全掩盖了。

注意 `IsDynamic()` 与 `WantsFrameTick()` 的分工：前者只决定"这一笔画进动态层还是
静态段"，后者才决定"要不要下一帧"。两个都得说清"聚焦时要帧"，只改前者不够——
第十三条（进度条闪空一帧）栽的是同一类坑。

### 改法

三块，缺一不可。

**一、组件侧：状态变化时登记"下一次到点"**

`UIComponent` 持有宿主注入的 `FrameScheduler*`（`AttachFrameScheduler`，随
`AddSceneComponent` 注入），组件自己决定什么时候登记/撤销：

```cpp
void PublishCaretDeadline() {
    if (!frameScheduler_) return;
    if (focused_) frameScheduler_->ScheduleFrameAt(this, nextCaretBlinkToggle_);
    else          frameScheduler_->CancelFrameAt(this);
}
```

登记点只有两处：`ResetCaretBlink()`（聚焦 / 打字重置）与每次翻转之后；失焦时撤销。

**二、宿主侧：有序表，O(log n) 登记、O(1) 取最早**

```cpp
std::multimap<std::chrono::steady_clock::time_point, const UIComponent*> schedule_;
std::unordered_map<const UIComponent*, std::chrono::steady_clock::time_point> deadlineOf_;  // 反查
mutable std::mutex scheduleMutex_;
```

- `ScheduleFrameAt`：反查表拿到旧 key → `equal_range` 定位并删掉（O(log n)）→ 插入（O(log n)）；
  时刻没变就直接返回，不做无谓的删+插。
- `CancelFrameAt`：同样的定位删除（O(log n)）。
- `NextScheduledFrame`：`schedule_.begin()` 即最小 key（O(1)），顺手清掉"组件已删 / 隐藏 /
  滚出视区"的陈旧条目。

对照旧做法：每帧 `for (component : components_)` 调用一个**带 `shared_lock` 的虚函数**问一遍，
是 O(n) 次虚调用 + n 次加锁。现在登记/撤销 O(log n)、读取 O(1)，
**取最早截止时刻不再扫组件**。

要诚实：`NeedsContinuousRedraw()` 里那次 `HasPendingFrameTicks()`（遍历全部组件问
`WantsFrameTick()`）**还在**。但它是短路的最后一环——只有"没脏区、也没补间在跑"时
才会真的扫，156 个组件实测 Release 约 0.18µs（按每秒 60 次算 ≈ 11µs/秒，单核 0.002%）。
它回答"现在要不要画"，与"下一次何时醒"是两件事；而且它发生在 `BeginDraw()` 之前，
**不在这 3ms 预算里**——所以要么单独量（画廊自检的 `frame-tick scan` 行），
要么就会永远看不见。

真要把它也变成 O(log n)，两条路（事件化 / 从动画侧推导）的代价与风险见
[FRAME_SCHEDULING.md](FRAME_SCHEDULING.md) §3.5；当前判断是不划算，理由在同一节。

**三、窗口层：三档睡眠时长**

```cpp
if (needsFrames)               waitMs = 16;                            // 有补间/脏区：帧间隔
else if (auto d = deadline)    waitMs = clamp(d - now, 1ms, 1000ms);   // 睡到下一次到点
else                           waitMs = INFINITE;                      // 真没活
state.wake.HybridWait(signal, spinUs, waitMs);
```

**线程与锁**

- 登记来自渲染线程（渲染里翻转、事件分发改焦点）与 UI 线程（自检钩子）都可能，
  统一由 `scheduleMutex_` 保护；`schedule_` / `deadlineOf_` 因此是 `mutable`（查询是 const）。
- 锁序固定为 `textMutex_ → scheduleMutex_`（`OnFocus` / `ResetCaretBlink` 持文本锁时登记）。
  `NextScheduledFrame` 持 `scheduleMutex_` 时**不回调组件逻辑**，只读 `Visible()` / `Bounds()`
  这类无锁字段——否则会和"文本锁→调度锁"形成环。
- 组件被删除时先 `CancelFrameAt` 摘表再释放（`RemoveSceneComponentById` 逐个摘，
  `ClearSceneComponents` 整表清空），否则调度表里会留悬垂指针，下一次唤醒就是野指针解引用。

自检里补了一条：聚焦时 `schedule focused=1`，失焦后 `afterBlur=0`。

**整条循环的分工见 [FRAME_SCHEDULING.md](FRAME_SCHEDULING.md)**（要不要画 / 何时醒 / 画多久），
那里还有 `HasPendingFrameTicks()` 的实测代价（Release 约 0.18µs/次，156 个组件）。

**一句必要的说明**：动画补间**没有**被改成"按时刻唤醒"——UIAnimation 的补间需要连续采样，
"有补间在跑"仍然是 16ms 一帧。这次改的是"到点做一次动作"这类事件，两者在同一个调度器里并存：
有补间 → 16ms；只有到点事件 → 睡到那一刻；都没有 → INFINITE。

### 证据

- caret 闪烁自检（新增）：聚焦 `TextInput` 后什么都不做睡 2s，数渲染帧与翻转次数。
  - 坏版本（只在"翻转时刻已到"要帧）：`frames=12 toggles=0 (1.3s idle)` → `FAIL reason=caret-blink`
  - 临时版（聚焦就逐帧要帧）：`frames=64 toggles=3 (2s idle)` —— 能闪，但整机 60fps 空转
  - 现在（到点唤醒）：`frames=18–28 toggles=3–4 (2s idle)` —— 还是会闪，帧数只剩淡入淡出那几帧
- 调度表：`caret blink schedule focused=1 afterBlur=0 ok=true`（Debug/Release 各两次都成立）
- 其它动画没被拖慢：`FUSION_ANIM_PROBE=1` 五个补间逐帧平滑到目标
  （tabs `0 → 0.089 → 0.334 → 0.613 → 0.876 → 0.998 → 1.000`），
  日志 `artifacts/log/anim_probe_deadline.txt`
- 两配置全绿：Release `draw firstMs=0.53–0.55 peakMs=1.44–1.57 wallPeakMs=1.67–1.78 over=0`；
  Debug `peakMs=2.06–2.30 over=0`；`pages=17 navItems=17 failures=0`
- 观测接口：`TextInput::CaretBlinkToggleCountForTest()`、`UiHost::RenderedFrameCount()`、
  `UiHost::ScheduledFrameCountForTest()`；测试侧 `UiHost::FocusComponentForTest()` 走真实聚焦链路
  （含 IME sink 注入），刻意不伪造鼠标事件——伪造输入会自己造脏区，正好把"靠输入喂帧"这个 bug 掩盖掉。

## N. `DwmExtendFrameIntoClientArea(margins=0)` 在 System 窗口上白白改掉 DWM 合成路径

- **症状**：Debug 画廊自检 `peakMs` 从 2.10~2.34 掉到 2.62~2.85（`over=0` 但已贴近 3ms 预算）；
  Release 也涨 0.2ms 左右，肉眼看不出差别，只有数字在抖。
- **根因**：为了"统一 frame 样式"，`ui::App` 在 `WindowFrame::System`（有边框）窗口上也调了
  `DwmExtendFrameIntoClientArea(margins = {0,0,0,0})`。margins 全 0 并不等于"什么都不做"——
  DWM 会把该窗口从"经典非客户区合成"切到"扩展边框合成"路径，整窗合成多一层，
  每帧成本上去，Debug 下被放大。
- **改法**：只有 `extendIntoClientArea == true` 时才调用；`System` 且未要求扩展时**一次都不调**。
  这条要在 `platform/dwm.hpp::ApplyFrameStyle()` 里用状态比较做幂等（已是目标值就不重复调 DWM）。
- **证据**：改成"仅 extend=true 才调"后 Debug 自检 `peakMs` 回到 2.43、Release 1.38，
  `over=0`；`build` 双配置全绿。提交 `1cda053`（v2(3b/6)）。
- **顺带**：任何 `DwmSetWindowAttribute` 都有类似副作用（深色模式会换一套系统绘制路径），
  所以 `ApplyFrameStyle` 必须"值没变就不调"，而不是每次 `app.frame = ...` 全量重放。


## TextBlock 配了 verticalAlign 却贴顶/偏移

- **症状**：`TextBlock` 的 paragraph alignment 配成 CENTER，真实窗口里文字仍贴顶，
  整体比基线高 13 物理像素；band diff 全在文字区、宽度/字距却完全一致（不是平移问题）。
- **根因**：`detail::TextBlock` 的 layout 是用 `TextStyle` 重建 format 的
  （`TextLayoutCache::GetOrCreate(..., &textStyle)`）；`TextStyle.verticalAlign` 默认
  Top 覆盖了创建 format 时传的 `DWRITE_PARAGRAPH_ALIGNMENT_CENTER`。
- **改法**：`ui::TextBlock` facade 在构造时把 `Options.verticalAlign` 同步进
  `textStyle`（Center/Bottom/Top），不要只改 format。
- **证据**：demo caption 标题改 TextBlock 后，文字 bbox `(479,17)-(862,39)`、n=1905
  与 v1 完全相同；band 逐像素 0（仅 y=0..1 外壳 AA）。


## 同一二进制两次抓图差几千像素：ScrollArea 650ms 滚动条 reveal 窗口

- **症状**：同一个 `ui_gallery.exe`、同一页、两次独立进程抓图，p1/p5/p8/p10 的像素差
  2385–10311：居中文字整体横移约 7px，右侧滚动条列也跟着变。跨进程逐页 diff 因此不可判读
  （一度把"0 差异"当成迁移验收结论，其实是抓图噪声）。
- **根因**：`detail::ScrollArea` 的滚动条显隐有 650ms 的 reveal 窗口
  （`TouchScrollReveal()` 把 `scrollRevealUntil_` 设为 now+650ms）。窗口期内
  `ShouldReserveVerticalScrollBar()` 为真（`scrollBar_.Visible() || ScrollBarOpacity() > 0.01`），
  内容宽度少一条 `kScrollbarGutter`（~14px）→ 所有居中文字横移 ~7px。抓图脚本原来在切页后
  700ms 抓，正好卡在窗口边缘；两次运行的 reveal 进度不同，于是同二进制也不同。
- **改法**：抓图脚本切页后 **settle 2s**（> 650ms reveal + 120ms 淡出），并在
  `FUSION_CAPTURE_FREEZE=1` 下关自检 / 关诊断浮层 / `wantsFrame=false`、光标停在屏幕角；
  **产品行为（滚动条动画）一行没改**。抓图统一用
  `PrintWindow(hwnd, hdc, PW_RENDERFULLCONTENT=2)`，避免抓到另一路 agent 的窗口。
- **证据**：改后 p1/p5/p8/p10 同一二进制两次抓图 diff = **0**；全 17 页里 12 页完全 0，
  其余 5 页只在 Spinner / 动态进度条的 bbox 内不同（按 R33 附则一列掩码）。
  见 `artifacts/m2/REPORT.md` 与 `artifacts/m2/6a2_repdiff_p*.png`。
