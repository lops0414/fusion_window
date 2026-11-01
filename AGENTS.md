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
  其中 `ids` 带重录原因码：`#2` 缓存脏（悬停/按下/动画）、`#3` 压根没缓存、
  `#4` 尺寸变了——别小看这三个码，`#3`/`#4` 往往意味着预热白做了。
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
- 需要写文件：`utils::async_log_file(env_name, append)` 拿流，
  再 `utils::console(*stream, fmt, args...)`。
  没设环境变量时它返回 `nullptr`，调用方直接返回，零开销、不碰文件系统。
- 理由：这些调用点大多在渲染线程或输入回调里（每帧都跑），
  同步 I/O 会直接把 R15 的 3ms 预算吃掉，并变成输入延迟。
- 自查（结果除注释外必须为空）：

  ```powershell
  Get-ChildItem -Recurse -Include *.hpp,*.cpp -File |
    Where-Object { $_.FullName -notmatch '\\build\\|\\utils\\console\.hpp' } |
    Select-String -Pattern 'std::cout\s*<<|std::cerr\s*<<|printf|fwrite|fopen_s\(|std::ofstream\s+\w+\('
  ```

  唯一允许出现 `std::cout <<` 的地方是 `utils/console.hpp` 自己——
  那些写在**后台写线程**里，不在调用线程，正是这条规则要的效果。

- 注释/文档里的反例说明不算违例，但别照抄。

---

## 既有约定摘要（R1–R14 要点）

- 中文交流；代码写 C++20 风格（`std::format` / `std::ranges` / Concepts，
  资源一律 RAII / `ComPtr`，不出现裸 `new`/`delete`）。
- **R14**：当我觉得"这是不是可以更简单"时，必须**先停下来问**，
  不许自己偷偷缩减需求或替换方案。
- 稳定性优先：改完必须跑 `artifacts/selftest_native_ui.ps1`（demo 全功能自检）
  和画廊自检（`FUSION_GALLERY_SELFTEST=1`），两套全绿才算完工。
- 结论必须有实测证据（截图 / 日志 / 数字），"应该是吧"不算结论。

## 踩坑文档

所有踩坑与设计文档都在 `docs/`：`PERF_PITFALLS.md`（**性能踩坑清单**，
每帧 3ms 相关的十一条坑 + 定位流程）、`PORTING.md`（移植须知）、
`RENDER_CACHE.md`（缓存/脏区/绘制预算）、`TEXT_INPUT.md`（输入控件）、
`TSF_IME.md`（IME 链路）。新增文档也放这里，别散落在 `ui/` 下。

**遇到"读数很干净但帧很慢"，先翻 `docs/PERF_PITFALLS.md`**；
解决完一个新坑，**必须**按那里的格式补一条（症状 → 根因 → 改法 → 证据），
不许只留在提交信息里——提交信息会被人翻不到，文档不会。
