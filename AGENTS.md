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

## R17 — 必须补齐 shadcn 类热门控件：TreeView / SpinButton / DatePicker / ColorPicker

- 四个都必须：**facade（`ui::TreeView/SpinButton/DatePicker/ColorPicker`）+ `Property` + 真实窗口验收 + 参与命中**；
  禁止只做 detail 内部件。
- **通用**：状态一律 `Property`（`expanded/value/date/color/checkedIds` 等），动作带括号（`expand()/stepUp()`）；
  键盘方向键/Enter/Space/Esc/Tab 全定义；焦点环可见；禁用不可交互；
  动画走 `AnimateSlot/transition`（90–180ms，R23）；行/按钮/滑块命中走 `HitTest/LocalPoint`（R15）；
  弹层走 Popup lane（压诊断、点外部/Esc 关、Esc 逐级）；尺寸按 DPI、颜色取 tokens（R18/R19）。
- **TreeView**：`TreeNode{text,id,hasChildren}`；`AddNode/RemoveNode/Clear`（R4 帧边界合并）；
  展开/收起动画、单选/多选、复选三态、`selectedId`、`OnSelectionChanged`；**可组合 Row（R25）**、
  **每节点都有动画（R26 不设槽上限）**、**复选命中 ≥20DIP 且不触发行选中**、**必须带统一 ScrollBar（R24/R36）**；
  1 万节点虚拟化（R21）、10 层展开、键盘全路径、命中随滚动正确。
- **SpinButton**：`min/max/step/value/wrap/decimals`、`Property<double> value`、`stepUp/stepDown`；
  长按 500ms 后 3× 加速、键盘 Up/Down/PageUp/Down/Home/End、内嵌输入（Enter/失焦提交、非法回退）、
  边界禁用；验收 0.1 步长无浮点毛刺、长按 2s、clamp/wrap、键盘、回退。
- **DatePicker**：`Property<ui::Date> date`、`Open/Close`、`OnDateChanged`；键入 `YYYY-MM-DD` 校验回退 +
  日历弹层（月/年、今天、清除）；min/max 置灰；键盘方向键/PageUp/Down/Enter/Esc；弹层 140–180ms；
  验收跨月/跨年、min/max、键盘、非法回退、Esc/点外关闭、60Hz。
- **ColorPicker**：`Property<ColorF> color`；SV 面板 + 色相 + alpha + hex（`#RRGGBB`/`#AARRGGBB`，R16 `rgba`）+
  最近色 8；键盘 Tab 分区（R32 焦点作用域）/方向键 ±1、Shift ±10；验收 hex 往返、HSV↔RGB ΔE≤1、alpha、
  键盘、弹层关闭。
- **画廊/文档**：4 页可交互示例 + `pages` 更新；`docs/API_DESIGN.md` 控件目录；证据落
  `artifacts/selftest/` 与 `artifacts/<控件>/`。细节见 `docs/` 对应控件文档与 `docs/SHADCN_COVERAGE.md`。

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

## R21 — 一切大列表必须虚拟滚动（O(可见)），禁止为全部行创建控件

- **范围**：TreeView/ListBox/Table/Select/Combobox/MessageScroller/日志/命令结果/颜色字体列表等所有可能很大的列表；
  新列表控件一律先接虚拟化。基类 `include/ui/components/virtual_list.hpp`；`ScrollView::Virtualize(model)`。
- **模型**：行控件复用池（可见 + overscan 4）只 re-bind；固定高 O(1)；变高用测高缓存 + Fenwick 前缀和；
  区间 `first=floor(scrollY/h)−overscan`、`count=ceil(viewport/h)+2×overscan` 后 clamp；
  行控件实现 `RowView{bind/unbind}`，复用时不得重建动画 owner。
- **交互**：↑↓/PageUp/Down/Home/End/Ctrl+End + `EnsureVisible`；命中只对已实现行；选择跟 row id；
  TreeView 展开/折叠重算区间、隐藏焦点回落父节点；`ScrollToIndex` 150–250ms；空态/增量加载不跳 scrollY。
- **禁止**：全量建控件/全量 Arrange/"渲染全部再裁剪"冒充虚拟化/变高全量重测/给 Table 开例外。
- **验收（真实窗口）**：10 万行滚动 10s `p50≤17.5/p99≤20/drop<1%/over=0`，行控件 ≤ 可见+8；
  100 万行同指标、内存增量 ≤ 可见行×行控件+常数；1 万变高 `p99≤25ms`、测高命中 >95%；
  TreeView 1 万节点 10 层；滚动 500px 后同 row id 命中；Ctrl/Shift 选择滚回不变；Home/End/Ctrl+End 焦点可见。
- **记录**：`virt=<control> rows=... visible=... overscan=4 p50=... p99=... drop=... over=0 rebuilds=... pass=1`。
  完整设计见 `docs/VIRTUAL_SCROLL.md`。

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

## R24 — 所有可滚动控件统一使用 `ui::ScrollBar`（禁止自绘/自算）

- 一切可滚动控件（ScrollView/VirtualScrollView/TreeView/ListBox/Table/ComboBox/ScrollArea/日志/命令结果/
  下拉候选/颜色字体列表等）必须实现 `ScrollableContent{ContentHeight/ViewportHeight/ScrollY/SetScrollY}`
  并 `ScrollBar::Bind(content)`；外观、命中、拖动、翻页、淡入淡出、主题取色全由标准 ScrollBar 负责。
- 尺寸：竖/横宽 10DIP（hover 视觉 12，不改布局）；thumb 最小 24DIP；track `muted` 30%、
  thumb `muted-foreground` 45%/hover 65%；圆角 full；右下角双条留 10×10。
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
- **验收（写 `artifacts/selftest/row_layout_<control>.txt`）**：
  1. 相邻元素 bbox 不相交（`right_i <= left_{i+1}+0.5px`），截图逐行；
  2. 长文本出 `…`、短文本完整；`HitTest` 文本区仍返回该行；
  3. 行间无像素重叠（边界扫线）；行绘制不越 row bounds；
  4. 滚动到任意位置 `boundRows == visibleRows`，无空白池行；
  5. 10 层缩进 = 160DIP，最深层文本仍 ≥40px（否则省略号）；
  6. 固定行高全为 28±0.5；命中：文本/复选框（≥20DIP）/箭头/行空白各自正确；
  7. 记录 `overlaps=0 clipped=0 emptyPoolRows=0 rowHeight=28 indent=16 ellipsis=1 pass=1`。
- 设计与排查清单见 `docs/ROW_LAYOUT.md`。

## R29 — 终极验收：`ui_regedit` 功能 1:1 对标 regedit + 读取真实注册表

- **必须真实**：Win32 Registry API（`RegOpenKeyEx/RegEnumKeyEx/RegEnumValue/RegQueryValueEx/RegSetValueEx/
  RegCreateKeyEx/RegDeleteKeyEx/RegDeleteValue`），支持 64/32 位视图；**禁止 mock/假树/JSON 快照**；
  大键按 R21 虚拟化 + 游标增量枚举。
- **功能对拍**：五根键懒加载、名称/类型/数据三列与格式化（DWORD/QWORD/BINARY/EXPAND_SZ/MULTI_SZ/NONE）、
  地址栏、新建项/值、F2 改名、Delete（子项确认）、双击编辑（字符串/DWORD 10/16 进制/hex/MULTI_SZ）、
  F5 保留选中、Ctrl+F/F3 搜索、收藏夹、`.reg` 导入导出（UTF-16LE roundtrip）、只读模式、状态栏、多选删除。
- **UI 用我们自己的**：R21 虚拟化 + R24 统一 ScrollBar（含 R35 预留区）+ R25 可组合 Row + R22 SplitView +
  R19 主题 + R23 动效 + R16 字体；行高 28、列宽可拖。
- **安全**：默认只读；写入需显式开关（红色标识）；写前导出 `%TEMP%\fusion_regedit_backup_<ts>.reg`；
  HKLM 二次确认；测试写只允许 `HKCU\Software\FusionWindow\Regedit\Sandbox`；asInvoker 不提权。
- **验收**：与 `reg.exe query /s` 对拍 0 差异（给 N/M）；`HKLM\SOFTWARE\Classes` 万级展开
  `p50≤17.5/p99≤20/over=0`；沙箱闭环真实落盘；导入导出 roundtrip；只读写入报错不崩；并发关窗 <2s；
  双配置 exit=0；`artifacts/selftest/regedit_parity.txt` + 截图 + 10s 录屏。
- 控件实战映射与逐项清单见 `docs/REGEDIT_ACCEPTANCE.md`。

## R30 — 终极验收目标只有三个：Markdown 编辑器、空当接龙、注册表编辑器

- **U1 Markdown**：`TextInput` 多行（R5）、富文本 run（R16）、`SplitView`（R22）、`ScrollArea`+`ScrollBar`
  （R24/R35）、IME、撤销/查找、1MB 文档虚拟化、主题；指标：输入 p50≤8ms/max≤30ms、1MB 滚动 `over=0`、
  `caretVis=1`、关窗 <2s。
- **U2 FreeCell**：拖拽（CapturePointer/4DIP/多指针/取消）、布局/z、发牌/移动/翻牌动画、撤销 ≥100 步、
  规则与 Windows FreeCell 对拍；指标：发牌 52 张 `p99≤18/drop=0/over=0`、回弹 ≤200ms、拖拽误差 ≤1px。
- **U3 regedit**：真实注册表（R29）、全控件实战、0 差异、万级展开、roundtrip。
- 其余程序（demo/gallery/canvas/target range/lifecycle/step8/font/theme/hitindex）是回归测试，不是终极目标；
  任何控件/框架改动后三个终极目标必须重跑。逐项清单见 `docs/ULTIMATE_ACCEPTANCE.md`。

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

## R36 — 滚动条尺寸固定，并**提升到独立 Layer**（不参与内容裁剪/重录）

- **背景**：ScrollBar 尺寸是固定的（R24：10DIP，hover 视觉 12DIP 不改变布局）。若和内容画在同一层，
  条的 hover 动画、thumb 拖动会污染内容的静态段/命令列表缓重录（R1/R27），还要为它反复算裁剪。
- **要求**：
  1. **独立 Layer**：每个窗口（或每个滚动宿主）有一个 **ScrollBar Lane**——独立的 `Layer`（R9：
     swapchain/DComp visual，`z` 在内容之上、Popup 之下）；所有滚动条控件属于该 Lane，**不画在内容层**；
  2. **尺寸固定**：`ScrollBar` 预留带恒为 10DIP（`ReserveExtent()`），hover 视觉 12DIP 只在自己的 Lane 内
     向外扩，**绝不触发内容层布局/重折行**（R35 的 `ContentRect` 仍是 `-10DIP`）；
  3. **互不重录**：条的 hover/press/thumb 动画只重绘 ScrollBar Lane；内容层的 `rebuilds`/命令列表缓存
     必须为 **0**（滚动本身引起的内容变化除外）；
  4. **命中优先**：指针落在预留带内 → 先命中 ScrollBar Lane（`SizeWE/SizeNS` 光标按 R33），
     不落到内容；不在带内 → 内容层命中（R15 同步）；
  5. **生命周期**：宿主销毁 → 先摘 bar 的 visual → 释放 Lane → 再销毁内容控件（日志
     `scrollbar lane detach` → `layer release`）；宿主不可见时 bar Lane 也不 Present；
  6. **层级顺序**：内容层 < ScrollBar Lane < Popup Lane < 诊断浮层（与 R7 弹层顺序一致）；
  7. **无条不建 Lane**：内容不溢出、无任何滚动条时不创建空 Lane（不浪费 visual/swapchain）。
- **验收（每个可滚动控件 / 每窗口）**：
  a) 同一窗口存在滚动条时 Layer 列表出现 `scrollbar` Lane，`z=内容+1`，日志有 `scrollbar lane`；
  b) 条 hover 5s：`contentRebuilds=0`、`contentStaticSegments` 数量不变、`over=0`；
  c) 拖动 thumb 5s：内容层只按滚动位置重绘（`rebuilds` 仅由 scrollY 变化产生），bar Lane 独立计时；
  d) 预留带点击命中 bar（`cursor=SizeWE/NS`），带外 1px 命中内容行（row id 正确）；
  e) 双条（横+竖）同 Lane，右下 10×10 空白；hover 时 12DIP 外扩只在 Lane 内，不遮内容文字；
  f) 窗口关闭顺序日志完整、exit=0、关窗 <2s；
  g) 记录 `artifacts/selftest/scrollbar_layer.txt`：
     `scrollbar_layer lane=1 z=content+1 hoverRebuilds=0 thumbDragRebuilds=.. over=0 pass=1`。
- 设计与实现要点见 `docs/SCROLLBAR_LAYER.md`。

## R37 — 测试程序默认必须**可手动操作**；自动跑测试必须显式开关（`--auto` / `FUSION_TEST_AUTO=1`）

- **事故**：`ui_split_view_test.exe` 双击/启动后自动跑断言、窗口一闪而过或自己乱动，用户无法手动拖分隔条验证。
- **要求**：
  1. **默认交互模式**：不带参数启动 = 可手动测试的演示窗口：
     - 真实可拖（R34）、可键盘调（R22）、可双击复位、可切主题；
     - HUD 实时显示关键状态（`ratio`、分隔条坐标、pane 尺寸、光标类型、帧耗时、`over`）；
     - 有"重置/切换主题/嵌套示例/退出"按钮或快捷键；
     - **不自动执行断言、不自动关窗、不自动拖动**；
  2. **自动模式**：仅当传入 `--auto`（或环境变量 `FUSION_TEST_AUTO=1`）时运行断言脚本，
     跑完打印结果并以 exit code 返回（0 通过 / 非 0 失败），**自动模式不得成为默认**；
  3. 两种模式共用同一份代码与控件，自动模式不得"另写一套假窗口"；自动模式也要真实窗口（R6），
     可以注入真实鼠标/键盘，但必须在窗口创建后由显式开关触发；
  4. 自动模式的证据文本必须写明 `mode=auto`，交互模式不得写 `pass=1` 之类的假结论；
  5. 所有 `ui_*_test.exe` 一律遵守（TreeView/DatePicker/ColorPicker/SpinButton/SplitView/ScrollBar…），
     新测试程序从第一天就这么写；
  6. 自动模式必须支持 `--auto --exit-after-tests`（跑完退出）与 `--auto --hold`（跑完停在窗口，便于看现场）。
- **验收**：
  a) 双击 `ui_split_view_test.exe`：窗口停留、可手动拖动分隔条（鼠标真实拖动跟手，R34）、HUD 数值跟着变；
  b) 无任何自动断言输出、不自动关闭（除非用户关窗）；
  c) `ui_split_view_test.exe --auto`：自动跑完、打印 `mode=auto ... pass=1`、exit=0、<2s 关窗；
  d) `--auto` 失败时 exit≠0 且打印失败项；
  e) 所有 `ui_*_test.exe` 都具备 `--auto`，默认交互（给 `grep` 或统一 helper 证据）；
  f) 记录 `artifacts/selftest/test_mode.txt`：`test_mode default=interactive autoFlag=--auto autoExit=0 pass=1`。
- 说明见 `docs/TEST_MODE.md`。

## R38 — 滚动条必须自动隐藏 + 淡入淡出（不是常驻可见）；自绘一律返工

- 内容溢出时默认 `opacity=0`；只有 hover 宿主（含预留带）、滚轮、拖 thumb、键盘翻页、焦点进入才淡入。
- 时序：淡入 150ms（EaseOut）→ 保持 800ms → 淡出 200ms 到 0；track/thumb/hover 同一 alpha；
  `alwaysVisible` 默认 false；opacity≈0 时 bar 不参与命中（滚轮归内容）。
- 自绘清零：`combo_box`、`chip_strip`、`image_frame` 及其它可滚动控件必须改 `ScrollBar::Bind`；
  Slider/ColorPicker 色相不算滚动条但必须用 `ui::Slider`，不许自绘轨道。
- 验收：闲置 `opacity=0` 且截图无条像素；hover 150ms 淡入（≥3 中间值）；移出 800+200ms 回 0；
  淡出后点原条区域命中内容行；`scrollbar_fade_<control>.txt`
  `idleOpacity=0 fadeIn=150 fadeOut=200 hold=800 samples=.. pass=1`。

## R39 — 全库**只能有一套 ScrollBar**，且必须与 `ui_gallery` 里的滚动条像素一致

- **事故**：仓库里同时存在 `include/ui/components/scroll_bar.hpp`（gallery/ScrollArea 用的旧实现）与
  `scrollbar_unified.hpp`（新迁移控件用的实现），两个类都叫 `ScrollBar`、外观/时序/命中各不相同——
  所以控件里的滚动条和 gallery 里的**不是同一条**。
- **要求**：
  1. **唯一实现 + 唯一文件**：全库只允许一个 `ui::ScrollBar`，**只放在 `include/ui/components/scroll_bar.hpp`**；
     `scrollbar_unified.hpp` 必须删除（内容合并进 `scroll_bar.hpp`），不得保留第二个滚动条头文件；
  2. **gallery 是外观基准**：新实现必须与 `ui_gallery` 中滚动条的**视觉逐像素一致**——
     宽度 10DIP（hover 12）、圆角、track `muted` 30%、thumb `muted-foreground` 45%/hover 65%、
     thumb 最小 24DIP、淡入 150ms/淡出 200ms/保持 800ms（R38）、预留 10DIP（R35）；
  3. **gallery 自身也必须用这一套**：`ScrollArea`/gallery 的所有滚动条改为同一个 `ui::ScrollBar`，
     不允许"gallery 是老的、控件是新的"；
  4. **像素对拍**：任取一控件滚动条与 gallery 滚动条，在相同内容/滚动位置/主题下裁剪对比，
     `diff_px=0`（抗锯齿掩码除外）；hover 态、淡入中间态、双条右下角也要一致；
  5. **删除旧类**：迁移完成后 `git grep -n "class ScrollBar" -- include/ui/components` 只能命中
     `scroll_bar.hpp`；其它滚动条头文件不得再定义类；
  6. **主题/DPI**：两者在同一 `ThemeTokens` 与 DPI 下取色、尺寸完全一致，禁止一个读 tokens、另一个写死。
- **验收**：
  a) `git grep -n "class ScrollBar"` 只有 1 处；
  b) 控件滚动条 vs gallery 滚动条：light/dark × 静止/hover/淡入中 的裁剪图 `diff_px=0`；
  c) 两边 `thumbPx/trackPx/band` 数字相同（误差 ≤1px）；
  d) 两边淡入淡出时序相同（150/800/200，trace 各 ≥3 中间值）；
  e) `artifacts/selftest/scrollbar_single_source.txt`：
     `scrollbar_single_source impl=scroll_bar.hpp gallery=same diff_px=0 classCount=1 pass=1`。

## R40 — 全库**只有一个滚动条文件：`include/ui/components/scroll_bar.hpp`**

- **要求**：
  1. `ui::ScrollBar` 的实现、`ScrollableContent`、`ReserveExtent()`、淡入淡出、命中、拖动、翻页全部在
     **`include/ui/components/scroll_bar.hpp`** 一个文件里；
  2. **`scrollbar_unified.hpp` 必须删除**（内容合并/改名进 `scroll_bar.hpp`），全仓不得再有该文件名；
     其它任何 `scrollbar*.hpp`/`scroll_bar_*.hpp` 也不允许存在；
  3. 所有控件/gallery/测试只 `#include "ui/components/scroll_bar.hpp"`，禁止 include 其它滚动条头；
  4. 验收：
     a) `git ls-files include/ui/components | grep -i scrollbar` 只能出现 `scroll_bar.hpp`；
     b) `git grep -n "scrollbar_unified" -- include src` 返回空（文档/规则里的历史说明可保留）；
     c) `git grep -n "class ScrollBar" -- include/ui/components` 只有 1 处；
     d) `git grep -n "scroll_bar.hpp"` 覆盖所有可滚动控件 + gallery + 测试；
     e) `artifacts/selftest/scrollbar_single_file.txt`：
        `scrollbar_single_file file=scroll_bar.hpp others=0 classCount=1 includes=all pass=1`。
- **迁移顺序**：把 `scrollbar_unified.hpp` 内容整体搬进 `scroll_bar.hpp`（保留现有 `ui::ScrollBar` 语义），
  改所有 include，删旧文件，跑 audit + 双配置编译 + gallery 像素对拍（R39）。

## R41 — 滚动条外观必须**从源码复原原实现**，1:1 对齐 gallery（禁止自创深色粗条）

- **事故**：统一后的条被"重新设计"成深色、粗、几乎占满预留带；gallery 原条是**细、浅灰、
  track 弱可见、full 圆角**。不是"调色"问题，是**没有复用原始绘制代码**。
- **唯一基准（源码）**：`include/ui/components/text_layout_cache.hpp` 的
  **`RenderStandardScrollbar` / `DrawRadixScrollbar`**（v1 与 HEAD 都在）就是 gallery 的原绘制：
  1. 几何：`thumb` 在 track 内沿轴向缩进 **0.5DIP**；圆角半径 = `min(width,height)*0.5`（full）；
  2. **track 不是不可见**：`trackOpacity = dragging?0.22 : hovered?0.18 : 0.14`，再 × visibility；
  3. **thumb**：`thumbOpacity = dragging?0.84 : hovered?0.74 : 0.62`，再 × visibility；
  4. 颜色：thumb 用 `accentColor`（即 `scrollThumbColor`），track 用 `outlineColor`（即 `scrollTrackColor`），
     经 `PrepareSharedBrush` 走主题解析；宽 = 10DIP（原 SurfaceStyle 的 10）。
- **要求**：
  1. `ScrollBar` 的绘制**必须调用 `RenderStandardScrollbar`**（或逐行复制这两个函数的几何/透明度），
     **禁止**另写一套 FillRoundedRectangle + 自定 alpha；
  2. 禁止深色（`#3F3F46`/`#27272A`）作常态 thumb；thumb 宽不得 ≥ 预留带 80%；
  3. hover 只按 0.62→0.74、drag 0.84 变化，不改宽；track 0.14/0.18/0.22；
  4. light/dark 由 tokens 决定，数值逻辑同一套；
  5. 如 gallery 当前也被新实现污染，先从 `git show v1:include/ui/components/scroll_bar.hpp` 恢复，
     再让所有控件调用同一函数。
- **验收**：`scrollbar_visual.txt`：
  `thumbWidth=10 trackOpacity=0.14/0.18/0.22 thumbOpacity=0.62/0.74/0.84 radius=full source=DrawRadixScrollbar galleryDiff=0 pass=1`
  + 控件条 vs gallery 条裁剪对比图（light/dark、静止/hover），`diff_px=0`（抗锯齿掩码除外）。

## R42 — 滚动条外观只认源码函数，禁止照截图重画

- `RenderStandardScrollbar`/`DrawRadixScrollbar` 是唯一绘制实现，控件/主题/DPI 都调用它。
- 禁止自写 thumb/track、自定圆角/透明度；`scroll_bar.hpp` 内不得有第二套 thumb/track 绘制。
- 检查：`git grep -n "DrawRadixScrollbar"` 至少 1 处调用；`git grep -n "FillRoundedRectangle" scroll_bar.hpp`
  只允许出现在调用该函数之外为零。

## R43 — 滚动条必须照抄 `ScrollbarState` 的**固定几何与颜色**：宽 8DIP、hover 不变宽、inset 10/edgePadding 2

- **事故**：绘制函数换对了，但几何是自定的：宽 10DIP、hover 12DIP → 比原版**宽**，肉眼直接不合格；
  颜色也被映射成 `muted-foreground`/`muted`，与原调用点不同。
- **源码基准（唯一）**：`include/ui/components/text_layout_cache.hpp` 的 `struct ScrollbarState`：
  - `baseThickness = 8.0f`、`hoverThickness = 8.0f`（**hover 不改宽**，只改透明度）；
  - `inset = 10.0f`（track 沿轴向两端内缩 10DIP）；
  - `edgePadding = 2.0f`（track 距视口边缘 2DIP）；
  - `minThumbExtent = 24.0f`；`Thickness()` 取 8；
  - `TrackBounds`：竖条 `right = viewport.right - 2`，`left = right - 8`，`top = viewport.top + 10`，
    `bottom = viewport.bottom - 10`；横条同理（底部 2、两端 10）；
  - `ThumbBounds`：thumb 长 = `max(24, trackExtent * viewport/content)`，再按 offset 归一化。
- **颜色基准**：`include/ui/facades.hpp` 的 `ScrollArea` 传 `thumb=primary`、`track=background`；
  `RenderStandardScrollbar(state, accentColor, outlineColor)`；透明度由 `DrawRadixScrollbar` 给
  （track 0.14/0.18/0.22，thumb 0.62/0.74/0.84，×visibility）。**禁止**改成 muted/mutedForeground。
- **要求**：
  1. `ScrollBar` 直接使用 `ScrollbarState`（或逐字段复制其常量）：宽 **8**、hover **8**、inset **10**、
     edgePadding **2**、minThumb **24**；**禁止 10/12DIP**；
  2. 预留 / 命中 / ContentRect 也必须按 8DIP（R35 的预留带 = 8），不是 10；
  3. 颜色：thumb=`primary`、track=`background`，light/dark 同一映射；
  4. hover 只改透明度（0.62→0.74），**宽度不变**；drag 0.84；
  5. 像素对拍：控件条 vs gallery 条 `thumbWidth` 差 ≤1px、颜色差 ≤2/255、`diff_px=0`。
- **验收**：`artifacts/selftest/scrollbar_color.txt`：
  `scrollbar_color thumbWidth=8 hoverWidth=8 inset=10 edgePadding=2 minThumb=24 thumb=primary track=background galleryDiff=0 pass=1`
  + light/dark 裁剪对比图；同一坐标取色与 gallery 一致（±2）。
