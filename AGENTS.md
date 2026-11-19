# 项目铁律（AGENTS.md · 合并版）

本文件是 `fusion_window` 的**验收标准**，不是建议。旧版逐条原文归档在
`docs/RULES_ARCHIVE.md`（R15–R49 全文，含所有历史细节与病例），本文件只留现行判据。
**两处冲突时以本文件为准**；本文件没写到的细节去归档里查。

编号从 **R0** 起，按主题合并：同一条规则只出现一次。

---

## R0 — 总则

- 中文交流；C++20（`std::format`/`std::ranges`/Concepts）；资源 RAII/`ComPtr`，不出现裸 `new`/`delete`。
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
  （`"fusion/ui/core/host.hpp"`、`"platform/dwm.hpp"`、`"prelude/legacy_prelude.hpp"`），**禁止 `../` 爬升**。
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
- **std/Win32 头只进 GMF**（`prelude/{win32,std}_prelude.hpp` 两支）；`<coroutine>` 只由 `:base` 在 purview 导出；源文件仍 `.hpp` + include guard，禁 `#pragma once`；消费端只需 `import fusion;`，prelude 由 `cmake/fusion_window.cmake` 以 `/FI` 注入。
- 验收 `three_parts.txt`：`parts=3 base=1 core=1 testing=1 guards=N/N build_s=.. tu40=ok gallery=pass over=0`。

## R58 — 外部项目接入：改 `cmake/fusion_window.cmake` / `docs/INTEGRATION.md` 必须父/平/子 × A/B 六组合实测通过并留 `artifacts/selftest/integration.txt`；顶层仍 39 exe；A 用法必须按文档额外 `include` helper（`FUSION_EXTERNAL_MODULE=ON`）。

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