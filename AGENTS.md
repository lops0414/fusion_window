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

- 预算 `kFrameDrawBudgetMs = 3.0`；口径 `BeginDraw→EndDraw` 的**线程 CPU 时间**，同时报墙钟。
- 每次改绘制/控件/布局/缓存后必跑「静止 / 滚动 / 切页」，报 `firstMs/peakMs/wallPeakMs/over`。
- 标准出口（Release 2296×1390@200%）：静止 0.63–0.85ms、滚动 0.86–1.42ms、切页 1.5–1.9ms、
  自检峰值 1.70–1.93ms；Debug 为 1.5–2 倍、峰值 2.30–2.58ms。**两配置都必须 <3ms，`over=0`**。
- 首帧单列（`FirstFrameCpuMs`）不计预算，也不许拿它抵别的帧。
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
- 结构变更（Add/Remove）投递到帧边界合并；文本唯一副本在 `TextInput::text_`，见 R5。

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
- Canvas 必须与 `CanvasRenderingContext2D` **1:1**（`docs/CANVAS.md` 清单）：7 个变换方法、`globalAlpha`、
  11 种 `globalCompositeOperation`、save/restore 覆盖变换+alpha+composite+clip+样式、clip 参与变换。
  缺一个算失败，不许"先做子集"。
- 无头只是产品能力：验收必须真实窗口（自检/压测/像素/交互），无头不得当唯一证据；虚拟时钟走 `app.now`。

## R10 — 流程与协作

- 一个工作流**复用同一个子代理**；只有"原会话真失败/终止且 `send_message` 恢复不了"或"两个完全独立任务"
  才新开，且必须写明理由与起点。并发上限 2（主任务 + 独立调查）。
- 不许以"上下文耗尽"为由换人：先 `/compact`；报耗尽必须给 HEAD、完成/未完成清单、一次压缩后仍失败的证据。
- 长任务（构建/自检/压测/录屏/fresh clone）必须后台跑并轮询，单次前台不超 ~60s；结束必须收口、不留孤儿进程。
- 提交前 `git status` 只 add 自己的文件；编不过立刻 `git checkout` 回绿，不许留半成品。
- 测试 exe 只从 `build\Release` / `build\Debug` 启动；其它目录产物先复制进 `build\Release`。

## R11 — 构建产物禁止安全警告弹窗（已解决：工作区文件夹状态，重建即恢复）

- 现象：双击 `build\Release\*.exe` 弹「打开文件 - 安全警告：无法验证发布者」，取消则 `ShellExecute` 返回 1223。
- 已排除：UAC/提权 API、SmartScreen 蓝框、MOTW（`dir /r` 为空）、签名状态（NotSigned）、manifest（asInvoker）。
- **禁止**：装自签根证书/信任发布者绕过；**禁止**把产物复制到工作区外/别的目录"证明能打开"——必须在原位解决。
- `S-1-4-770979344-997416664` 是 **DSH 沙箱对本人工作区的授权**（非未知用户/入侵）；移除须用户确认+备份，
  且沙箱可能失去写权限。
- 仓库侧：构建后跑 `tools/strip_zone.ps1`（复核 `Zone.Identifier` 为 0）；自检用 CreateProcess 直启。
- **复发处理**：先在同父目录新建空文件夹放一份 exe 双击验证（能开 ⇒ 工作区文件夹状态问题）；
  备份改动后删除工作区、从远端重新克隆即恢复。排查记录见 `docs/BLOCKER_SECURITY_WARNING.md`。
- 结论（2026-11-08）：删除并从远端重新克隆后，`build` 里 exe 双击**可直接打开**；
  根因是原工作区文件夹对象携带的不可见状态，与 exe/签名/ACL/MOTW 无关。

## R12 — artifacts 只追踪 `selftest`，且 selftest 里**只允许文本/脚本**

- **追踪范围**：`artifacts/` 下只有 `artifacts/selftest/` 允许进 git；其余目录（`m1_visual`、
  `m2`、`canvas`、`frames_*`、`step8*` 等）一律 `gitignore`，证据留在磁盘、不进仓库。
  `.gitignore` 必须包含：
  ```
  /artifacts/*
  !/artifacts/selftest/
  ```
- **文件类型**：`artifacts/selftest/` 里**禁止任何图片与视频**（png/jpg/jpeg/gif/bmp/webp/ico/svg 位图、
  mp4/avi/mov/webm/mkv），只允许**文本与代码**：`.ps1 .py .md .txt .json .jsonl .log .csv .yaml .yml .gitignore`。
  截图/录屏证据放 `artifacts/<其它目录>`（已忽略）或仓库外，**不得**塞进 selftest。
- `.gitignore` 里必须显式拦掉二进制后缀（防止误 `git add -f`）：
  ```
  /artifacts/selftest/**/*.png
  /artifacts/selftest/**/*.jpg
  /artifacts/selftest/**/*.jpeg
  /artifacts/selftest/**/*.bmp
  /artifacts/selftest/**/*.gif
  /artifacts/selftest/**/*.webp
  /artifacts/selftest/**/*.mp4
  /artifacts/selftest/**/*.avi
  /artifacts/selftest/**/*.webm
  /artifacts/selftest/**/*.mkv
  ```
- 验收：`git ls-files artifacts | grep -v '^artifacts/selftest/'` 必须为空；
  `git ls-files artifacts/selftest` 里不得出现上述二进制后缀；`git status --ignored` 里能看到被忽略的证据目录。

## R13 — Frameless 标题栏必须**对齐 Win11 原生**：字体图标三键、精确颜色与过渡、App 图标 + HTSYSMENU、NCHITTEST 分区、截图不越界

`ui_frameless` 曾被判不合格，以下逐条为硬要求（实现只在 `platform/dwm.hpp` + `ui/title_bar.hpp`，
app 层不许手绘三键）：

1. **三键必须是字体图标**，不许再用 `ImageButton` 的几何符号：
   `Segoe Fluent Icons`（回退 `Segoe MDL2 Assets`）——最小化 `\uE921`、最大化 `\uE922`、
   还原 `\uE923`、关闭 `\uE8BB`；尺寸按 `GetSystemMetrics(SM_CXSIZE)`（Win11 常为 46px），
   高度 = 标题栏高，高 DPI 下清晰。
2. **颜色精确**（浅色主题）：常态背景**透明**、图标取主题前景色；最小化/最大化 hover → 背景过渡到
   `#E5E5E5`；**关闭 hover → `#C42B1C`，图标变纯白 `#FFFFFF`**；按下态关闭 `#B22A1D`、
   其它键更深灰，图标不透明度约 0.5。深色主题不得写死浅色值，按主题推导。
3. **hover/press 必须是渐变过渡**（100–150ms，从当前进度反向），禁止瞬间跳色；
   动画只改 alpha/颜色，不改布局、不触发静态段重录。
4. **左侧 App 图标**：用窗口 `HICON`（`WM_GETICON`/`GetClassLongPtr(ICON_SMALL)`）绘制，
   尺寸 `SM_CXSMICON`，左侧留系统标准边距；命中返回 **`HTSYSMENU`**（右键/单击弹系统菜单，
   双击等价关闭由系统处理），不许返回 `HTCAPTION`。
5. **NCHITTEST 分区**：App 图标 `HTSYSMENU`；三键区 `HTMINBUTTON/HTMAXBUTTON/HTCLOSE`
   （最大化按钮在最大化状态仍为 `HTMAXBUTTON`）；标题空白 `HTCAPTION`；四边四角
   `HTLEFT/HTRIGHT/HTTOP/HTBOTTOM/HTTOPLEFT/…`；全部只在 `platform/dwm.hpp` 里判。
6. **WM_NCCALCSIZE**：Frameless 下移除标准边框但**保留 DWM 阴影与缩放动画**（返回 `WVR_ALIGN*`
   或 `0` 视需要，不能把阴影裁掉）。
7. **截图不许越界**：`DwmExtendFrameIntoClientArea` 的 `MARGINS` 用 `{1,1,1,1}`；
   取窗口边界必须用 `DwmGetWindowAttribute(DWMWA_EXTENDED_FRAME_BOUNDS)`（不是 `GetWindowRect`）；
   抓图用 `PrintWindow(hwnd, hdc, PW_RENDERFULLCONTENT = 2)`；截图区域不得出现窗口外的桌面内容。
8. **标题栏高度必须用系统标准公式**（禁止写死 32/36）：`platform/dwm.hpp` 提供
   `StandardCaptionHeight(HWND)`，内部 `AdjustWindowRectExForDpi(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForWindow(hwnd))`
   后返回 `-rc.top - 2`（物理像素）；Frameless 的 caption 高度、TitleBar 高度（`height<=0` 时取
   `app.frame.captionHeightLogical`）、NCHITTEST 的 caption 带、图标/三键垂直居中、EFB 裁剪全部沿用它。
   验收必须打印 `dpi / rc.top / 物理高度 / DIP`，并证明 `caption_layout(DIP)` 与它 `delta=0`。
9. **验收**（每条给证据）：
   a) 三键 hover 前/后各一张截图 + 关闭键 hover 的像素取色 **= `#C42B1C`**、图标 **= `#FFFFFF`**；
   b) 同一交互 t=0/t+80ms 的数值或像素证明"渐变而非瞬变"（R6）；
   c) 命中探针逐点返回 `HTSYSMENU / HTMINBUTTON / HTMAXBUTTON / HTCLOSE / HTCAPTION / HTLEFT…` 表格；
   d) 图标区单击弹出系统菜单（截图），双击关闭窗口（退出码 0）；
   e) `EXTENDED_FRAME_BOUNDS` 与 `PrintWindow(2)` 抓图四周无窗口外像素（与屏幕截图比对）；
   f) 双配置构建绿、关窗 <2s。

## R14 — `WindowFrame::System` 的 DWM 三键必须**真正可点**（回归红线）

- **现象**：非 Frameless（System）窗口，标题栏右侧 DWM 绘制的 最小化/最大化/关闭 点击无反应。
  根因是命中/消息被自绘路径吃掉：NCHITTEST 对整条 band 返回 `HTCAPTION`，或
  `WM_NCLBUTTONDOWN` 把 `HTMINBUTTON/HTMAXBUTTON/HTCLOSE` 无条件路由给 TitleBar 控件
  （System 下根本没有这些控件），且没有交回 `DefWindowProc`。
- **要求**：
  1. **System 的命中由平台判定**：在扩展帧（caption 变客户区）下，`platform::dwm::HitTest`
     必须按系统度量给出三键命中——从客户区右缘往左：`HTCLOSE` / `HTMAXBUTTON` / `HTMINBUTTON`，
     按钮宽度用 `GetSystemMetricsForDpi(SM_CXSIZE, dpi)`，其余 caption 带才返回 `HTCAPTION`；
  2. **System 的三键消息必须交回系统**：`WM_NCLBUTTONDOWN`/`WM_NCLBUTTONDBLCLK` 命中三键时
     `break` → `DefWindowProc`（由系统执行 close/maximize/minimize），**禁止**走 TitleBar 控件路由、
     禁止 `SetCapture` 后什么都不做；
  3. band 拖拽与菜单命中只能作用于**三键左侧**的区域；菜单命中区（`captionContentRect`）优先走场景命中；
  4. Frameless 的三键仍走自绘控件（R13），两条路径不得互相污染。
- **实现细则（2026-11-09 回归复盘，必须照做）**：
  1. System 的 `WM_NCHITTEST` **先调 `DwmDefWindowProc`**；有答案就用它的（悬停高亮由 DWM 原生绘制）。
     只有 DWM 不回答时才用 `DWMWA_CAPTION_BUTTON_BOUNDS` 的实际矩形三等分兜底——
     **禁止**用 `SM_CXSIZE` 估算按钮区（估偏会把关闭键命中成最大化键）。
  2. `WM_NCMOUSEMOVE` / `WM_NCMOUSELEAVE` 在 System 下**必须转发 `DefWindowProc`**
     （否则系统不重绘三键悬停，表现为"悬停没有任何反应"）；Frameless 才由自绘控件处理。
  3. 菜单命中带（`captionContentRect`）的右边界必须**夹到三键左边界**；
     命中判定里三键区**永远优先**于菜单带。
  4. 这些路径只允许在 `platform/` 内实现；app 层不许再写一遍 NCHITTEST/NC 消息。
- **验收（真实鼠标，逐条给状态断言）**：
  a) `WM_NCHITTEST` 在关闭/最大化/最小化按钮上分别返回 `HTCLOSE(20)/HTMAXBUTTON(9)/HTMINBUTTON(8)`，
     按钮左侧同一高度返回 `HTCAPTION(2)`；
  b) 点最大化两次 → `IsZoomed` 由 `False→True→False`；
  c) 点最小化 → `IsIconic == True`；
  d) 点关闭 → 进程 `exit=0`，关窗 <2s；
  e) 点 band 空白仍能拖动窗口（`HTCAPTION`），点菜单项仍能展开菜单。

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

## R16 — 字体必须**多字体 + facade 管理**（禁止把 `Segoe UI` 写死在渲染路径）

- **现状缺口**：`TextStyle` 只有 `fontFamily` 字段，实际格式由各处 `CreateTextFormat` 现建；
  host 里固定 5 个格式；没有字体注册表、没有 family 回退链、没有自定义字体加载、没有 run 级字体。
- **要求**：
  1. **`ui::FontSpec`**（值类型）：`families`（**回退链**，如 `{"Segoe UI","Microsoft YaHei","Segoe UI Emoji"}`）、
     `weight`、`style`（normal/italic/oblique）、`stretch`、`size`（DIP）、可选 `features`；
     `FontSpec` 是唯一字体描述，任何控件/富文本 run 都用它，不许再传裸 `L"Segoe UI"`。
  2. **`ui::FontRegistry`（App 拥有）**：`Resolve(FontSpec) -> FontHandle`，**按 spec 缓存 `IDWriteTextFormat`**；
     `LoadFontFile(path)` / `LoadFontCollection(files)` 支持自定义 ttf/otf；`DefaultFont` 可设；
     缓存 key = 完整 spec 哈希；**禁止每帧/每次排版新建 TextFormat**（给命中的 `cacheHits` 计数）。
  3. **回退**：缺字形时按 `families` 顺序 + `IDWriteFontFallback` 回退（CJK/emoji/符号）；给"拉丁+中文+emoji 混排"用例。
  4. **run 级字体**：富文本 run 可各自带 `FontSpec`（family/weight/size/color），同一段落内混排；
     `TextBlock`/`TextInput` 的 facade 暴露 `font`（`FontSpec` 属性）与 run 级设置入口。
  5. **facade 语法糖**：`textBlock.font = ui::FontSpec{ .families={"Microsoft YaHei"}, .size=16 }`；
     全局默认走 `app.fonts.DefaultFont`，改默认后**新**控件生效，已存在控件保持原 spec（文档写清）。
  6. **性能与线程**：`Resolve` 线程安全（任意线程可调用）、命中缓存时不分配；`LoadFontFile` 只允许初始化期调用。
- **验收**（真实窗口 + 像素/trace）：
  a) 同一行 `Hello 世界 🎯` 三种字形都正确渲染（截图 + 缺字形计数 0）；
  b) 同一段落两段不同 family（Segoe UI / 微软雅黑）与不同 weight/size，各自像素区域与 `FontSpec` 对应；
  c) 自定义 ttf 加载后显示并可通过 family 名引用；
  d) 200 个控件用 20 个不同 `FontSpec`：`cacheHits` 占主导、`over=0`、排版耗时数字；
  e) 删除某个 family 的文件后回退链仍然渲染（给回退命中日志）。

## R17 — 必须补齐 shadcn 类热门控件：**TreeView / SpinButton / DatePicker / ColorPicker**

当前控件集缺这四类，属于"库不完整"，不是可选项。四个都必须是 **facade（公开 API）+ `Property`**、
**真实窗口验收**、**参与命中（R15）**，禁止只做 detail 内部件。

### 17.1 通用要求（四个控件都适用）
- 公开 facade：`ui::TreeView` / `ui::SpinButton` / `ui::DatePicker` / `ui::ColorPicker`，构造即 `Add<T>`；
  状态一律 `Property`（`expanded`/`value`/`date`/`color` 等），动作带括号（`expand()`/`stepUp()`）；
- **键盘可达**：方向键/Enter/Space/Esc/Tab 全部定义；焦点环可见；禁用态不可交互；
- **动画**：展开/收起、弹层开合走 `AnimateSlot`/`transition`（90–180ms），遵守 R7 同 alpha、不许瞬变；
- **命中**：行/按钮/滑块命中必须走 `HitTest`/`LocalPoint`（R15），滚动/动画/弹层中同样准确；
- **弹层**：DatePicker/ColorPicker 的浮层走 `Popup` lane（压诊断、点外部/Esc 关闭、Esc 逐级）；
- **DPI/主题**：所有尺寸按 DPI 缩放，颜色取主题（不写死）。

### 17.2 TreeView
- 数据：`ui::TreeNode { std::wstring text; std::wstring id; bool hasChildren; }`；
  `tree.AddNode(parentId, node)` / `tree.RemoveNode(id)` / `tree.Clear()`；
- 行为：展开/收起（动画）、单选 + 可选多选、`Property<std::wstring> selectedId`、`OnSelectionChanged`；
  可选复选框（三态：勾/半勾/空）；键盘：上下移动、左右展开收起、Enter 选择；
- 规模：**1 万节点虚拟化**（只排可见行），滚动 60Hz、`over=0`；节点增删走帧边界合并（R4）；
- 验收：展开 10 层、折叠父节点子树隐藏、键盘全路径、1 万节点滚动 `over=0`、命中随滚动正确。

### 17.3 SpinButton（Up-Down 微调）
- API：`SpinButton{ min, max, step, value, wrap, decimals }`；`Property<double> value`；
  `stepUp()/stepDown()`、`OnValueChanged`；
- 行为：上下按钮（按住**长按连续步进**，加速曲线：500ms 后 3×）、键盘 Up/Down/PageUp/PageDown/Home/End、
  直接键入数字（内嵌 `TextInput`，失焦/Enter 提交、非法输入回退旧值）、到达边界时禁用对应按钮；
- 动画：按钮 press 反馈、数值变化时文本 `transition`（80–120ms）；命中与 R15 一致；
- 验收：步进精度（0.1 步长不出浮点毛刺）、长按 2s 连续、边界 clamp/wrap、键盘全路径、非法输入回退。

### 17.4 DatePicker
- API：`DatePicker{ .mode = Date|DateTime, .min, .max, .firstDayOfWeek }`；`Property<ui::Date> date`；
  `Open()/Close()`、`OnDateChanged`；
- 行为：文本框（可键入 `YYYY-MM-DD` 并校验，非法回退）+ 日历弹层（月/年切换、今天、清除）；
  min/max 置灰；键盘：方向键选日、PageUp/Down 换月、Enter 提交、Esc 取消；
- 动画：弹层 140–180ms 淡入缩放，与 R7 一致；弹层压诊断；点外部关闭；
- 验收：跨月/跨年选择正确、min/max 置灰、键盘全路径、键入非法日期回退、弹层 Esc/点外关闭、60Hz。

### 17.5 ColorPicker
- API：`ColorPicker{ .mode = RGB|HSV|Both, .alpha }`；`Property<ColorF> color`；`OnColorChanged`；
- 行为：色块预览 + 饱和度/明度面板 + 色相滑块 + alpha 滑块 + hex 输入（`#RRGGBB`/`#AARRGGBB`，走 R16 的 `ui::rgba`）；
  最近使用色 6–8 个；键盘：Tab 切分区、方向键微调（±1，Shift ±10）；
- 动画：滑块 thumb 拖动跟手、弹层 140–180ms；命中用 `LocalPoint`；
- 验收：hex 输入解析/格式化一致（往返相等）、HSV↔RGB 转换误差 ΔE ≤1、alpha 合成正确、键盘微调、弹层关闭路径。

### 17.6 画廊与文档
- `ui_gallery` 增加 4 页（或并入现有分类），每页有可交互示例 + 状态显示；`pages` 计数随之更新；
- `docs/API_DESIGN.md` 增"控件目录"一节，列出 shadcn 对照表（已有/新增/未做）；
- 每个控件的验收输出落 `artifacts/selftest/`（文本），截图/录屏落 `artifacts/<控件>/`（gitignore）。

## R18 — 主体必须**严格 1:1 对齐 shadcn/ui 设计稿**（token / 几何 / 像素）

- **设计源**：`docs/@shadcn_ui - Design System (Community).fig`（Figma 导出包）+ 官方默认 token；
  完整 token / 几何表见 `docs/SHADCN_DESIGN.md`（**唯一规范**，组件源码不得自定数值）。
- **Token 唯一来源 `ui::ThemeTokens`**（light/dark）：
  `background #FFFFFF / #09090B`、`foreground #09090B / #FAFAFA`、`primary #18181B / #FAFAFA`、
  `primary-foreground #FAFAFA / #18181B`、`secondary|muted|accent #F4F4F5 / #27272A`、
  `muted-foreground #71717A / #A1A1AA`、`destructive #EF4444 / #7F1D1D`、`border|input #E4E4E7 / #27272A`、
  `ring #A1A1AA / #D4D4D8`；组件**禁止硬编码 `#RRGGBB`**（token 文件除外）。
- **字体**：Inter（回退 `Segoe UI` / `Microsoft YaHei`），走 R16 的 `FontRegistry`；字号阶梯
  12/14/16/18/20/24/30/36，正文 400、按钮 500、标题 600。
- **几何**（必须一致）：Button h36/px16、Input h36/px12、Card p24/圆角 12/1px 边框 + sm 阴影、
  Badge h22、Checkbox 16、Switch track 24×44、Dialog 圆角 12/遮罩 `rgba(0,0,0,.8)`、
  Popover 圆角 8 + md 阴影；圆角阶梯 4/6/8/12/full；间距 4px 网格。
- **状态/变体齐全**：Button 六变体四尺寸、Input 五态（含 focus ring 与 error）、Badge 四变体、
  Alert 四语义、Card 五槽位；**focus-visible** 才显示 ring（鼠标点击不显示）；hover 90–120ms、
  弹层 140–180ms（R7），禁止瞬变。
- **像素验收（硬口径）**：
  1. `ui_gallery` 新增 **"shadcn parity" 页**，每组件按 token 渲染在固定原点；
  2. 几何：bbox 逐边与参考裁剪图误差 **≤1px**（100% DPI；200% 按 2×）；
  3. 颜色：填充/边框/文字与 token **逐字节相等**（抗锯齿像素除外）；
  4. 圆角：4 点采样误差 ≤1px；文字行高/基线误差 ≤1px（字形栅格掩码可豁免，bbox 必须一致）；
  5. 每组件给 **light / dark / focus 三张裁剪图 + diff 像素数**，达标 = 0（文字抗锯齿掩码除外）；
  6. `grep` 组件源码无硬编码十六进制与 `Segoe UI`；
  7. 中文允许行高 +1px，但必须在 diff 报告单列。
- **落地顺序**：`ThemeTokens` → Button/Input/Card/Badge/Alert → Dialog/Popover/Dropdown/Toast →
  parity 页 + `tools/shadcn_parity.py` diff 工具 → 新控件（R17）从一开始按表实现。
- **例外**：任何偏离必须登记到 `docs/SHADCN_COVERAGE.md` 并写明理由，否则不合格。

## R19 — 主题必须**facade 管理、可切换、可定制**，且 1:1 对齐 shadcn token

- **现状**：`WidgetContext.theme` 只有 4 个色（surface/accent/outline/text），没有 theme 值类型、
  没有注册表、没有运行期切换、没有定制入口；组件里仍有写死色。
- **要求**：
  1. **`ui::ThemeTokens`**：R18 全表（background/foreground/card/popover/primary/secondary/muted/accent/
     destructive/border/input/ring + radius + spacing + typography + shadow），light/dark 两套；
     这是**唯一**颜色来源，组件禁止硬编码 `#RRGGBB`。
  2. **`ui::Theme`**（不可变值类型）：持有一组 tokens + `name`；`Theme::Light()` / `Theme::Dark()` /
     `Theme::HighContrast()` 内置；`With(Overrides)` 返回新主题（定制不改全局）；
  3. **`ui::ThemeRegistry`（App 拥有）**：`Register(name, Theme)`、`Find(name)`、`Current`；
     `app.theme` 是 `Property<Theme>`（赋值即切换）；`app.themeMode` 支持 `Light/Dark/System`，
     `System` 跟随 OS（`WM_SETTINGCHANGE`/注册表 AppsUseLightTheme）并在运行时自动切换；
  4. **运行期切换**：不重启、不重建控件；切换在**帧边界**生效（同一帧内所有控件用同一主题，禁止半帧混色）；
     只有几何类 token（radius/control height/ spacing）变化才允许重排，纯颜色切换**不得触发 layout**；
     切换耗时 <100ms、无闪烁（不许出现一帧旧底新字）；
  5. **子树作用域**：`container.theme = theme` 让子树使用独立主题（如暗色侧栏嵌在亮色窗口），
     切换只影响该子树；作用域随控件销毁自动恢复；
  6. **定制入口**：`app.theme = ui::Theme::Dark().With({ .primary = ui::rgb(0x7C3AED), .radius = 10.0f })`；
     `app.themes.Register("brand", custom); app.theme = app.themes.Find("brand")`；
  7. **可观测**：`app.theme.name`、`OnThemeChanged`（帧尾派发，R4/R16 语义一致）；
- **验收（真实窗口，逐条给证据）**：
  a) demo/gallery 运行中切 Light→Dark→自定义 brand：截图三张，所有控件（按钮/输入/卡片/菜单/弹层/滚动条）都变；
  b) 切换耗时（点击→新主题全部生效）<100ms；切换帧 `over=0`；无 layout 重排（`rebuilds` 不因纯颜色切换增加）；
  c) 对比度：正文/按钮文字对背景 ≥4.5:1，大字号 ≥3:1，脚本计算并打印；
  d) 半帧混色检测：切换当天帧抓图，不得出现"旧背景 + 新文字"或反之；
  e) 子树作用域：暗色侧栏嵌亮色窗口，切换只影响子树；
  f) `grep` 组件源码无硬编码 `#RRGGBB`（主题文件与测试除外）；
  g) 双配置 exit=0、关窗 <2s、无泄漏。

## R20 — 以 shadcn **PDF 设计稿为像素基准**，逐页 1:1（27 页清单见 `docs/SHADCN_PARITY_PAGES.md`）

- **基准源**：`docs/shadcn ui/pdf/@shadcn_ui - Design System (Community).pdf`（27 页，逻辑 1056×736）；
  `.fig` 只作风格参考（`canvas.fig` 二进制，不作像素基准）。
- **渲染**：必须用 LibreOffice Kit（`office-render` skill 的 node/cli 路径）以 144dpi 渲染参考页，
  产物放 `artifacts/shadcn_ref/`（gitignore），不许用第三方截图工具代替。
- **页面结构 1:1**：每页 = 大标题 + 一句描述 + 右上 `View docs` 按钮 + 分隔线 + 演示区；
  `ui_gallery` 的 "shadcn parity" 页按同一结构、同一逻辑画布（1056×736）逐页复刻。
- **逐页验收**（每页一行，缺一不可）：
  `page=NN component=... bbox_delta=0 color_delta=0 radius_delta=0 text_baseline_delta=0 diff_px=0 pass=1`；
  - `bbox_delta` ≤1px、颜色逐字节相等、圆角 4 点采样 ≤1px、文字基线 ≤1px（字形抗锯齿掩码可豁免）；
  - 演示区动态内容（如 Progress 60%）按固定值渲染后再比；
  - 任一页 `diff_px>0` 即整体不通过，不许"大部分过"。
- **顺序**：按 PDF 页码 1→27 推进；每完成一页（或一组）更新 `docs/SHADCN_PARITY_PAGES.md` 状态列，
  并在 `ui_gallery` parity 页显示 pass/fail 列表。
- **工具**：`tools/shadcn_parity.py`（裁剪 + diff + 输出上面的行格式）；参考图/截图/diff 图放
  `artifacts/shadcn_ref`、`artifacts/parity`（均 gitignore），文本结果放 `artifacts/selftest/`。

## R21 — 一切大列表必须**虚拟滚动**（O(可见)），禁止为全部行创建控件

- **适用范围**：TreeView、ListBox、Table、Select/Combobox、MessageScroller、日志/命令结果列表、
  颜色/字体选择列表等所有"行数可能很大"的控件；**新增列表控件一律先接虚拟化**。
- **模型**：行控件**复用池**（可见 + overscan 4）只 re-bind 数据，不新建/销毁；
  固定行高 O(1)；变高行用**测高缓存 + 前缀和（Fenwick）**，未知行先估后回填；
  区间 `first = floor(scrollY/h) − overscan`、`count = ceil(viewport/h) + 2×overscan` 并 clamp。
- **交互**：键盘 ↑↓/PageUp/Down/Home/End/Ctrl+End 且 `EnsureVisible(row)`；命中只对已实现行；
  选择状态跟 **row id** 不跟控件实例；TreeView 展开/折叠后重算区间、隐藏焦点回落父节点；
  `ScrollToIndex` 顶对齐/最小滚动，带动画 150–250ms；空态/增量加载不跳 scrollY。
- **禁止**：为全部行创建控件或布局；每帧全量 `Arrange()`；"渲染全部再裁剪"假装虚拟化；
  变高行每次滚动全量重测；只给静态列表做虚拟化而 TreeView/Table 例外。
- **性能验收（真实窗口，硬指标）**：
  1. **10 万行固定高滚动 10s**：`p50≤17.5ms / p99≤20ms / dropRate<1% / over=0`
     （60Hz 平台是 16ms 等待 + 1ms 定时器量化，实测下限 17.2–17.4ms；报表必须附 `rawP50`，
     不得用四舍五入把 17.4 报成 17.0），
     行控件数 ≤ 可见行 + 2×overscan；
  2. **100 万行**：指标同上（证明与总行数无关），内存增量 ≤ 可见行×行控件 + 常数；
  3. **1 万行变高（18–80px）**：`p99≤25ms`，测高缓存命中率 >95%；
  4. **TreeView 1 万节点展开 10 层**：展开/折叠后区间正确、无全量重排、`over=0`；
  5. **命中/选择**：滚动 500px 后点同一行命中同一 row id；Ctrl/Shift 选择后滚动回来集合不变；
  6. **键盘**：Home/End/Ctrl+End 后焦点行可见，PageDown 方向正确。
- **落点**：`include/ui/components/virtual_list.hpp`（区间 + 复用池 + 变高缓存 + EnsureVisible）作为
  TreeView/ListBox/Table/Select/MessageScroller 的共同基类；`ScrollView::Virtualize(model)`；
  行控件实现 `RowView{bind/unbind}`，复用时不得重建动画 owner。
- **记录**：每个虚拟化控件在 `artifacts/selftest/` 输出
  `virt=<control> rows=... visible=... overscan=4 p50=... p99=... drop=... over=0 rebuilds=... pass=1`。
  完整设计见 `docs/VIRTUAL_SCROLL.md`。

## R22 — 视图分割与可拖拽间隔（SplitView）是必备布局能力

- **API**：`ui::SplitView(orientation, {PaneSpec...})`；`PaneSpec{ id, size, minSize, maxSize, weight, collapsible }`；
  `Property<float> ratio`（第一栏占比，拖拽写它）；`ResetToDefaults()`、`AdjustBy(pane, delta)`、
  可选 `SaveState/RestoreState`；可嵌套。
- **尺寸**：固定 `size` → `minSize` → 弹性 `weight` 分配剩余；每栏 ≥ `minSize`；
  **内容尺寸优先**（R16 SizeHint > minSize 时自动抬高下限）。
- **分隔条**：视觉 1px `border` 线，**命中区 8 DIP**（`LocalPoint`/R15）；hover 线 2px + `ring` 色，
  90–120ms 过渡；光标 `IDC_SIZEWE`/`IDC_SIZENS`。
- **拖拽**：按下 `CapturePointer`，拖动实时写 `ratio`（**一帧一次 Arrange**，不许每像素重排），
  越界即停；双击恢复默认（或折叠/展开 150–250ms 动画）；键盘 ←→/↑↓ 调 8DIP、Shift ×4、Ctrl+Home 重置。
- **约束**：拖动帧 `layout ≤0.8ms`（Release）；嵌套 3 层同样满足；栏内滚动容器 `scrollY` 不因比例变化重置；
  分隔条动画不触发栏内容重录。
- **验收**（真实窗口）：
  1. 50%→30% 拖拽，释放后 `ratio=0.30±0.005`，宽度 ±1px；
  2. 拖到 0 停在 `minSize`，另一栏不被挤没；
  3. 双击回 50% 且动画中间值 ≥3、150–250ms；
  4. 键盘 +8/+32DIP、Ctrl+Home 复位；
  5. 嵌套 3 层互不影响；
  6. 分隔条 8DIP 命中区（线外 4px 可拖），内容区不误触；
  7. 拖动 5s：`p99≤20ms / drop<1% / over=0`；
  8. 栏内长文本（SizeHint 200px）时下限自动抬到 200；
  9. `artifacts/selftest/split_accept.txt` 一行记录，双配置 exit=0、关窗 <2s。
- 设计细节见 `docs/SPLIT_VIEW.md`；shadcn 对应组件为 `Resizable`（见 `docs/SHADCN_COVERAGE.md` P1）。

## R23 — **所有控件必须有过渡与动画**（状态变化禁止瞬变）

- **适用范围**：所有新增控件（P0/P1/P2）与原有控件补齐；动效 token / 逐控件矩阵见 `docs/MOTION.md`（唯一规范）。
- **动效 token**：`motionHover 100ms EaseOut`、`motionPress 70ms`、`motionFocus 90ms`、`motionFast 120ms`、
  `motionBase 160ms`、`motionPopover 160ms`、`motionExit 120ms`、`motionPage 220ms`、`motionShimmer 1200ms`；
  一律走 `AnimateSlot`/`transition`/`ui::animate`（UIAnimation 后端），**禁止 `std::this_thread` 或每帧手写插值**。
- **硬件要求（逐控件矩阵见文档）**：hover/press/focus/选中/展开/弹层/错误/加载/删除态**都必须有过渡**；
  唯一允许瞬时的是 `reduced-motion` 开启时（直接跳终值）。
- **中断与反向**：动画中途状态反转必须从**当前进度**反向（`AnimateSlot` 语义），不许跳回起点。
- **布局 vs 视觉**：hover/press/focus 只改视觉、不动布局；展开/收起是布局动画，必须走 R21 的行区间/高度模型。
- **命中同步**：几何动画命中同帧跟随（R15）；纯颜色动画不得重建命中索引。
- **性能**：单控件动画 ≤0.05ms/帧；同屏 100 个动画控件 `over=0`（R1）。
- **可观测**：每个新增控件必须给 `artifacts/selftest/motion_<control>.txt`：
  `motion=<control> property=opacity from=0 to=1 samples=5 span=98ms reduced=0 pass=1`。
- **验收（每控件）**：≥3 个中间值、时长 token ±20%、终值精确；hover 中途移出从当前值回落；`reduced-motion` 无中间帧；
  几何动画 50% 时点新位置命中；100 个同屏动画 `over=0`；双配置 exit=0、关窗 <2s。
- **顺序**：先 `ui::MotionTokens` + `App.reducedMotion`；新控件实现时同步接入；原 22 个控件逐项补齐并出 trace；
  `ui_gallery` 增 "Motion" 页。

## R24 — **所有可滚动控件统一使用 `ui::ScrollBar`**（禁止自绘/自算滚动条）

- **强制**：ScrollView、VirtualScrollView、TreeView、ListBox、Table、日志视图、命令面板结果等
  一切可滚动控件，**必须**用 `ui::ScrollBar` 管理滚动条；发现自绘方块/细线或自己算 thumb 的，返工。
- **绑定**：控件实现 `ScrollableContent{ContentHeight/ViewportHeight/ScrollY/SetScrollY}`，调 `ScrollBar::Bind(content)`；
  滚动条只画 thumb/track 并处理指针键盘，把归一化值写回内容；**双向同步**（滚轮/拖动/thum 三者一致）。
- **外观**：竖宽 10DIP（hover 12）、横向 10DIP；thumb 最小 24DIP；track=`muted` 30% 透明、
  thumb=`muted-foreground` 45%/hover 65%（token）；圆角 full；右下角 10×10 留空。
- **显示**：内容超出才显示；**淡入 150ms / 淡出 200ms**（R23）；滚动中保持可见 800ms。
- **交互**：拖动捕获跟手、点轨道翻页（pageStep）、Shift+点击跳转、键盘 PageUp/Down/Home/End 同步；
  命中区 ≥8DIP（`LocalPoint`，R15）；**默认必须预留条宽（R35）**，只有显式 `overlay=true` 才允许浮层覆盖。
- **验收（每个可滚动控件，写 `artifacts/selftest/scrollbar_<control>.txt`）**：
  1. 溢出可见/不溢出隐藏（淡出 200ms）；
  2. `thumb = viewport/content × track` 误差 ≤1px；拖到底=内容底；
  3. 滚轮与拖动双向同步、无抖动；点击轨道=PageDown；
  4. hover 宽 10→12、色 45%→65%（90ms）；移出恢复；
  5. TreeView/虚拟列表 100 万行拖动 `p99≤20ms`、`over=0`；
  6. 主题切换后 track/thumb 取色来自 tokens；
  7. `overlay` 下滚动条不挡行点击（命中穿透）。
- **禁止自绘（硬红线）**：任何"有滚动区域/裁剪溢出"的控件——ScrollView、VirtualScrollView、ListBox、
  Table、TreeView、MessageScroller、日志/命令结果、下拉候选、颜色/字体列表、代码编辑器预览等——
  **一律禁止自己画滚动条**：禁止自绘 thumb/track、禁止自算 `viewport/content` 比例、
  禁止自己处理 thumb 拖动与轨道点击。**必须**实现 `ScrollableContent` 并 `ScrollBar::Bind(content)`，
  由标准 `ui::ScrollBar` 统一负责外观、命中、拖动、翻页、淡入淡出、主题取色。
- **新增控件门槛**：新控件若内容会溢出，**先接 `ScrollBar` 再谈提交**；PR/提交说明必须写
  `scrollbar=<control>` 与证据文件名，否则视为未完成。
- **代码级检查（必须过）**：
  1. `git grep -n "thumb" -- include/ui/components` 只允许出现在 `scrollbar_unified.hpp`/`scroll_bar.hpp`；
  2. 控件文件里不得出现 `DrawRoundedRectangle(...thumb...)`、`SetScrollY` 自算比例、
     `IDC_SIZEWE` 自建滚动条等；
  3. 每个可滚动控件必须有 `scrollbar_<control>.txt`，且 `pass=1`。
- 设计与 API 见 `docs/SCROLLBAR.md`。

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

## R26 — 动画数量**不得有固定上限**（槽池必须可增长；禁止 8/64/250/256 这类硬上限）

- **问题**：`AnimationRuntime` 曾用"256 槽 + 32 持久/224 短动画 + 队列 16 + 活跃 250"的固定池，
  超出即 `Rejected`；TreeView 又用 8 槽固定池，导致"前 8 行有动画、后面瞬变"。**这些都是错的**。
- **要求**：
  1. **槽池可增长**：初始容量 64，按 1.5× 增长（或 chunk 链表），用 free-list 复用；
     每个动画独立 `IUIAnimationVariable` + storyboard；**任意 N 个动画都必须能同时存在**，只受内存限制；
  2. **队列可增长**：入队不得因固定容量返回 `Rejected`；用 chunked ring / MPSC growable，
     满时扩容而不是丢弃（扩容失败才报 `OutOfMemory`，不静默）；
  3. **持久/短动画分区可保留，但两区都可增长**，分区只影响淘汰优先级，不是数量上限；
  4. **软预算**：可配置 `softLimit`（默认 4096 活跃）——超过时允许**合并/降频**（例如同属性轨道融合、
     30Hz 步进），但必须计数 `softLimited` 并打日志；**不得** `Rejected` 或静默停掉；
  5. **禁止**：任何"固定槽数 + 超限拒绝/静默丢弃"的实现；禁止把"8 行动画"写进 TreeView/虚拟列表
     （行高动画应由 **行高进度**驱动，不需要每行一个槽）；
  6. **内存**：Track 用紧凑结构 + 复用；1 万动画的内存增量必须线性可测，不许每帧分配。
- **验收（真实窗口）**：
  a) 同时启动 **5000** 个 opacity 动画（5000 个控件）：全部有中间值、无 `Rejected`、`over=0`、
     关窗 <2s；内存增量线性且无泄漏；
  b) 1 万个动画创建/取消混合 100 轮：`residual=0`、无崩溃；
  c) 队列压满：1 万次 `animate()` 在同一帧入队 → 全部生效（队列扩容），无丢失；
  d) TreeView 1000 节点随机展开 20 个：**每个**都有动画中间值（不许 8 槽截断）；
  e) 软预算触发：`softLimited>0` 且动画仍在推进（降频而非停止）。
- **记录**：`artifacts/selftest/animation_capacity.txt`：
  `anim capacity active=5000 rejected=0 softLimited=.. peakTrackBytes=.. over=0 pass=1`。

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
- **验收（写 `artifacts/selftest/row_layout_<control>.txt`）**：
  1. 相邻元素 bbox 不相交（`right_i <= left_{i+1}+0.5px`），截图逐行；
  2. 长文本出 `…`、短文本完整；`HitTest` 文本区仍返回该行；
  3. 行间无像素重叠（边界扫线）；行绘制不越 row bounds；
  4. 滚动到任意位置 `boundRows == visibleRows`，无空白池行；
  5. 10 层缩进 = 160DIP，最深层文本仍 ≥40px（否则省略号）；
  6. 固定行高全为 28±0.5；命中：文本/复选框（≥20DIP）/箭头/行空白各自正确；
  7. 记录 `overlaps=0 clipped=0 emptyPoolRows=0 rowHeight=28 indent=16 ellipsis=1 pass=1`。
- 设计与排查清单见 `docs/ROW_LAYOUT.md`。

## R29 — 终极验收：`ui_regedit` 必须**功能 1:1 对标 regedit + 读取真实注册表**

- **真实性（硬要求）**：必须用 Win32 Registry API（`RegOpenKeyEx/RegEnumKeyEx/RegEnumValue/RegQueryValueEx/
  RegSetValueEx/RegCreateKeyEx/RegDeleteKeyEx/RegDeleteValue`）读取**真实注册表**；
  支持 `KEY_WOW64_64KEY/KEY_WOW64_32KEY` 视图切换；**禁止 mock 数据/内置假树/只读 JSON 快照**。
  大键按 R21 虚拟化 + `RegEnumKeyEx` 游标增量枚举。
- **功能对拍**（与系统 regedit 一致，缺一不可）：五根键懒加载树、右列表 名称/类型/数据 三列、
  类型字符串与数据格式化（DWORD/QWORD/BINARY/EXPAND_SZ/MULTI_SZ/NONE）、地址栏跳转、新建项/值、
  F2 重命名、Delete 删除（含子项确认）、双击修改（字符串/十进制+十六进制 DWORD/hex 二进制/多行 MULTI_SZ）、
  F5 刷新保留选中、Ctrl+F/F3 搜索（项名/值名/数据，范围=分支/全表，结果双击跳转）、收藏夹（持久化到
  `HKCU\Software\FusionWindow\Regedit\Favorites`）、`.reg` 导入导出（UTF-16LE，roundtrip）、
  拒绝访问错误提示、状态栏（路径/子项数/值数/32-64 位）、菜单与快捷键（F2/F5/Delete/Ctrl+C/V）、值列表多选删除。
- **UI 必须是我们自己的风格**：R21 虚拟化树/表 + R24 统一 ScrollBar + R25 可组合 Row +
  R22 SplitView 分栏（比例持久化）+ R19 主题 + R23 动效 + R16 字体；视觉遵循 R18 token，不照抄 regedit 皮肤，
  但行高 28、列宽可拖、信息密度接近。
- **安全**：默认只读，写入需显式开关（状态栏红色标识）；写前自动导出
  `%TEMP%\fusion_regedit_backup_<ts>.reg`；`HKLM` 写入二次确认；测试写操作**只允许**在
  `HKCU\Software\FusionWindow\Regedit\Sandbox`；进程 `asInvoker` 不自动提权。
- **验收（真实窗口 + 真实注册表）**：
  1. 对 `HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion` 与 `HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer`
     用 `reg.exe query /s` 导出比对：子键名集合、值名/类型/数据 **0 差异**（给 N/M 数量）；
  2. DWORD/QWORD/BINARY/MULTI_SZ 显示与 regedit 截图一致（≥5 值）；
  3. `HKLM\SOFTWARE` 搜 "Windows" 前 20 条与 regedit 集合一致，F3 循环；
  4. 展开 `HKLM\SOFTWARE\Classes`（万级子键）`p50≤17.5/p99≤20/drop<1%/over=0`；
  5. 沙箱闭环：新建项/值→改名→改数据→删除，每步 `reg.exe query` 验证真实落盘；
  6. 导出→删除→导入 roundtrip 0 差异；
  7. 只读键写入：明确错误、不崩、无 UAF；
  8. 并发 F5/展开/切换根键/边枚举边关窗：无崩溃、关窗 <2s；
  9. 双配置 exit=0、无泄漏；`artifacts/selftest/regedit_parity.txt` + 截图 + 10s 录屏。
- **控件实战验收映射（这个项目的真正目的：用 regedit 场景验收控件实际效果）**：
  | 控件 | regedit 中必须验证的实际行为 |
  | --- | --- |
  | TreeView（R17.2/R25/R28） | 五根键懒加载、展开/收起动画**每个节点都有**、10 层缩进、可组合行（图标+键名+值数 Badge）、复选/多选不适用但行选中与键盘 ↑↓←→ 必须正确、命中随滚动 |
  | Table（R21/R28） | 名称/类型/数据三列、列宽可拖、行高 28、类型与数据格式化、多选删除、行命中与列命中 |
  | SplitView（R22） | 左树/右表分栏拖拽、最小 160DIP、双击复位、比例持久化 |
  | ScrollBar（R24） | 树与表各自滚动条：thumb 公式、拖动/滚轮双向同步、150/200ms 淡入出、overlay 不挡行点击 |
  | Dialog / 输入框（R17/R18） | 编辑值对话框（字符串/DWORD 十进制+十六进制/二进制 hex/MULTI_SZ）、新建项/值、确认删除 |
  | Popover / Menu / ContextMenu | 右键菜单（新建/重命名/删除/导出）、菜单快捷键列、禁用项（只读时） |
  | Input / Button / Badge | 地址栏跳转、工具栏按钮、值类型 Badge、只读标识 |
  | Toast / 状态栏 | 保存/导入/权限错误提示、状态栏实时计数 |
  | Tab/主题（R19） | 多标签页（可选）与 Light/Dark 切换后全控件颜色/裁剪正确（R27） |
  | 虚拟化（R21） | `HKLM\SOFTWARE\Classes` 万级子键展开/滚动不卡、内存 O(可见) |
- 验收时**每一条控件行为都要有数值/截图证据**（不是"窗口能开就行"）；这就是终极验收的意义：
  **用真实注册表数据把 TreeView/Table/SplitView/ScrollBar/Dialog 等控件逼到极限**。
- 完整矩阵与落地顺序见 `docs/REGEDIT_ACCEPTANCE.md`。

## R30 — 终极验收目标**只有三个**：Markdown 编辑器、空当接龙、注册表编辑器

- 终极目标 = 三个产品级程序（`docs/ULTIMATE_ACCEPTANCE.md` 是唯一清单）：
  1. **U1 Markdown 编辑器**：`TextInput` 多行（R5）、富文本 run（R16）、`SplitView`（R22）、
     `ScrollArea`+`ScrollBar`（R24）、IME/TSF、撤销/查找、1MB 文档虚拟化（R21）、主题（R19）；
     硬指标：输入 p50≤8ms/max≤30ms、1MB 滚动 `over=0`、`caretVis=1`、exe 关窗 <2s。
  2. **U2 空当接龙 FreeCell**：拖拽（CapturePointer/4DIP/多指针/取消，第 8 步）、布局/z 顺序、
     发牌/移动/翻牌/胜利动画（R23）、撤销 ≥100 步、规则与 Windows FreeCell 逐张对拍；
     硬指标：发牌 52 张 `p99≤18/drop=0/over=0`、无效移动回弹 ≤200ms、拖拽 delta 误差 ≤1px。
  3. **U3 注册表编辑器 regedit**：**真实注册表**（Win32 API，禁 mock）、TreeView/Table/SplitView/
     ScrollBar/Dialog 实战、与 `reg.exe query /s` 对拍 **0 差异**、万级展开 `over=0`、
     沙箱闭环真实落盘、导入导出 roundtrip。
- **其余程序（demo/gallery/canvas/target range/lifecycle/step8/font/theme/hitindex 等）是回归/特性测试，
  不是终极目标**；但任何控件/框架改动后，三个终极目标必须重跑。
- **验收要求**：每个终极目标逐条对照"验证控件 / UI 特性 / 硬指标"，缺一项即不通过；
  证据落 `artifacts/selftest/` 文本 + `artifacts/<目标>/` 截图/录屏（gitignore）。
- **通过顺序**：U1 → U2 → U3（U3 依赖控件全部收口，是控件的"终极考试"）。

## R31 — 同一进程必须支持**多个 App/窗口**（窗口类重复注册不得 abort）

- **事故**：`ui_date_picker_test.exe`（Debug）启动即 abort，断言在 `App` 构造：
  `RegisterClassExW` 返回失败 → `App` 返回失败。根因是测试里先建 Calendar 的 App，再建 DatePicker 的 App，
  两个 `App` 用同一个 `className`，第二次 `RegisterClassExW` 返回 `ERROR_CLASS_ALREADY_EXISTS`，
  平台把它当成致命错误。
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

## R35 — 内容绘制必须**给滚动条预留区域**（横版/竖版/全版），禁止内容画到滚动条底下

- **事故**：控件把行/文本画到滚动条覆盖区，滚动条压住内容；或者条出现后内容不缩，最后一列/最后一行看不见。
- **要求**：
  1. 每个可滚动控件必须显式定义 `ContentRect()`：
     `ContentRect = Bounds − 滚动条预留区`，**所有绘制、clip、命中、布局、EnsureVisible 都用 ContentRect**；
  2. 预留规则按方向：
     - **竖版（只有垂直滚动条）**：`ContentRect.right -= scrollbarThickness`（10DIP，hover 也不超过 12DIP，
       预留固定 10DIP，不许因 hover 抖动布局）；
     - **横版（只有水平滚动条）**：`ContentRect.bottom -= scrollbarThickness`；
     - **全版（两个都有）**：`right -= t` **且** `bottom -= t`，右下角只扣一次（不许重复扣 20DIP）；
     - **无滚动条**：不预留；
  3. 预留宽度由 `ui::ScrollBar` 的 `ReserveExtent()` 提供（10DIP），禁止各控件写死数字；
  4. **overlay 只是显式例外**：`overlay=true` 时才允许条浮在内容上，且必须同时满足：
     内容额外留 ≥2DIP 安全边、命中区不遮行点击、可随时关闭 overlay 回预留模式；
     默认必须**预留**，不许默认 overlay；
  5. 条出现/消失时布局变化 = 恰好 10DIP（一个方向），不许内容跳动超过 1px；
  6. 嵌套滚动（横+竖）时角部落 10×10 空白，不被任一条占用。
- **验收（每个可滚动控件）**：
  a) 内容右/下边缘 ≤ `ContentRect.right/bottom`（像素扫边，越过即 FAIL）；
  b) 竖条出现后最后一列文本仍完整可见（截图 + 文本 bbox 在 ContentRect 内）；
  c) 横条出现后最后一行仍完整可见；
  d) 双条：右下角 10×10 为空，不重复扣宽；
  e) `bounds.width − ContentRect.width` 等于 0 或 10（或 20 双条），误差 ≤1px；
  f) hover 滚动条（10→12）**不改变** ContentRect（不抖动）；
  g) 记录 `artifacts/selftest/scrollbar_reserve_<control>.txt`：
     `reserve=<control> mode=vertical band=10 contentRight=.. lastColVisible=1 hoverStable=1 pass=1`。
