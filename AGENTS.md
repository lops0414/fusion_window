# 项目铁律（AGENTS.md）

本文件是 `fusion_window` 的**验收标准**，不是建议。
任何 agent 在这套代码上动手，提交前逐条自查；不满足就重做，
不接受"这次先这样"。

编号沿用既有约定（R1–R14 是更早几轮确立的，要点见文末摘要），
以下两条是本轮追加的硬性要求。

---

## R15 — 每一帧绘制耗时不得超过 3ms，且必须实测后贴数字

- 预算常量：`fusion::ui::UiHost::kFrameDrawBudgetMs = 3.0`。
- 计时口径：`BeginDraw()` → `EndDraw()` 之间的**线程 CPU 时间**
  （`QueryThreadCycleTime` 换算）。不含 `Present()` 的垂直同步，
  也不含线程被系统抢占的时间——抢占不是我们的绘制成本。
  墙钟同时记录、一并报出（`MaxFrameWallMs()`），不许只挑好看的那个说。
  用 `GetThreadTimes` 测不出 1ms 级：它的精度只有一个时钟刻度（实测 ~15.6ms），
  会得到 0 或 15.62 这种假数。
- **每次验证都要**：改绘制路径、加/改控件、改布局、改缓存逻辑之后，
  必须至少跑「静止 / 滚动 / 切页」三种场景，并给出 `peakMs` 与超预算帧数 `over`。
  画廊自检已经内置这三段（切页 17 页 + 真实滚轮 8 次，滚轮没生效会直接判失败）。
- 首帧单独记账（`FirstFrameCpuMs()`）：那是进程里第一次真正执行 D2D 绘制、
  建管线编译着色器，属启动开销。它不计入预算，但**也不许拿它去抵消**后面的超预算帧。
- 标准出口（Release，客户端 2296×1390、DPI 200%）：静止 0.63–0.85ms（悬停在卡片上
  也是这个数）；滚动 0.86–1.42ms；切页 1.5–1.9ms；自检全程峰值 **1.70–1.93ms**。
  Debug 版慢 1.5–2 倍，自检峰值 **2.30–2.58ms**。**两个配置都必须 <3ms**，
  没有"只报 Release"的余地。
- 滚动平移必须用变换矩阵，**不许**给 `DrawImage(commandList, offset, 插值)` 传偏移量：
  那会让 D2D 把命令列表当图像处理（中间表面 + 采样合成），实测 1.42ms 对 0.86ms。
- 画廊自检把"超一帧"当失败条件：`FAIL reason=draw-over-budget frames=N`，
  并打印 `gallery: draw firstMs=… peakMs=… wallPeakMs=… budgetMs=3.00 over=…`。
  超预算的那一帧还会自报现场：`rebuilds= rendered= segments= segmentMs= phases(anim/layout/engine/diag/endDraw) ids=`。
  其中 `ids` 带重录原因码（共五个）：`#1` 不可缓存控件内容变了、`#2` 缓存脏（悬停/按下/动画）、
  `#3` 压根没缓存、`#4` 尺寸变了、`#5` 动画 frame-tick 直绘（正常）。
  别小看这几个码，`#3`/`#4` 往往意味着预热白做了。
- 结论用 Release 数字，Debug 数字一并列；两边都要在预算内。
- 取证物：诊断浮层截图 `Dirty redraws N / M   draw X.XXms cpu Y.YYms  max Z.ZZms`
  （`cpu` 超预算时文字变红），或自检日志行。

## R16 — 禁止任何同步写的输出流，一律 `utils::console` 异步

- `ui/`、`platform/`、`gallery/`、`main.cpp` 里**禁止**出现：
  - `std::cout <<` / `std::cerr <<` / `std::wcout <<`
  - `printf` / `fprintf` / `sprintf_s` 拼日志
  - `fopen_s` + `fwrite` / `fputs` / `fputc` 直接落盘
  - `std::ofstream` 就地打开写、`OutputDebugString`
- 控制台输出：`utils::console(fmt, args...)`。
- 需要写文件：调用点自己持有**函数内静态** `std::ofstream`（按环境变量打开），
  再 `utils::console(stream, fmt, args...)` 走异步队列。
  没设环境变量时流保持未打开，调用方直接返回，零开销、不碰文件系统。
  新版 `console.hpp` 是 MPMC 队列实现，**没有** `async_log_file`，别再引用它。
- 理由：这些调用点大多在渲染线程或输入回调里（每帧都跑），
  同步 I/O 会直接把 R15 的 3ms 预算吃掉，并变成输入延迟。
- **禁止 `new` 出流对象**：`static std::ofstream* s = new std::ofstream(...)` 一律不许。
  裸 `new` 的流永远不会被析构——既是内存泄漏，也意味着**退出时没有 flush**，
  崩溃/关窗前的最后几行日志直接丢。写法固定成"函数内静态**对象** + 返回它的地址"：

  ```cpp
  inline std::ostream* TraceStream() {
      static std::ofstream stream = [] {
          std::ofstream file;
          if (const char* path = std::getenv("FUSION_WINDOW_TRACE_LOG")) {
              file.open(path, std::ios::binary | std::ios::trunc);
          }
          return file;
      }();
      return stream.is_open() ? &stream : nullptr;
  }
  ```
  自查：`Get-ChildItem -Recurse -Include *.hpp,*.cpp | Select-String 'new std::ofstream'`
  在 `deps/` 之外必须为空。
- **这条只针对"流对象"**。下面这些是**自己管理内存**的既定写法，不是违例，
  不要去"顺手修"它们（改了只会引入悬垂/双析构风险）：
  - `static WindowState* state = new WindowState()`（进程级单例，故意活到进程结束，
    不能做成函数内静态对象：它被引用传进线程、窗口过程，析构顺序无法保证）；
  - `ComPtr<T> p = new T()`（COM 对象由 `ComPtr` 接管，引用计数归零即释放）；
  - `new (mem) Node{}`（placement new，走自己的内存池，没有堆分配）。
- 自查（结果除注释外必须为空）：

  ```powershell
  Get-ChildItem -Recurse -Include *.hpp,*.cpp -File |
    Where-Object { $_.FullName -notmatch '\\build\\|\\console\.hpp|\\utils\\aver\.hpp' } |
    Select-String -Pattern 'std::cout\s*<<|std::cerr\s*<<|printf|fwrite|fopen_s\(|std::ofstream\s+\w+\('
  ```

  唯一允许出现 `std::cout <<` 的地方是 `deps/utils/console.hpp` 自己——
  那些写在**后台写线程**里，不在调用线程，正是这条规则要的效果。

- 注释/文档里的反例说明不算违例，但别照抄。

---

## 既有约定摘要（R1–R14 要点）

- 中文交流；代码写 C++20 风格（`std::format` / `std::ranges` / Concepts，
  资源一律 RAII / `ComPtr`，不出现裸 `new`/`delete`）。
- **R14**：当我觉得"这是不是可以更简单"时，必须**先停下来问**，
  不许自己偷偷缩减需求或替换方案。
- 稳定性优先：改完必须跑 `artifacts/selftest/entrypoint/verify.ps1 -Mode Native`（demo 全功能自检）
  和画廊自检（`FUSION_GALLERY_SELFTEST=1`），两套全绿才算完工。`-Mode Visual` / `-Mode GalleryIme` / `-Mode Stats` / `-Mode Refactor` / `-Mode All` 是另外几个模式。
- 结论必须有实测证据（截图 / 日志 / 数字），"应该是吧"不算结论。

## 踩坑文档

所有踩坑与设计文档都在 `docs/`（索引见 `docs/README.md`）：`PERF_PITFALLS.md`（**性能踩坑清单**，
每帧 3ms 相关的二十条坑 + 定位流程）、`RENDER_CACHE.md`（缓存/脏区/绘制预算）、
`FRAME_SCHEDULING.md`（渲染循环：要不要画 / 何时醒 / 画多久，含 `HasPendingFrameTicks` 的代价）、
`PORTING.md`（移植须知）、`WINDOW_LAYER.md`（窗口层合成顺序与三个配置位）、
`TEXT_INPUT.md`（输入控件，含 caret 闪烁的到点唤醒）、`TSF_IME.md`（IME 链路）、
`CONSOLE.md`（附加控制台的静默最小化）。新增文档也放这里，别散落在 `include/` 下。
`docs/DIAGNOSTICS.md` 是断言/诊断的使用说明。

**遇到"读数很干净但帧很慢"，先翻 `docs/PERF_PITFALLS.md`**；
解决完一个新坑，**必须**按那里的格式补一条（症状 → 根因 → 改法 → 证据），
不许只留在提交信息里——提交信息会被人翻不到，文档不会。


---

## R21 — 一切断言与运行期诊断必须走 `aver::verify`

- 头文件：`deps/utils/aver.hpp`（`#include "utils/aver.hpp"`，deps 是搜索根）。
- 用法：`aver::verify(condition, "这句失败时到底说明什么");`
  第二个参数必须是**能定位问题**的中文说明，不许写 `"failed"`、`"assert"` 这种废话。
- 它自动捕获调用点的文件名/行/列/函数名，失败时打印
  `[ASSERTION FAILED] <说明> at [file:line:col func]` 然后 `std::terminate()`。
- **禁止**再用 `assert`、`ATLASSERT`、`__debugbreak()`、`std::abort()` 做同类判断；
  也不要写 `if (!cond) { log(...); return; }` 把不变量当普通分支吞掉——
  不变量被破坏时程序已经不可能给出正确结果，必须立刻停。
- 什么叫不变量（该断言）：指针/句柄非空、索引在界内、计数非负、
  耗时/尺寸落在物理可能的区间、状态机顺序、COM 接口返回值。
  什么叫业务判断（不该断言）：用户输入是否合法、自检里的功能项是否通过——
  那些走 `failures` 计数并如实报告，不许把"测试没过"变成"进程崩了"。
- 断言只放在**错误即不可继续**的地方；热路径上不要用它做每帧检查
  （分支可预测但失败即终止，不适合放渲染循环里当报警器）。
- R16 的唯一例外：`aver.hpp` 内部用 `std::cerr` 同步输出。只在断言失败路径触发，
  此刻进程即将终止，不存在掉帧问题；别照抄到别处。

## R22 — 长任务必须后台跑并轮询，禁止把调用阻塞到没有响应

- 编译、全量重建、批量回归、压测、录屏、自检、fresh clone/安装依赖这类**分钟级**操作，
  一律 `run_in_background` 起成后台作业，**立刻拿到 job id**。
- 起完之后**必须轮询**：`job_output`（短 `timeout_ms`，30–60s 量级）或 `job_list`；
  每次轮询是"看一眼进展"，不是"等到结束"。有输出就继续推进；没输出就去做别的可并行的事。
- **禁止**让单次前台调用挂几分钟不动——用户看到的就是"agent 卡住了"，无法判断是在编译、
  在跑测试，还是已经死了。一次前台调用超过 ~60s 就必须转后台。
- 同一件事只能有一个在跑的作业：重跑前先 `job_list` 确认没有同类作业在跑，
  不要重复启动编译/重复启动同一个应用实例（会互相踩窗口、踩 TSF）。
- 结束时必须收口：`job_output(wait=true)` 或 `job_list` 确认作业已结束、拿到退出码；
  不再需要的作业用 `job_kill` 停掉，不留孤儿进程（尤其是 `fusion_window`/`ui_gallery`）。
- 深层的理由：预算（R15）和取证（R3/R21）都要求"边跑边看"。把 3 分钟的编译塞进一次
  前台调用，等于把整个会话的最长静默期拉到 3 分钟——期间出错也发现不了。
- 自查：如果一次工具调用预期超过 60s，问自己"它能不能后台跑？我能不能同时做点别的？"
  两个答案都是"不能"时才允许前台阻塞。

## R23 — 文档只允许一份，零额外拷贝；违反即视为失败

- **唯一副本**：输入框的文本只存在于 `TextInput::text_` 一处。`platform/` 侧（`SimpleTextStore`/`TextService`）
  **禁止持有任何文本副本**——包括但不限于 `storeText_`、影子文档、`DocumentSnapshot::text`、
  按 revision 缓存的全文拷贝。TSF/IME 要读文本，就直接读同一份（`LockRead()` 只覆盖这次读取，读完即放）。
- **禁止整篇拷贝**：任何"每次按键/每帧把整篇文本 assign/copy 一次"的写法都算失败，
  不论它挂在 `SyncMirrorFromInput()`、快照发布、通知前 diff、还是别的新名字下。
  例外只有两类：① `GetText` 把被要求的区间拷进 TSF 自己的缓冲区（API 语义，区间有界）；
  ② 控件自身为了排版分片取子串（有界、与输入链路无关）。
- **不许拿"缓存"当理由**：曾用"镜像只是读缓存"为一次 O(N) 拷贝辩护，实测 20 万字符文档
  每键约 800KB 拷贝，已全部删除（`8d57f57`）。以后任何"加一份副本换锁"的方案直接否决。
- **渲染线程不得被 TSF 阻塞**：任何方案都不许让渲染线程等 TSF 回执（`SendMessage`、
  `WaitForSingleObject`、条件变量等）。TSF 线程的写入只允许持 `textMutex_` 完成一次 O(改动)
  的替换；渲染线程对同一把锁的等待必须是一次读写替换的量级，而不是一整帧、更不是一次往返。
- **要动这条规则必须先问**：若确实需要"单一所有者 + 渲染线程纯视图"（TSF 线程独占文档、
  渲染只发 op），按 R14 先停下来问，并必须同时给出：渲染线程**零阻塞**的证据、
  输入延迟 p50/max 实测、以及压测（`caretVis=0` 即 FAIL）全绿。缺一项即为失败。
- **验收（每次改输入链路必做）**：
  1. 自查：`grep` 全仓不应命中 `storeText_|SyncMirrorFromInput|snapshot->text|shadowText`；
  2. 输入延迟实测：`PostMessage(WM_CHAR)` → dump `text` 增长的 p50/max，并报告相对上次的变化；
  3. 压测（`artifacts/selftest/torture_input.ps1`，含 L:巨量文本caret）与 Release/Debug 自检
     `over=0 failures=0`——**自检必须与压测分开跑、窗口在前台**，否则 `scroll-not-swept` 会假失败。
- 依据与病例：`docs/TSF_IME.md` §11「第六阶段（含零拷贝回退）」、`docs/TSF_MIRROR_PLAN.md` 回退行。

## 目录约定（2026-11 重组后）

```
include/      本项目头文件：ui/ platform/ gallery/
deps/         外部来源代码：utils/（console.hpp、aver.hpp），deps 也是搜索根
src/          所有实现：src/demo.cpp、src/gallery.cpp

```
- 顶层不许再出现新的源码目录；新模块一律挂在 `include/<模块>/` 与 `src/<模块>.cpp` 下。
- 包含写法保持 `#include "ui/core/host.hpp"`——`include/` 是搜索根，不是前缀。
- `docs/` `artifacts/` `cmake/` 是文档与证据目录，不属于源码（样本与记录都放在 `artifacts/` 下）。

## R24 — 多行输入框一律**自顶向下**排版，末尾不许预留空白

- 多行 `TextInput` 的文本从内容视区**上沿**开始往下排：第一行的行顶 =
  内容视区 `top`（= 外框 − 该边边框宽 − 该边 padding）。**不许**贴底、不许垂直居中、
  不许为了"填满固定高度"去下移内容或拉伸行距。
- 内容不足一屏时，文字下面剩余的空间是控件固定高度本身，属于正常外观；
  反过来把内容下移（把空白堆到上方）就是**错误**，实测被判定不合格。
- 内容超过一屏时只允许**最小幅度上滚**，且滚动上限必须是
  `maxScrollY = max(0, 内容高度 − 视区高度)`：
  **禁止** `+ 一整行`／`+ EstimateLineHeight()` 这类预留——那会让文档末尾能滚过头，
  文字下面空出一整行（曾实测 18.85px ≈ 1.1 行、文档中部 51.87px ≈ 3.1 行）。
- 锚点必须继续跟光标走（多行分片窗口按锚点切），不许为了"少滚一点"把锚点改成
  只在滚轮时更新：那样巨量文本下光标会被判在窗口外（`caretVis=0`，压测 L 阶段红）。
- 验收（每次动输入框滚动都要重跑）：
  1. dump `scrollY == maxScrollY`、`caretVis=1`、正文最后一行的底边贴视区下沿（gap ≈ 0）；
  2. `artifacts/selftest/torture_input.ps1` 12 阶段全绿（`caretVis=0` 即 FAIL）；
  3. 跑完这些输入测试后 **关窗口必须正常退出**：标题栏不许出现"未响应"，
     进程要在 2 秒内结束。测试脚本一律先 `WM_CLOSE` 再按需兜底 kill，
     不许直接 kill 了事——那会把关闭路径的挂起掩盖掉。
- 依据与读数：`docs/TEXT_INPUT.md`「多行输入的竖直滚动偏移」、提交 `b5cf87a` 的实测数字。

## R26 — 测试脚本**禁止**改被测窗口的大小 / 位置 / 最大化状态

- 自检、压测、探针、截图脚本一律**不许**调用 `SetWindowPos` 带 `cx/cy`、`MoveWindow`、
  `ShowWindow(SW_MAXIMIZE / SW_RESTORE)`。窗口就按它自己启动时的大小跑。
- 为什么这条会踩：PowerShell 默认**不感知 DPI**，脚本里 `SetWindowPos(h, 0, 40, 40, 1500, 940, ...)`
  在 200% 缩放的开销显示器上会变成 **3000×1880 物理像素**——用户看到的就是"每次测试都把窗口放大"。
  修法不是"改成小一点的数"，而是**根本不传尺寸**：
  `SetWindowPos(h, IntPtr.Zero, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER)`。
- 允许的窗口操作只有两类：
  1. `SetForegroundWindow`（截图 / 前台门禁需要）——且必须先验证
     `GetForegroundWindow() == hwnd`，否则**放弃截图**，不许去抓用户桌面上别的窗口；
  2. `PostMessage(WM_CLOSE)` 优雅关闭。
- 截图只截**窗口矩形**（`GetWindowRect` + `CopyFromScreen` 该矩形），
  不许整屏抓图（会抓到用户正在用的其它程序）。
- 确实需要特定客户区尺寸来验证布局时：在**应用侧**用环境变量在创建时指定，
  或者在报告里明确说明"这一项需要 X×Y"，不许脚本在运行中改窗口尺寸。
- 自查（`artifacts/` 下 pip 到 `SetWindowPos` 的行必须全是上面那个带 `SWP_NOSIZE|SWP_NOMOVE` 的形式）：
  `Get-ChildItem artifacts -Recurse -Include *.ps1 | Select-String -Pattern 'SetWindowPos|MoveWindow|SW_MAXIMIZE'`

## R27 — 多线程跨线程操作 GUI 是本项目的**基底与特点**，不许妥协

- 这套 UI 从第一天起就允许**任意线程**操作控件（TSF 线程写文本、渲染线程读、
  外部线程改属性）。任何设计/重构/API 提案，只要把模型收缩成"仅 GUI 线程可碰控件"，
  **直接否决**，不接受"先单线程、以后再说"。
- 现状证据（改之前先读一遍再动嘴）：`text_input.hpp` 的 `textMutex_` 与
  `ApplyPendingHostEditsNow()`、`text_service.hpp` 的 `callMutex_` 与锁队列、
  `ui_window.hpp` 的 `UiWindowLoop::wake`、`host.hpp` 属性 setter 里的
  `MarkContentChanged()`。详见 `docs/THREADING.md`。
- **属性路径必须无锁，且不许用 `atomic<shared_ptr>`**：≤8 字节的 POD 用 `std::atomic<T>`；
  >8 字节或非平凡值（`D2D1_RECT_F`、`std::wstring`、结构）用 **seqlock + 预分配双槽**
  （`std::atomic<uint64_t> seq_` + 两个槽，写奇数→赋值→写偶数，读 `s1`→读槽→`s2` 相等才成功）。
  理由：MSVC 的 `atomic<shared_ptr>` 是**锁实现**（`is_lock_free()==false`），
  16B 的 `atomic<T>` 也不保证 lock-free —— 换上去只是把锁藏起来。
  写 = 原子 store / seq 发布 + 原子置脏位；用户任意线程 `widget.text = L"..."` /
  `widget.accentColor = c` 就是正确用法，**不许**要求"先 Post 到 UI 线程"，
  也**不许**用 mutex 保护属性。`Mutate()` 读-改-写用 CAS 或 seqlock 重试，不上锁。
- **同步原语按重量选**，越往后越要写理由：
  `std::atomic` → seqlock/双缓冲 → `std::binary_semaphore`/`counting_semaphore`
  （只用于必须真的挂起等待的场景，底层 `WaitOnAddress`，比 mutex+条件变量轻得多）→
  `std::mutex`/`shared_mutex`/`condition_variable`（**最后手段**，只允许 `textMutex_`(R23) 与
  TSF `callMutex_`，且注释里必须写明为什么不能用前三档）。
  现状 `Property<T>` 里是裸 `T value_`（`ui_component.hpp:567`），跨线程赋值是数据竞争
  —— 这是**要修的技术债**，不是"禁止跨线程写"的理由。
- 只有两类允许顺序化，且都不在属性路径上：① 结构变更（`Add`/`Remove`）投递到帧边界合并
  （入队 O(1)，重排在帧首）；② 文档文本保留 `textMutex_`（R23：只允许一份文本、渲染线程不许等 TSF，
  在文本上做不到"无锁 + 零拷贝"）。其余一律原子。
- 任何对外 API 都必须给出**线程契约矩阵**（操作 × 允许线程 × 同步机制 × 最坏阻塞），
  同步机制一栏写"原子 load/store"，不许写"控件锁"。缺这一项的 API 文档视为设计不完整，不许进实现。
- 回调**不持任何 GUI 锁**：调用用户回调之前必须释放控件锁/`textMutex_`/订阅表锁。
  `TextInput::NotifyChanged` 目前在 `textMutex_` 内回调，属于已知缺陷，改到它附近时必须顺手改成锁外派发。
- 跨线程投递必须是**显式 API**（`ui::Post<Event>`），不许逼用户自己 `PostMessage`，
  也不许偷偷把同步语义换成"投给 UI 线程异步执行"而让调用方看不见。
- 与 R15/R23 的关系：跨线程写只允许"改数据 + 置脏"，**禁止**在调用线程重排/重建命令列表；
  渲染线程对锁的等待只允许一次读写替换的量级（R23 原文）。
- 反模式（见到就打回）：引入"GUI 线程"概念并全员 `Post`；一把全局锁保护整棵树；
  为"避免竞争"禁止跨线程订阅；把回调强行搬到渲染线程再声称线程安全；
  在文档里回避线程契约矩阵。
- 验证：线程归属用 `aver::verify` 断言；多线程压测（同时改不同控件 / 同一控件同一属性）
  固定轮次不触发断言且 `over=0`；Release/Debug 自检全绿。

## R28 — 不许反复新开子代理，一个工作流复用同一个

- **一个工作流只开一个子代理**，后续步骤一律用 `send_message` 复用同一个。
  它已经有仓库上下文、已经踩过的坑、已经验收过的步骤，新开等于把这些全丢掉重来。
- 只有三种情况允许新开，且必须在提交/回复里写明理由：
  1. 原 agent **已失败/被终止**，且 `send_message` 恢复不了（拿不到它的会话）；
  2. 两个任务**完全没有共享上下文**（例如"审计文档"与"改渲染路径"并行），
     并且它们是真正并行、不互相踩构建/窗口/TSF 的独立工作；
  3. 用户明确要求。
- 新开时必须写清楚：为什么不能复用、旧 agent 的最后结论是什么、新 agent 从哪个 HEAD 开始。
- **并发上限：同时最多 2 个**（主任务 1 个 + 独立调查 1 个）。
  同一件事严禁两个 agent 同时跑——会互相踩 `cmake --build`、抢窗口、抢 TSF（见 R22）。
- 复用时要**先同步最新状态**：当前 HEAD、已完成到第几步、约束/规则变了吗、验收数字基线是多少。
  不要假设它知道它没参与过的改动。
- 判据：如果一次任务里出现"第 N 步换了另一个 agent"，就必须在上面这些条件里对得上，
  否则视为违反本规则。

## R29 — 对外属性一律 `Property`，**禁止** `SetXxx()` / `Xxx()` 存取器

- 凡是"可读可写、代表控件/应用状态"的东西，对外必须是**属性成员**，用户直接写
  `widget.text = L"..."`、读 `widget.text`、比 `widget.text == L""`、格式化
  `std::format(L"{}", widget.text)`。**不许**出现 `widget.SetText(...)`、
  `widget.Text()`、`app.SetTitle(...)` 这种括号存取器。
- 属性必须支持：
  1. 赋值：`p = value;`（任意线程，无锁，R27）；
  2. 隐式读取：`const T& v = p;` / `std::wstring s = p;`；
  3. 比较：`p == value`、`p != value`（自由函数 + ADL，不要靠用户 `.Value()`）；
  4. 格式化：为 `Property<std::wstring>` 等提供 `std::formatter` 特化，
     保证 `std::format(L"{}", p)` 直接可用。
- **动作/工厂仍然是函数**（这条是边界，别抬杠）：`Add<T>(...)`、`Run()`、`Quit()`、
  `Disconnect()`、`Post<E>(...)` 是"做事"，不是"状态"，保留括号。
  判断标准：如果它只是"读或写一个值"，就必须是属性；如果是"触发行为"，才是方法。
- 现状要清理的：`ui::App::SetTitle`（改 `title` 属性）、
  `ui::TextInput::Text()` / `SetText()`（改 `text` 属性）、其它 facade 上的同类存取器。
- 验收：`hello_app.cpp` 里**不许**出现 `Text()`/`SetTitle` 之类；
  grep 公开头 `include/ui/{app,widgets,theme,events,layout}.hpp` 不应命中
  `\bSet[A-Z]\w*\(` / `\b[A-Z]\w*\(\)\s*(const)?\s*\{` 形式的属性存取器（动作除外）。

## R30 — 窗口边框/系统外观由 `ui::App` 统一支持，不许各 app 自己调 DWM

- `ui::App` **必须原生支持** `DwmExtendFrameIntoClientArea`、深色模式、
  标题栏/边框颜色，并以**属性**暴露（R29）：`app.frame = ui::FrameStyle{ ... }`，
  不许出现 `app.SetFrame(...)` / `app.EnableCustomCaption()` 这类方法。
- **唯一入口**：所有 DWM 调用集中在 `platform/dwm.hpp`，只有 `App` 调用它；
  `src/demo.cpp`、`src/gallery.cpp` 里**禁止**出现 `DwmExtendFrameIntoClientArea`、
  `DwmSetWindowAttribute`、`DwmGetWindowAttribute`（读标题栏按钮矩形的调试代码也要收进 platform）。
- **有边框 / 无边框必须是 App 的两个模式，不许混淆**（`ui::WindowFrame::System` /
  `ui::WindowFrame::Frameless`，默认 `System`）：
  - **有边框窗口**：标题栏与**最小化/最大化/关闭三键全部交给 DWM 画**。
    我**们绝不自绘**三大金刚键、也不许在客户区画一条假标题栏。
    我们的职责只有：`DWMWA_CAPTION_COLOR`/`DWMWA_BORDER_COLOR`/`DWMWA_USE_IMMERSIVE_DARK_MODE`
    这类"调色"属性，以及把 `WM_NCHITTEST` 原样交回 `DefWindowProc`。
  - **无边框窗口**（`Frameless`，且必须同时 `customCaption = true`）：
    才允许出现 `ui::TitleBar` 与内建的最小化/最大化/关闭三个 `ImageButton`；
    此时拖拽/双击最大化/边缘 resize/`Alt+Space` 的命中由 `platform/dwm.hpp` 统一返回，
    不许每个 app 自己写 `WM_NCHITTEST`。
  - 断言：`TitleBar` 只能在 `Frameless` 下创建（`aver::verify`），
    在 `System` 模式下构造它直接失败——不给"先画着再说"留口子。
- **能力 ≠ 默认**：能不能把控件放进非客户区是一回事，用户想不想是另一回事。
  默认 `System`（系统标题栏 + DWM 三键）；只有显式 `Frameless` 才走自绘路径。
  判定非客户区命中（`HTCLOSE`/`HTMAXBUTTON`/`HTLEFT`…）由 platform 层按
  `app.frame.customCaption` 统一返回，不许每个 app 各写一份 `WM_NCHITTEST`。
- **黑色 hack 必须做对**（见 `docs/WINDOW_LAYER.md`「黑色 hack」）：
  类背景刷黑 / `WM_ERASEBKGND` 填黑、`SetWindowTheme(hwnd, L"", L"")` 关掉非客户区主题绘制、
  `WM_NCCALCSIZE`/`WM_NCACTIVATE` 对 `WindowFrame::System` **必须透传**给 `DefWindowProc`，
  自绘标题栏时用 `DwmDefWindowProc` 兜底；不给扩展区填浅色（浅色 + DWM 合成会出现白雾，200% DPI 更明显）。
  这一整套只允许出现在 `platform/dwm.hpp::ApplyFrameStyle()`，`ui::App` 调用，app 层不许各写一份。
- 运行期改 `app.frame` 必须生效：属性写是原子的，DWM 调用在窗口线程执行（帧边界提交，R27）。
- 验收：`grep -r "DwmExtendFrameIntoClientArea|DwmSetWindowAttribute" src/ include/`
  只允许命中 `include/platform/dwm.hpp`（以及 `ui/app.hpp` 里对它的调用）；
  `demo` 与 `gallery` 都必须经 `ui::App` 建窗；两配置构建 + 画廊自检 + demo 关窗全绿。

## R31 — Layer 模型：有 swapchain 才叫 Layer，控件可放到任意 Layer

- **定义**：一个 `Layer` = 一个 swapchain + 一个 DComp visual。**窗口自身就是 Layer 0**
  （它的 swapchain 就是主层）。任何 `CanvasMode::Swapchain` 的 Canvas **也是一个 Layer**。
- **必须能承载控件**：Layer 上可以直接 `Add<控件>`，控件坐标是该层的**层内坐标**；
  不接受"Canvas 走 swapchain 后控件放不上去"——那等于把分层能力和控件体系割裂。
- **合成顺序**由 DComp visual 树决定（`layer.z` / `MoveAbove/MoveBelow`）；不用的层跳过绘制与 Present。
- **命中测试**仍走场景树，跨层按 z 从上到下派发，第一层消费（`return true`）即止；拖拽可跨层。
- **预算**：R15 的 3ms 是**所有可见层之和**，`sum(layer.drawMs) + 同步开销 ≤ 3ms`，
  每层单独记账并打印 `layer: id= mode= draw= present=`；同步点只等本帧已提交的层（超时 1ms，R23）。
- **迁移**：`Composited ⇄ Swapchain` 切换时，该 Canvas 及其子控件整体迁移到新层/迁回父层，
  保留最后一帧，不许闪白；`widget.layer` 运行期可改（帧边界生效）。
- **销毁顺序**（违反会崩）：`visible=false` → detach visual → 释放 swapchain/D2D target →
  处理层内控件 → 最后拆 Layer 0。日志必须能看到 `layer detach` → `swapchain release`。
- 依据与验收：`docs/LAYERS.md`（含 API 形状、5 项验收：控件能落在 Swapchain 层并被点击、
  主层静止时该层仍动、`sum(layer.drawMs)` 记账、跨层拖拽、关窗 <2s）。

## R32 — 无头模式（离屏渲染）是 Layer 架构的正式能力，不许当成"测试补丁"

- `ui::App` **必须支持 headless**：`AppOptions{ .headless = true, .size, .dpiScale, .timeStep }`，
  不创建 HWND / DComp visual / swapchain，渲染到离屏目标，`app.RenderFrame()` 出帧、
  `app.SaveFrame(path)` 存 PNG、`app.image` 取 RGBA8。
- **Layer 语义在无头下不变**：`layer.z` 决定合成顺序，各层渲到自己的离屏纹理再合成；
  `CanvasMode::Swapchain` 退化为"独立离屏层 + 合成"，**两种 Canvas 模式在无头下必须产出同一张图**
  （差 ≤2/255）。
- **虚拟时钟**：动画/caret/滚动的时间来源必须走 `app.now` / `app.timeStep`，由 `app.Advance(frames)` 推进；
  **禁止**控件内部直接取墙钟，否则无头截图不可复现。
- **验收必须用真实窗口，不许拿无头代替**（用户明确要求）：
  自检、压测、探针、像素比对、交互测试**一律跑真实 HWND + 真实 DComp/swapchain + 真实输入路径**。
  理由：很多 bug 只在真实窗口下出现——DWM 合成/边框/DPI 切换、输入法与 TSF 线程、
  焦点与前台门禁、Present 与垂直同步、窗口销毁顺序、`WM_NCHITTEST` 命中……
  无头模式**渲染路径不同**，会把这类 bug 全部掩盖掉。
  无头只作为**产品能力**（导出图片、无桌面环境生成素材）使用，**永远不能作为唯一证据**。
  允许的唯一用法是"真实窗口已经证明过的同一画面上，额外用无头产出一份素材"，
  且报告里必须写清"证据来自真实窗口运行"。
- 无头模式照样计入 R15：`peakMs`/`wallPeakMs`/`over` 都要报；不许因为"不 Present"就不记账。
- 无头自身验收：`ui_hello --headless --out x.png` 与有窗口版本 pixel-diff ≤2/255；
  `gallery --headless --pages all` 出 17 张图；`app.Advance(60)` 与有窗口 1 秒 diff ≤2/255；
  日志断言无 HWND/DComp/swapchain 创建。**这些只是无头功能的自测，不替代任何窗口验收。**
- 依据：`docs/HEADLESS.md`。

## R33 — 迁移必须**像素级一致**：有一点对不上就算失败

- 任何"把旧界面迁到新 API"的工作（demo/gallery/任何页面），验收标准是
  **功能可达 + 视觉像素级一致**，两者都要，缺一不可。**"看起来差不多"、"功能一样就行"一律不接受。**
- 判据用**机器 diff**，不用肉眼：
  1. 基线取**迁移前**的真实窗口截图（同机、同 DPI、**默认窗口尺寸**，R26：不许脚本改尺寸/位置；
     `demo` 用 `artifacts/frames_ime/step3_demo.png` 这一代）；
  2. 迁移后用同样方式截图，按窗口/标题栏锚点做**平移对齐**后逐像素 diff；
  3. 输出 `diff.png` + 按行分块的 bbox 与像素占比，逐块清零。
- **判定**：结构差异（控件位置、尺寸、圆角、描边、字号、行高、图标、诊断浮层、网格原点/间距）
  **必须为 0 像素**。任何非零块都算失败，必须定位到根因（`SurfaceStyle` / `Theme` 字号 / 布局 padding /
  `WM_SETICON` / 网格基准点 / 诊断开关…）并修到 0。
- **不设"抗锯齿豁免"的白名单**：若某块差异确实来自平台抗锯齿（例如 1px 边缘灰度），
  必须在 `diff` 报告里单独列出 bbox、像素数、根因，并**由审阅者逐条批准**；
  未批准的差异一律算失败。不许自己宣布"这是抗锯齿，可以忽略"。
- 迁移期间**不许**为了"看起来像"在应用里手绘补丁（那是把旧实现搬回来）；
  差异只能在库能力/主题/布局层面修。
- 基线截图与 diff 报告必须入库（`artifacts/`），提交信息里贴路径与像素数。

### R33 附则：允许掩码的两类区域（其余一律算失败）

1. **运行期动态内容**（诊断浮层的数字、动画/进度条当前值、caret 闪烁相位、时间戳）：
   允许掩码，但必须同时证明**几何完全一致**（bbox、圆角、背景、字体、标签文字一致），
   附未掩码的放大对比图，报告里写掩码 bbox 与像素数，且掩码区域不计入分母。
2. **窗口外壳**（DWM 圆角/边框/阴影，即 `GetWindowRect - GetClientRect` 映射出的外环）：
   允许掩码，但必须满足：
   - 掩码 = 客户区之外的区域，最多外扩 **8 物理像素**；
   - 环内像素数必须 ≤ `(窗口宽 + 窗口高) × 2 × 8`（防止把客户区裁进"外壳"）；
   - 报告里给出外壳 bbox、像素数，并**另附"仅客户区"的裁剪对比图**，其结构差异必须为 0。

**除此之外没有任何豁免**：客户区内的 1px 偏移、字体差、宽度差、圆角差，一律算失败。

### R33 附则二：基线必须是 v1 构建，diff 必须逐区域列 bbox

- **基线不许用中间阶段的截图**（例如某次迁移后的 `step3_demo.png`）——那就把"已经丢的东西"当成标准，
  diff 当然是 0。基线只能用 **v1（`0cb699c`）构建出来的真实窗口**截图，同机、同 DPI、默认窗口尺寸。
- **diff 结论必须逐区域列出**：每个卡片、每个控件区块一个 bbox + 差异像素数 + 结论
  （例如"右卡 Layout family 区：0"、"左侧原生面板：0"）。**全局百分比不能作为结论**——
  一整块控件缺失只占 0.0015% 也能"通过"，这是实际上发生过的漏检。
- 报告里必须附**每块区域的 before/after 裁剪图**（不是一张整窗拼图），否则视为没有取证。
- 任何"这块区域本来就不该有"的判断，必须回 v1 源码/截图核对，不许用推理。

### R28 附则：**不许以"上下文耗尽"为由换人**，先 `/compact` 压缩后继续

- 子代理报"上下文耗尽/需要重启"时，**先要求它 `/compact` 压缩上下文再继续**。
  用户的判断是准的：多数情况根本没耗尽，换人只会丢掉已建立的上下文、浪费 token、命中失效。
- 只有**真正的**失败才允许换人：进程崩溃/被终止、工具不可用、会话无法恢复。
  报"耗尽"时必须同时给出：当前 HEAD、"已经完成/未完成"清单、以及一次 `/compact` 后仍失败的证据。
- 复用一个会话的收益是复利：它记得踩过的坑、验收基线、被否过的方案。换人 = 从零重建 = 更慢更贵。
- 验收：出现"N 步换了 M 个 agent"时，必须有 `/compact` 尝试记录与真正失败的原因，否则视为违规。

## R34 — **禁止任何"打开文件 - 安全警告"弹窗**：测试 exe 只从 `build\` 启动

- 事故：从 `v1src\build\Release\`、`.worktree-*\`、`artifacts\tmp\` 直接启动刚构建出来的
  `fusion_window.exe`，Windows 弹出「打开文件 - 安全警告 / 无法验证发布者」挡住用户桌面。
  （已核查：这些 exe **没有** `Zone.Identifier` 流，所以不是 MOTW，是"新目录 + 未签名 exe"触发。）
- **只允许从 `build\Release\*.exe` 与 `build\Debug\*.exe` 启动**（这两个目录的 exe 从未弹过）。
  任何其它目录构建出来的 exe（worktree / v1src / artifacts/tmp / 网络路径）**一律不许直接启动**。
- 需要跑别的构建产物（例如 v1 基线）时，**先把它复制进 `build\Release\`**（例如
  `fusion_window_v1.exe`），再从该目录启动；复制前后都 `Get-Item -Stream *` 确认没有 `Zone.Identifier`。
- 一旦出现安全警告弹窗：**立刻关闭弹窗、停止该验证项、如实上报**，不许反复尝试、不许留着弹窗挡住用户。
  换方案（例如用仓库内既有截图 + v1 源码常量核对）比强行跑一个会弹窗的 exe 正确。
- 判定：任何一次出现该弹窗，视为该步验收失败（不是"环境问题"）。

## R35 — **`WindowFrame::System` 下"标题栏 + 菜单栏二合一"必须成立**，禁止"菜单下沉"

- 有边框窗口（`System`，demo 就是）**必须**能做到"标题栏与菜单栏在**同一条带**里"，
  也就是 v1 那种二合一外观。**不许**用"菜单下沉到 caption 下方 26px 条"作为替代方案，
  那不是迁移，是改版；再出现这种"替代"视为失败。
- 实现方式唯一：`WindowFrame::System` **+ `extendIntoClientArea`**（`DwmExtendFrameIntoClientArea`
  的 margins 覆盖整条 caption 高度）→ 客户区从**窗口顶端**开始 → 我们在这条带里用**控件**
  画标题（`TextBlock`）与 `MenuBar`；**最小化/最大化/关闭三键仍由 DWM 画**（R30 不变，绝不自绘三键）。
- 布局必须**给三键让位**：用 `platform::CaptionButtonBounds(hwnd)`（或 `dwm.hpp` 的等价接口）
  取三键区域，band 的右侧内容止于该区域左边界；窗口宽度变化/DPI 变化时重算。
- 命中测试：band 内的空白区返回 `HTCAPTION`（保持拖动 / 双击最大化）；band 内属于我们控件的区域
  返回 `HTCLIENT`；三键区域交回 `DefWindowProc`/`DwmDefWindowProc`（R30）。
- 客户区原点 `client top == window top`（v1 就是这样），`hostViewport` 的 caption 偏移按此归零；
  任何"扩展后客户区下移"的副作用必须在本步修掉。
- 验收（R33 口径）：与 **v1 的 0cb699c** 逐像素比，"标题+菜单条"整条带差异 **0**；
  三键由 DWM 画且位置正确；拖动/双击最大化/边缘 resize 正常；关窗 <2s。
- 之前文档里那句"二合一与 R30 冲突、菜单下沉是批准的替代方案"**作废**，需改写。

## R36 — 迁移必须**功能一个不落**：标题栏/菜单栏的每一条交互都要对拍

- R33 管"像素一致"，**R36 管"交互一致"**。两者都过才算迁移完成。
  只有"长得一样"但点不动、拖不动、hover 没反应、弹层点不到 —— 视为失败。
- 标题栏/菜单栏的**功能清单**（逐条对拍，缺一条算失败）：
  1. **可点击**：菜单项左键点击触发命令（点击后状态栏/视图有可观察变化）；
  2. **可拖动**：按住标题空白拖动整窗（真实鼠标事件，测完把窗口位置复原，R26 例外注记）；
  3. **双击最大化 / 再双击还原**；
  4. **边缘 resize**（四边 + 四角，命中 `HTLEFT/HTTOP/…`）；
  5. **hover**：标题带与菜单项都要有 hover 态（视觉可分辨）；
  6. **动画**：hover/展开/收起要有过渡（不是瞬间出现/消失），动画必须走 `RegisterAnimationSlot` + 帧驱动；
  7. **展开/收起**：点击展开、点同项收起、悬停切到别项、点击外部收起、`Esc` 收起；
  8. **键盘**：`Alt` 聚焦菜单、`Alt+字母` 加速键、`←→` 切顶级、`↑↓` 选条目、`Enter` 触发；
  9. **弹层在最顶**：菜单弹层必须压在**诊断浮层之上**，不许被诊断面板/其它 lane 挡住；
  10. **弹层内条目可 hover + 点击**，且禁用项可见但不可点。
- 命中测试的硬要求：标题带里**属于我们控件的区域必须 `HTCLIENT`**（走场景命中），
  只有**空白区**才返回 `HTCAPTION`；给出的 `captionContentRect` 必须是**根据控件实际 bounds 动态算的**，
  不许写死一个矩形（写死就会"标题盖住菜单，hover 进不去"）。
- 弹层层级：菜单属于**最高层**（`Popup`/最高 `floatingLane`），必须在诊断浮层之上；
  弹层打开时获取指针捕获，点击外部关闭（`CapturePointerOutsidePopup`），`Esc` 关闭。
- 验收方式（不许用"看起来能点"）：写交互探针脚本，用**真实鼠标/键盘事件**按控件几何定位，
  逐条断言：点击触发命令（状态行文本变化）、拖动后窗口 rect 位移、双击后 `IsZoomed` 翻转、
  hover 后该区域像素与静止态不同（取两点比色）、弹层 bbox 的 z 高于诊断浮层（截图分层验证）。
  每条给证据文件路径。

## R37 — 标题+菜单整条带必须**整行可拖动**，点击菜单项仍要展开；弹层必须压过诊断浮层

### 37.1 拖动行为（不可妥协，必须与 v1 完全一致）

- v1 的行为是：**在整条"标题+菜单"带内按下并移动，任何位置都能拖动窗口**（含菜单项文字上），
  而**原地点击菜单项则展开菜单**。迁移后不许退化成"只有空白区能拖"。
- 实现（唯一路径）：
  1. `WM_NCHITTEST`：整条 band（标题+菜单所在行）一律返回 **`HTCAPTION`**（不要为了菜单点击返回 `HTCLIENT`）；
  2. `WM_NCLBUTTONDOWN`（`HTCAPTION` 分支）：记录按下点、按下的菜单项索引、窗口起始 rect，
     然后交 `DefWindowProc` 走系统移动循环；
  3. `WM_EXITSIZEMOVE`：若窗口 rect **未变化**（位移 < 3 DIP），且按下点落在某个菜单项上 →
     **打开该菜单**（等价于一次点击）；
  4. `WM_MOVING`/`WM_SIZE`：移动过就**不**打开菜单（拖动优先）；
  5. 右键 / `Alt` / 键盘路径不受影响，仍走各自的菜单打开逻辑。
- 验收：真实鼠标
  a) 在菜单项文字上按下并拖动 60px → 窗口位移、**菜单不展开**；
  b) 在菜单项文字上原地按下抬起 → 菜单展开；
  c) 在标题文字/空白处拖动 → 窗口位移；
  d) 双击 → 最大化/还原。
  每条给窗口 rect 前后值与截图（R36 的探针脚本扩展）。

### 37.2 弹层必须**压过诊断浮层**（渲染顺序，不是只改 z 值）

- 事故：菜单弹层 `z=2000`、诊断浮层 `z=1000`，但**实际绘制顺序**仍是诊断后画，
  于是弹层被诊断条压住（截图可见"关于 D2D 引擎"被 `Dirty redraws …` 盖住）。
- 硬要求：宿主必须**按 z 排序绘制**，且 **Popup lane 最后画**；
  诊断浮层属于普通 overlay lane（z 固定 1000），**不许**在 popup 之后绘制。
  验收：`grep` 证明宿主绘制循环按 z 排序；截图证明同一帧里弹层文字完整可见、诊断条在弹层之下。
- 弹层还要：不被任何 lane 的裁剪矩形截断（弹层内容若超出宿主可视区，需要自己的裁剪域），
  打开时 `CapturePointer`、点外部关闭、`Esc` 关闭。

## R38 — 子菜单必须**右侧折叠展开**弹出，hover 必须有**平滑动画**（不许瞬变）

### 38.1 子菜单（有 children 的条目）

- 有子项的父条目必须在**右侧显示箭头指示**（v1 是 `▶`/`›`，位置：条目右内边距内，垂直居中）；
- **子菜单必须是右侧独立的弹出层（flyout），不许把子项缩进展开在父弹层里**（v1 截图就是右侧独立浮层）；
- 展开时机：**父行 hover 即展开 flyout**（同时支持点击父行 toggle、键盘 `→` 展开 / `←` 收起）；
  **父菜刚打开时 flyout 必须处于折叠态**（见 R42）；父条目点击**不触发命令**，只切换展开；
- 锚点与翻转：flyout 左上角贴父条目右侧、垂直对齐父条目顶部；若右侧空间不足则**翻转到左侧**；
  若底部溢出则向上平移，保证完整可见；
- 层级：flyout 与父弹层同一最高层（Popup lane），**在诊断浮层之上**（R37.2）；
  支持任意深度链式展开，`Esc` **逐级关闭**（先关最深层），点击外部关闭全部；
- 命中：flyout 内条目可 hover / 点击；父条目 hover 高亮保持；移到兄弟条目时旧 flyout 关闭、新 flyout 打开。

### 38.2 hover / 展开 / 收起的动画（不许生硬瞬变）

- 所有菜单相关视觉变化都必须走 `RegisterAnimationSlot` + 帧驱动，**禁止直接改 alpha/位置后立即生效**：
  1. **条目 hover 高亮**：淡入/淡出（建议 90–120ms，`ease-out`），移出时反向淡出，**不许**瞬间跳变；
  2. **弹层出现/消失**：透明度 + 极小的位移（建议 140–180ms），关闭时反向淡出；
  3. **子菜单 flyout**：与父弹层同节奏淡入，切换时旧 flyout 淡出、新 flyout 淡入（可重叠）；
  4. **标题淡出/菜单出现**（R35 的 band 行为）：同样走动画，不许瞬时切换。
- 反向操作必须平滑：快速移入移出时动画**从当前进度反向**，不许重置到 0 再开始（会看到闪一下）。
- 动画期间**不得**改变布局（只改 alpha / 偏移），且**不得**触发静态段重录（`ids` 里不应出现 `#1/#2` 成片）。

### 38.3 验收（全部要证据）

1. 子菜单截图：父条目右侧有箭头；hover 后**右侧独立 flyout** 出现（不是缩进）；
2. 右键边缘场景：右侧空间不足时 flyout **翻转到左侧**（截图）；
3. 动画：hover 进入/移出的 **t=0 与 t=+80ms** 两帧截图 + 像素差（证明是渐变不是瞬变）；
   弹层出现/消失同样两帧；
4. 链式深度 ≥2 层时 `Esc` **逐级关闭**（三张截图：两级展开 → Esc → 一级 → Esc → 全关）；
5. `peakMs` 与 `over=0`：动画帧不得超预算（R15）。

## R39 — 顶级菜单**点击才展开**，hover **只做"已展开后的切换"**

- **关闭态**：鼠标在标题带/菜单项上滑动 **不展开任何菜单**（可以有过场高亮，但**不得弹出弹层**）。
- **打开**：只有**左键点击**菜单项才展开（按住拖动仍按 R37.1 拖窗，位移 ≥3 DIP 不算点击）。
- **已展开态**：鼠标移到**其它顶级菜单项**上 → **直接切换**到那一项（旧弹层关、新弹层开，
  走 R38.2 的淡出/淡入动画，允许重叠）。
- **收起**：点击同一项再收；点击弹层外任意位置收；`Esc` 收（有子菜单时逐级收，R38.1）；
  窗口失焦/切到别的程序也收。
- **键盘**：`Alt`/`F10` 聚焦菜单（此时可用 `←→` 切顶级、`↑↓` 选项、`Enter` 触发）；
  `Alt+字母` 直接打开该项；聚焦态下 `←→` 切换与"已展开态悬停切换"等价。
- **禁止**：悬停自动展开（现在就是这个 bug）；悬停就用弹层"抢"走用户点击；点击父项却直接触发命令。
- 验收（真实鼠标）：① 关闭态 hover 全部四项各 300ms → 全程**无弹层**（四张截图，弹层区像素与静止一致）；
  ② 点击"文件" → 弹层出现；③ 不点击，鼠标移到"编辑" → **切换**为编辑弹层（旧弹层已收）；
  ④ 再点"编辑" → 收起；⑤ 点弹层外 → 收起；⑥ `Alt+F` → 打开文件菜单。
  每条给截图与"弹层是否可见"的断言值。

## R40 — 菜单项"按下-移动-抬起"的精确语义：**点击切换开关，按住移动只拖窗**

标题+菜单带内一次鼠标交互的完整判定（与 v1 完全一致，逐条实现）：

1. **按下（button down）**：只记录 `pressPoint`、命中的菜单项、窗口起始 rect、
   按下前的菜单状态（`wasOpen` / `wasOpenItem`）。**按下本身不展开、不收起任何菜单**。
2. **按住移动**：
   - 位移 **≥ 3 DIP** 即判定为**拖拽**：整窗跟随移动（走系统移动循环 / R37.1）；
   - 拖拽一旦成立，**本次交互的"点击"语义作废**：抬起后**不得**打开或关闭菜单；
   - 拖拽中可以移出 band、移出窗口，窗口继续跟随。
3. **抬起（button up）且全程位移 < 3 DIP** → 判定为**点击**：
   - 若该菜单项**当前未展开** → 展开它；
   - 若该菜单项**当前已展开**（就是它自己） → **关闭它**（**再点即关，toggle**）；
   - 若当前展开的是**别的**项 → 切换到被点击项（不等价于"关"）。
4. **双击**：双击间隔内两次"点击"落在同一项时，**第二次按 toggle 关掉**（不要变成"关了又开"）。
5. 以上判定只针对**菜单项上的点击**；band 空白/标题文字上的按下+移动 = 纯拖窗，
   按下+原地抬起 = 什么都不做（不打开任何菜单）。

**禁止**：
- 按下就展开（现在有这个问题就改）；
- 拖拽结束后又补一次"点击"（会变成"拖完顺手弹菜单"）；
- 点击已展开的项时"先关再开"（视觉上闪一下）；
- 用 hover 代替点击（R39 已禁止）。

**验收（真实鼠标，逐条给窗口 rect 与菜单可见性）**
a) 点"文件"→ 开；再点"文件"→ 关（两张截图 + 可见性断言）；
b) 按住"文件"不动 200ms 再抬起 → 开（按下不展开，抬起才开）；
c) 按住"文件"移动 60px 再抬起 → 窗口位移，菜单**仍然关闭**；
d) 点"文件"开 → 按住"文件"拖 60px 抬起 → 窗口位移 + 菜单**仍保持开**（不切换、不闪）；
e) band 空白按下移动 → 仅拖窗；空白按下原地抬起 → 菜单状态不变。

## R41 — 菜单带“可拖动”与“可点击”必须共存；子菜单右侧 flyout；hover 必须淡入淡出

- 整条标题+菜单带可拖动（R37.1 / R40）**不得**以牺牲点击为代价：原地点击（全程位移 <3 DIP）
  必须打开/toggle 菜单；“能拖但点不开”视为失败。
  验收（同一构建、真实鼠标）：a) 点“文件”开、再点“文件”关；b) 按住“文件”不动 200ms 抬起 → 开；
  c) 按住“文件”拖 60px 抬起 → 窗口位移、菜单仍关闭；d) 已展开时按住拖动 → 窗口位移、菜单保持展开。
- 有 children 的菜单项**必须**在右侧弹出**独立 flyout**（v1 行为），**不许**把子项缩进画在父弹层里；
  父条目右侧要有 `›` 箭头（右内边距内、垂直居中）；右侧空间不足翻转到左侧，底部溢出上移；
  支持任意深度链式；`Esc` 逐级关闭；移出父条目/移到兄弟项时旧 flyout 关闭。
  证据：父条目箭头 + 右侧独立 flyout 截图；右侧不足翻转截图；≥2 级 Esc 三张截图。
- 所有 hover / 展开 / 收起必须 `RegisterAnimationSlot` + 帧驱动淡入淡出（hover 90–120ms，
  弹层/flyout 140–180ms，反向从当前进度，不许重置到 0 再开始），**禁止瞬变**。
  证据：同一交互 t=0 与 t=+80ms 两帧截图 + 像素差非 0；动画期间只改 alpha/偏移，不改布局。

## R42 — 子菜单（flyout）**必须默认折叠，hover 才展开**

- **父菜单刚打开时**：`openChild_` 必须为 **-1**，任何子菜单都**不得**自动展开。
  （当前 bug：`Open()` 里把 `openChild_` 指到第一个有子项的行，导致一打开"文件"就看到
  "打开近期"的子项已经摊开——这是错的。）
- **展开**：鼠标 hover 到父行（含 `›` 箭头区）→ 展开该行 flyout；键盘 `→` 同样展开。
  **点击父行不做任何事（不展开、不折叠、不触发命令）**，见 R43。
- **换图**：已展开时 hover 到**另一个父行** → 旧 flyout 关、新 flyout 开（可动画重叠）。
- **收起**：鼠标离开"父行 ∪ flyout"联合区域 → 关闭 flyout（允许 ≤120ms 容错延迟，
  防止从父行斜向移动到 flyout 时被误关）；`←`/`Esc` 关闭；父菜单关闭时一并关闭。
- **禁止**：父菜单打开就自动展开第一个子菜单；hover 父行无反应；从父行移向 flyout 途中被关掉。
- 验收（真实鼠标）：
  ① 点"文件"打开 → **四个 flyout 全部折叠**（截图 + `openChild_ == -1` 断言）；
  ② hover "打开近期" → 右侧 flyout 出现（截图）；
  ③ 不点击，把鼠标斜向移进 flyout 内 → flyout **不消失**（截图或断言）；
  ④ hover 到"退出"（无子项）→ 上一个 flyout 关闭；
  ⑤ 鼠标移出弹层 → flyout 与 popup 依次收起（可动画）。

## R43 — 子菜单与 Windows 原生一致：**hover 进入展开、hover 溢出折叠**，且条目要有 hover 高亮

### 43.1 展开/折叠只由 hover 决定（禁止点击）

- **hover 进入父行（含 `›` 箭头区）→ 展开该 flyout**；允许 0–150ms 的进入延迟，但**不得要求点击**。
- **hover 溢出（离开"父行 ∪ flyout"联合区域）→ 折叠**；允许 ≤120ms 容错（R42），但不得残留。
- **点击父行（有 children）＝ 什么都不做**：不展开、不折叠、不触发命令。
  （R42 里"点击父行 toggle"作废；`R38.1` 同句作废。）
- 展开/折叠仍可用键盘：`→` 展开、`←`/`Esc` 折叠（逐级），与 hover 行为并存。
- 移动路径容错：从父行斜向/横向移入 flyout 的途中**不得**瞬间折叠（联合矩形 + 延迟）。

### 43.2 flyout 条目必须有 hover 高亮（选中提示）

- flyout 内每个条目 hover 时必须有**可见的选中态**：与 popup 条目**同一套**高亮背景 + 文字色
  （圆角 5、内缩 4、透明度 0.10 同款），**不许**只有文字颜色变化或完全无变化。
- 键盘选中（`↑↓`）在 flyout 内也要用同一高亮；hover 与键盘选中可同时存在，视觉取并集。
- **禁用项**：可见但不高亮、不可点、不触发命令。
- 高亮切换必须走 R38.2 的 `hoverAlpha` 淡入淡出（90–120ms 反向），不许瞬变。
- 验收（真实鼠标）：① hover 父行 → flyout 出现（**全程不点击**）；
  ② 鼠标移出联合区域 → flyout 折叠；③ 点击父行 → flyout 状态**不变**、无命令触发；
  ④ flyout 条目 hover → 该行背景像素与未 hover 行不同（给两点取色/像素差）；
  ⑤ 键盘 `↓` 在 flyout 内移动 → 高亮跟着走（截图）；⑥ 禁用项 hover 无高亮。

## R44 — 一旦开始拖拽标题/菜单带，菜单**必须立即折叠**（拖拽优先）

- **触发**：在标题+菜单带内按下并移动（位移 ≥3 DIP，进入系统移动循环）即视为拖拽开始。
- **动作**：拖拽开始的**同一帧/同一次消息处理内**必须 `Close()` 所有菜单（popup + flyout），
  且 `openChild_ = -1`、`active_ = false`、相关 hover 态清理。
- **拖拽期间**：不得再打开任何菜单——hover 不弹、点击不弹、`Alt` 加速键也不弹；
  菜单状态必须保持"全关"直到拖拽结束。
- **拖拽结束**（`WM_EXITSIZEMOVE` / 抬起）后：**不得**自动恢复或重新打开刚才的菜单；
  下一次交互按 R39/R40 的规则重新判定。
- 不允许“先关再拖，但 hover 又把菜单弹回来”的闪回。
- 验收（真实鼠标，每步截图 + 菜单可见性断言）：
  ① 点开"文件"（弹层可见）→ 在**菜单项文字上**按下并拖 60px → 窗口位移、**拖拽中弹层已消失**、
     拖拽结束后**仍无弹层**；
  ② 点开"文件" → 在 band **空白/标题文字**上按下拖 60px → 同样"拖拽开始即取消菜单、结束后不恢复"；
  ③ 拖拽过程中把指针移回原菜单项位置 → **不得**出现弹层（hover 不得趁拖拽重新打开）。

## R45 — 动画/插值类验收**必须用数值 trace**，不许只靠截图

- 本项目已经三次被"截图时间分辨率"坑过：① DPI 缩放抓错窗口；② 键盘焦点在原生子面板导致键无效；
  ③ 动画验收用 `PrintWindow` 抓 t0/t+80ms，而 `PrintWindow` 本身要 50–80ms，
  170ms 的动画在"第二帧"时早已结束，于是**有动画也会看起来像瞬变**。
- **判定标准**：动画是否真的在插值，必须给**数值序列**——在渲染路径里按环境变量开关打点，
  打印 slot 值逐帧变化（例如 `popupA: 0.005 → 0.16 → 0.55 → 0.80 → 0.91 → 1.000`）。
  出现**严格递增/递减的中间值**才算通过；只有 0/1 两个值就是瞬变。
- trace 代码：开环境变量才输出（R16：函数内静态流 + `utils::console`），**验完必须删除**，
  提交说明里写清 trace 文件名与序列。
- 截图仍要留（证明视觉结果），但**不能作为"动画生效"的唯一证据**；两者都要。
- 反例（不许再犯）：只贴两张截图说"t+80ms 已经变了所以有动画"；
  或只贴两张图说"t+80ms 没变化所以没动画"。

## R46 — 标题/菜单带：**整宽可拖**、**单次 toggle**、**背景与文字同 alpha**、**图标与标题同 alpha 整体淡入淡出**、**原有动画演示不得丢**

用户实测判定迁移后的 demo 不合格，逐条立规：

1. **整条标题/菜单带全宽可拖动**（不是只有菜单项那一段）：
   `WM_NCHITTEST` 的"可拖动 band"必须是**窗口客户区顶部的整行**——
   从 x=0 到 **三键左边界**（`CaptionButtonBounds().left`），包含**左侧原生面板上方那段**、
   标题文字、菜单项之间与两侧空白。给的 `captionContentRect` 只用于"菜单点击命中"，
   **不得**再被当作"可拖动区域"。R37.1 的"任意位置拖动"按整宽实现。
2. **菜单点击必须单次 toggle、立即生效**：一次点击只允许"开一次"或"关一次"，
   不允许出现"开了又被第二条路径再开/先关再开"的双次弹层；状态切换必须在**同一次消息处理内**
   完成（不许等动画），动画只是视觉过渡。
3. **弹层背景与世界文字必须同一 alpha**：`RenderPopup`/`RenderFlyout` 里背景、描边、文字、
   快捷键、分隔线、hover 高亮必须**乘同一个 slot 值**（`popupAlpha`/`flyoutAlpha`），
   不许出现"文字先出现、背景后出现"的脱节；位移偏移也只作用一次。
4. **程序图标与标题文本视为一个整体，同 alpha 淡入淡出**（用户明确更正，此前"图标常驻"的说法作废）：
   菜单展开时二者**一起**淡出、收起时**一起**恢复；**不许**出现"图标先没了标题还在""标题先回来图标没回来"
   这类脱节。实现上必须用**同一个** slot/alpha 值同时作用于图标与标题文字，
   且收起后**同一帧内**恢复到原透明度（检查 `menuAlpha` 是否停在 0 没回去）。
5. **原有动画演示不得丢——指的是"我们自己的 `ui::ProgressBar` 控件"**（用户明确更正：
   不是左栏原生面板里那条）：demo 场景里那条 **"UIAnimation bridge 0%"** 的进度条必须**在动**：
   `hooks.onFrame` 每帧写 `progress.value`（0 → 1 循环，或往返），
   显示百分比文字与填充条同步变化。**填充条停在 0% / 文字一直不变 = 回归**。
   其它会动的还有 ② 标题/菜单淡入淡出、③ 卡片 hover 过渡。
   证明方式按 R45：`progress.value` 的数值 trace（至少两个不同值且单调变化），
   或同一位置两点像素差；**只截一张图不算证据**。
- 验收：真实鼠标 + 真实键盘，四条缺陷各给"修复前后"对比与断言：
  a) 在红圈位置（左侧面板上方 band）按下拖 60px → 窗口位移；
  b) 点一次菜单 → 只出现一次弹层；再点一次 → 关闭（不许闪现两次）；
  c) 展开过程中抓两帧：背景与文字亮度同步变化（同一 alpha）；
  d) 展开→收起后"图标+标题"整体与初始态 diff 为 0，且淡出/恢复过程中二者 alpha 始终同值（两帧对比）；
  e) `ui::ProgressBar`（"UIAnimation bridge"）在 2 秒内 `progress.value` 出现至少两个不同值
     （R45 数值 trace），且填充条宽度/百分比文字随之变化（两点像素差）。

## R47 — 指针在菜单带内，band 必须**一直显示菜单标签**（不得因弹层关闭而回显标题）

- **状态定义**：band 有两种外观——**标题态**（图标+标题）与**菜单态**（文件/编辑/视图/帮助 标签）。
  切换的判据是**指针是否在 band 内**（或键盘 Alt/F10 聚焦），**不是弹层是否打开**。
- **要求**：
  1. 指针进入 band（y ∈ [0, captionHeight]，x ∈ [0, 三键左边界]）→ 切到菜单态（可带短动画，如 120–180ms）。
  2. **在菜单态下点击某个菜单项、再点同项把弹层关掉**——只要指针**仍在 band 内**，
     必须**保持菜单态**，**不得**闪回标题态。弹层关闭 ≠ band 失活。
  3. 只有指针**离开 band**（允许 ≤120ms 容错延迟）才回到标题态；
     离开期间若弹层仍开着，按 R42 的规则先收弹层、再回标题。
  4. 键盘 `Alt`/`F10` 聚焦同样保持菜单态，直到 `Esc`/离开 band/弹层全部关闭且键盘失焦。
- **反例（现在就是错的）**：点开菜单 → 再点关闭 → 弹层消失的同时 band 立刻回标题，指针明明还在 band 上。
- 验收（真实鼠标，三张截图 + 状态断言）：
  a) 指针移入 band → 菜单态（标题隐含）；
  b) 点开"文件" → 弹层出现；再点"文件"关闭 → **指针不动**，band **仍是菜单态**（对比 a 的截图应一致）；
  c) 指针移出 band → 回到标题态（图标+标题回来）；
  d) 指针再移入 → 又回到菜单态。

## R48 — Canvas 接口必须与 `CanvasRenderingContext2D` **1:1 对齐，缺一算失败**

- `ui::Canvas` 的 `ctx` 必须完整实现 `docs/CANVAS.md`「接口清单」里的成员，**不允许"先做子集"**。
  用户明确点名的两组尤其不能缺：
  1. **变换**：`getTransform` / `rotate` / `scale` / `translate` / `transform` /
     `setTransform`（重置单位矩阵后再叠加）/ `resetTransform`；
  2. **合成**：`globalAlpha`、`globalCompositeOperation`（至少 11 种：`source-over` `source-in`
     `source-out` `source-atop` `destination-over` `destination-in` `destination-out`
     `destination-atop` `lighter` `copy` `xor`）。
- 语义要求：
  - 所有绘制（路径/文本/图形/图片）都应用**当前变换**；`setTransform` 后 `getTransform` **立即**一致；
  - `save()/restore()` 必须保存/恢复：变换、`globalAlpha`、`globalCompositeOperation`、裁剪、样式；
  - `globalAlpha` 与合成模式是**属性**（R29），不是 setter；
  - 裁剪（`clip`）必须参与变换（在变换后坐标系里裁剪）。
- 验收（真实窗口，逐项）：
  1. 变换：`translate(100,0)` 后同一 `fillRect(0,0,20,20)` 像素位置整体右移 100；`scale(2,2)` 尺寸翻倍；
     `rotate(π/2)` 正方形旋转后 bbox 交换；`setTransform` 三次叠加与 `transform` 三次叠加结果一致；
     `resetTransform` 后回到原点；
  2. `save/restore`：改 transform/alpha/composite/clip 后 restore，全部复位（逐项断言）；
  3. `globalAlpha`：0.5 的半透明矩形叠两层，重叠区比单层更深（给像素值）；
  4. `globalCompositeOperation`：同一场景在 `source-over` / `lighter` / `xor` / `destination-out`
     下产出的图像两两 diff 非 0（给 diff 数值）；
  5. 全部成员在 `ui_canvas_test` 里各至少被调用一次（可用编译期断言/用例清单），
     `grep` 清单里的成员名与实现一一对应。

## R49 — 构建产物**禁止弹出"打开文件 - 安全警告 / 无法验证发布者"**（禁止装证书绕过）

- **症状**：Explorer 双击 `build\Release\*.exe` 弹「打开文件 - 安全警告：无法验证发布者」，
  点"取消"则程序根本不启动（`ShellExecute` 返回 `ERROR_CANCELLED = 1223`）。
  这不是 UAC、不是提权 API、也不是 SmartScreen 的全屏蓝框；是 **Attachment Manager 的"未知发布者"确认**。
- **判定**：该弹窗一出现，就是本项目的回归，**必须修**，不许当"环境问题"绕过去。
- **禁止**：用"安装自签根证书 / 信任发布者"的方式绕过（会在用户桌面弹证书安装警告，已明确否决）；
  也不许把 `requestedExecutionLevel` 改成 `requireAdministrator` 之类去换弹窗。
- **仓库侧修复（必须做）**：
  1. 构建后跑 `tools/strip_zone.ps1`：删除 `build` 下所有 exe/dll 的 `Zone.Identifier` 流并复核为 0；
  2. 自检/探针一律用 **CreateProcess**（`& $exe` / `Start-Process -WindowStyle Normal` 的直启）而不是
     "模拟资源管理器双击"的 ShellExecute 路径来跑被测程序；
  3. 若 strip 后仍弹，必须在报告里给出：文件是否签名（`Get-AuthenticodeSignature`）、
     `Get-Item -Stream *` 与 `dir /r` 的实际输出、Windows 版本，以及机器侧的"基于声誉的保护"设置
     （该项需要管理员，仓库不改系统设置，只能上报）。
- **验收**：`tools/strip_zone.ps1` 退出码 0 且打印 `remaining=0`；双击任一 `build\Release\*.exe`
  不再出现安全警告；`& $exe` 能起窗口；关窗 <2s。
