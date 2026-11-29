# 项目铁律（fusion_window · 唯一规范）

本文件是 `fusion_window` 的**唯一验收标准**，不是建议。
`AGENTS.md` 只是入口，指向本文件；动手前必须读完本文件全部约束条目。

- **现行规则**：下方"现行规则（R0–R63）"，唯一判据。
- **历史归档**：附录 A（旧版 R15–R49 全文），已被现行合并版取代，只作病例与细节参考；
  与现行规则冲突时，一律以现行规则为准。

---

# 现行规则（R0–R63）

本文件是 `fusion_window` 的**验收标准**，不是建议。旧版逐条原文归档在
`docs/RULES_ARCHIVE.md`（R15–R49 全文，含所有历史细节与病例），本文件只留现行判据。
**两处冲突时以本文件为准**；本文件没写到的细节去归档里查。

编号从 **R0** 起，按主题合并：同一条规则只出现一次。

---

## R0 — 总则

- 中文交流；**C++23**（`std::format`/`std::ranges`/Concepts/`std::span` 等）；资源 RAII/`ComPtr`，不出现裸 `new`/`delete`。
- **std 只走模块导入，禁止任何 std 文本包含**（2026-11-28 用户定稿）：
  1. std 的唯一入口是 `import std;`（:base 里 `export import std;`，消费端 `import fusion;` 即得）；
     另加 `import std.compat;` 只是为拿 C 全局名（`int64_t`/`size_t`/`printf`），同样是标准模块、不是文本包含。
  2. **禁止任何 `#include <std 头>`**（`<string>`、`<vector>`、`<cstdint>`、`<stdio.h>`…，含 C 头），
     也禁止再出现"专门用来 `#include` std 的单独文件"（旧 `prelude/std_prelude.hpp` 已删除）。
     同一个 TU 里 `import std;` 与 `#include <string>` 并存必然 C1116，这不是风格问题。
  3. 宏（`stdout`/`stderr`/`errno`/`ERANGE`/`SIZE_MAX`/`ATOMIC_FLAG_INIT`/`min`/`max`）不会被模块导出，
     用到时改标准库等价物（`std::cerr`、`std::numeric_limits<T>::max()`、`std::atomic_flag f{}`…）。
  4. Win32/D2D/DWrite/DComp/TSF 头仍然只进 GMF（`prelude/win32_prelude.hpp` 一支），由 `/FI` 注入。
  5. 构建生成器必须 **Ninja Multi-Config**：CMake 4.5 手册 cmake-cxxmodules(7) 写明 `import std` 只有
     Ninja 生成器支持（VS 生成器不能为 IMPORTED 目标建 BMI），`CMakeLists.txt` 顶部对此有 FATAL_ERROR 守门。
- **先问再加戏**：觉得"能不能更简单"、想缩减或替换需求时**先停下来问**，不许自己改需求。
- **结论必须有实测证据**（截图/日志/数字）；"应该是吧"不算。
- **禁止绕过**：不许用"装证书/换目录/关掉测试/删掉功能"去通过验收；验收失败就修代码。
- 每步验收固定四项：①双配置构建绿 ②回归（见 R9）③性能（见 R1）④关窗 <2s。

## R1 — 性能：每帧 < 3ms，必须报数字

- 预算 `kFrameDrawBudgetMs = 3.0`；口径 `BeginDraw→EndDraw` 的**线程 CPU 时间**。
- 首帧单列（`FirstFrameCpuMs`）不计预算。
- **3.0ms 只对 Release 成立**。Debug（`/Od` + `/RTC1` + 调试堆）下 D2D 每帧结构性多花
  40% 以上（`ui_date_picker_test` 实测 2.7–4.3ms，把源码退回未改动版本重编同样超），
  这两个用例在 Debug 用 ×1.5（4.5ms）判，只用于回归防劣化；证据行打印 `budget=`。
- **判据不是"max 必须 < 预算"**，而是 `超预算帧数 ≤ 总帧数/100`（99% 的帧达标）。
  单帧尖峰常来自 OS 抢占（Defender/VPN 常驻），拿它判死等于测抖动；但超预算帧
  必须逐帧打印阶段分解，真劣化（连续多帧、某阶段整体抬升）一样能被抓住。
- ASan（`FUSION_ASAN=ON`）不适用 3ms/帧耗时断言；功能断言必须全过且 0 ASan 报告。
- 滚动平移必须用变换矩阵，不许给 `DrawImage(commandList, offset, interp)` 传偏移。
- 超预算帧必须能自报现场（`rebuilds/rendered/segments/segmentMs/phases/ids`）；`ids` 原因码：
  `#1` 内容变了、`#2` 缓存脏、`#3` 没缓存、`#4` 尺寸变了、`#5` 动画直绘。

## R2 — 日志：禁止同步 IO，一律 `utils::console`

- `ui/ platform/ gallery/ main.cpp` 禁止 `std::cout/cerr/wcout <<`、`printf`、`fopen_s+fwrite`、
  就地 `std::ofstream`、`OutputDebugString`。
- 写文件用「函数内静态对象 + 返回地址」，按环境变量开；**禁止 `new` 出流对象**（不 flush、泄漏）。
- 例外：`console.hpp` 自己的后台写线程、`aver.hpp` 断言失败路径；另有三种自管内存写法不算违例：
  进程级 `new WindowState`、`ComPtr<T> = new T()`、placement new。

## R3 — 断言：一切不变量走 `aver::verify`

- `aver::verify(cond, "能定位问题的中文说明")`；禁止 `assert/ATLASSERT/__debugbreak/abort`，
  也不许 `if(!cond){log;return;}` 吞掉不变量。
- 该断言：指针/索引/计数/耗时区间/状态机顺序/COM hr；不该断言：用户输入合法性、自检结果（走 failures 计数）。

## R4 — 线程与属性（多线程是基底，不许收缩）

- 任意线程可写属性；**属性路径无锁**：≤8B 用 `std::atomic`；>8B/非平凡用 **seqlock 双槽**；
  **禁 `atomic<shared_ptr>`**，禁 mutex 保护属性。
- 同步原语按重量：atomic → seqlock/双缓冲 → semaphore → mutex（只允许 `textMutex_` 与 TSF `callMutex_`，须注释理由）。
- 对外状态一律 `Property`：赋值/隐式读/比较/`std::format` 可用；**禁止 `SetXxx()`/`Xxx()`**（动作可带括号）。
- 回调不持任何 GUI 锁，必须在锁外派发；跨线程投递用显式 `ui::Post<E>`。
- 任何对外 API 必须给线程契约矩阵（操作×线程×同步×最坏阻塞），同步栏写"原子 load/store"。
- **结构变更（Add / Remove / Clear）必须允许任意线程直接调用**：调用线程只构造 facade/登记意图，
  不得改 `children_/scene_/facades_`；由无锁 MPSC 队列投递，帧首在渲染线程合并执行（FIFO）。
  Remove 后组件立即不可见/不可命中；返回的 facade 引用在应用前仍可安全写属性。
  验收见 `lifecycle_cross_thread.txt`：`add=5 remove=3 clear=1 noCrash=1 over=0 pass=1`。
- **禁止应用/示例直接调用 `fusion::platform::UiWindowLoop::Instance().RequestRedraw()`**：
  属性写入、`animate/transition`、结构变更等路径必须由框架自己请求帧；只有 platform/App 内部允许直接调用。
- **禁止“后台只发布原子值、帧首再改 TextBlock”**：后台线程必须**直接写控件属性**（`TextBlock.text` 等），
  框架负责线程安全（seqlock 存储 + 帧首 commit）；定宽单行文本更新只重绘、**不得触发重排**。
  验收必须录屏 **≥60s**（覆盖秒个位、十位、分钟进位），逐帧只允许**变化位**翻页，
  禁止整段时钟位移/连带；记录 `artifacts/selftest/clock_flip.txt` 或等价证据。
- **`Property` 订阅槽禁止固定上限**：内联 8 槽（registry 内嵌节点，claim-once 发布、零堆分配）
  + 溢出链（CAS 头插、按需分配、**永不拒绝**）；订阅数只受内存限制，`RejectedCount()` 对订阅路径恒为 0。
  节点内容发布后**永不改写**（派发端无锁读才安全），节点统一在 Property 析构时回收。
  验收 `artifacts/selftest/property_subscribers.txt`：`subs=1000 fired=1000 rejected=0 inline=8 overflow=992 cancel=500 pass=1`。
- 文本唯一副本在 `TextInput::text_`，见 R5。

## R5 — 文档文本：唯一副本、零额外拷贝

- 文本只存在 `TextInput::text_`；platform 侧禁止任何副本（`storeText_`/快照/影子文档/按 revision 缓存全文）。
- 禁止"每次按键/每帧整篇 assign/copy"；例外仅 `GetText` 有界区间、控件排版有界子串。
- 渲染线程不得等 TSF（`SendMessage`/`WaitForSingleObject`/条件变量一律禁止）；持锁只做一次 O(改动) 替换。
- 多行输入**自顶向下排版**：首行行顶 = 内容视区 top；`maxScrollY = max(0, 内容高 − 视区高)`，不许 `+一行` 预留；
  光标锚点必须跟着走（否则压测 `caretVis=0`）。
- 验收：`grep` 无 `storeText_|SyncMirrorFromInput|snapshot->text|shadowText`；输入延迟 p50/max；
  `torture_input.ps1` 12 阶段全绿；关窗 <2s（先 `WM_CLOSE` 再兜底 kill）。

## R6 — 测试与取证（脚本、抓图、动画）

- 脚本**禁止改窗口大小/位置/最大化**；只允许 `SetForegroundWindow`（先验证 `GetForegroundWindow()==hwnd`）与 `WM_CLOSE`。
  需要特定尺寸时在**应用侧**用环境变量指定。
- 截图/输入注入：`SetProcessDpiAwarenessContext(-4)` → 前台重试 → **键盘必须 `AttachThreadInput`+`SetFocus`**
  → `PrintWindow(h,hdc,2)`；不许整屏抓图。
- 动画是否在动**必须给数值 trace**（slot 严格单调中间值），`PrintWindow` 50–80ms 分辨率不够，截图只作辅证。
- 自检必须与压测分开跑、窗口在前台；`scroll-not-swept` 类假失败要注明。
- 长任务后台跑+轮询（R10）；同一件事只允许一个构建在跑。

## R7 — 窗口、标题栏、菜单带

- **DWM 唯一入口** `platform/dwm.hpp`，app 不许调 Dwm*；边框模式 `System`（默认，DWM 画三键、我们绝不画）
  / `Frameless`（才允许 `TitleBar`，`System` 下构造必须 `aver::verify` 失败）。
- 黑色 hack 只准在 `ApplyFrameStyle()`：类背景刷黑、`SetWindowTheme(hwnd,L"",L"")`、
  `NCCALCSIZE/NCACTIVATE` 对 System 透传、`DwmDefWindowProc` 兜底、不给扩展区填浅色。
- **System 下标题+菜单二合一**：`extendIntoClientArea` 盖满 caption → 客户区从窗口顶端开始 →
  用控件画标题与 MenuBar；band 右侧止于三键左边界。
- **整条带全宽可拖**：`HTCAPTION` 范围 x∈[0, 三键左边界]，含左侧原生面板上方、标题文字、两侧空白；
  `captionContentRect` 只用于菜单点击命中。
- 单击菜单：**单次 toggle、同一消息处理内生效**（不许双次弹层、不许先关再开）；拖拽开始（≥3 DIP）
  立即 `Close()` 全部菜单，拖拽期间 hover/点击/Alt 都不得开，结束后不恢复。
- band 外观由**指针是否在带内**（或 Alt/F10 聚焦）决定：在带内一直显示菜单标签，关弹层不回标题。
- 弹层：`Popup` lane 最后画（压在诊断浮层上）、打开即捕获、点外部/Esc 收、Esc 逐级。
  hover 展开 flyout（点击父行无效）、移出联合区收起（≤120ms 容错）、条目 hover 高亮。
- 动画：hover 90–120ms、弹层/flyout 140–180ms，全部 `AnimateSlot` 反向从当前进度；
  背景/描边/文字/快捷键/分隔线/高亮**同一个 alpha**；图标与标题视为一个整体同 alpha；不许瞬变。
- **原有动画不得变静态**：demo 自己的 `ui::ProgressBar`（UIAnimation bridge）必须 `onFrame` 写值在动。

## R8 — 迁移必须像素级 + 交互一个不落

- 基线只能用 **v1** 的真实窗口截图（同机同 DPI 默认尺寸）；不许拿中间阶段截图当基线。
  （历史重写后 tag `v1` 指向 `fcbec9b`，等价于原始 `0cb699c`：内容相同、哈希不同。）
- 机器 diff，按窗口锚点对齐；结构差异（位置/尺寸/圆角/描边/字号/行高/图标/诊断/网格）必须 **0**。
- 只允许两类掩码：①运行期动态内容（须附几何一致证明与 bbox/像素数）②窗口外壳（客户区外 ≤8px 环）。
- 结论**逐区域列 bbox+像素数**，不许用全局百分比；每块要给 before/after 裁剪图。
- 交互逐条对拍（R36 清单）：点击/拖动/双击最大化/边缘 resize/hover/动画/展开收起/键盘/弹层压诊断/禁用项。
- 抓图必须可复现：`FUSION_CAPTURE_FREEZE=1`（关自检、关诊断、固定时间步）+ 2s settle 越过滚动条 650ms reveal。

## R9 — Layer、Canvas、无头

- **Layer = swapchain + DComp visual**；窗口是 Layer 0；`CanvasMode::Swapchain` 也是 Layer；
  Layer 上必须能 `Add<控件>` 且可点击（层内坐标、跨层按 z 命中）。
- 合成顺序由 `layer.z`；不可见层不绘制不 Present；预算 = 所有可见层之和，每层记 `layer: id= mode= draw= present=`。
- 迁移 `Composited ⇄ Swapchain` 保最后一帧不闪白；`widget.layer` 运行期可改（帧边界生效）。
- 销毁顺序：`visible=false` → detach visual → 释放 swapchain/target → 层内控件 → 最后 Layer 0；
  日志必须有 `layer detach` → `swapchain release`。
- **帧首提交必须覆盖所有层控件**：顺序固定 `userOnFrame → CommitFrame → LayerHost::Sync/Render`；
  层内属性脏位要派发到该层（只失效该层，主层 `rebuilds` 保持 0）。
- Canvas 必须与 `CanvasRenderingContext2D` **1:1**（7 个变换、`globalAlpha`、11 种 composite、save/restore、clip），清单见 `docs/CANVAS.md`；缺一算失败。
- 无头只是产品能力：验收必须真实窗口（自检/压测/像素/交互），无头不得当唯一证据；虚拟时钟走 `app.now`。

## R10 — 流程与协作

- 一个工作流**复用同一个子代理**；只有"原会话真失败/终止且 `send_message` 恢复不了"或"两个完全独立任务"
  才新开，且必须写明理由与起点。并发上限 2（主任务 + 独立调查）。
- 不许以"上下文耗尽"为由换人：先 `/compact`；报耗尽必须给 HEAD、完成/未完成清单、一次压缩后仍失败的证据。
- 长任务（构建/自检/压测/录屏/fresh clone）必须后台跑并轮询，单次前台不超 ~60s；结束必须收口、不留孤儿进程。
- 提交前 `git status` 只 add 自己的文件；编不过立刻 `git checkout` 回绿，不许留半成品。
- **提交后必须重建再验**：验收数字必须来自 HEAD 的二进制；禁止用提交前构建的 exe 取证（曾出现 exe 比提交早 20 分钟）。
- 测试 exe 只从 `build\Release` / `build\Debug` 启动；其它目录产物先复制进 `build\Release`。

## R11 — 构建产物禁止安全警告弹窗（已解决：工作区文件夹状态，重建即恢复）

- 现象：双击 `build\Release\*.exe` 弹「无法验证发布者」，取消则 `ShellExecute` 返回 1223；UAC/SmartScreen/MOTW/签名/manifest 均已排除。
- **禁止**装自签根证书绕过，**禁止**把产物复制到工作区外"证明能打开"——必须原位解决。
- 复发处理：同父目录新建空文件夹放一份 exe 双击（能开 ⇒ 工作区文件夹对象状态问题）→ 备份后删除工作区、从远端重克隆即恢复；
  构建后跑 `tools/strip_zone.ps1`（`Zone.Identifier` 必须为 0）。记录见 `docs/BLOCKER_SECURITY_WARNING.md`。

## R12 — artifacts 只追踪 `selftest`，且 selftest 里**只允许文本/脚本**

- **追踪范围**：`artifacts/` 下只有 `artifacts/selftest/` 允许进 git；其余目录（`m1_visual`、
  `m2`、`canvas`、`frames_*`、`step8*` 等）一律 `gitignore`，证据留在磁盘、不进仓库。
  `.gitignore` 必须有 `/artifacts/*` + `!/artifacts/selftest/`。
- **文件类型**：`artifacts/selftest/` 里**禁止任何图片与视频**（png/jpg/jpeg/gif/bmp/webp/ico/svg 位图、
  mp4/avi/mov/webm/mkv），只允许**文本与代码**：`.ps1 .py .md .txt .json .jsonl .log .csv .yaml .yml .gitignore`。
  截图/录屏证据放 `artifacts/<其它目录>`（已忽略）或仓库外，**不得**塞进 selftest。
- `.gitignore` 必须显式拦掉 `selftest/**/*.{png,jpg,jpeg,bmp,gif,webp,ico,svg,mp4,avi,mov,webm,mkv}`（防误 `git add -f`）。
- 验收：`git ls-files artifacts | grep -v '^artifacts/selftest/'` 必须为空；
  `git ls-files artifacts/selftest` 里不得出现上述二进制后缀；`git status --ignored` 里能看到被忽略的证据目录。

## R13 — Frameless 标题栏必须对齐 Win11 原生（三键/颜色/命中/截图）

- 三键必须字体图标（`Segoe Fluent Icons`，回退 `Segoe MDL2 Assets`）：`\uE921/\uE922/\uE923/\uE8BB`，
  尺寸 `SM_CXSIZE`，高度=标题栏高。
- 浅色：常态透明；最小化/最大化 hover `#E5E5E5`；关闭 hover `#C42B1C` + 图标 `#FFFFFF`；关闭按下 `#B22A1D`；
  深色按主题推导，不写死。
- hover/press 必须 100–150ms 渐变（从当前进度反向），只改 alpha/颜色，不触发重排。
- App 图标用 `HICON`，尺寸 `SM_CXSMICON`，命中 `HTSYSMENU`（单击/右键系统菜单，双击关闭）。
- NCHITTEST：`HTSYSMENU / HTMINBUTTON / HTMAXBUTTON / HTCLOSE / HTCAPTION / HTLEFT…`，只在 `platform/dwm.hpp` 判。
- `WM_NCCALCSIZE` 保留 DWM 阴影；`MARGINS{1,1,1,1}`；截图用 `DWMWA_EXTENDED_FRAME_BOUNDS` + `PrintWindow(2)`。
- 标题栏高度用 `StandardCaptionHeight(HWND)`（`AdjustWindowRectExForDpi` 后 `-rc.top-2`），禁止写死 32/36；
  验收打印 `dpi/rc.top/物理高度/DIP` 且 `caption_layout delta=0`。
- 验收：关闭键 hover 像素 `#C42B1C`/图标 `#FFFFFF`；t=0/t+80ms 渐变；命中表；图标单击系统菜单、双击 exit=0；
  抓图四周无窗口外像素；双配置绿、关窗 <2s。细节见 `docs/RULES_ARCHIVE.md`。

## R14 — `WindowFrame::System` 的 DWM 三键必须真正可点（回归红线）

- System 的 `WM_NCHITTEST` **先调 `DwmDefWindowProc`**；不回答才用 `DWMWA_CAPTION_BUTTON_BOUNDS` 实际矩形
  三等分兜底（**禁止** `SM_CXSIZE` 估算）。
- System 三键命中时 `WM_NCLBUTTONDOWN/DBLCLK` 必须 `break` → `DefWindowProc`（系统执行 close/max/min），
  禁止走 TitleBar 控件路由或 `SetCapture` 空转。
- `WM_NCMOUSEMOVE/LEAVE` 在 System 下必须转发 `DefWindowProc`（否则无 hover）；Frameless 才自绘。
- 菜单命中带右边界夹到三键左边界，三键区永远优先；这些路径只在 `platform/` 实现。
- 验收：命中 `HTCLOSE/HTMAXBUTTON/HTMINBUTTON/HTCAPTION` 表格；最大化两次 `IsZoomed False→True→False`；
  最小化 `IsIconic=True`；关闭 exit=0 且 <2s；band 空白可拖、菜单可开。

## R15 — 动画中的元素，**命中区域必须与动画后的几何同步**（禁止用上一帧 bounds 命中）

- **问题**：元素在做位置/尺寸/变换动画时，渲染用动画值、命中却仍用静态 `bounds_`（或上一帧的 hit index），
  表现为"看着在动，点不到；点旧位置反而命中"。
- **要求**：
  1. 命中判定必须使用**当前帧提交后的几何**（`bounds`/`x`/`y`/`preferredWidth`/`preferredHeight` 以及动画中的
     `translate/scale/rotate`）；渲染用哪一帧的值，命中就必须用同一帧的值。
  2. 命中索引（`hitIndex`/z 排序表）必须在**帧首 commit 之后、输入派发之前**重建或按"几何版本号"失效；
     任何动画改变了几何的帧，都必须让索引失效，不许复用上一帧。
  3. 带变换的命中：先用控件的**逆变换**把指针映射回本地坐标再判 `bounds`；缩放/旋转后的可视区即命中区。
  4. 指针捕获（`CapturePointer`）期间：捕获者仍按其**当前**（动画中）几何判断移动/释放；捕获关系不因几何变化而丢失。
  5. 动画改变布局（`preferred*` 推动父/兄弟）时，被推动的兄弟控件同样要在**同一帧**内更新命中。
  6. 禁止"动画期间临时禁用命中"或"动画结束再恢复命中"这种取巧；也禁止只给静止态建索引、动画态用近似矩形。
- **验收**（真实鼠标 + 数值 trace，逐条给证据）：
  a) 让一个 Button 从 x=0 动画到 x=200（300ms）：在动画进行到 ~50% 时，按**当前渲染位置**点击 → 命中并触发 OnClick；
     按**起点位置**点击 → **不**命中；
  b) 尺寸动画（`preferredWidth/Height`）进行中，点击新尺寸边缘内部 → 命中；点旧边缘外 → 不命中；
  c) `translate`/`scale` 动画进行中，命中点随视口位置移动（截图 + 命中 id trace 对照）；
  d) 拖动一个正在动画的控件：捕获不断、跟手；动画与拖动同时改属性时的合成规则在文档里写明并一致；
  e) 动画结束后的命中与静止态完全一致（同一坐标点命中 id 相同）。

## R16 — 字体多字体 + facade 管理

- `ui::FontSpec`（families 回退链、weight、style、stretch、size、features）是唯一字体描述，禁止裸 `Segoe UI`。
- `ui::FontRegistry`（App 拥有）：按 spec 缓存 `IDWriteTextFormat`，`Resolve` 线程安全、命中不分配；
  支持 `LoadFontFile/LoadFontCollection`；`cacheHits` 可观测；禁止每帧新建 TextFormat。
- 缺字形按 families + `IDWriteFontFallback` 回退；富文本 run 可各自带 `FontSpec`。
- facade：`textBlock.font = ui::FontSpec{...}`；改 `app.fonts.DefaultFont` 只对新控件生效。
- 验收：`Hello 世界 🎯` 三种字形齐、两段不同 family/weight 像素对应、自定义 ttf 可用、200 控件 20 spec 命中缓存、删字体仍回退。

## R17 — 必须补齐 shadcn 类热门控件：TreeView / SpinButton / DatePicker / ColorPicker

- 四个都要：facade + `Property` + 真实窗口验收 + 参与命中，不许只做 detail 内部件。
- 通用：状态 `Property`，动作带括号；方向键/Enter/Space/Esc/Tab 全定义；焦点环可见；禁用不可交互；
  动画 90–180ms（TreeView 展开按 R45）；命中 `HitTest/LocalPoint`（R15）；弹层走 Popup lane；tokens-only。
- TreeView：`TreeNode{text,id,hasChildren}`、Add/Remove/Clear、单选/多选/复选三态、`selectedId`；
  Row 可组合（R25）、每节点动画（R26）、复选命中 ≥20DIP、统一 ScrollBar、1 万节点虚拟化（R21）。
- SpinButton：min/max/step/value/wrap/decimals、长按 500ms 后 3×、键盘全路径、内嵌输入校验回退、边界禁用。
- DatePicker：`Property<ui::Date>`、日历弹层、min/max 置灰、键盘全路径、140–180ms、非法输入回退。
- ColorPicker：`Property<ColorF>`、SV+色相+alpha+hex、最近色 8、Tab 分区（R32）、方向键 ±1/Shift ±10。

## R18 — 严格 1:1 对齐 shadcn/ui（token / 几何 / 像素）

- 设计源：`docs/@shadcn_ui - Design System (Community).fig`；唯一规范 `docs/SHADCN_DESIGN.md`。
- token 唯一来源 `ui::ThemeTokens`（light/dark 全表）；组件禁硬编码 `#RRGGBB`；字体 Inter（回退 Segoe UI/雅黑）。
- 几何：Button h36/px16、Input h36/px12、Card p24/圆角12/1px 边框、Badge h22、Checkbox 16、
  Switch 24×44、Dialog 圆角12、Popover 圆角8 + md 阴影；圆角阶梯 4/6/8/12/full；4px 网格。
- focus-visible 才显示 ring；hover 90–120ms、弹层 140–180ms。
- 像素验收：bbox 误差 ≤1px、颜色逐字节相等、圆角 4 点 ≤1px、行高/基线 ≤1px；
  每组件 light/dark/focus 三图 + diff_px=0；例外登记 `docs/SHADCN_COVERAGE.md`。

## R19 — 主题 facade 管理、可切换、可定制

- `ui::ThemeTokens`（light/dark 全表）是唯一颜色来源，组件禁硬编码 `#RRGGBB`。
- `ui::Theme` 不可变值类型；`Theme::Light()/Dark()/HighContrast()/With(overrides)`。
- `ui::ThemeRegistry` 由 App 拥有：`Register/Find/Current`；`app.theme` 是 `Property<Theme>`；
  `app.themeMode` 支持 Light/Dark/System 并跟随 OS。
- 运行期切换在帧边界生效；纯颜色切换不得触发布局；<100ms、无半帧混色。
- 子树作用域：`container.theme = theme`；可观测 `app.theme.name`/`OnThemeChanged`。
- 验收：Light→Dark→Brand 三张截图、切换 <100ms、`rebuilds` 不增、对比度 ≥4.5:1、双配置 exit=0。

## R20 — 以 shadcn PDF 设计稿为像素基准（27 页）

- 基准 `docs/shadcn ui/pdf/...pdf`，LibreOffice Kit 144dpi → `artifacts/shadcn_ref/`；每页逻辑画布 1056×736，`ui_gallery` parity 页同构。
- 逐页验收：`page=NN bbox_delta=0 color_delta=0 radius_delta=0 text_baseline_delta=0 diff_px=0 pass=1`；
  任一页 `diff_px>0` 即整体失败。工具 `tools/shadcn_parity.py`；状态写 `docs/SHADCN_PARITY_PAGES.md`。

## R21 — 一切大列表必须虚拟滚动（O(可见)）

- 范围：TreeView/ListBox/Table/Select/Combobox/日志/命令结果/颜色字体列表等所有可能很大的列表；
  新列表一律先接虚拟化。基类 `virtual_list.hpp`；`ScrollView::Virtualize(model)`。
- 行控件复用池 = 可见 + overscan 4，只 re-bind；固定高 O(1)；变高用测高缓存 + Fenwick 前缀和；
  行控件实现 `RowView{bind/unbind}`，复用时不得重建动画 owner。
- 交互：↑↓/PageUp/Down/Home/End/Ctrl+End + `EnsureVisible`；命中只对已实现行；选择跟 row id；
  `ScrollToIndex` 150–250ms；空态/增量加载不跳 scrollY。
- 禁止：全量建控件/全量 Arrange/"渲染全部再裁剪"/变高全量重测/给 Table 开例外。
- 验收：10 万行 10s `p50≤17.5/p99≤20/drop<1%/over=0`、行控件 ≤ 可见+8；100 万行同指标；1 万变高 `p99≤25ms`、命中 >95%；记录 `virt=... pass=1`。

## R22 — 视图分割与可拖拽间隔（SplitView）

- `ui::SplitView(orientation, {PaneSpec...})`；`PaneSpec{id,size,minSize=120,maxSize,weight,collapsible}`；
  `Property<float> ratio`；`ResetToDefaults()/AdjustBy(pane,delta)`；可嵌套。
- 尺寸：固定 `size` → `minSize` → 弹性 `weight`；每栏 ≥ `minSize`；**内容 SizeHint 优先**。
- 分隔条：视觉 1px `border`，命中 8DIP；hover 2px + `ring`（90–120ms）；光标 `SizeWE/SizeNS`。
- 拖拽（R34）：`CapturePointer` + **grabOffset 绝对跟随**（误差 ≤1px），一帧一次 Arrange；
  双击复位（150–250ms）、键盘 8DIP/Shift×4/Ctrl+Home。
- 拖动帧 `layout≤0.8ms`；嵌套 3 层同样；栏内 `scrollY` 不因比例重置；条动画不重录内容。
- 验收：50%→30% `ratio=0.30±0.005`；min 夹紧；双击动画中间值 ≥3；键盘；嵌套独立；8DIP 命中；
  5s `p99≤20ms/over=0`；`split_accept.txt`；双配置 exit=0、关窗 <2s。细节见 `docs/SPLIT_VIEW.md`。

## R23 — 所有控件必须有过渡与动画（禁止瞬变）

- 动效 token（`docs/MOTION.md`）：hover 100ms、press 70ms、focus 90ms、fast 120ms、base 160ms、popover 160ms、exit 120ms、page 220ms、shimmer 1200ms；一律走 `AnimateSlot`/`transition`/`ui::animate`，禁止手写插值。
- hover/press/focus/选中/展开/弹层/错误/加载/删除态都必须有过渡（reduced-motion 例外，直接跳终值）；
  中断反向从当前进度；hover/press/focus 只改视觉不动布局；几何动画命中同帧跟随（R15）。
- 性能：单控件 ≤0.05ms/帧；同屏 100 动画控件 `over=0`。
- 每控件交 `motion_<control>.txt`：`samples≥3`、时长 token ±20%、终值精确、hover 中途移出可回落。
- 验收：≥3 中间值；100 动画 `over=0`；双配置 exit=0、关窗 <2s；`ui_gallery` 有 Motion 页。

## R24 — 所有可滚动控件统一使用 `ui::ScrollBar`（禁止自绘/自算）

- 一切可滚动控件（ScrollView/VirtualScrollView/TreeView/ListBox/Table/ComboBox/ScrollArea/日志/命令结果/
  下拉候选/颜色字体列表等）必须实现 `ScrollableContent{ContentHeight/ViewportHeight/ScrollY/SetScrollY}`
  并 `ScrollBar::Bind(content)`；外观、命中、拖动、翻页、淡入淡出、主题取色全由标准 ScrollBar 负责。
- 尺寸/颜色/外观按 R35/R38/R39/R41–R43，此处不重复数值。
- 交互：拖动捕获跟手（R34）、点轨道翻页、Shift+点击跳转、键盘 PageUp/Down/Home/End；命中区 ≥8DIP。
- 显示/预留/隐藏：R35（默认预留 10DIP）、R36（独立 Layer）、R38（闲置隐藏、150/800/200ms 淡入出）。
- **禁止**：自绘 thumb/track、自算 `viewport/content`、自管拖动；`TrackBounds/ThumbBounds/DrawThumb/scrollThumb`
  只允许出现在 `scroll_bar.hpp`（R39/R40 唯一实现）。
- 新增控件门槛：会溢出就先接 ScrollBar 再提交；提交说明写 `scrollbar=<control>` + 证据。
- 验收：每控件 `scrollbar_<control>.txt`（七项 + R35/R38 字段）`pass=1`；`tools/scrollbar_audit.py`
  `unbound=0`；`git grep thumb` 只命中 scrollbar 文件。设计与 API 见 `docs/SCROLLBAR.md`。

## R25 — TreeView 节点必须是**可组合 Row**，全部节点动画一致，复选可点

- **Row 可组合**：`TreeNode` 的显示内容不是单一文本——
  `tree.RowFactory([](const TreeNode& n) -> RowSpec)` 返回 `RowSpec{ std::vector<RowPart> parts; }`，
  `RowPart` 支持：文本（带 `FontSpec`/颜色）、图标（字体图标或位图）、Badge、复选框、自定义控件
  （`Add<Button>` 等，行内可交互）；**禁止**只画文本或把行内容写死在 `TreeView` 内部。
- **动画一致性（本次 bug）**：展开/收起**每个节点都必须有动画**；不允许"前 8 个有、后面瞬变"。
  实现要求：动画按**行高进度**驱动（`VirtualList` 的 row-height animator），
  或动画槽池**可增长**（R26：不得固定 8/64 槽），行数超过初始容量时按需扩容，绝不允许"前 N 行有动画、后面瞬变"；
  trace 里每个展开节点都要有 ≥3 个中间值。
- **复选可点（本次 bug）**：`checkable` 时复选框命中区 ≥20DIP，点击切换并阻止行选中冒泡冲突；
  三态（勾/半勾/空）正确；键盘 Space 切换；`checkedIds` 变化回调恰好一次。
- **滚动条（本次 bug）**：TreeView 必须带 `ui::ScrollBar`（R24），随内容/视口显示与淡出。
- **验收**：1000 节点随机展开 20 个（跨视口内外）全部有动画中间值；复选点击 20 次计数正确；
  Row 组合示例（图标+文本+Badge+行内按钮）可交互；滚动条可见且拖动/滚轮同步；100 万行 `over=0`。

## R26 — 动画数量不设固定上限（槽池/队列必须可增长）

- `AnimationRuntime` 旧"256 槽 + 32 持久 + 队列 16 + 活跃 250"与 TreeView 8 槽**全部作废**。
- 槽池初始 64、1.5× 增长（或 chunk 链表）+ free-list；每个动画独立 `IUIAnimationVariable`+storyboard；
  任意 N 个可同时存在，只受内存限制。
- 入队不得因容量 `Rejected`：chunked ring/MPSC 满则扩容；扩容失败才报 `OutOfMemory`（不静默）。
- 持久/短分区可保留但都可增长；`softLimit`（默认 4096）超限允许**合并/降频**（同属性轨道融合、30Hz），
  必须 `softLimited` 计数与日志，不得 `Rejected`/静默停。
- 禁止固定槽数、禁止"8 行动画"；行高动画由**行高进度**驱动，不需要每行一槽。Track 紧凑+复用，1 万动画线性。
- 验收：5000 opacity 并发全部有中间值/`rejected=0/over=0`/关窗 <2s；1 万创建取消 100 轮 `residual=0`；
  1 万同帧入队全生效；TreeView 1000 节点随机展开 20 个每个 ≥3 中间值；软预算触发仍推进。
  记录 `animation_capacity.txt`：`active=5000 rejected=0 softLimited=.. peakTrackBytes=.. over=0 pass=1`。

## R27 — 主题切换**不得破坏裁剪**（视区外不得出现内容像素）

- **事故**：gallery 连续切换主题几次后内容越出视区（卡片/文字画到 ScrollArea 视口外）。
  根因类别：主题重烘只换颜色没重算 clip；重排后旧 viewport 未下发；静态段缓存保留旧 clip；
  段 key 未包含 clip；`PushLayer` 与 clip 顺序颠倒。
- **不变量**：
  1. **裁剪是每帧真值**：绘制前所有 clip 由当前帧 `bounds/viewport/scrollY` 计算，禁止复用上帧/上主题 clip；
  2. **重烘必带 clip**：命令列表颜色重烘或几何重烘时，重建命令必须携带当前 clip；
  3. **主题切换后**：静态段缓存（`archivedSegments_`）失效或按新 clip 重录；
  4. **溢出即背景**：客户区/ScrollArea 视口之外像素必须等于背景色（容差 ≤2/255），不得有残影；
  5. `RenderCached` 的段 key **必须包含 clip**；`ScrollArea` 绘制必然 `PushAxisAlignedClip(viewport)` 且成对 Pop；
  6. 命中索引只在几何变化时失效（R15），纯颜色切换不得重建。
- **回归测试（必须自动化，不许只看一眼）**：
  1. 连续切主题 **20 次**（Light/Dark/System/Brand 循环）；
  2. 每次切完滚到 **25% / 50% / 100%** 三个位置；
  3. 每步抓图，断言：视口外 8px 环像素 == 背景（≤2/255）、内容 bbox 不越界、`over=0`、纯颜色切换 `rebuilds` 不增；
  4. 结果 `artifacts/selftest/theme_clip_regression.txt`：
     `theme_clipping toggles=20 scroll=3 outOfViewportPixels=0 over=0 pass=1`；
  5. 失败必须保留截图并标出越界区域，不许"重跑一次就过"。
- 设计与排查清单见 `docs/THEME_CLIPPING.md`。

## R28 — 列表行必须**真实布局 + 行级裁剪**（禁止手写像素偏移；禁止重叠/截断/空白池行）

- **事故**：TreeView 行内复选框压字、文本被硬裁（`b1182` 显示 `b118`）、行重叠、底部空白行。
  根因：手写 `x = 8 + level*16` 画元素、文本没减槽位宽度、池行未隐藏、无行级 clip。
- **行模型**：每行 = 水平布局容器，固定槽位：
  `[缩进 level×indent] [展开箭头 16] [复选框 16+4] [图标 16+4] [文本 flex+ellipsis] [尾部 Badge/按钮]`；
  文本宽度 = 行宽 − 缩进 − 箭头 − 复选框 − 图标 − 尾部 − padding；**必须 CharacterEllipsis/WordEllipsis**；
  行内元素垂直居中；绘制前 `PushAxisAlignedClip(row bounds)`，结束 Pop。
- **虚拟定位**：第 i 行 y = `RowTop(i) − scrollY`；只 Bind/绘制与视口相交的行；未绑定池行 `visible=false`；
  展开/收起时后续行 y 由前缀和重算，动画中行高用当前插值（R15 命中同帧）。
- **禁止**：手写偏移直接绘制、文本不设 trimming、超行 bounds 不裁剪、空白池行绘制、行高与元素不一致。
- **验收（写 `artifacts/selftest/row_layout_<control>.txt`）**：①相邻元素 bbox 不相交；②长文本省略号、`HitTest` 正常；
  ③行间不重叠、绘制不出行 bounds；④`boundRows==visibleRows` 无空白池行；⑤10 层缩进 160DIP；
  ⑥行高 28±0.5、文本/复选框(≥20DIP)/箭头/行空白命中各自正确；
  ⑦记录 `overlaps=0 clipped=0 emptyPoolRows=0 rowHeight=28 indent=16 ellipsis=1 pass=1`。
- 设计与排查清单见 `docs/ROW_LAYOUT.md`。

## R29 — 终极验收：`ui_regedit` 1:1 对标 regedit + 真实注册表

- 必须 Win32 Registry API（`RegOpenKeyEx/RegEnumKeyEx/RegEnumValue/RegQueryValueEx/RegSetValueEx/...`），
  支持 64/32 视图；**禁止 mock/JSON 快照**；大键 R21 虚拟化 + 游标增量枚举。
- 功能对拍：五根键懒加载、三列（名称/类型/数据）与格式化（DWORD/QWORD/BINARY/EXPAND_SZ/MULTI_SZ/NONE）、
  地址栏、新建项/值、F2 改名、Delete（子项确认）、双击编辑、F5 保留选中、Ctrl+F/F3、收藏夹、
  `.reg` 导入导出（UTF-16LE roundtrip）、只读模式、状态栏、多选删除。
- UI 全部用本项目控件：R21/R24/R25/R22/R19/R23/R16；行高 28、列宽可拖。
- 安全：默认只读；写入需显式开关（红色）；写前导出 `%TEMP%\fusion_regedit_backup_<ts>.reg`；
  HKLM 二次确认；测试写只允许 `HKCU\Software\FusionWindow\Regedit\Sandbox`；asInvoker 不提权。
- 验收：与 `reg.exe query /s` 0 差异（给 N/M）；`HKLM\SOFTWARE\Classes` 万级展开 `p50≤17.5/p99≤20/over=0`；
  沙箱闭环落盘、导入导出 roundtrip、只读写入不崩、关窗 <2s、双配置 exit=0；
  `regedit_parity.txt` + 截图 + 10s 录屏。细节见 `docs/REGEDIT_ACCEPTANCE.md`。

## R30 — 终极验收目标只有三个：Markdown 编辑器、空当接龙、注册表编辑器

- **U1 Markdown**：多行 `TextInput`（R5）、富文本 run（R16）、`SplitView`（R22）、`ScrollBar`（R24/R35）、IME、撤销/查找、
  1MB 虚拟化、主题；输入 p50≤8ms/max≤30ms、1MB 滚动 `over=0`、`caretVis=1`、关窗 <2s。
- **U2 FreeCell**：拖拽（CapturePointer/4DIP/多指针/取消）、布局/z、发牌/移动/翻牌动画、撤销 ≥100 步、与 Windows
  FreeCell 规则对拍；发牌 52 张 `p99≤18/drop=0/over=0`、回弹 ≤200ms、拖拽误差 ≤1px。
- **U3 regedit**：真实注册表（R29）、全控件实战、0 差异、万级展开、roundtrip。
- 其余程序（demo/gallery/canvas/lifecycle 等）是回归测试；任何控件/框架改动后三个终极目标必须重跑。见 `docs/ULTIMATE_ACCEPTANCE.md`。

## R31 — 同一进程必须支持**多个 App/窗口**（窗口类重复注册不得 abort）

- **事故**：两个 `App` 用同一 `className`，第二次 `RegisterClassExW` 返回 `ERROR_CLASS_ALREADY_EXISTS` 被当成致命错误。
- **要求**：
  1. 窗口类注册失败时，**`ERROR_CLASS_ALREADY_EXISTS` 视为成功**（同一个 `UiWindowProc`/实例，
     复用已有类）；其它错误才算失败；
  2. 同一进程内可以顺序创建/销毁多个 `App` 与多个窗口；每个 `App` 的 D3D/DComp/TSF/主题状态互相独立；
  3. 关闭一个 `App` 不得影响另一个 `App` 的窗口、动画、属性队列（R4/R9 生命周期）；
  4. 任何"进程级单例"（窗口类、动画 Runtime、主题默认、Property 队列）都必须支持多实例或按 App 分区。
- **回归（必须自动化）**：
  a) 单进程顺序创建 **3 个 App**（不同 className 与相同 className 各一组）→ 全部创建成功、都能关窗 exit=0；
  b) 两个 App 同时存在：各自动画/主题/滚动互不干扰（数值 + 截图）；
  c) 关第一个 App 后，第二个 App 继续运行 ≥3s 不崩、`over=0`；
  d) Debug 双配置 exit=0，无 CRT abort；
  e) 记录 `artifacts/selftest/multi_app.txt`：`multi_app created=3 same_class=1 concurrent=1 exit=0 pass=1`。

## R32 — 控件内部 **Tab 必须可被消费**（焦点作用域 / Focus Scope），宿主不得抢走

- **事故**：ColorPicker 内部 Tab 应在 SV→Hue→Alpha→Hex→SV 间循环，但宿主 `HandleKeyDown` 先把
  `VK_TAB` 用于"控件间焦点遍历"，组件只能在 `OnKeyDown` 里验证——实机上按 Tab 会直接跳走，
  组件内部键盘路径**不可用**。
- **要求**：
  1. `UIComponent` 增加 `virtual bool WantsTab() const { return false; }`；焦点控件 `WantsTab()==true` 时，
     **先派发给它**（`OnKeyDown`），未被消费才走宿主焦点遍历；
  2. `Shift+Tab` 反向同理；`Ctrl+Tab` 永远留给宿主（切页/切窗口）；
  3. **焦点作用域**：Dialog/Sheet/Drawer/ColorPicker 弹层等模态或复合控件设置 `FocusScope`，
     其内部 Tab 只在作用域内循环，不逃逸到作用域外；关闭作用域后焦点回到打开者；
  4. 可访问性：Tab 顺序 = 视觉顺序；禁用控件跳过；`focus-visible` 环只在键盘操作时出现；
  5. 宿主必须提供 `FocusScope` 栈（或 `BeginFocusScope/EndFocusScope`），嵌套作用域按栈生效。
- **验收（真实窗口）**：
  a) ColorPicker 聚焦后按 Tab 5 次，焦点顺序 SV→Hue→Alpha→Hex→SV，**不离开控件**；Shift+Tab 反向；
  b) Dialog 打开后 Tab 在对话框内循环（≥3 个可聚焦元素），Esc 关闭后焦点回打开它的按钮；
  c) 普通页面 Tab 仍按布局顺序遍历所有控件（无 `WantsTab` 时行为不变）；
  d) Ctrl+Tab 仍触发宿主切页；
  e) 记录 `artifacts/selftest/tab_scope.txt`：`tab_scope colorpicker=5 dialog=cycle back=1 pass=1`。

## R33 — 可拖拽/可调整的命中区**必须换系统光标**（并给 hover 视觉反馈）

- **事故**：SplitView 分隔条可以拖，但鼠标指针始终是箭头，用户不知道这里能拖；平台 `CursorKind` 里
  根本没有尺寸调整光标，`SplitView` 也无从返回。
- **要求**：
  1. `ui::CursorKind` 必须包含 `SizeWE / SizeNS / SizeNWSE / SizeNESW`，平台映射到
     `IDC_SIZEWE / IDC_SIZENS / IDC_SIZENWSE / IDC_SIZENESW`；
  2. 任何可拖拽/可调整的控件必须实现 `CursorAt(point)`：**命中调整区即返回对应光标**，
     拖拽过程中保持该光标，离开后恢复 `Arrow`；
     - 分隔条（R22）→ `SizeWE`/`SizeNS`；表头列宽（Table）→ `SizeWE`；窗口边缘 resize 由平台负责；
     - 可拖拽卡片/节点 → `Hand`（拖动中 `SizeAll` 可选）；
  3. **hover 视觉反馈**：调整区 hover 时有可见变化（分隔条 1px→2px + `ring` 色 90–120ms，
     R23 同 alpha），不能只换光标不换视觉；
  4. 命中区必须 ≥8DIP（外扩 2px），`LocalPoint` 计算（R15），缩放/DPI 下一致；
  5. 禁止"光标只在按下后变"或"只在某一小段像素上变"；进入命中区即变。
- **验收**：
  a) 左右分栏分隔条：指针移入 8DIP → `SizeWE`，移出 → `Arrow`；拖动全程 `SizeWE`；
  b) 上下分栏分隔条：`SizeNS` 同理；
  c) 表头列边界：`SizeWE`；卡片 hover：`Hand`；
  d) hover 线加粗可见（截图）且过渡 90–120ms；
  e) 记录 `artifacts/selftest/split_cursor.txt`：
     `split_cursor axis=h divider=(x,y) hit=1 cursor=SizeWE outside=Arrow dragHold=1 pass=1`。

## R34 — 拖拽必须**1:1 跟随指针**（拖哪停哪；禁止"按比例估算/丢步/回弹"）

- **事故**：SplitView 分隔条拖动不跟手——用户拖到某处松手，分隔条不在指针下，感觉"拖哪不停哪"。
  根因通常是：用"累计 delta × 比例"而不是"指针绝对位置 − 抓取偏移"；帧边界合并丢了中间位置；
  clamp 到 minSize 后没有保持抓取偏移；DPI 缩放换算错误。
- **要求**：
  1. **抓取偏移（grab offset）**：pointer down 时记录 `grabOffset = dividerCenter − pointerPos`；
     拖动中 `dividerCenter_target = pointerPos + grabOffset`（1:1，不做平滑/弹簧），
     再换算为 `ratio = (target − paneStart) / paneExtent`；
  2. **误差 ≤1px**：拖动全过程，分隔条实际中心与 `pointerPos + grabOffset` 的偏差 ≤1px（DPI 下按物理像素算）；
  3. **夹紧只在边界**：触碰 `minSize/maxSize` 时停住，但不改变 grabOffset；反向拖动应立即跟回
     （不许"先回弹一段才开始动"）；
  4. **不做比例平滑**：拖动中禁止对 ratio 做缓动/阻尼/四舍五入；松手后保持最终位置，
     不允许"松手吸附到最近整格"（除非显式开启吸附并在 UI 上标注）；
  5. **帧边界合并只允许"最新位置胜出"**：一帧内多个 move 必须用最后一个指针位置算，
     不许用累计 delta 相加（丢步来源）；
  6. **两种轴**：水平分隔条看 X、垂直看 Y；坐标统一用**客户区物理像素**，与 `LocalPoint` 一致（R15）。
- **验收（真实鼠标，必须实际拖动而非合成事件）**：
  a) 从分隔条中心按下，拖到 20 个不同位置（含左/右/中/接近 min/max），
     每个采样点 `|dividerCenter − (pointer + grabOffset)| ≤1px`；
  b) 拖到最左 minSize 后反向拖回，反向第一帧即开始跟随（无"回弹死区"）；
  c) 松手位置 = 松手时指针位置（±1px），不吸附、不跳变；
  d) 快速甩动（500px/0.2s）后松手，最终位置与最后指针位置一致（不丢步）；
  e) 嵌套 SplitView 的内层拖动同样 ≤1px；
  f) 记录 `artifacts/selftest/split_drag_precision.txt`：
     `split_drag samples=20 maxErr=.. minClamp=.. reverse=1 noSnap=1 pass=1`，并附拖动过程截图。

## R35 — 内容绘制必须给滚动条预留区域（横/竖/全版）

- 每个可滚动控件定义 `ContentRect() = Bounds − 预留带`；**绘制、clip、命中、布局、EnsureVisible 全用它**。
- 竖版 `right -= t`；横版 `bottom -= t`；双条 `right/bottom 各 -= t`（右下只扣一次，留 8×8 空白）；无条不预留。
- `t = ScrollBar::ReserveExtent()`（**8DIP，R43**），控件禁止写死；条出现/消失布局只变 8DIP。
- 默认**预留**；`overlay=true` 仅显式例外（内容额外 ≥2DIP、命中穿透、可随时关）。
- hover 只改透明度，不改宽、不改 ContentRect（不抖动）。
- 验收：内容右/下 ≤ ContentRect（像素扫边）；最后一列/行完整可见；`bounds−ContentRect` ∈ {0,8,16}；
  `scrollbar_reserve_<control>.txt`：`reserve=<c> band=8 lastColVisible=1 hoverStable=1 pass=1`。

## R36 — 滚动条提升到独立 ScrollBar Lane

- 每窗口一条 Lane（`Layer`，`z=内容+1`，Popup 之下）；条只属于该 Lane。
- 尺寸固定 8DIP（R43）：hover 只改透明度，不改宽、不触发内容重排。
- 条动画只重绘 Lane；内容层 `rebuilds`/静态段为 0（滚动本身除外）。
- 命中：预留带内先命中 Lane（`SizeWE/NS`），带外 1px 命中内容行。
- 生命周期 `scrollbar lane detach → layer release`；无条不建 Lane。
- 验收 `scrollbar_layer.txt`：`lane=1 z=content+1 hoverRebuilds=0 over=0 pass=1` + 命中 row id。

## R37 — 测试程序默认必须**可手动操作**；自动跑测试必须显式开关（`--auto` / `FUSION_TEST_AUTO=1`）

- **要求**：
  1. **默认交互模式**（不带参数）：真实可拖/可键盘调/可双击复位/可切主题，HUD 显示 `ratio`/分隔条坐标/pane 尺寸/
     光标类型/帧耗时/`over`；**不自动断言、不自动关窗、不自动拖动**。
  2. **自动模式**只在 `--auto` 或 `FUSION_TEST_AUTO=1` 时启用：跑完打印 `mode=auto ... pass=1`、exit=0；失败 exit≠0；
     必须支持 `--auto --exit-after-tests` 与 `--auto --hold`；两种模式共用同一份代码，不许另写假窗口。
  3. 所有 `ui_*_test.exe` 一律遵守（TreeView/DatePicker/ColorPicker/SpinButton/SplitView/ScrollBar…），新测试从第一天就这么写。
  4. **子系统**：测试/工具 exe 一律 `WIN32`，禁止控制台黑窗；输出走 `utils::console`/文件，`--auto` 自退、不留窗口/进程。
- **验收**：双击停留可手动拖（R34）；`--auto` 自跑 `pass=1` exit=0 且 <2s 关窗；`grep` 证明每个 `ui_*_test` 都有 `--auto`；
  记录 `artifacts/selftest/test_mode.txt`：`test_mode default=interactive autoFlag=--auto autoExit=0 pass=1`。说明见 `docs/TEST_MODE.md`。

## R38 — 滚动条必须自动隐藏 + 淡入淡出（不是常驻可见）；自绘一律返工

- 内容溢出时默认 `opacity=0`；只有 hover 宿主（含预留带）、滚轮、拖 thumb、键盘翻页、焦点进入才淡入。
- 时序：淡入 150ms（EaseOut）→ 保持 800ms → 淡出 200ms 到 0；track/thumb/hover 同一 alpha；
  `alwaysVisible` 默认 false；opacity≈0 时 bar 不参与命中（滚轮归内容）。
- 自绘清零：`combo_box`、`chip_strip`、`image_frame` 及其它可滚动控件必须改 `ScrollBar::Bind`；
  Slider/ColorPicker 色相不算滚动条但必须用 `ui::Slider`，不许自绘轨道。
- 验收：闲置 `opacity=0` 且截图无条像素；hover 150ms 淡入（≥3 中间值）；移出 800+200ms 回 0；
  淡出后点原条区域命中内容行；`scrollbar_fade_<control>.txt`
  `idleOpacity=0 fadeIn=150 fadeOut=200 hold=800 samples=.. pass=1`。

## R39 — 全库只能有一套 ScrollBar，且与 `ui_gallery` 像素一致

- 唯一实现 `ui::ScrollBar`（见 R40）；gallery 为外观基准（R41/R43）：宽 8DIP、full 圆角、track .14/.18/.22、thumb .62/.74/.84、minThumb 24、淡入 150/800/200、预留 8DIP。
- 验收 `scrollbar_single_source.txt`：`impl=scroll_bar.hpp gallery=same diff_px=0 classCount=1 pass=1`。

## R40 — 全库**只有一个滚动条文件：`include/ui/components/data/scroll_bar.hpp`**

- **要求**：
  1. `ui::ScrollBar` 的实现、`ScrollableContent`、`ReserveExtent()`、淡入淡出、命中、拖动、翻页全部在
     **`include/ui/components/data/scroll_bar.hpp`** 一个文件里；
  2. **`scrollbar_unified.hpp` 必须删除**（内容合并/改名进 `scroll_bar.hpp`），全仓不得再有该文件名；
     其它任何 `scrollbar*.hpp`/`scroll_bar_*.hpp` 也不允许存在；
  3. 所有控件/gallery/测试只 `#include "ui/components/scroll_bar.hpp"`，禁止 include 其它滚动条头；
  4. 验收：
     a) `git ls-files include/ui/components` 里滚动条文件只能出现 `data/scroll_bar.hpp`；
     b) `git grep -n "scrollbar_unified" -- include src` 返回空（文档/规则里的历史说明可保留）；
     c) `git grep -n "class ScrollBar" -- include/ui/components` 只有 1 处；
     d) `git grep -n "scroll_bar.hpp"` 覆盖所有可滚动控件 + gallery + 测试；
     e) `artifacts/selftest/scrollbar_single_file.txt`：
        `scrollbar_single_file file=scroll_bar.hpp others=0 classCount=1 includes=all pass=1`。

## R41 — 滚动条外观必须从源码复原（禁止自创深色粗条）

- **唯一基准**：`text_layout_cache.hpp` 的 `ScrollbarState` + `RenderStandardScrollbar`/`DrawRadixScrollbar`。
- 几何：`baseThickness=hoverThickness=8`、`inset=10`、`edgePadding=2`、`minThumb=24`、thumb 轴向缩进 0.5、
  圆角 `min(w,h)*0.5`；颜色：thumb=`primary`、track=`background`（facades ScrollArea 传参）。
- 透明度：track `0.14/0.18/0.22`，thumb `0.62/0.74/0.84`，均 ×visibility。
- 要求：必须调用 `RenderStandardScrollbar`；禁止 muted/mutedForeground 映射；禁止 10/12DIP 宽。
- 验收：`scrollbar_visual.txt`：`thumbWidth=8 hoverWidth=8 inset=10 edge=2 thumb=primary track=background galleryDiff=0 pass=1`
  + light/dark 裁剪对比。

## R42 — 滚动条外观只认源码函数，禁止照截图重画

- `RenderStandardScrollbar`/`DrawRadixScrollbar` 是唯一绘制实现，控件/主题/DPI 都调用它。
- 禁止自写 thumb/track、自定圆角/透明度；`scroll_bar.hpp` 内不得有第二套 thumb/track 绘制。
- 检查：`git grep -n "DrawRadixScrollbar"` 至少 1 处调用；`git grep -n "FillRoundedRectangle" scroll_bar.hpp`
  只允许出现在调用该函数之外为零。

## R43 — 滚动条必须照抄 `ScrollbarState`：宽 8、hover 8、inset 10、edgePadding 2、颜色 primary/background

- `baseThickness=hoverThickness=8`（hover 不改宽）、`inset=10`、`edgePadding=2`、`minThumbExtent=24`；
  TrackBounds：竖条 `right=viewport.right-2, left=right-8, top+10, bottom-10`；横条同理。
- 颜色：`thumb=primary`、`track=background`（原 ScrollArea 调用点）；**禁止** muted/mutedForeground。
- 预留带/命中/ContentRect 都按 **8DIP**（R35），不是 10/12。
- 验收：`scrollbar_color.txt`：`thumbWidth=8 hoverWidth=8 inset=10 edgePadding=2 thumb=primary track=background galleryDiff=0 pass=1`
  + light/dark 同点取色 ±2。

## R44 — 自动化测试必须**自驱动帧**，禁止依赖/劫持物理鼠标键盘

- **事故**：`--auto` 靠 OS 鼠标移动才出帧，还用 `ParkCursor` 挪用户鼠标（跑不完 + 劫持输入）。
- **要求**：
  1. **自驱动帧**：`--auto` 每帧结束若未完成，必须主动请求下一帧（`UiWindowLoop::Instance().RequestRedraw()`
     或等价公开 API）；**不允许**依赖 OS 鼠标/键盘消息推进状态机；
  2. **禁止劫持物理输入**：自动化里**禁止** `SetCursorPos`/`ClipCursor`/`SendInput`/`mouse_event`；
     synthetic 指针必须走内部路径（直接命中/`LocalPoint`/组件 `OnPointer*` 或显式 `ui::Post`），
     不得移动、锁定或捕获用户的真实指针；不得抢焦点；
  3. **可复现完成**：`--auto` 在无人操作、窗口未聚焦、鼠标不动的情况下必须自行跑完；
     **60s 看门狗**：超时立即记失败、关窗、`exit≠0`，禁止挂死；
  4. **退出契约**：`--auto` 完成打印 `mode=auto ... pass=1` 并 `exit=0`；失败 `exit≠0`、关窗 <2s；
  5. 若确实需要真实鼠标（R34 这类精度验收），必须显式 `--auto --real-mouse`（默认关闭），
     结束后恢复原光标位置；默认自动化一律内部注入；
  6. 新测试从第一天遵守；违反者按"测试不合格"处理。
- **验收**：
  a) 不动鼠标、不聚焦窗口跑 `--auto`：自驱完成、`exit=0`、≤60s；
  b) 全程 `GetCursorPos` 前后一致（±0px）、无 `ClipCursor` 生效；
  c) 注入失败时 `exit≠0` 且 60s 内退出；
  d) 记录 `artifacts/selftest/auto_drive.txt`：
     `auto_drive selfDriven=1 cursorMoved=0 clip=0 elapsedMs=.. exit=0 pass=1`。

## R45 — `ui_gallery` 左侧必须是分类树（WinUI Gallery 形态）

- 9 分类 + 54 叶子；分类行 chevron 只展开/折叠（右页不变），叶子行才切页。
- 选中行整行 `accent`（跨满宽、圆角 6）；未选中 hover 50%；行高 40DIP、左 padding 12；
  叶子 Badge 高 20/圆角 4/`ring` 描边；展开态与选中项持久化到 `HKCU\Software\FusionWindow\Gallery`。
- 左栏 TreeView + 统一 ScrollBar（8DIP 预留）；**左右两栏都无边框/圆角卡片/阴影/焦点环**，
  只一根 1px `border` 竖线（左右各 16DIP 留白）。
- 主题切换按钮在右页标题行右上（32×32 ghost），DropdownMenu 选 Light/Dark/System/Brand。
- 键盘 ↑↓/←→/Enter/Home/End；54 条目全可达。
- 验收 `gallery_nav.txt`：`categories=9 leaves=54 chevron=1 rowH=40 badge=3 selectedFullRow=1 categoryNoSwitch=1 leafSwitch=54/54 persist=1 scrollbar=1 pass=1`。

## R46 — 弹层按可用空间自适应方向（禁止固定向下）

- 统一 `PlacePopup(anchor, preferredSize, workArea)`：下方不够 → 上方（底边贴 anchor 顶）；
  右缘越界 → 翻左；四向都不够取空间大的一侧并限高（可用空间 − 8DIP）。
- 超出限高走内部 ScrollBar（R24/R35）；翻转立即生效，resize 后重算。
- 适用 Select/Combobox/DropdownMenu/ContextMenu/Popover/DatePicker/Command/Tooltip。
- 验收 `popup_placement.txt`：`below=1 above=1 flipX=1 maxHeight=1 resizeReclip=1 pass=1`。

## R47 — 弹层必须有柔和阴影（blur12/offsetY4/alpha .12-.20，四边不许裁）

- 只改阴影；面板白底/1px border/圆角8/内边距4 保持不动。
- 首选 `D2D1Shadow`（blur=12、offsetY=4、spread=0、alpha=0.12/0.20）；本机输出为空时可用等价高斯（σ=blur/2），但须在 `docs/POPUP_SHADOW.md` 登记参数。
- 面板外扩 16DIP 阴影区，Layer bounds 必须含它；阴影不参与命中。
- 实测：四边各取 2/6/12DIP 采 RGB；要求单调、相邻差 ≤8/255、左右差 ≤2/255、底部暗度>顶部。
- 验收 `popup_surface.txt`：`blur=12 offsetY=4 alpha=.12/.20 margin=16 clipped=0 hardEdge=0 sym=.. monotonic=1 pass=1` + 四边采样表 + 浅/深截图。

## R48 — 静止帧零重绘（红线，demo 除外）

- 非 demo 窗口：交互结束静置 2s 后，观察 3s：`drawDelta=0 presentDelta=0 rebuildsDelta=0 dirtyFrames=0`。
- 例外：正在播放的动画、TextInput 光标闪烁（仅该控件）、显式 alwaysVisible HUD、**ui_demo（进度条常驻动画）**。
- 定位：先量 drawDelta，再二分 `WantsHostFrameTick`/`IsAnimating`；禁止关动画/砍功能过验收。
- **hover 结束不许残留 tick**：hover/press/focus 槽到终值必须停；鼠标移开 1.5s 后 3s 内 `drawDelta=0`；
  `SetHostHovered`/`OnHover` 必须幂等，禁止每帧重复 reveal；`dirty redraws==0` 时一个字都不画。
- 验收 `idle_redraw.txt`：`window=3s drawDelta=0 presentDelta=0 rebuildsDelta=0 dirtyFrames=0 pass=1` + 3s 日志。
- **指针移动不算脏**：只移动鼠标、未进入任何可交互控件或 hover 状态未变化时，不许 `MarkContentChanged`/出帧。
- **外部独立核验（必做）**：静置 3s 内进程 CPU 时间增量 ≤30ms（Release）、窗口 HUD `Dirty redraws` 不变、
  无 `RequestRedraw` 调用；探针只作辅证，不许只信自报数字。

## R49 — demo 两条红线：左栏 Win32 经典面板、DWM 三键

- **事故**：改动后 `ui_demo` 左栏原生面板消失、System 三键不见。
- **不可逾越**：
  1. 左栏 Win32 经典控件面板必须可见可交互（不是 planned/占位/空卡）；
  2. `WindowFrame::System` 的 DWM 三键（最小化/最大化/关闭）必须存在、可点（R14），不许被我们的控件盖住。
- **demo 允许持续重绘**：左栏进度条本身要驱动动画，**不得**把 demo 纳入静止零重绘断言。
- 验收：`artifacts/selftest/demo_regress.txt`：
  `demo leftPanel=1 dwmButtons=1 maxRestore=1 minimize=1 close=0 pass=1` + 整窗截图。

## R50 — 非 demo 窗口必须过"静止零重绘"探针

- 除 `ui_demo`（`exempt=animation`）外，所有 `ui_*_test` / `ui_gallery` 必须支持 `--idle N`：
  静置 2s 后统计 N 秒 `framesDelta/drawDelta/presentDelta`，全 0 才 exit 0。
- `tools/idle_audit.py` 逐个跑 `--idle 3`，输出 `artifacts/selftest/idle_audit.txt`：
  `idle_audit apps=N pass=N fail=0 exempt=demo`；任何非豁免 app `drawDelta>0` 即失败。
- 禁止场景层局部清脏当修复；根因在框架/组件层（Popup lane 渲染后清账已修、
  `WantsFrameTick`/`IsAnimating` 只在真动画时真、持久 UIAnimation 必须能停、诊断 HUD 不得自请求帧）。

## R51 — System 标题栏三键的悬停过渡必须由 DWM 完整播完（禁止中途停滞）

- **事故/根因**：应用拦截/吞掉 NC 鼠标消息或用自绘覆盖三键，DWM 过渡失去驱动（录像见归档）。
- **要求**：
  1. `WindowFrame::System` 下，三键区域的 NC 鼠标消息必须**原样转发 `DefWindowProc`**（含 `WM_NCMOUSELEAVE`），
     应用不得 `return 0` 吞掉、不得 `SetCapture`、不得用自绘覆盖三键像素；
  2. 指针从 NC 三键进入客户区时，必须让 DWM 收到离开事件并把淡出播完，不得停在中值；
  3. 过渡必须**单调**（淡入只增、淡出只减），相邻帧差有界，禁止 >100ms 的平台（stall）；
  4. 应用自己的 band hover 动画与 DWM 三键动画互不覆盖：三键像素只由 DWM 画。
- **验收（逐帧，不许只看一眼）**：录屏 30fps → 逐帧取关闭键区域 RGB：
  `fadeIn` 序列单调、`fadeOut` 序列单调、`maxPlateauMs ≤ 100`、终值误差 ≤2/255；
  记录 `artifacts/selftest/caption_fade_frames.txt`：
  `caption_fade fps=30 frames=.. monotonicIn=1 monotonicOut=1 maxPlateauMs=.. endDelta=.. pass=1`
  + 中间帧拼图（`artifacts/record/sheet_*.png`）。

## R52 — 标题+菜单 band + DWM 三键 必须提供可复制模板示例（Canvas 内容）

- **行为遵守 `docs/RULES_ARCHIVE.md` 标题菜单栏全套 R35–R47**（双态 band/整宽可拖/点击语义/flyout/同 alpha/压诊断），模板只是可复制封装。
- 交付：`examples/caption_canvas_window.cpp`（单文件可复制）+ target `ui_caption_canvas` + `docs/TEMPLATE_CAPTION_CANVAS.md`。
- 模板窗口：System + extendIntoClientArea + band（标题/MenuBar，右止于三键）+ 整带可拖 + 内容区一个 Canvas（默认静态）。
- **标题与菜单必须同一行**（band 顶在客户区 y=0）；**禁止**系统 caption 行 + 自绘 band 行两行叠（曾判不合格）。
- band 左端固定 **图标(16DIP) → 标题 → 菜单**，整体贴左；图标命中 `HTSYSMENU`；窗口默认尺寸为内容的 0.75 倍（居中、不最大化）。
- 验收 `template_caption.txt`：`caption=1 menu=1 dwmButtons=1 canvas=1 staticIdle=1 close=0 pass=1`
  + 整窗截图 + 三键/菜单真实可操作（关闭 <2s）。

## R53 — 窗口 chrome 必须是 `App` 上的可选装饰器（pipe），不许另起构造参数

- **App 必须先写**：`ui::App app(config, hooks);`；标题来自 `config.title`，菜单来自 `app.menus`
  （`Property<std::vector<MenuBar::Item>>`，帧边界重建；空则只显示图标+标题）。禁止 `ChromeWindow({.title,.menus})`。
- facade 是**空 tag**，只用 pipe：`auto& form = app.Root(ui::Column{...}) | ui::ChromeWindow;`，返回 content 容器，band 在 content 上方、不继承 padding。
- `ChromeWindow` = System + 扩展帧 + DWM 三键（R14/R51）+ 真实 HICON + band 双态；`FramelessWindow` = 自绘三键（R13）+ 其余同 Chrome。
- core 只允许 `Container::WrapWith(bandSpec)`（仅 `Root(spec)` 后 children 为空时）与 `App::AddWindowProcHook/AddFrameCallback`；不改 platform/components。
- **缺省不变**：不写 `|` 时行为与现状完全一致（原生 caption、无 band、不要求 `app.menus`）；`App` 构造不得 `CreateWindow`，
  装饰器先写 frame 再 `EnsureWindow()`；禁止运行时 `ApplyChrome` 补（会双行，R52 判不合格）。
- config 最小化：`resizable/manageTextService/noRedirectionBitmap` 默认 true、960×600、className 自动、caption 高度自动；
  frame/extend/caption 由装饰器覆盖，demo config ≤5 行。
- 验收 `chrome_facade.txt`：`chrome=1 frameless=1 pipeOp=1 appFirst=1 menusViaApp=1 titleViaConfig=1 noOptionsArg=1
  dualState=1 dwmButtons=1 customButtons=1 close=0 pass=1` + 两个 demo 截图 + 默认路径回归（demo/gallery）双配置绿。

## R54 — 源码目录与文件归属（`include/` 平级，`fusion/` 只放 `ui/`）

- `include/fusion/` **只允许 `ui/`**：`ui/{api,core,components/{data,inputs,overlays,primitives,text},detail,gfx,theme}`。
- 与 `fusion` 平级：`include/platform/`、`include/gallery/`、`include/demo/`、`include/export/`、
  `include/prelude/`；`deps/utils/` 不动。
- 搜索根只有 `include/` + `deps/`；引号 include 写**以 include/ 为根的规范路径**
  （`"fusion/ui/core/host.hpp"`、`"platform/dwm.hpp"`、`"prelude/win32_prelude.hpp"`），**禁止 `../` 爬升**。
- 每份头必须 include guard（路径派生 `FUSION_<路径>_HPP`），禁 `#pragma once`；禁 `.ixx`、禁 `modules/`。
- **一个概念一个文件**：布局只有 `ui/api/layout.hpp`（ContentRoot/LayoutBase/栈布局/Container）；
  事件+拖拽只有 `ui/core/events.hpp`；弹层只有 `ui/detail/popup.hpp`（placement+shadow）；
  主题颜色映射 `ui/theme/theme_color_map.hpp`；demo 场景只有 `demo/demo_scene.hpp`（**含实现，禁 `src/demo_scene.cpp`**）。
- **`ui/core/` 禁止再新增"单类型小文件"**：新的布局取值类型必须并进现存宿主，不许再开
  `size.hpp` 之类的几十行文件。现有宿主只有两个：
  - `ui/core/align.hpp` —— `ui::Align` + `ui::Size`（尺寸**只有 `ui::Size` 一个名字**，
    取值只用类内静态常量 `ui::Size::Unset/Auto/Inherit` 或数字；**禁止** `ui::size::unset`
    这类小写别名/第二套枚举入口）；
  - `ui/core/grid_track.hpp` —— `ui::GridTrack` + `ui::GridSpan`。
  新增类型优先并入这两处；确实无处可归时并入 `ui/api/layout.hpp`，**不要再加第三个类型头**。
- 非 inline 定义写进对应 `include/export/*.cppm` 的 purview；`src/` 只允许 `demo/ gallery/ tests/` 三个目录。
- 源码/文档必须 UTF-8 无 BOM，禁止乱码：`python tools/check_encoding.py` 必须 0 命中。
- 验收 `ui_tree.txt`：`fusionOnlyUi=1 siblings=5 relativeIncludes=0 guards=N/N build=1 gallery=pass pass=1`
  + `Get-ChildItem include/fusion -Directory` 只有 `ui` + `docs/UI_TREE.md` 与实际一致 + 双配置构建绿。

## R55 — 滚动条几何不变量：只按 `TrackBounds` 画，禁止穿内容/跨满高/双条串轴

- **事故**：条穿内容、长度≈整块高；`TrackBounds` 用错 bounds / 横竖 rect 张冠李戴 / 旧 `ScrollView` 重复接管 / `Render` 绕过 `TrackBounds()`。
- **要求**：
  1. 条只允许在 `ScrollBarLane`（R36）或内容层按 `TrackBounds()` 绘制。竖条
     `right=bounds.right-2, left=right-8, top=bounds.top+10, bottom=bounds.bottom-10`；横条同参；
     **禁止**用内容区、父容器、整窗 bounds 当轨道。
  2. 固定 **8DIP** 宽（hover 不改宽）、`inset=10`、`edgePadding=2`、`minThumb=24`；双条时**右下 8×8 只扣一次**（R35/R43）。
  3. **竖条只写 `ScrollY`、横条只写 `ScrollX`**，禁止共用同一 offset；rect 轴向必须自洽（竖条 h>w，横条 w>h）。
  4. 条数 = 需求数：未溢出 `opacity=0` 且不参与命中（R38）；`ScrollView` 的历史 18 槽不得被新双条路径改写。
  5. `ScrollableContent` 接口纵向语义不变，横滚用适配器把 `ScrollY` 映射到 `scrollOffsetX`（禁改公共接口）。
- **判失败**：条穿内容、条长≈整块、条宽≠8DIP、竖/横互换、条数多/缺、压字。
- **验收**：demo/gallery 与 tag `compared-base-before-migrate` 逐区域对拍，条区域 `diffPx=0`；`scrollbar_*` 全绿；`scrollbar_horizontal.txt` 给 `barCount/barW/barLen/axis/offsetX`；关窗 <2s。只认提交后重建的 Release（R10）。

## R56 — 禁止中间件生成与二次开销（源码纯净度）

- **禁止生成源码/影子接口**：不许 `configure_file`/`file(GENERATE)`/脚本生成接口文件；**`export` 直接写在框架源码**
  （`include/fusion/**/*.cppm`）的定义上；禁止另建 `.ixx` 副本；`export { #include ... }` 只许作过渡且登记 `docs/TODO.md`。
- **只导出公开 API**：只有用户直接使用的公开类型/函数可 `export`（`ui/api` 的 App/Container/facade/Theme/FontSpec 等）；
  `detail/`、`ui/core` 内部、platform 实现、gallery/demo **一律不 export**；每个模块维护 `include/fusion/public-api.txt`，
  `export` 行必须与清单一致，不在清单内的符号不得出现 `export`（迁移期例外见 `docs/TODO.md` 登记）。
- **测试支撑例外**：`fusion.testing` 模块可 export 测试辅助（如 `ParseTestMode`/`KeyEdgeWatcher`），但必须单列
  `include/fusion/public-api.testing.txt`，且 gallery/demo/示例等产品程序不得 `import fusion.testing`。
- **禁止镜像/影子副本**：同一类型/函数只允许一处定义。
- **禁止二次解析/二次开销**：不许让编译器为同一批声明解析两遍（PCH 已否决）；不许"先生成再包含"的中间文件或运行期间接层。
- 验收 `source_purity.txt`：`ixx=0 generatedSources=0 mirrorHeaders=0 dupImpl=0 publicOnly=1 build=1 regress=1 pass=1`；
  `git ls-files '*.ixx'` 为空、`git ls-files | grep modules/` 为空、`export` 行 ⊆ `public-api.txt`、
  `git grep "file(GENERATE)"` 为空；一条命令构建仍成立。

## R57 — 真·3 模块分区（`fusion:base` / `fusion:core` / `fusion:testing`）

- `export/fusion.cppm`：`export module fusion;` + `export import :base;` + `export import :core;`；分区在 `fusion.base.cppm`（utils）与 `fusion.core.cppm`（其余），`fusion.testing` 独立模块（仅 `ui/detail/test_mode.hpp`，产品程序禁止 import）。
- **std 只走 `import std;`（+ `import std.compat;` 取 C 全局名），Win32 头只进 GMF**（`prelude/win32_prelude.hpp` 一支，`std_prelude.hpp` 已删除）；**禁止任何 std 文本包含**（见 R0）；`deps/utils` 的 aver/console/fatal_trap/property 四支都是独立模块单元（`.hpp` 文件名 + `export module`，CMake 里以 `LANGUAGE CXX` 登记进 `FILE_SET CXX_MODULES`）；源文件仍 `.hpp` + include guard，禁 `#pragma once`；消费端只需 `import fusion;`，Win32 预置由 `cmake/fusion_window.cmake` 以 `/FI` 注入。
- 验收 `three_parts.txt`：`parts=3 base=1 core=1 testing=1 guards=N/N build_s=.. tu40=ok gallery=pass over=0`。

## R58 — 外部项目接入：改 `cmake/fusion_window.cmake` / `docs/INTEGRATION.md` 必须父/平/子 × A/B 六组合实测通过并留 `artifacts/selftest/integration.txt`；顶层仍 43 exe；A 用法必须按文档额外 `include` helper（`FUSION_EXTERNAL_MODULE=ON`）。

## R60 — 一个窗口 = 1 块 swapchain（离屏渲染）+ 1 个 `IDCompositionVirtualSurface`（上屏）

- swapchain 只作渲染目标、不再 `Present/Present1`；每帧 `CopyResource`→SRV→D2D `DrawImage` 到 virtual surface 后 `Commit` 上屏。
- band 画在 caption 条内；三键不擦 alpha、不涂盖，可见且不漏后窗。禁止：swapchain 直接 Present、擦 alpha、拆两块 swapchain。
- 验收 `chrome_caption.txt`：`virtualSurface=1 presentSkipped=1 buttonsVisible=1 leakPx=0 hit=3 pass=1` + 全屏截图。

## R59 — 三键区：DWM 三键可见可点 **且** 不许透出后窗（缺一判失败）

- 三键由 DWM 画、可见、命中 `HTMINBUTTON/HTMAXBUTTON/HTCLOSE`；三键区不许透出后窗、不许整块涂盖；内容层不得覆盖该矩形。
- 验收：全屏截图 + 三键取样 = caption 底色 + 命中表 + 三形态 `diffPx=0`。

## R61 — 绘制顺序必须由 facade 的 `z` 表达

- 每个 `WidgetFacade` 暴露 `Property<int> z`（默认 0）；同层绘制与命中按 z 升序，z 相同按插入序；`layer` 优先于 `z`（R9），弹层 lane 恒在内容之上（R7）。
- 改 z 帧边界生效并请求重绘；禁止靠增删子控件调层级。
- 验收：两个重叠兄弟交换 z → 绘制与命中同时交换；`artifacts/selftest/z_order.txt`：`z_order draw=1 hit=1 sameZ=insertion pass=1`。

## R62 — `Property` 全仓只有一个实现文件：`deps/utils/property.hpp`

- **唯一文件**：`Property<T>`（值 + 订阅派发）与 `Property<T&>`（getter/setter 视图）
  **两个模板都在 `deps/utils/property.hpp`（`export module utils.property;`）里**。
- **禁止第二份**：不得再出现 `include/fusion/ui/core/property.hpp`、`ui_component.hpp` 里内联的
  `Property<T>`、`widget_cell.hpp`（已并入）、任何 `property_*.hpp`／别名头／`using` 第二定义入口。
- **命名唯一**：只有 `Property<T>` 一个名字，`ui::Property` / `fusion::ui::Property` 两个名字废弃；
  值语义写 `Property<T>`（T 非引用），视图语义写 `Property<T&>`。
- **约束用 Concept**：主模板 `template<ValueType T> class Property`，
  `concept ValueType = !std::is_reference_v<T>`；`Property<T&>` 是偏特化。**禁止 `static_assert` 做类型约束**。
- **自包含**：Property 依赖的派发原语（`LifetimeState` / `ConnectionToken` / `PropertyDispatchItem` /
  `PropertyChangeQueue` / `PropertyHost` / `Connection` / `Subscription` / `InvokeIfAlive`）与 Property 同文件；
  该文件只依赖 std，模块层次固定 `utils.property`（叶） ← `utils.console` ← `fusion:base` ← `fusion:core`，
  **禁止反向 import**。
- **单一存储**：`Property<T>` 自带 seqlock 值槽 + 宿主线程快照（`committed_`）+ 惰性订阅表
  （首个 `OnChanged` 才建 registry，内联 8 槽 + 溢出链不变）；**不再有 `WidgetCell`**。
- **读三入口**：`const T& Get()` 只给宿主线程（Debug 断言线程 id 与该属性无非宿主写者）；
  `operator T()` / `PeekCopy()` 给任意线程（seqlock 拷贝）。
- **移动**：`move ctor` 仅 detached（`aver::verify(!attached_)`）；`move-assign` 与拷贝全 `= delete`；
  facade/外壳 4 个特殊成员全 delete ⇒ attach 后地址不可能变。
- 验收：`git ls-files | grep -c 'property\.hpp'` == **1**；`class Property` 只在
  `deps/utils/property.hpp`（主模板 + `T&` 偏特化两处）；`git grep "ui::Property\|fusion::ui::Property"` 为空；
  `git grep -c WidgetCell` == 0；双配置构建绿 + `ui_hello` 用户代码零 diff。


## R63 — 验收必须"断言 + 视觉"双证据：数值全绿不等于画对了

- **双证据**：任何改动只要碰到**绘制 / 布局 / 字体 / 颜色 / 尺寸 / 内边距 / 对齐**，
  提交前必须同时给出两类证据，缺一不算过：
  1. **断言**：相关自动测试 `pass=1`（`ui_gallery` / `ui_primitives_test` / `ui_step8_test --auto` 等）
     + Release/Debug 0 error + C5337 = 0；
  2. **视觉**：**至少一张截图**，并且**亲眼看图**后写一句话说明"看到了什么"
     （截图路径 + 对照结论写进提交信息或 `docs/TODO.md`）。
- **截图工具**：`tools/probes/capture_gallery_page.ps1 -Page <N> -Out <png>`
  （Button 页 = 0；ToggleButton = 1；Kbd = 9）。**该脚本必须保持纯 ASCII**——
  Windows PowerShell 5.1 会把无 BOM 的 UTF-8 按 cp936 解码，一个中文字符就让整个脚本
  解析失败（`26043ec` / `e05b2ec` 已踩过）。
- **怀疑视觉变化时，必须做对照构建**：`git worktree add` 检出**上一个已知良好提交**单独构建，
  抓同一页做像素 diff（Pillow）；差异必须**逐块解释**（"主题图标区"可以，"看起来差不多"不可以）。
- **禁止**：
  - 用"测试全绿"代替看画面（反例见下）；
  - 用"我看过了"代替断言；
  - 为了让像素 diff 通过而放宽阈值或删断言。
- **验收清单**（照抄即用）：

  ```
  cmd //c /tmp/fw_rel.bat        # 0 error
  cmd //c /tmp/fw_dbg.bat        # 0 error
  python tools/check_encoding.py # suspect=0 lost-bytes=0 not-utf8=0
  ui_gallery / ui_primitives_test / ui_input_test / ui_overlay_test /
  ui_facade_size_test / ui_layout_v7_test / ui_step8_test --auto   # 全 pass=1 / rc=0
  powershell -File tools/probes/capture_gallery_page.ps1 -Page 0 -Out artifacts/check_p0.png
  # -> 打开这张图确认：文字居中、内边距正常、没有贴边/重叠/错位
  ```

- **反例（R63 的由来）**：`e435795` 修复的 Button 文字回归——坏版本 `a2771d2` 上
  16 项数值测试**全绿**、关窗探针 `pass=1`、`--auto` 25/25，但按钮文字实际贴左上角、
  内边距为 0（阶段 4e 迁移时丢了 4 个成员初值）。数值断言测的是行为和几何 API，
  **测不到"画出来是错的"**——所以视觉证据是独立的一票。

---

# 附录 A — 历史归档（旧版 R15–R49 全文，仅作病例参考）

> 以下为合并前逐条原文，编号与现行规则**不是同一套**（旧 R15/R16… 与现行 R15/R16… 内容不同）。
> 引用时只认现行编号；此处只保留历史细节与踩坑记录。

### 项目铁律（AGENTS.md）

本文件是 `fusion_window` 的**验收标准**，不是建议。
任何 agent 在这套代码上动手，提交前逐条自查；不满足就重做，
不接受"这次先这样"。

编号沿用既有约定（R1–R14 是更早几轮确立的，要点见文末摘要），
以下两条是本轮追加的硬性要求。

---

#### R15 — 每一帧绘制耗时不得超过 3ms，且必须实测后贴数字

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

#### R16 — 禁止任何同步写的输出流，一律 `utils::console` 异步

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

#### 既有约定摘要（R1–R14 要点）

- 中文交流；代码写 C++20 风格（`std::format` / `std::ranges` / Concepts，
  资源一律 RAII / `ComPtr`，不出现裸 `new`/`delete`）。
- **R14**：当我觉得"这是不是可以更简单"时，必须**先停下来问**，
  不许自己偷偷缩减需求或替换方案。
- 稳定性优先：改完必须跑 `artifacts/selftest/entrypoint/verify.ps1 -Mode Native`（demo 全功能自检）
  和画廊自检（`FUSION_GALLERY_SELFTEST=1`），两套全绿才算完工。`-Mode Visual` / `-Mode GalleryIme` / `-Mode Stats` / `-Mode Refactor` / `-Mode All` 是另外几个模式。
- 结论必须有实测证据（截图 / 日志 / 数字），"应该是吧"不算结论。

#### 踩坑文档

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

#### R21 — 一切断言与运行期诊断必须走 `aver::verify`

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

#### R22 — 长任务必须后台跑并轮询，禁止把调用阻塞到没有响应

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

#### R23 — 文档只允许一份，零额外拷贝；违反即视为失败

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

#### 目录约定（2026-11 重组后）

```
include/      本项目头文件：ui/ platform/ gallery/
deps/         外部来源代码：utils/（console.hpp、aver.hpp），deps 也是搜索根
src/          所有实现：src/demo.cpp、src/gallery.cpp

```
- 顶层不许再出现新的源码目录；新模块一律挂在 `include/<模块>/` 与 `src/<模块>.cpp` 下。
- 包含写法保持 `#include "ui/core/host.hpp"`——`include/` 是搜索根，不是前缀。
- `docs/` `artifacts/` `cmake/` 是文档与证据目录，不属于源码（样本与记录都放在 `artifacts/` 下）。

#### R24 — 多行输入框一律**自顶向下**排版，末尾不许预留空白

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

#### R26 — 测试脚本**禁止**改被测窗口的大小 / 位置 / 最大化状态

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

#### R27 — 多线程跨线程操作 GUI 是本项目的**基底与特点**，不许妥协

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

#### R28 — 不许反复新开子代理，一个工作流复用同一个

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

#### R29 — 对外属性一律 `Property`，**禁止** `SetXxx()` / `Xxx()` 存取器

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

#### R30 — 窗口边框/系统外观由 `ui::App` 统一支持，不许各 app 自己调 DWM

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
  只允许命中 `include/platform/dwm.hpp`（以及 `ui/api/app.hpp` 里对它的调用）；
  `demo` 与 `gallery` 都必须经 `ui::App` 建窗；两配置构建 + 画廊自检 + demo 关窗全绿。

#### R31 — Layer 模型：有 swapchain 才叫 Layer，控件可放到任意 Layer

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

#### R32 — 无头模式（离屏渲染）是 Layer 架构的正式能力，不许当成"测试补丁"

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

#### R33 — 迁移必须**像素级一致**：有一点对不上就算失败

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

##### R33 附则：允许掩码的两类区域（其余一律算失败）

1. **运行期动态内容**（诊断浮层的数字、动画/进度条当前值、caret 闪烁相位、时间戳）：
   允许掩码，但必须同时证明**几何完全一致**（bbox、圆角、背景、字体、标签文字一致），
   附未掩码的放大对比图，报告里写掩码 bbox 与像素数，且掩码区域不计入分母。
2. **窗口外壳**（DWM 圆角/边框/阴影，即 `GetWindowRect - GetClientRect` 映射出的外环）：
   允许掩码，但必须满足：
   - 掩码 = 客户区之外的区域，最多外扩 **8 物理像素**；
   - 环内像素数必须 ≤ `(窗口宽 + 窗口高) × 2 × 8`（防止把客户区裁进"外壳"）；
   - 报告里给出外壳 bbox、像素数，并**另附"仅客户区"的裁剪对比图**，其结构差异必须为 0。

**除此之外没有任何豁免**：客户区内的 1px 偏移、字体差、宽度差、圆角差，一律算失败。

##### R33 附则二：基线必须是 v1 构建，diff 必须逐区域列 bbox

- **基线不许用中间阶段的截图**（例如某次迁移后的 `step3_demo.png`）——那就把"已经丢的东西"当成标准，
  diff 当然是 0。基线只能用 **v1（`0cb699c`）构建出来的真实窗口**截图，同机、同 DPI、默认窗口尺寸。
- **diff 结论必须逐区域列出**：每个卡片、每个控件区块一个 bbox + 差异像素数 + 结论
  （例如"右卡 Layout family 区：0"、"左侧原生面板：0"）。**全局百分比不能作为结论**——
  一整块控件缺失只占 0.0015% 也能"通过"，这是实际上发生过的漏检。
- 报告里必须附**每块区域的 before/after 裁剪图**（不是一张整窗拼图），否则视为没有取证。
- 任何"这块区域本来就不该有"的判断，必须回 v1 源码/截图核对，不许用推理。

##### R28 附则：**不许以"上下文耗尽"为由换人**，先 `/compact` 压缩后继续

- 子代理报"上下文耗尽/需要重启"时，**先要求它 `/compact` 压缩上下文再继续**。
  用户的判断是准的：多数情况根本没耗尽，换人只会丢掉已建立的上下文、浪费 token、命中失效。
- 只有**真正的**失败才允许换人：进程崩溃/被终止、工具不可用、会话无法恢复。
  报"耗尽"时必须同时给出：当前 HEAD、"已经完成/未完成"清单、以及一次 `/compact` 后仍失败的证据。
- 复用一个会话的收益是复利：它记得踩过的坑、验收基线、被否过的方案。换人 = 从零重建 = 更慢更贵。
- 验收：出现"N 步换了 M 个 agent"时，必须有 `/compact` 尝试记录与真正失败的原因，否则视为违规。

#### R34 — **禁止任何"打开文件 - 安全警告"弹窗**：测试 exe 只从 `build\` 启动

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

#### R35 — **`WindowFrame::System` 下"标题栏 + 菜单栏二合一"必须成立**，禁止"菜单下沉"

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

#### R36 — 迁移必须**功能一个不落**：标题栏/菜单栏的每一条交互都要对拍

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

#### R37 — 标题+菜单整条带必须**整行可拖动**，点击菜单项仍要展开；弹层必须压过诊断浮层

##### 37.1 拖动行为（不可妥协，必须与 v1 完全一致）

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

##### 37.2 弹层必须**压过诊断浮层**（渲染顺序，不是只改 z 值）

- 事故：菜单弹层 `z=2000`、诊断浮层 `z=1000`，但**实际绘制顺序**仍是诊断后画，
  于是弹层被诊断条压住（截图可见"关于 D2D 引擎"被 `Dirty redraws …` 盖住）。
- 硬要求：宿主必须**按 z 排序绘制**，且 **Popup lane 最后画**；
  诊断浮层属于普通 overlay lane（z 固定 1000），**不许**在 popup 之后绘制。
  验收：`grep` 证明宿主绘制循环按 z 排序；截图证明同一帧里弹层文字完整可见、诊断条在弹层之下。
- 弹层还要：不被任何 lane 的裁剪矩形截断（弹层内容若超出宿主可视区，需要自己的裁剪域），
  打开时 `CapturePointer`、点外部关闭、`Esc` 关闭。

#### R38 — 子菜单必须**右侧折叠展开**弹出，hover 必须有**平滑动画**（不许瞬变）

##### 38.1 子菜单（有 children 的条目）

- 有子项的父条目必须在**右侧显示箭头指示**（v1 是 `▶`/`›`，位置：条目右内边距内，垂直居中）；
- **子菜单必须是右侧独立的弹出层（flyout），不许把子项缩进展开在父弹层里**（v1 截图就是右侧独立浮层）；
- 展开时机：**父行 hover 即展开 flyout**（同时支持点击父行 toggle、键盘 `→` 展开 / `←` 收起）；
  **父菜刚打开时 flyout 必须处于折叠态**（见 R42）；父条目点击**不触发命令**，只切换展开；
- 锚点与翻转：flyout 左上角贴父条目右侧、垂直对齐父条目顶部；若右侧空间不足则**翻转到左侧**；
  若底部溢出则向上平移，保证完整可见；
- 层级：flyout 与父弹层同一最高层（Popup lane），**在诊断浮层之上**（R37.2）；
  支持任意深度链式展开，`Esc` **逐级关闭**（先关最深层），点击外部关闭全部；
- 命中：flyout 内条目可 hover / 点击；父条目 hover 高亮保持；移到兄弟条目时旧 flyout 关闭、新 flyout 打开。

##### 38.2 hover / 展开 / 收起的动画（不许生硬瞬变）

- 所有菜单相关视觉变化都必须走 `RegisterAnimationSlot` + 帧驱动，**禁止直接改 alpha/位置后立即生效**：
  1. **条目 hover 高亮**：淡入/淡出（建议 90–120ms，`ease-out`），移出时反向淡出，**不许**瞬间跳变；
  2. **弹层出现/消失**：透明度 + 极小的位移（建议 140–180ms），关闭时反向淡出；
  3. **子菜单 flyout**：与父弹层同节奏淡入，切换时旧 flyout 淡出、新 flyout 淡入（可重叠）；
  4. **标题淡出/菜单出现**（R35 的 band 行为）：同样走动画，不许瞬时切换。
- 反向操作必须平滑：快速移入移出时动画**从当前进度反向**，不许重置到 0 再开始（会看到闪一下）。
- 动画期间**不得**改变布局（只改 alpha / 偏移），且**不得**触发静态段重录（`ids` 里不应出现 `#1/#2` 成片）。

##### 38.3 验收（全部要证据）

1. 子菜单截图：父条目右侧有箭头；hover 后**右侧独立 flyout** 出现（不是缩进）；
2. 右键边缘场景：右侧空间不足时 flyout **翻转到左侧**（截图）；
3. 动画：hover 进入/移出的 **t=0 与 t=+80ms** 两帧截图 + 像素差（证明是渐变不是瞬变）；
   弹层出现/消失同样两帧；
4. 链式深度 ≥2 层时 `Esc` **逐级关闭**（三张截图：两级展开 → Esc → 一级 → Esc → 全关）；
5. `peakMs` 与 `over=0`：动画帧不得超预算（R15）。

#### R39 — 顶级菜单**点击才展开**，hover **只做"已展开后的切换"**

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

#### R40 — 菜单项"按下-移动-抬起"的精确语义：**点击切换开关，按住移动只拖窗**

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

#### R41 — 菜单带“可拖动”与“可点击”必须共存；子菜单右侧 flyout；hover 必须淡入淡出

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

#### R42 — 子菜单（flyout）**必须默认折叠，hover 才展开**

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

#### R43 — 子菜单与 Windows 原生一致：**hover 进入展开、hover 溢出折叠**，且条目要有 hover 高亮

##### 43.1 展开/折叠只由 hover 决定（禁止点击）

- **hover 进入父行（含 `›` 箭头区）→ 展开该 flyout**；允许 0–150ms 的进入延迟，但**不得要求点击**。
- **hover 溢出（离开"父行 ∪ flyout"联合区域）→ 折叠**；允许 ≤120ms 容错（R42），但不得残留。
- **点击父行（有 children）＝ 什么都不做**：不展开、不折叠、不触发命令。
  （R42 里"点击父行 toggle"作废；`R38.1` 同句作废。）
- 展开/折叠仍可用键盘：`→` 展开、`←`/`Esc` 折叠（逐级），与 hover 行为并存。
- 移动路径容错：从父行斜向/横向移入 flyout 的途中**不得**瞬间折叠（联合矩形 + 延迟）。

##### 43.2 flyout 条目必须有 hover 高亮（选中提示）

- flyout 内每个条目 hover 时必须有**可见的选中态**：与 popup 条目**同一套**高亮背景 + 文字色
  （圆角 5、内缩 4、透明度 0.10 同款），**不许**只有文字颜色变化或完全无变化。
- 键盘选中（`↑↓`）在 flyout 内也要用同一高亮；hover 与键盘选中可同时存在，视觉取并集。
- **禁用项**：可见但不高亮、不可点、不触发命令。
- 高亮切换必须走 R38.2 的 `hoverAlpha` 淡入淡出（90–120ms 反向），不许瞬变。
- 验收（真实鼠标）：① hover 父行 → flyout 出现（**全程不点击**）；
  ② 鼠标移出联合区域 → flyout 折叠；③ 点击父行 → flyout 状态**不变**、无命令触发；
  ④ flyout 条目 hover → 该行背景像素与未 hover 行不同（给两点取色/像素差）；
  ⑤ 键盘 `↓` 在 flyout 内移动 → 高亮跟着走（截图）；⑥ 禁用项 hover 无高亮。

#### R44 — 一旦开始拖拽标题/菜单带，菜单**必须立即折叠**（拖拽优先）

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

#### R45 — 动画/插值类验收**必须用数值 trace**，不许只靠截图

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

#### R46 — 标题/菜单带：**整宽可拖**、**单次 toggle**、**背景与文字同 alpha**、**图标与标题同 alpha 整体淡入淡出**、**原有动画演示不得丢**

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

#### R47 — 指针在菜单带内，band 必须**一直显示菜单标签**（不得因弹层关闭而回显标题）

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

#### R48 — Canvas 接口必须与 `CanvasRenderingContext2D` **1:1 对齐，缺一算失败**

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

#### R49 — 构建产物**禁止弹"打开文件 - 安全警告 / 无法验证发布者"**

- 症状：Explorer 双击 `build\Release\*.exe` 弹「打开文件 - 安全警告：无法验证发布者」；
  取消则 `ShellExecute` 返回 1223，程序不启动。已核实**不是** UAC/提权 API、**不是** SmartScreen 蓝框、
  也**没有** MOTW（`dir /r`/`Get-Item -Stream *` 均为空），exe 未签名、manifest 为 asInvoker。
- 判定：该弹窗出现即本项目回归，必须处理；**禁止**安装自签根证书/信任发布者来绕过（会在桌面弹证书警告，
  已明确否决），也禁止改 `requestedExecutionLevel`。
- 仓库侧：构建后跑 `tools/strip_zone.ps1`（删除并复核 `Zone.Identifier`），自检一律用 CreateProcess 直启；
  若仍弹，报告里必须给：签名状态、`dir /r` 输出、Windows 版本、以及机器侧"基于声誉的保护"设置
  （该项需管理员，仓库不改系统设置，只能上报）。
- **禁止搬迁绕过**：不许把产物复制到工作区外/别的目录去"证明能打开"，必须在 `build` 原位解决。
- `S-1-4-770979344-997416664` 是 **DSH 沙箱对本人工作区的授权**（harness 的 diagnose-windows-sandbox-acl 技能原文：
  "DSH 的 S-1-4-* 授权与 Everyone 的 DeleteSubdirectoriesAndFiles 拒绝都是预期项"），不是未知用户/入侵；
  移除须用户确认并备份，且沙箱可能失去该工作区写权限。
- 验收：`tools/strip_zone.ps1` 打印 `remaining=0` 且退出 0；双击任一 exe 不再弹窗；`& $exe` 能起窗口、关窗 <2s。
