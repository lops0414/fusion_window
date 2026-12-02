# TODO / 未完成事项（2026-11-16 更新）

> 本文件只记录**仍未完成**与**本轮已完成**的关键事项，避免下次接手重新考古。
> 历史快照细节已归档到 `docs/RULES_ARCHIVE.md` 与 git 历史。

## 0. 当前构建入口

| 项 | 值 |
|---|---|
| 生成器 | **`Ninja Multi-Config`**（2026-11-28 起；`import std;` 只有 Ninja 支持，见第 18 条） |
| 编译器 | MSVC 19.52 / toolset 14.52（shell 里必须先 `call vcvars64.bat`） |
| Release | `cmake --build build --config Release`（Ninja 自己并行，不需要 `--parallel`） |
| Debug | `cmake --build build --config Debug` |
| 输出 | `build\Release\*.exe` / `build\Debug\*.exe`（各 **43** 个） |
| Debug 全量预算 | **≤600 s**（全量实测 92.7 s；Release 全量 179.9 s） |

- `CMakePresets.json` / `build.ps1` 已删除；根目录只留 `.gitignore`、`AGENTS.md`、`CMakeLists.txt`。
  `build/Directory.Build.rsp` 只在 VS 生成器下写；Ninja 下并行度由 Ninja 决定。
- **2026-11-28 生成器从 VS 18 2026 换成 Ninja Multi-Config**：R0 把 std 底座改成 `import std;`，
  而 CMake 4.5 手册 cmake-cxxmodules(7) 明确 `import std` 只支持 Ninja 生成器（VS 生成器不能为
  IMPORTED 目标建 BMI）。旧结论"因需要 VS 开发环境而回退 VS 生成器"作废——现在 shell 先 call
  vcvars64.bat 即可，`docs/BUILD_PERF.md` §0 已改写。

## 1. 本轮已完成（2026-11-16）

- ✅ **R26 动画容量**：槽池/队列改为可增长（页表 + free-list + 无界 deque），删除固定
  256/250/16 上限；新增 `softLimit`/`peakTrackBytes`；5000 并发实测
  `active=5000 rejected=0 over=0 pass=1`（`artifacts/selftest/animation_capacity.txt`）。
- ✅ **R36 `laneDraws=0`**：根因是测试的 5s 窗口内条没有动画（静止 held-hover），
  已改为窗口内每 900ms 切换 hover；`laneDraws>0` 且内容层 `rebuilds=0`
  （`artifacts/selftest/scrollbar_layer.txt`）。
- ✅ **中文乱码清零**：全仓按行回滚 UTF-8↔cp936 双向误解，补回丢字节；
  `python tools/check_encoding.py` 必须 0 命中（规则见 `docs/ENCODING.md`）。
- ✅ **删除 `src/fusion_impl.cpp`**：非 inline 定义并入 `include/export/fusion.core.cppm`
  purview；`src/` 只允许 `demo/ gallery/ tests/` 三个目录。

## 2. 未完成 / 已记账（✅ = 已完成）

1. **同一进程双窗口**：`platform/ui_window.hpp` 的 `WindowState` 与
   `UiWindowLoop::Instance()` 仍是进程级单例；R31 的真实双窗口验收未过
   （`multi_app.txt` 只验证了两个 runtime）。
2. **横向滚动 Lane**：`scrollbar_horizontal.txt` 仍是 `laneCreated=0`；
   横滚本身（`scrollX` 偏移、内容宽、横条）已可用，Lane 自动接管待接。
3. **R1 性能数字陈旧**：架构重构后未重测「静止 / 滚动 / 切页」三态。
4. **Debug 全量**：本轮只增量编过部分 Debug target，未跑全量 39 exe。
5. **`split_accept.txt` 偶发 `pass=0`**：需在干净 HEAD 上复跑并归因（环境还是回归）。
6. **`ui_scrollbar_controls_test` 的 R36 静态段断言**：现在量的是「有动画的 5s」；
   若后续改回静止窗口，需要同时改断言口径（见 `docs/SCROLLBAR.md`）。
7. ✅ **R4 mutex 欠账已清（2026-11-16）**：`TransitionPump::driverMutex_`、`App::sceneMutex_/sceneCv_`
   以及原清单中的 `host scheduleMutex_`、`animation_backend slotMutex_/requestsMutex_/finishEventsMutex_`、
   `font_registry mutex_`、`ui_component static mutex`、`demo.cpp` 两个 snapshot mutex 全部移除。
   animation 三个结构改为真无锁：slot 页表 RCU（atomic/CAS + retired 链）、freeSlots 原子栈、
   requests/finish 无锁 MPSC 批量栈 + 单消费者 Drain；host 调度改为组件 `scheduledDeadlineNs` 原子字段
   + 渲染线程扫描取最早。font 改每线程 TextFormat 缓存（代际失效）、component 改成每线程诊断流、
   demo snapshot 改成原子字段/双缓冲、scene_graph 发布门用 atomic_flag wait、
   TransitionPump driver 归渲染线程独占、App scene 握手用 atomic<bool> wait/notify。
   - 线程矩阵：`animate` 任意线程 CAS push、`Pump` 单消费；slot 页表读 acquire/写 CAS release；
     schedule 任意线程 atomic store、渲染线程 acquire load。最坏阻塞 = 0（animation/host）。
   - **R4 白名单**：只允许 `text_input.hpp` 的 `textMutex_`/`std::shared_mutex` 与 TSF `callMutex_`。
   - **白名单豁免（用户 2026-11-16 定为强制）**：`src/demo/hello_app.cpp` **必须**使用 **semaphore**（`std::binary_semaphore`/`CreateSemaphore` 等价物）做"按指定时长睡眠"的定时步进——该语义（精确等待 N 毫秒后可被唤醒、可被中断）**atomic 实现不了**，专员此前把它替换成 atomic 轮询是错的、已由用户改回并顺带修了定时误差漂移。今后任何人不得再动 hello_app 的 semaphore 实现；此条视为该文件的指定实现方式，不按"多余同步原语"处理。
   - **验收口径**：`git grep -n "std::mutex|scoped_lock|lock_guard|unique_lock|condition_variable" -- include src`
     只剩上述白名单（含 hello_app 的 semaphore）；`ui_gallery`/`ui_animation_test`/`ui_scrollbar_controls_test`/`ui_transition_test` 全 exit=0。

8. ✅ **启动第 2 个计数帧偶发超 3ms（用户决定先记账，不继续追 10/10）**：
   修前 4.6–6.9ms（`Show` 时 `InvalidateRenderCachesForTheme` 导致 14 个 TextBlock `#2` 全量重录）；
   修后 10 连跑 9/10 达标、1/10 = 3.267ms，约 10% 偶发；`manyPeakMs` 0.5–1.1ms 未退步。
   已做：去掉 Show 后无条件清缓存、第 2 次 Present 后再 Show；剩余偶发属首个可见帧
   D2D/DWM 绑定尾差，先记账。
9. ✅ **R50 idle 口径不一致（用户决定先记账）**：`ui_gallery` 的 idle 探针走环境变量
   `FUSION_GALLERY_IDLE_PROBE`，而 R50 写的是“所有 `ui_*_test`/`ui_gallery` 支持 `--idle N`”；
   按 `--idle 3` 调用会挂住（180s 超时）。要么给 gallery 补 `--idle N` 统一入口，要么改 R50 措辞，
   本轮不动。

10. ✅ **P0 回归：TSF 打字链路全废（除 demo 外所有用例的 TextInput 打不进字）——✅ 已修复（f012225）**
    - **症状**：`ui_input_test` / `ui_hello` 输入框 / `ui_gallery` 搜索框，点击输入框后键盘输入无任何字符；输入法候选窗跑到屏幕右下角（无 caret 位置）。
    - **好/坏提交（用户实测）**：`167f9e0` 正常；**first-bad = `296fd78`**（"首帧 Present 后才 ShowWindow"：创建时 `SW_HIDE`，渲染线程首帧/第二帧后才 `ShowAfterFirstPresent`）；`43fc62b` 也坏。
    - **关键差分证据（两版同一探针：Tab 聚焦 + 真实 `keybd_event` 输入 `abc`）**：
      - `167f9e0`：`BindTextInput ti=0x0 prev-null=1` 但 **`input="abc"` 读回成功**；日志有 `RequestLock/GetSelection/OnLockGranted` 各两次 → **普通字符走宿主按键路径，TSF 只在 IME 组合时才用**。
      - `886516a`（坏）：同样 `BindTextInput ti=0x0`，但 `input=""`（键被吞），且**完全没有 `RequestLock/GetSelection/OnLockGranted`** → **TSF 文档会话根本没有建立**。
      - 相关源码：`text_service.hpp` / `input_field.hpp` / `text_input.hpp` 从 `167f9e0` 到 HEAD **零改动**；`host.hpp` 的 `UpdateFocused`（`dynamic_cast<TextInput*>`）也零改动；唯一相关差异是 `ui_window.hpp` 的延迟 Show。
    - **机制结论**：TSF（微软拼音）在"隐藏窗口"上被 `kHostReadyMessage` 初始化/关联，`ShowWindow` 之后不会自动重走"可见 + 激活"流程，导致文档会话/锁不建立，按键被吞、也没有 `GetTextExt` 调用（候选窗默认位置）。不是 caret provider、不是 InputField 绑定问题（`167f9e0` 同样 `ti=0x0` 也能打字）。
    - **已否掉的方案（不要重做）**：
      1. `37d9e89` / `2e65553`（Show 后恢复焦点 / 重投递焦点并重绑 TextInput）——无效，已 revert（当前 HEAD `886516a` 即 revert 后的状态）。
      2. `UIComponent::ImeTextInput()` + 给 `InputField` 接 caret sink——方向错误（`167f9e0` 证明 caret 绑定不是打字前提）；只在 IME 组合/候选窗位置才相关。
      3. 用 `SendMessage/PostMessage(WM_CHAR)`、直接调 `OnChar`、直接赋 `text` 证明"能打字"——**假阳性，禁止**；真实验证必须 `keybd_event`/`SendInput` + 点击到真实输入控件。
    - **下一步（建议实现顺序）**：
      1. 保留延迟显示（用户红线：`create(visible=0) → first-present(visible=0) → show(visible=1)`）；
      2. 把 TSF 初始化/关联从 `kHostReadyMessage`（隐藏期）推迟到 `ShowAfterFirstPresent()` 之后，在**窗口线程**执行 `InitTextService(hwnd)` + `AttachTextServiceHost(host)`，再按 `GetFocus()==hwnd` 决定是否 `FocusTextService()` + 派发宿主 `WM_SETFOCUS`；幂等，不重复 CoCreate/AssociateFocus；
      3. 验收判据（缺一不可）：日志重新出现 `RequestLock/GetSelection/OnLockGranted`（与 `167f9e0` 同量级）→ `abc` 读回 `abc` → 开微软拼音输入 `nihao` 时出现 `GetTextExt caret-valid rect=(...)` 且候选窗贴输入框光标；
      4. 测试流程（探针必须先证明点中）：打印输入控件屏幕 rect（布局 bounds + `ClientToScreen`）→ 点其中心 → 日志 `focused type=... dyncastTextInput=1`/`BindTextInput ti=<非0>` → 再注入按键。
    - **当前工作区状态（2026-11-16 13:5x）**：HEAD `886516a`；主树有**未提交** WIP（`include/platform/ui_window.hpp`、`include/fusion/ui/core/host.hpp`、`src/tests/input_test.cpp` + 两个 artifacts），内容为"TSF 初始化推迟到 Show 后 + `UpdateFocused` 诊断日志"，**尚未验证通过，不得直接提交**；继续前先复核 diff。

11. ✅ **P0：Chrome/System 三键区"要么透出后窗、要么把三键盖没"——✅ 已修复（f9b61bc：swapchain 离屏渲染 + virtual surface 上屏）**
    - **症状**：`ChromeWindow`（System + 扩展帧）标题右侧三键区：透明时透出后面窗口（用户红框）；把该区不透明铺满时，DWM 三键直接消失（用户第二次判不合格）。
    - **关键事实（实测）**：
      1. 三键是 **DWM 画在我们内容之下**：三键矩形填不透明红后，三键中心取样 `rgb=(255,0,0)`、`PrintWindow` 同样红 → 任何不透明像素都会盖住三键；
      2. `DESTINATION_OUT` 擦 alpha=0 只是"有时看起来正常"：DWM 激活态会自己画 caption 底板；**未激活/关透明效果/Win10** 时 alpha=0 就是真透出。品红底窗对照实测：未激活 `leakPx=1746/1746`，激活时 `3/1746`（仅右缘 6px 边框）；
      3. 当前合成结构：`compositionSwapChain=true`，`state.layers`=2（layer0=swapchain 全窗、layer1=band overlay）；`protectedCaptionRect` 由 `DWMWA_CAPTION_BUTTON_BOUNDS` 换算，实测 `(888,0,960,18)` DIP @dpi=2，但相对客户区有 ~8–12px 偏差（按钮 bounds 相对 WindowRect，客户区被边框内缩）。
    - **结论**：唯一正解 = **内容层（swapchain visual）不覆盖三键矩形**，把该矩形留给系统 frame（DWM 底板 + 按钮，天然不透明且可点）。涂盖不行（盖按钮），擦 alpha 不行（漏后窗）。
    - **方案 A（已定，暂缓实施；用户 2026-11-16 要求先放着）**：顶层 swapchain visual 缩到"客户区 − 三键矩形"（`BuildLayers`/`EnsureSwapChain`/`ResizeSwapChain`/`RenderFrame` 里设 visual 的 clip/offset 或改两块 visual：左段整高 + 右段从 caption 底开始），同步 `hostViewport`、DIP→像素、命中映射；`DWMWA_CAPTION_BUTTON_BOUNDS` 的偏移以实测校准。允许改 `platform/ui_window.hpp` 层几何与 `platform/dwm.hpp` 的 rect 换算，**不许**动显示时机/TSF/band 语义/Frameless/Default。
- **用户实测（决定性）**：用 Canvas 把**整个背景涂红**，三键区**没有瑕疵像素**、三键也在。说明三键并不是被内容层盖住（DWM 三键合成在我们内容**之上**），真正的问题是：**band 背景只画到三键左边界，右侧三键矩形那一块 swapchain 露着 alpha=0（没被任何绘制覆盖）**，于是未激活/关透明/Win10 时透出后窗。之前"整块填不透明 → 三键消失"的实验是填法/次序不对（在 band 图层里单独填了该矩形，盖住了 DWM 的合成位置），不是设计约束。
- **2026-11-16 追加实验（专员，未提交）**：在 `PaintCaptionBand` 里"每层画完后用主题背景填全宽 caption 条"→ 整条 caption 变纯白、标题/菜单/三键全消失（`inkPx=0`）。两个问题：①该填充跑在**每层**结束后，把 layer1 的 band overlay 也盖了；②三键是否真在内容之上仍未定论（与本条上面的红底实验结论相反）。**该实验不能作为"单块不可行"的结论**，需按"只在 swapchain 层、overlay 之前填"重做一次再判。
- **虚拟表面改造清单（照 `D:\contribute\tetrisBot\src\3rdparty\chrome`；下一轮一次做完）**：
  1. `WindowState` 加 `ComPtr<IDCompositionVirtualSurface> virtualSurface`；`swapChainComposition==true` 时 `dcompDevice->CreateVirtualSurface(w,h,B8G8R8A8_UNORM,PREMULTIPLIED)`，`visual->SetContent(virtualSurface.Get())`；
  2. 每帧：`virtualSurface->BeginDraw(nullptr, IID_PPV_ARGS(&dxgiSurface), &offset)` → `CreateBitmapFromDxgiSurface` → 设为 D2D target → 画 → `EndDraw()` + `dcompDevice->Commit()`；不再 `Present/Present1`；
  3. `ResizeSwapChain` 改为重建/`Resize` virtual surface 并释放 per-frame bitmap；
  4. `state.swapChainTarget` 改为每帧创建/释放；`DrawLayer` 的 `Surface::SwapChain` 分支同步；
  5. 验收：四项（三键可见+标题菜单可见 / 品红 `leakPx=0` / 三键中心=band 底色 / 命中表）+ `PrintWindow(2)` 的 `inkPx` 双判据。
- **已实施（2026-11-16，已提交）**：按方案 B 落地——交换链保留为**离屏渲染目标**（不再 `Present/Present1`）；每帧 `D3D11 CopyResource` 拷进可采样纹理 → D2D `DrawImage(SOURCE_COPY)` → `IDCompositionVirtualSurface`（`swapChainVisual->SetContent`）→ `EndDraw` + `dcompDevice->Commit()`，`presentedFrames` 由 Commit 驱动；`ResizeSwapChain` 同步 `virtualSurface->Resize` 并重建源纹理。**漏后窗根因是 R52 的 `DESTINATION_OUT` 擦除**：三键矩形底缘多擦了一行（`leakPx=290`），已整段删除（DWM 三键/标题栏合成在内容之上，不需要也不允许擦 alpha）。实测：`leakPx=0`（292×57 全采样）、`titleInk=2093`/`menuInk=5372`、三键背景 `255,255,255`、命中 3/3（`IsIconic=True`、`IsZoomed False→True→False`、关闭 750ms exit=0）、`ui_hello` 3/3、`ui_gallery --auto` 与 `FUSION_GALLERY_IDLE_PROBE=1` 均 exit=0 且 `drawDelta=0`；证据 `artifacts/selftest/chrome_caption.txt`，探针 `tools/probes/chrome_caption_probe.ps1`。
- **测量必须先修对（上一轮失败的真正原因）**：①三键点击坐标 `screenX = windowRect.left + buttonBounds.left + buttonWidth*(i+0.5)`、`screenY = windowRect.top + buttonBounds.top + buttonHeight/2`；②每次点击前 `SetForegroundWindow` 成功且 `GetForegroundWindow()==hwnd` 断言，否则记 FAIL；③泄漏必须同时给"三键区"与"band 底缘那一行"两个数，且在品红底窗 + 窗口真前台双断言下采样；④三键可见性用 `PrintWindow(2)` 三键区非底色像素数 `inkPx`，不用"看起来有"。+1px 的改动已实测构建通过（2.8s/0 error）但**未做有效验收，已 `git checkout` 撤回**，下轮连同修好的探针一起做。
- **下一步**：R60 的"2 块 swapchain"口径需与本次实现对齐——当前是**单块整窗交换链（离屏）+ 虚拟表面上屏**，三键矩形不属任何 visual（由 DWM 画）。若仍要拆 client/band 两块，须先定改规则，不要重复实现。
- **R60 说明**：R60 已按"2 块 swapchain（client + band）"写定；若 A0 成功，需要回头把 R60 改成"单块整窗 + 三键 1px 让位"，两者只留一个。
    - **验收（R59 已写入 AGENTS.md）**：全屏截图三键可见且区内无后窗（品红底窗 leakPx=0）；三键中心 3 点 = 系统 caption 底色；命中 `HTMINBUTTON/HTMAXBUTTON/HTCLOSE`（最小化 `IsIconic=True`、最大化两次 `False→True→False`、关闭 exit=0<2s）；`Frameless`/`Default` 同点 `diffPx=0`；`artifacts/selftest/chrome_caption.txt`：`buttonsVisible=1 leakPx=0 hit=3 framelessDiff=0 defaultDiff=0 pass=1`；回归 hello 10/10 + gallery/input/animation/scrollbar/transition/multi_app + `--clean-first` 39 exe + `--idle`。
    - **现状（2026-11-16 15:5x）**：HEAD `2452e1a`（已 revert 涂盖版 `0dddabe`、R59 已纠正为"两条件同时成立"），工作区干净，39 exe 绿；实现专员因预算不足停手，**未提交**。已有探针 `tools/chrome_caption_probe.ps1`（含 `-CaptionMagenta` 对照与 `PrintWindow(2)` 采样）可直接复用。

12. **`fusion_window`（demo）关闭退出码 `0xC000013A`——未复核，待查**
    - 现象：专员在虚拟表面改造（`f9b61bc`）后报告，关闭 demo 时进程退出码 `0xC000013A`（CTRL_C_EXIT / 被强制终止类），耗时约 54ms；它称用 `HEAD~1`（未改 `ui_window.hpp`）的构建复现，判断属既有行为。
    - **主会话未独立复核**（用户 2026-11-16 明确"没预算了"）；其余 5 个窗口与 `ui_hello`/`ui_gallery` 均为 exit=0。
    - 待办：① 在干净 HEAD 上跑 `fusion_window.exe` → `WM_CLOSE` → 记 exit code 与耗时，确认是否稳定复现；② 若复现，用 `git bisect` 定位（重点怀疑关闭序列/渲染线程 join/DComp Commit 与窗口销毁的竞态）；③ 修好后与 R49（demo 左栏/三键）一起验收：`ui_demo` 关窗 <2s 且 exit=0。

13. ✅ **`Property` 订阅槽必须无限（内联 8 + 溢出链表），禁止 8 槽上限 —— ✅ 已完成（2026-11-19）**
    - 原现状：`include/fusion/ui/core/ui_component.hpp:842` `kMaxChangedSubscribers = 8`，`ChangedSlot` 用
      `std::array<std::atomic<ChangedSlot*>, 8> slots`，第 9 个订阅者起走拒绝路径（原注释写"超过显式拒绝（RejectedCount++）"）。
    - 要求：**内联 8 槽 + 溢出链表**（`inline slots[8]` 满后挂到 `overflow` 原子链/CAS 链表，链表节点按需增长、不可拒绝），
      订阅者数量只受内存限制；取消订阅（`Connection` 析构）要从内联或溢出链中摘除并回收节点。
    - 并发约束（R4）：属性路径无锁；内联槽用 `atomic<ChangedSlot*>`，溢出链用 CAS 头插 + 按 token 摘除（或带 retired 链延迟回收）；
      派发时先拷贝快照（内联 8 + 溢出链一次），回调在锁外派发，不允许持任何 GUI 锁。
    - 验收：①单属性注册 1000 个订阅者 → 一次赋值全部回调、计数 `ChangedSubscriberCount()==1000`、零拒绝；
      ②注册 1000 后随机取消 500 → 剩余 500 个仍全部回调、被取消的 0 次；③8 个以内无堆分配（可用分配计数验证内联路径）；
      ④R26 式并发：多线程同时注册/赋值/取消，`Rejected=0`、无崩溃、`residual=0`；
      ⑤记录 `artifacts/selftest/property_subscribers.txt`：`subs=1000 fired=1000 rejected=0 inline=8 overflow=992 cancel=500 pass=1`。
    - 规则同步：完成后在 `AGENTS.md` R4 补一句"`Property` 订阅槽禁止固定上限（内联 8 + 溢出链）"。
    - **✅ 落地（2026-11-19）**——设计取舍写清楚：
      - `ChangedRegistry` 里 **8 个内联节点是 registry 的成员**（`std::array<ChangedSlot, 8> inlineNodes`），
        配 `slots[8]` 原子指针 + `claimed[8]` 认领位；订阅路径 CAS 认领 → **填完 → release 发布指针**。
        节点发布后内容**永不改写**，所以"边派发边订阅"不会撕裂 `std::function`/`shared_ptr`，
        派发端零锁读；≤8 个订阅**槽节点零堆分配**（只有 registry + `ConnectionToken`）。
      - 第 9 个起挂 `overflowHead` 原子链：CAS 头插、按需 `make_unique` 节点、无上限、永不拒绝；
        `RejectedCount()` 在订阅路径恒为 0（接口保留给队列满等兜底统计）。
      - 取消订阅 = `ConnectionToken::Disconnect()`（节点留在原处但失效，派发端逐槽复查令牌）。
        **节点不在订阅路径回收**（派发可能正读到它），全部挂在 `owned` 链上，`~Property` 时统一
        Disconnect + `delete` 堆节点（内联节点是成员，只摘链不 delete）——与改动前的回收时机一致。
      - 诊断：`InlineChangedCount()` / `OverflowChangedCount()` / `ChangedSlotHeapAllocations()`
        （进程级计数，`detail::NoteChangedSlotHeapAllocation()`，只统计溢出节点）。
      - 新测试 `src/tests/property_subscribers_test.cpp`（`ui_property_subscribers_test`，headless，WIN32 子系统 + mainCRTStartup）：
        19 条断言，Release/Debug 双绿；证据 `artifacts/selftest/property_subscribers.txt`：
        `subs=1000 fired=1000 rejected=0 inline=8 overflow=992 cancel=500 pass=1`。
      - 回归：`ui_api_surface_test` 的旧"第 9 个被拒绝"断言改为"第 9 个成功、落在溢出链、Rejected 仍 0"，
        Release 62 checks / Debug 64 checks（含 `_CrtCheckMemory==1` + `_CrtDumpMemoryLeaks==0`）全绿。

14. ✅ **`WidgetFacade` 缺基本 `width`/`height`，只有 min/max 与 preferred —— ✅ 已修复（R62，2026-11-17）**
    - 现状：`include/fusion/ui/api/widgets.hpp:212` 的 `WidgetFacade` 只暴露 `PreferredHeight(s)`/`ContentHeight`/`ContentWidth` 与 min/max（`minWidth/maxWidth/minHeight/maxHeight`），**没有直接可写的 `width`/`height`**；每个控件只能靠 preferred + 容器布局间接得到尺寸，用户无法"把某个控件设成 200×120"。
    - 要求：给 `WidgetFacade` 增加一等的 **`width` / `height`**（`Property`），取值支持三种：
      1. **数字**（固定 DIP 尺寸）；
      2. **`inherit`**：**继承父级** 的 width/height（取父容器同一轴向的尺寸，父级 `auto` 则继续向上解析）；
      3. **`auto`**：**撑满父级** width/height（等同 stretch 填满可用空间，含父 padding 扣减）。
      `width`/`height` 各自独立解析；优先级：数字（显式固定） > `min/max` 夹紧 > `inherit`/`auto` > `preferred*`/内容 SizeHint > 默认。容器 stretch/align 对显式尺寸不再覆盖；全部走 `Property`（R4 无锁路径）；`Add<T>({.width=200,.height=120})` 聚合初始化可直接写，也可写 `ui::Size::Inherit` / `ui::Size::Auto`；补"尺寸语义表"文档。
    - 验收：①`Add<Button>({.width=200,.height=120})` → 组件 `bounds` = 200×120（误差 ≤1px）；②`width=0` 时按内容/preferred；③`width=100, minWidth=150` → 取 150；④`width=200, maxWidth=180` → 取 180；⑤在 stretch 容器里显式 `width` 不被覆盖；⑥`ui_gallery`/`ui_hello` 回归 exit=0，`artifacts/selftest/facade_size.txt`：`facade_size fixed=200x120 auto=1 clampMin=150 clampMax=180 stretchKeep=1 pass=1`。
    - **✅ 已完成（2026-11-17）**：语义表文档 `docs/FACADE_SIZE.md`。
      - 类型：`ui::Size`（`include/fusion/ui/core/align.hpp`，8 字节平凡类型）四态
        `Unset / Fixed / Inherit / Auto`；浮点隐式构造让 `.width = 200` 直接可写，
        枚举写 `ui::Size::Inherit` / `ui::Size::Auto`。
      - 属性：`WidgetFacade::width/height` 是 `Property<Size>`（R4 无锁，写后只请求重排）；
        `FixedWidthOrZero()/FixedHeightOrZero()` 已按 min/max 夹紧（先 max 后 min）。
      - 布局：`ColumnLayout` / `RowLayout` / `OverlayLayout` 三处消费——数字当固定项
        （强制 `grow=0`，stretch/align 不再覆盖）、`Auto` 当 `grow=1`（撑满可用内尺寸）、
        `Inherit` 取父容器外框尺寸；未写时行为与改动前完全一致。
      - Options：51 个 facade 的 `Options` 追加 `Size width/height`（放末尾，不打乱既有序）；
        原本就是 `float width/height` 的 18 个（Dialog/Toast/CaptionButton/Canvas…）统一改成
        `Size`，内部按 `.value` 取数值。
      - **后续（2026-11-17 用户要求"只留一个语义"）**：`Canvas` / `Skeleton` 自己的
        `Property<float> width/height` 已**删除**——它们遮蔽基类同名成员，`canvas.width =
        ui::Size::Auto` 直接编译失败（C2679）。现在 `.width/.height` 对所有控件只有基类
        `Property<Size>` 一份；Canvas 的像素缓冲改为跟随布局矩形
        （`CanvasComponent::SyncSizeToBounds()`），并修掉 `Add<Canvas>({.width = Auto})`
        把缓冲建成 1px 的缺口。顺带修掉同源 bug：`Canvas` 也自己声明了 `component_`，
        遮蔽基类成员 → `Component()` 对 Canvas 永远返回 `nullptr`，布局/渲染拿不到它。
        详见 `docs/FACADE_SIZE.md` §5.1。
      - 实测（`artifacts/selftest/facade_size.txt`，Release）：
        `fixed actual=200.0x120.0`、`content width=69.0(=内容 hint) height=44.0`、
        `clamp_min=150.0`、`clamp_max=180.0`、`stretch_keep=120.0`（stretch=1 也没被拉宽）、
        `auto=908.0`（= 外框 924 − 2×8 padding）、`inherit=924.0`（比 Auto 正好宽 16），
        汇总行 `facade_size fixed=200x120 auto=1 clampMin=150 clampMax=180 stretchKeep=1 pass=1`，
        `exit=0`、`closeMs=22.3`。
      - 回归：`ui_gallery --auto --exit-after-tests` exit=0；`ui_hello` 等布局敏感 10 target
        冒烟 10/10 起窗、关窗 52–73ms；`ui_layout_grow_test` 7/7 仍全绿（Flexbox 语义未回退）；
        `ui_primitives_test`（Skeleton shimmer）与 `ui_split_view_test`（split_drag maxErr=47）
        的失败与 HEAD 基线逐字相同，`over=0 peak=2.20ms`。

15. **P0 重构：布局引擎 = 标准 Flexbox 主轴分配（扣除固定 → 按比例瓜分剩余 → 递归向下传递）**
    - **现象**：`Row`/`Column` 嵌套时内部叶子（TextInput 等）未设宽 → Measure=0；中间容器无 grow 权重 → 吃不到剩余 → 整块塌缩成细线，或剩余空间被外层 Spacer 全吃。
    - **错误实现**：`RowLayout::Arrange` 现为 `share = extra * weight / weightTotal; width = clamp(width + share, ...)`，把 grow 当成"在极小测量宽上叠加剩余"，不是比例分配。
    - **必须按此算法重写（Row 横向、Column 纵向同理）**：
      1. **分两阵营**：固定项（`grow==0`）保持自然测量尺寸；拉伸项（`grow>0`）瓜分剩余空间；
      2. **计算固定空间**：`fixedSpace = Σ(width of grow==0) + (count-1)*gap + padding*2`；
      3. **剩余空间**：`remainingSpace = contentRect.width - fixedSpace`；
      4. **按比例瓜分**：`share = remainingSpace * (child.grow / Σgrow)`，且 **`finalWidth = share`（直接等于 share，禁止再加初始测量宽）**；
      5. **智能推断**：**容器节点**（Row/Column/ScrollView）不写 grow 默认为 `1.0`（自动吃剩余）；**叶子**（Button/Text/Input）不写 grow 保持内容宽（0）；
      6. **递归**：外层把 `finalWidth` 作为子容器的 `contentRect.width` 往下传；子容器内部重复同一套（扣固定高 → 分剩余高）。
    - **边界防呆**：①`remainingSpace < 0` 按自然尺寸排布、允许溢出；②全无 grow 且无可推断容器 → 自然尺寸靠左/顶；③`Σgrow > 1` 归一化（1.0/2.0=0.5）并 Debug 警告。
    - **API 缺口**：`ui::Row`/`Column`/`ScrollView` 增 `float grow = 0.0f;` 并透传 `Container::Stretch()`；`Spacer(grow)` 语义同上。
    - **API 统一（并入本条）**：`Add` 一律带模板：`Add<ui::Column>` / `Add<ui::Row>` / `Add<ui::ScrollView>` / `Add<ui::Overlay>`，**禁止** `Add(ui::Column{...})` 两套写法；实现为 `Add` 对这四个类型的特化 → `enum class ContainerKind { Column, Row, ScrollView, Overlay }` 走同一创建路径；**禁止**把 `Column/Row/ScrollView/Overlay` 改造成 `Component`。全仓（gallery/demo/examples/tests）一次迁完、删旧重载、文档同步；验收 `git grep -n "Add(ui::\(Column\|Row\|ScrollView\|Overlay\){"` 为空。
    - **验收（下列代码必须原样跑通，禁止写 `preferredWidth`）**：
      ```cpp
      auto& scope = page.Add<ui::Row>({ .gap = 0, .padding = 0 });
      scope.Add<ui::Spacer>({ .grow = 0.25f });          // 左 25%
      auto& area = scope.Add<ui::Column>({ .gap = 30, .padding = 0 }); // 智能推断 = 0.5
      scope.Add<ui::Spacer>({ .grow = 0.25f });          // 右 25%
      auto& hint = area.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });
      ui::TextInput& name = area.Add<ui::TextInput>({ .placeholder = L"名字…" });
      auto& buttons = area.Add<ui::Row>({ .gap = 12, .padding = 0 });
      auto& ok = buttons.Add<ui::Button>({ .text = L"确定", .primary = true });
      buttons.Add<ui::Spacer>({ .grow = 1.0f });
      auto& quit = buttons.Add<ui::Button>({ .text = L"退出" });
      ```
      断言：`area` 宽 = 0.5×可用宽（±1px）、`hint`/`name` 撑满 `area`、`ok`/`quit` 保持内容宽且不被拉伸、Spacer 吃掉中间剩余；多层（`Column{grow=.3}`/`Column{grow=.7}`，内层 `Row{grow=1}` 中两块 `.grow=.5`）同样精确。证据 `artifacts/selftest/layout_grow.txt`：`grow_ratio=1 nestedNoCollapse=1 leafProtected=1 normalize=1 pass=1` + 截图 `artifacts/record/layout_case{1,2,3}.png`。
    - **回归**：demo/gallery 双配置绿、R48 静止零重绘、gallery 像素不变（结构性改动必须迁移前后对拍）。
    - **✅ 已完成（2026-11-16）**：语义文档 `docs/LAYOUT_FLEX.md`。
      - 算法落在 `ui::detail::FlexItem` + `DistributeFlexMainAxis`（Row/Column 共用一份）：
        固定项取 natural；`remaining = inner - Σ固定项 - (n-1)*gap`；拉伸项 `extent = remaining*grow/Σgrow`
        **不叠加测量宽**；`min/max` 只在结果上 clamp 一次，不做二次重分配。
      - 推断：Row 里的容器（未显式 `preferredWidth`、主轴不滚动）按 `(1-Σ显式grow)/推断项数`
        补权重；Column **不推断**（实测给 20px 标签自动吃满剩余会把 `Empty` 按钮挤出屏幕，
        `ui_primitives_test` 报 `OnAction count=0`）——要占剩余高必须显式 `.grow`。
      - API：四个容器加 `float grow`，`Add` 改为 `template <ContainerSpec T> Add(T)`，
        旧四重载已删；全仓 30+ 文件（gallery/demo/examples/tests/文档）一次迁完。
      - 实测（`artifacts/selftest/layout_grow.txt`，Release 与 Debug 数字完全一致）：
        `grow_ratio scope=964.00 area=482.00 ratio=0.5000`、
        `fill_children hint=name=482.00`、`leaf_protected ok=56.00 quit=56.00`、
        `nested_no_collapse area=(482.00x182.48) buttons=(482.00x44.00)`、
        `grow_split_03_07 (0.3000,0.7000)`、`recursive_halves 144.60/144.60`、
        `normalize (0.3333,0.6667)`，7/7 `pass=1`、`exit=0`、`closeMs` 20–27ms；
        汇总行 `grow_ratio=1 nestedNoCollapse=1 leafProtected=1 normalize=1 pass=1`。
        截图 `artifacts/record/layout_case{1,2,3}.png`。
      - 连带修掉：`SplitView` 旧编码「起点=下限 + stretch=目标-下限」在新语义下少一段下限
        （拖拽实测 0.30→0.24），改为直接下发显式尺寸。
      - 回归实测（2026-11-16，Release + Debug 双配置构建均 `exit=0`）：
        - 布局敏感 10 个 target 冒烟（`tools/probes/step8_smoke.ps1`）：10/10 起窗、抓图成功、
          关窗 54–132ms（<2s 门槛）。`fusion_window` 退出码 `0xC000013A` 属第 12 条既有问题
          （`artifacts/selftest/chrome_smoke.txt` 同样记录该码）。
        - `--auto` 绿：`ui_gallery`/`ui_animation_test`/`ui_transition_test`/
          `ui_scrollbar_controls_test`/`ui_tree_view_test`/`ui_overlay_test`/`ui_input_test`/
          `ui_lifecycle_test`/`ui_hitindex_accept_test`/`ui_api_surface_test`/`ui_spin_button_test`。
        - `ui_theme_window_test` 走 `tools/probes/theme_accept.ps1`：`result=PASS failures=0`，
          切换 latency 0.13–0.21ms、`hitIndexRebuilds 1→3`、切换帧 `over=0`。
        - 既有失败（**用 HEAD 基线单独构建复跑，逐字相同 → 与本次改动无关**）：
          `ui_color_picker_test`/`ui_date_picker_test` 在 150% DPI 环境下
          `zorder closedPick=ui.app.widget.4`、`viewport=(-26,-26,1186,826)`、`overall pass=0`，
          HEAD 构建输出完全一致（入库证据里的 `pass=1` 来自当时 100% DPI 的运行）。
          `ui_step8_test`/`ui_canvas_test`/`ui_menu_test`/`ui_widgets_smoke`/`ui_virtual_list_test`
          没有 `--auto` 解析（源码 0 命中），传 `--auto` 必然等到超时 124；已用抓图探针
          验证起窗/渲染/关窗正常。
      - 遗留（非本条引入）：`tools/*.py` 里 5 个一次性改写脚本仍以字符串字面量形式保留
        `Add(ui::Row{` 这类旧写法（无任何文档/工具引用）；源码只剩 3 行注释说明"禁止这样写"。

16. ✅ **Debug 全量构建慢（15 分钟级）→ 预算 ≤600 s，已修复（2026-11-17）**
    - **现象**：2026-11-17 11:52 的 `cmake --build build --config Debug --parallel` 跑了 **15 分 32 秒**仍未结束
      （42 个工程还剩 4 个 exe 没链接完）；此前每次「提交后双配置重建」都被 Debug 拖住。
    - **归因**（MSBuild `/clp:PerformanceSummary` + 分步计时，22 逻辑核）：
      - 关键路径：模块（4 个 `.cppm`）串行前置 **41 s**；单消费端 TU+链接 **10 s**；41 个消费端各自还要跑一次
        模块扫描（`SetModuleDependencies` 406 s 合计，每次加载 36 MiB ifc）。
      - 实测口径（同一棵树，clean-first）：并行 **93–120 s**、**强制串行（`-m:1`）363 s**、Release 177 s。
        两种口径都 <600 s，所以「Debug 天生超预算」不成立。
      - 15 分 32 秒那次是**叠加开销**：调试前刚跑完 Release 全量、紧接着 8 个 `--auto` 全屏测试同跑（吃满 GPU/CPU）；
        编译期 41 个工程各写一份 `vc145.pdb`（`ui_hello` 一份 5.2 MB）全走 `mspdbsrv`；首次往 2.7 GB PDB 写入触发杀软扫描。
      - `ClCompile` 累计 1015 s 不能用「累计 ÷ 并发」推墙钟：它把模块扫描与编译各算一次，并行时单 TU 还会因超线程/降频膨胀。
    - **修复**：
      1. CMake configure 时在**构建目录**写 `build/Directory.Build.rsp`（内容 `/m`）：MSBuild 构建 `build/` 下的工程
         会自动读它，于是**任何入口都并行**。实测 `cmake --build build --config Debug`（不写 `--parallel`）也是 **93 s**。
         仓库根仍然只有 3 个文件，rsp 落在已被 gitignore 的 `build/`。
      2. Debug 调试信息改 `/Z7`（`CMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded`）：编译期不再为 41 个工程各写一份
         PDB，`build/Debug` 3.0 GB → 2.8 GB，编译期不再挤 `mspdbsrv`。
      3. 验收门禁：`python tools/build_time.py`（默认 Debug / clean-first / 预算 600 s），跑完写
         `artifacts/selftest/build_perf.txt`。
    - **判据**：`cmake --build build --config Debug --clean-first` 墙钟 **≤600 s**，41 个 exe 齐；本机 22 逻辑核实测
      **93 / 105 / 120 / 105 / 108 s**（五次，含提交后重建），不带 `--parallel` 同样 93 s，强制串行 `-m:1` 363 s。
    - **证据**：`artifacts/selftest/build_perf.txt`：
      `build_perf config=Debug clean=1 elapsed_s=108 exes=41 cores=22 budget_s=600 pass=1`；
      明细与串行对照见 `docs/BUILD_PERF.md` §10。
    - **仍未做（记账）**：41 次模块扫描 + 41 次链接是剩下地板，要再压到 60 s 以内只能拆模块分区
      （R57 目前是 3 分区，动之前先改规则）。
    - **红线**：同一时刻只允许一个构建（R6/R10）、构建期间不跑 `--auto` 全屏测试；两者叠加会把 ~100 s 拉成 15 分钟。

17. ✅ **UI 布局引擎 v7（架构重整 + Flex 柔性约束 + Flow + Grid + Anchors + 依赖图）—— 已落地（2026-11-17）；
    当日复测发现并修复一处 Grid 测量越界（Debug 断言 `vector subscript out of range`）**
    - **契约来源**：用户下发的《UI 布局引擎重构升级 · 完整终极版契约》（只规定 Facade 与行为语义，
      内部实现由本项目调查后决定）。落地设计、Facade 差异处理、算法复杂度记账：`docs/LAYOUT_V7.md`。
    - **五块**：
      1. **架构重整**：`WidgetFacade`（Node 层：rect/anchors/parent/dependents，无 children）→
         `ComponentFacade`（+ `Add<T>` + 内嵌布局容器）/ `LeafFacade`（编译期无 `Add`）。
         Panel / Button / TextInput / Card 能 Add；Label / Icon / Tag / TextBlock 不能（`Add` 不在基类上）。
         新增 `ui::Panel` / `ui::Icon` / `ui::Tag`；`Add` 是建立父子关系的唯一入口。
      2. **Flex 柔性约束**：`grow + min/max + ideal`，grow 分配后按区间裁剪、差额回流**最多两轮**；
         只有 grow 时与 v6 逐字一致（向后兼容）；min>max / 负值 Debug 报错、Release 按 max/0。
      3. **Flow**：假想宽度折行 → Arrange 按实际宽重算行数并覆盖 Measure 高度；`mainAlign`/`crossAlign`。
      4. **Grid**：`GridTrack{Fixed/Fr/Auto/MinContent/MaxContent}` + `gridColumn/gridRow`（1-based 半开区间）
         + 自动排布；两阶段测量（内容轨道先测、Fr 后分配）；Arrange 按实际尺寸重算。
      5. **Anchors + 依赖图**：6 锚线 + baseline + `fill`/`centerIn`/父哨兵/unset；
         边在**注册阶段展开**（fill→4、centerIn→2）、解绑同步注销；**Kahn 拓扑排序 O(V+E)**；
         任意长度间接环用 DFS 三色检出，Debug 抛错带环路径、Release 全部 unset 降级流式。
    - **硬性禁止**（摘要）：只有布局容器能 Add；`setParent/attach`；父哨兵隐式转组件；
      `fill = anchors.left`；while 反复扫边；只检直接反边；解绑后残留边；求解期动态展开边；
      Release 遇环崩溃；循环引用持有；Measure 阶段假设锚点尺寸；Flow/Grid 沿用 Measure 高度；
      写 NaN；grow+min/max 无限二次分配。
    - **判据**：契约 §4 全部用例（主场景 / 架构层 / Flex 专项 / Flow 专项 / Grid 专项 / Anchors 10 项 /
      依赖图 5 项 / 边界 4 项）在 `ui_layout_v7_test` 里全绿，证据 `artifacts/selftest/layout_v7.txt`；
      `ui_layout_grow_test` / `ui_facade_size_test` / `ui_primitives_test` / `ui_gallery` 不回归。
    - **实测（2026-11-17）**：
      - 构建：Release 全量 **exit 0**、Debug 全量 **exit 0**（双配置 41 exe 全出）。
      - 断言：`ui_layout_v7_test` **23 条 criterion 全 pass=1**（`artifacts/selftest/layout_v7.txt`），
        其中 8 条是**编译期**守门（`Leaf 没有 Add` / `fill = anchors.left` / `parent` 转组件指针
        全部 static_assert 成"必须不成立"）。
      - 复杂度：200 节点 `fill` 长链首帧整树 **≈17.8 ms**（线性；阈值 200 ms 兜底）。
      - 回归：`ui_layout_grow_test`（grow 7 条）、`ui_gallery`、`ui_split_view/ui_virtual_list/
        ui_tree_view/ui_menu/ui_overlay/ui_step8/ui_scrollbar_controls/ui_spin_button/ui_canvas/
        ui_animation/ui_theme/ui_input` 全部 rc=0（Release），`ui_layout_v7_test`/`ui_gallery`
        Debug 亦 rc=0。
      - **四条曾红、现已全部转绿（2026-11-19）**——四条都与 Grid 崩溃无关，各自根因与修法：
        1. `ui_facade_size_test`（`criterion=content`）→ **RowLayout 交叉轴口径错了**：v7 把
           "未写高度"实现成"撑满行高"，把单行按钮/标签拉到兄弟的最高行高。改成
           **未写高 = 自身固有高**（宽度定后再量高，纯占位如 Spacer 无固有高才退回撑满），
           显式 `Auto` 才撑满。`Slot` 加 `heightIntrinsic` 标记区分三种来源。
        2. `ui_primitives_test`（`Skeleton shimmer intermediate=0`）→ **无限动画注册进了没人
           Pump 的运行时**：场景构建在帧作用域之外（`CurrentRuntime()==nullptr`），
           `animate_for` 于是挂到全局 `AnimationRuntime::Instance()`，值永远停在 0。
           修法：`UiHost::AddSceneComponent` 里用 `ScopedCurrentRuntime(&animationRuntime_)`
           包住 `AttachAnimationSystem`，挂载期的动画一律进本宿主 runtime。
        3. `ui_date_picker_test`（dark 下 `popup=#FFFFFF`）→ **弹层表面没做绘制期角色映射**：
           `DrawPopupSurface` 直接用构造期 `tokens.popover`，运行期切主题后仍是旧值。
           修法：填充与描边都过 `ResolveThemeColor`（与 `DrawSurfaceBorder` 同口径）。
        4. `ui_color_picker_test`（`zorder`：`panel=(708,-22,...)`、`borderPixel=#000000`）→
           主要是**探针写错了**：采样点落在弹层盖不住的边框段、且用"亮而不白"猜颜色；
           改成先用 `PickForTest` 确认"关着时命中诊断浮层"、再在弹层覆盖范围内按 token
           边框色扫描，并把 anchor 抬到面板顶部让弹层真的压住下边框。产物断言保留原判据。
    - **性能判据的两个环境前提（写进验收前必查）**：
      - **电源方案一律保持系统默认「平衡」，禁止改成「高性能」（用户明令，2026-11-19）**。
        平衡方案 `PROCTHROTTLEMIN=5%`，冷机头一两分钟里时钟还没拉起，首次跑 `dp/cp` 会看到
        3.2–5.3 ms；**预热一轮（第一次结果丢掉）后立刻回到稳态**，同一份二进制在平衡方案下
        实测：`dp` Release 7 连跑峰值 1.91/2.08/2.10/2.32/2.43/2.66/2.99 ms、
        Debug 2.67 ms；`cp` Release 1.62–1.90 ms、Debug 2.30 ms，全部 `over=0`。
        结论：3 ms 断言在**平衡方案 + 预热**下成立，不需要也不允许动电源方案；
        顶到 3 ms 的是冷机时钟坡道，不是代码（已 A/B 证明）。
      - **弹层第一次真正绘制的那一帧单列**（建 D2D 管线 + 阴影位图/高斯核着色器，
        实测 `engine≈2.0 + EndDraw≈2.0 ms`），与进程首帧同类，沿用既有
        `excludeOverFrames` 机制不计预算；其后每帧稳定 1.3–2.3 ms（Release）/
        1.8–2.6 ms（Debug）。
      - **预算口径 = 产品 UI 帧，扣掉测试自己打开的右上角诊断浮层**
        （`cp/dp` 的 `config.showDiagnostics = true` 只为了 zorder 探针；host 里
        `FramePhaseTimes::diagnostics` 的注释本来就写着"诊断用，不参与预算判定"）。
        实测该浮层在 Debug 里占 0.9–1.3 ms，不扣掉就是拿"测试仪表的开销"判产品超预算。
        判据改为 `productCpu = LastFrameCpuMs − phases.diagnostics > 3.0`，
        原始峰值仍记录并打印（证据行新增 `peakProductCpuMs=` 字段，`peakCpuMs=` 保留原值）。
        A/B 依据：改口径前 Debug `cp` 连续 3 次里 2 次红（HEAD 未改任何代码也一样：
        3.141 / 2.670 / 3.269），改后 8 连跑峰值 2.12–2.86 全绿；Release `cp` 1.43–1.92、
        `dp` 2.13–2.24，全部 `over=0`。
    - **落地时被契约逼出来的 6 个修正**（都已写进 `docs/LAYOUT_V7.md`）：
      1. `node.anchors.left` 作右值必须表示**本节点自己的边**（原实现返回"绑到了谁"，
         `btn.anchors.left = root.anchors.left + 10` 语义就错了）→ `AnchorLine` 记 owner。
      2. `a.anchors.baseline = b.anchors.baseline` 会被**隐式拷贝赋值**抢走（拷槽指针、不建边）
         → 显式定义 `operator=(const AnchorLine&)` 为"绑定"。
      3. `Container` 也要有 `anchors`（`root.anchors.left`），但把 `anchors::Set` 作值成员会让
         导入方报 MSVC **C2079**（导出模块时类体内实例化嵌套命名空间类型）→ 懒分配 `Set*` +
         `Set&` 引用成员。
      4. `ChildMeasureWidth/Height` 原先不认 R62 的 `width/height` 与 `min/max`：
         `.width = 120` 的 Tag 在 Flow 里被当成内容宽（折行算错）、容器 `maxWidth=500` 仍按 964 折行
         → 测量优先级改为 **显式尺寸 > ideal > preferred**，且先夹 min/max 再量高。
      5. 锚点求解的"定宽/定高"分支漏了 `HCenter/VCenter/Baseline`（`centerIn` + 显式尺寸的弹窗
         根本居中不了）→ 补齐；NaN 兜底改为**逐轴**，一个坏偏移不再吞掉另一条正确锚边。
      6. **[崩溃修复] Grid 的测量与排布各写了一套自动排布**：`PreferredWidth/PreferredHeight`
         用的是"只自增、不回绕"的游标（`row = autoRow++`），`rows={Auto,Auto}` 配 3 个自动子项
         时游标走到索引 2，`rowHeights[2]`（size 2）越界。Debug 走 `_STL_VERIFY` 弹
         "Debug Assertion Failed: vector subscript out of range"，**Release 静默踩内存**（所以
         首轮 Release 全绿完全没暴露）。修复：抽出唯一的 `detail::ResolveGridPlacements`
         （显式先占位 → 按 Add 序找第一个空位 → 网格满压最后一格），Measure 与 Arrange 共用；
         同时补 `detail::NormalizeGridTracks`（轨道为空时列补 `Fr(1)`、行补 `Auto`），
         否则 `Add<ui::Grid>({})` 会索引空的 `spec.columns/rows`——同一类越界的第二个入口。
      7. **[回归修复] `Row` 交叉轴把"未写高度"当成了"撑满行高"**：单行里的按钮/标签被拉到
         兄弟的最高行高（`ui_facade_size_test` 的 `content` 判据由此失真）。改为三段语义：
         固定高/`Inherit` 用数值、显式 `Auto` 撑满、**未写 = 自身固有高**（宽度定后再量，
         纯占位无固有高才退回撑满）。
    - **复测证据（2026-11-17 晚，重启后）**：
      - 症状：用户双击 `build\Debug\ui_layout_v7_test.exe` 弹 CRT 断言框（模态，挂住进程）。
      - 定位手段：`deps/utils/fatal_trap.hpp`（新增）——把 CRT 报告钩子/invalid-parameter/
        purecall/terminate/SEH 全部改成「写证据 + `TerminateProcess` 非 0 退出（3=断言、4=SEH）」，
        并用 DbgHelp 就地符号化调用栈。**本机没有 cdb/windbg，这是唯一能拿到越界行号的途径**。
        首次运行即打印：`#02 vector:2021 std::vector<float>::operator[]` →
        `#03 app.hpp:1709 Container::PreferredHeight` → `#04 ChildMeasureHeight` →
        `#05 ColumnLayout::Arrange`，退出码 3。所有 `src/tests/*.cpp` 都已包含该头（不再需要人点弹窗）。
      - 修复后：Debug/Release `--auto` 均 **rc=0**，23 条 criterion 全 pass=1；视口矩阵
        （960x640 / 800x600 / 1280x720 / 1920x1080 / 2560x1440 / 1024x1400）与 64 步
        `WM_MOUSEMOVE` hover 扫掠全 rc=0。

18. **D3.2 `width/height` 的 `using` 方案已证伪，机制查清（2026-12-01，勿再尝试）**
    - 旧说法（`docs/FACADE_MIGRATION.md` 原文「using 仍解析到 Options 的同名成员」）**不准确**。
    - 实测证据（HEAD `58604d8`，Release，`ui_facade_size_test` 临时探针，已全部回退）：
      - `cdb dt -v ui_facade_size_test!fusion::ui::Button`：`WidgetFacade::width` **全类只有一份**，
        `WidgetFacade` 内 `+0xB28`（绝对 `+0xB30`）；`sizeof(Button)=9112 < 2x sizeof(WidgetFacade)=15616`
        -> **不是两份基类子对象**；
      - `&b.width - (char*)b = 0xB28`，比正确地址**少 8 字节**（= `WidgetFacade` 相对 `Button` 的基类偏移）；
      - 写入 `b.width = 240` 后 `WidthSpec()` 仍为 0（写进 `idealHeight` 尾部：布局不动且静默踩内存）；
      - 对照：`&b.bounds == &base.bounds`（`sameBounds=1`）；显式
        `static_cast<WidgetFacade&>(b).width = 300` 后 `WidthSpec()=300`（基类路径正常）；
      - 最小复现（单 TU、同样的多重继承链 + 同名遮蔽者）：`&b.width == &base.width`，偏移正确
        -> 差异只在**模块化 TU**。
    - 机制：MSVC 在模块化 TU 下对「`using` 引入中间基类数据成员」的访问**漏加基类偏移**（8 字节）。
    - 现状：保留同名引用成员方案（`Property<Size&>& width;` + 构造列表绑定）；**不要再试 using**。
    - 守卫：`ui_facade_size_test` 新增运行时判据 `width_identity`
      （`&b.width == &static_cast<const WidgetFacade&>(b).width`，height 同理），编译期判据抓不到它。
    - 工具记录：本机**有** cdb —— `D:\Windows Kits\10\Debuggers\x64\cdb.exe`（旧记录「本机没有 cdb/windbg」作废）。
    - 未验证：把 `WidgetFacade` 改成 `virtual` 继承能否绕开该 codegen 路径（理论上走 vbase offset，
      但会改 ABI/布局，需单独 A/B + 全量测试；本轮未做）。
    - 已提交（2026-12-02）：Visual Studio Developer Community #11189382
      https://developercommunity.visualstudio.com/t/MSVC-C20-modules-omit-base-offset-for/11189382
      报告正文（英文）与最小复现：`docs/BUG_MODULES_USING_OFFSET.md`、`docs/repro/modules_using_offset/`。

19. **窗口 resize 闪烁（内容滞后一帧）—— 已修复（2026-12-02，用户实测通过）**
    - 根因：两段时序空隙。① `virtualSurface->Resize()` 会清空正在显示的表面，DWM 在
      Commit 前合成到空白；② 只 Commit 不够，窗口尺寸生效时 DWM 手里仍是旧尺寸表面。
    - 方案（三步缺一不可，详见 `docs/PERF_PITFALLS.md` 第十二条修订）：
      WM_NCCALCSIZE 三路握手（等 applied 达标）+ virtualSurface/backSurface 复用双缓冲
      + Commit 后 `DwmFlush()`。
    - 验收：用户实测不闪；`ui_gallery`/`ui_facade_size_test`/`ui_primitives_test` rc=0；
      关窗探针 `readyMs=152.9 closeMs=60.4 exit=0 pass=1`；`fusion_window` 关窗 exit=0
    - 注意：`DwmFlush` 在渲染线程、仅 resize 帧调用；双缓冲**每帧新建 pending 表面**。
      复用版（back 只建一次）实测会重新闪（尺寸跟踪错位），不要退回复用。

## 3. 验收命令

```powershell
python tools/check_encoding.py                 # files with mojibake: 0
python tools/strip_std_includes.py --check     # std 文本包含残留：removed=0（R0）
cmake --build build --config Release           # Ninja Multi-Config，不需要 --parallel
build\Release\ui_layout_v7_test.exe --auto            # 布局 v7（契约 §4，写 artifacts/selftest/layout_v7.txt）
build\Release\ui_layout_grow_test.exe --auto          # grow 向后兼容（7 条）
build\Release\ui_gallery.exe --auto --exit-after-tests
build\Release\ui_animation_test.exe --auto --exit-after-tests
build\Release\ui_scrollbar_controls_test.exe --auto --exit-after-tests
build\Release\ui_property_subscribers_test.exe --auto # R4 订阅槽无上限（19 条）
```

## 阶段 3/4：Facade 大重构（进行中）

迁移配方见 `docs/FACADE_MIGRATION.md`。进度：

- [x] 阶段 1：Property 三合一（R62）+ Facade 骨架 + `StoreSilently/MutateSilently`
- [x] 阶段 2：Add 双路径（`AdoptWidget` / `AddComponent`）+ `ComponentContext` 复用 `WidgetContext`
- [x] 阶段 2b：`ui::TextBlock` 迁移（样板）
- [x] 阶段 3a：`ui::Separator` 迁移（最简样板）
- [x] 阶段 3b：Separator / Skeleton / Badge / Kbd / Label / Empty / Alert / Toast / Tooltip
      / Avatar / Spinner / Pagination / ProgressBar / Slider / Breadcrumb / RadioButton
      / Knob / Checkbox / Switch / ImageFrame / ChipStrip / ExpandableNote / Tag
      （23 个，TextBlock 另算第 1 个）
### 阶段 3 结论（27 个控件全部有了去处）

- **23 个**已迁到 FacadeBase；
- **Icon** 保留为预置包装（原因见 docs/FACADE_MIGRATION.md §5：字段名 `glyph/size/color`
  与 TextBlock 的 `text/fontSize/accentColor` 不同，改就是需求变更）；
- **MenuBar / OverlayTrigger / Command** 是 Component，并入阶段 4。

- [ ] 阶段 3c：其余 4 个 —— Icon / MenuBar / OverlayTrigger / Command
      · Icon：包装 TextBlock 但字段名不同（glyph/size/color vs text/fontSize/accentColor），
        不能直接套 FacadeBase（会让 `Add<Icon>({ .glyph = ... })` 失效），
        需要先给 TextBlock 组件加"图标模式"或单独设计映射；
      · MenuBar / OverlayTrigger / Command：交互/浮层型，本质是 Component，
        并入阶段 4 的 Component 批次一起做更合理。
      （每个约 6 次工具调用，按 docs/FACADE_MIGRATION.md 逐个走）
- 备注：`Icon`/`Tag` 是"包装另一个组件"（Icon→TextBlock、Tag→Badge）且 Options 不同，
  要单独设计映射，不能直接套 FacadeBase。
- [x] 阶段 4a-4e：Component —— Card / Panel / ScrollArea / ToggleButton / Button / TextInput / ListBox / ImageButton / ComboBox / Select / Tabs / Table / Popover / Dialog / AlertDialog / DropdownMenu / ContextMenu / Combobox / MenuBar（18/18 ✅）
- [ ] 阶段 4：18 个 Component（`kAcceptsChildren=true` + 外壳 `Add`）、11 个直连 WidgetFacade
- [ ] 阶段 4b：删 `widget_cell.hpp`、`Raw()`、手写视图、`ui::`/`fusion::ui::` 双命名空间

已知既有抖动（与本次重构无关，基线同样复现）：`ui_split_view_test` 的 `split_drag maxErr=47`
（真实鼠标 20 点采样的 80ms 窗口在机器繁忙时差一帧）、`ui_step8_test` 是交互式 demo 无自动用例。

## 已知抖动：ui_lifecycle_test 的动画 owner 悬空崩溃（**既有**，非重构引入）

**最新证据（对照实验）**：session 起点 `7eb3f70`（本次重构开始**之前**）单独构建
`ui_lifecycle_test` 连跑 10 次 → **1 次 SIGSEGV、1 次 rc=1**，栈与本仓库当前完全一致。
结论：这是**既有**缺陷 + 本机敏感，不是 Facade 重构引入的；它同一提交两次跑结果不同，
所以**不适合当验收判据**（与 `ui_split_view_test`、`ui_primitives_test` 的性能判据同类）。

### 机理（栈已固定）
```
Property<bool>::PeekCopy ← Property<bool>::operator bool ← UIComponent::Visible
 ← UIComponent::VisibleInHierarchy ← UiHost 的 ownerVisibility_ lambda
 ← AnimationRuntime::HasActive ← UiHost::NeedsContinuousRedraw ← RenderThreadMain
```
`AnimationRuntime::tracks_` 是裸 `std::vector<Track>`：渲染线程在 `HasActive()` 里遍历并
经 `ownerVisibility_` **解引用 `track.owner`**，UI 线程同时 `push_back`/`clear`/`DetachOwner`。
`~UIComponent()` 的 detach 钩子只保证"已析构的 owner 被标记"，挡不住并发读。

### 我试过但**没有**采用的做法
给 `tracks_` 加 `shared_mutex` + 在 `HasActive` 里按墓碑跳过 owner：改动完成后 lifecycle
仍然崩（2/7），说明观察到的崩溃**不在** tracks_ 的遍历竞态上（更可能在
`VisibleInHierarchy` 沿 `parent_` 走到的**已析构父节点**上）。没有证据能证明它有效，
所以没有提交——按"不引入未验证改动"的规矩退回。

### 建议的正解方向
宿主注入的 `ownerVisibility_` 不该解引用 owner（把"我在不在视口里"做成
**owner → bool 的弱注册表**，销毁时注销；查询只查表不解引用），或让
`VisibleInHierarchy` 改为查场景图快照而不是沿裸 `parent_` 指针走。这是一项独立任务。

## 原记录（保留：机制分析仍然成立）

**证据**（干净树 = `ed372e5`，未含任何未提交改动）：`ui_lifecycle_test` 连跑 8 次
**2 次 0xC0000409 / SIGSEGV**，栈固定：

```
Property<bool>::PeekCopy ← Property<bool>::operator bool ← UIComponent::Visible
 ← UIComponent::VisibleInHierarchy ← UiHost 的 ownerVisibility_ lambda
 ← AnimationRuntime::HasActive ← UiHost::NeedsContinuousRedraw ← RenderThreadMain
```

**机理**：`AnimationRuntime::tracks_` 是裸 `std::vector<Track>`——
渲染线程在 `HasActive()` 里遍历并解引用 `track.owner`，UI 线程同时在
`push_back`/`clear`/`DetachOwner`。`~UIComponent()` 的 detach 钩子只保证
"已析构的 owner 被标记"，挡不住**正在析构**那一刻的并发读。

**影响**：所有"动态删除控件 + 无限动画"的场景（lifecycle / gallery 删页）都可能命中；
它让验收数字不可靠（同一提交两次跑结果不同）。

**修法（下一轮优先做）**：给 `tracks_` 加一把读多写少的锁（或改成"发布不可变快照"），
`HasActive` 只读快照；`DetachOwner` 与 `push_back` 走写锁。改完用 lifecycle 连跑 20 次
作为判据（目标 20/20）。

### 阶段 4 剩余两个的工作笔记（已验证有效，DropdownMenu/ContextMenu 已按此完成）

**DropdownMenu / ContextMenu**：菜单 facade 里有 **11 个探针视图**（`itemRects` /
`shortcutRects` / `hoveredItem` / `submenuRect` / `submenuChildRect` …），全部依赖
`Raw()` + `widget->`。本轮我试图整块替换 facade，结果把这些视图连带删掉，
overlay 测试立刻报 `itemRects 不是成员`。
**下一轮做法**：只改"类声明 + 构造函数 + 尾部成员"三处，**视图区一个字都不动**，
把 `Raw()` 改成返回 `Impl()` 的地址即可（其余照旧）。

### 阶段 4 收尾清单（下一轮从这里继续）

**先做（1 个）**
- [x] `MenuBar`（`456ede5`）：组件 `overlays/menu_bar.hpp` 的 `items_` 是裸 vector、`bandActive` 已是
      公开 Property。迁移点在"items 要变成 Options 里的 Property + 三个回调收进 Events"
      （`onOpened` / `onClosed` / `onTriggered`）。外壳的 `items` 是可写视图、`bandActive` 只读。

**再做（7 个直连 facade，无独立组件）**
`Command` / `Icon`（已定为预置包装例外）/ `Input` / `OverlayTrigger` / `ScrollBar` /
`Spacer`（无组件）/ `Textarea`
——这批要么是"薄转发"，要么根本没有底层组件，**不需要 FacadeBase**；
按 `docs/FACADE_MIGRATION.md §5 例外清单`的口径逐个判断，能删的手写视图先删。

**最后（删旧结构）**
1. 删 `deps/utils/widget_cell.hpp`（确认已无引用）；
2. 清掉各处 `Raw()`（现在只剩视图里的转发用途）；
3. 收口 `ui::` / `fusion::ui::` 双命名空间；
4. 复查 `docs/FACADE_MIGRATION.md` 的坑 1–9 是否都已固化进代码或注释。

### 阶段 4 薄转发批次：现状分类（本轮普查）

| 控件 | 当前位置 | 底层组件 | 迁移要点 |
|---|---|---|---|
| `Command` | facades_overlay.hpp | `overlay::CommandPalette` | ✅ 已迁（`d79ede0`，浮层模板） |
| `ScrollBar` | facades.hpp:417 | `detail::ScrollBar` | ✅ 已迁（`b6142a0`）—— Options 合并为 `orientation/value/pageSize/width/height` + 内部 `vertical/overlay/alwaysVisible`，Adapter 仍在 facade 但改读 Options |
| `Input` | facades_input.hpp:57 | `detail::InputField` | ✅ 已迁（`1c338e4`）—— format 经 Options 构造前注入（同 Textarea） |
| `Textarea` | facades_input.hpp:178 | `detail::Textarea` | ✅ 已迁（`bee7e38`）—— format 经 Options 构造前注入 |
| `OverlayTrigger` | facades_overlay.hpp:76 | `overlay::OverlayTrigger` | ✅ 已迁（`c50adf9`） |
| `Icon` | facades_primitives.hpp | `detail::TextBlock` | 预置包装例外（§5），不改 |
| `Spacer` | facades.hpp:678 | 无 | 无 Options 可托管，不改 |

**薄转发批次已全部收口**（Command / OverlayTrigger / ScrollBar / Textarea / Input 已迁；Icon 预置包装、Spacer 无组件，按 §5 不改）。

### 最后一件事：删旧结构
1. 删 `deps/utils/widget_cell.hpp`；
2. 清残留 `Raw()`（现在基本只剩各处视图转发）；
3. 收口 `ui::` / `fusion::ui::` 双命名空间；
4. 复查坑 1–11 是否都已固化。

### Textarea 迁移失败记录（本轮回退，下一轮重做）

尝试把 `Textarea` 迁到 FacadeBase 后，`ui_input_test` 报
**`textarea.overflow` / `textarea.scroll` 两条失败**（其余全过）。
现象是"高度/滚动"链路，怀疑点（按可能性排序）：

1. `Options` 里我把 `text` 放到 `placeholder` 前面，而调用点写的是
   `.placeholder → .text`——C5337 是 0，但**初始化顺序**仍是声明顺序，
   如果某处依赖"先 text 后 editable"就可能错位；
2. 基类 `TextInputSurface` 的 `onTextChanged` 回调语义被我改成了
   `[&events]{ events.changed.Emit(); }`，可能与旧的 `Runtime::SetEditable` 时序不同；
3. `SetPreferredHeightSink` / `SetLayoutRequestSink` 的注册顺序。

**重做时的做法**：先只动组件（保留旧 facade），确认 `input` 全绿；再动 facade。
不要一次改两边——这一轮两条链路同时改了，失败点无法二分。

### Textarea 失败根因（本轮用二分法定位）

**方法**：先只动组件（保留旧 facade）→ `ui_input_test pass=1`；再只动 facade
→ `textarea.overflow,textarea.scroll` 失败。**问题一定在 facade 侧的新构造路径。**

**根因**：`Textarea::DesiredHeight()` 用的是
`input_.ContentSize(textWidth)`，而 `input_`（InnerField）在**构造时**就用
`bodyFormat_` 建好了文本布局。我走 "先构造、后 `SetFormats` 注入" 的路子，
`input_` 里那份布局仍建在 `nullptr` format 上 → 量到 0 高度 → 高度被 clamp 到
最小/最大行数之间，溢出与滚动两条断言就挂了。

**结论**：对**高度依赖文本布局**的控件，format 必须在构造期就有，
`SetFormats` 这种"事后补"只对"布局不依赖文本度量"的控件（如 Combobox 的列表项）成立。

**下一步（两种做法，二选一）**：
1. 给 `InnerField`/`InputField` 加 `SetFormats()` 并**重建内部布局**（较干净，但要小心
   已有的 TSF 状态）；
2. 让 facade 在 `Base(...)` 之前把两个 format 塞进 Options（`ComPtr` 字段），
   组件构造期就有——缺点是 Options 里出现 COM 指针。

`Input` 大概率是同一问题（它也走 `DesiredHeight`/宽度度量），一并按上面的结论处理。

### 删旧结构 · 第 1 步结论：`WidgetCell` **不能删**

普查结果（`grep -rn "WidgetCell<"`）：

| 位置 | 用途 | 处置 |
|---|---|---|
| `theme/theme_service.hpp:245` `WidgetCell<Theme> pendingTheme_` | 跨线程主题发布（seqlock 双槽正合适） | **保留**——它不是"facade 提交队列"，是独立的跨线程值传递 |
| `src/tests/widget_cell_bench.cpp` | 专门的写延迟基准 | 保留（删了就没基准了） |
| 若干注释 | 已过时（说"text/accentColor 走 WidgetCell"） | ✅ 本轮全部改写为现状 |

**结论**：`widget_cell.hpp` 继续存在，但**语义收窄**为"跨线程值传递原语"，
不再是 facade 的提交队列。清理动作改为：**把过时注释改对**（本轮已做），
而不是删文件。

### 删旧结构 · 第 2 步结论：残留 `Raw()` 保留（它是 `Impl()` 的一行包装）

普查：`Raw() const` 只剩 **6 处**（Combobox / DropdownMenu / ContextMenu / Command /
TextBlock / MenuBar），全部是 `return static_cast<X*>(&Impl());` 一行。
另 1 处在 `WidgetFacade` 基类（`Raw<T>()`），被 `animate_for` 等泛型路径用，必须留。

它们**不再是"绕过 Options 的旁路"**：手写视图早在阶段 3/4 清光，现在只剩探针/动作
方法里的一次类型还原。删掉能省 6 行，却会让 20 多处调用点改写成 `GetImpl()`，
收益为负——**保留**，并在注释里写清"这是 Impl() 的薄封装，不是老 Raw() 语义"。

### 删旧结构 · 第 3 步评估：命名空间收口**不能一步做完**

`ui` 与 `fusion::ui` 是**两个不同的命名空间**：
- `fusion::ui`（core/components，FusionCore 模块）——组件在 `fusion::ui::detail`；
- `ui`（API 层，全局命名空间下的 UI 命名空间）——facade 在 `ui`，辅助函数在 `ui::detail`。

如果把 API 层整体改到 `fusion::ui`，`ui::detail` 就会**和 `fusion::ui::detail` 撞名**
（`ui::detail::ButtonPalette`/`ResolveFontSize` vs 组件 `detail::TextBlock`…），
而 `ui::detail::` 在仓库里有 **659 处**引用。

**安全路径（分两轮）**：
1. 先把 API 层的辅助命名空间 `ui::detail` 改名 `ui::facade`（659 处机械替换 + 编译验证）；
2. 再把 `namespace ui {` 整体改为 `namespace fusion::ui {`，并在末尾加
   `namespace ui = fusion::ui;`（用户代码 `ui::Button` 不变）。

### 删旧结构 · 第 3 步实测：命名空间收口**比评估更麻烦**（本轮尝试后回退）

本轮实际动手做了"先拆 `ui::detail`"的第一步，失败并回退，原因是**`ui::detail`
不只在 api 层**——它在 **18 个文件**里被定义/使用：

```
api/{app,chrome_window,facades_overlay,frameless_window,layout,widgets}.hpp
export/fusion.core.cppm
core/{animation,events,layer,transition,widget_cell}.hpp
detail/animation_backend.hpp
gfx/canvas.hpp
theme/theme.hpp
components/data/{virtual_list_view,...}.hpp
```

我先只改 api + export 两层并加 `namespace detail = facade;` 过渡别名，编译报
**C2386「detail 已存在」**——因为 `theme.hpp`/`core/*.hpp` 里已经在 `namespace ui`
下开了 `detail`，别名与它们冲突。

**结论**：这不再是"机械改名"，而是**跨 18 个文件、三个层（core/api/组件）的命名空间
重组**。它需要：
1. 一次性把 18 个文件的 `ui::detail` 全部改成 `ui::facade`（含 659 处限定引用）；
2. 才能加别名、再改 `namespace ui` → `fusion::ui`。

**风险**：ADL / 重载决议会随之变化，必须全量构建 + 全部测试 + 画廊截图复核。
**建议**：作为独立任务单开一轮（甚至单独分支），不要在收尾阶段夹带。
本轮改动已全部回退，树保持绿。

## 终验报告（阶段 1–4 完成后，`6da1405` 基线）

### 构建
| 项 | 结果 |
|---|---|
| Release 全量 | **44/44 目标，0 error** |
| Debug 全量 | **0 error** |
| C5337（Options 字段顺序） | **0**（Release / Debug 各验一次） |

### 自动测试（Release，`--auto --exit-after-tests`）
| 测试 | rc | 关键断言 |
|---|---|---|
| `ui_gallery` | 0 | 全页交互自检 |
| `ui_primitives_test` | 0 | `pass=1` |
| `ui_input_test` | 0 | `pass=1 failures=`（空） |
| `ui_overlay_test` | 0 | `pass=1 failures=none` |
| `ui_facade_size_test` | 0 | — |
| `ui_layout_v7_test` | 0 | — |
| `ui_animation_test` | 0 | — |
| `ui_transition_test` | 0 | — |
| `ui_theme_test` | 0 | `pass=1` |
| `ui_property_subscribers_test` | 0 | `pass=1` |
| `ui_api_surface_test` | 0 | — |
| `ui_date_picker_test` / `ui_color_picker_test` / `ui_layout_grow_test` | 0 | — |
| `ui_scrollbar_controls_test` | **0（`start /wait` 连测 3 次 EXITCODE=0）** | 五个控件的 `pass=1`（见 `artifacts/selftest/scrollbar_*.txt`） |

**交互式（不支持 `--auto`，rc=124 是超时不是失败）**：
`ui_menu_test` / `ui_font_test` / `ui_canvas_test` / `ui_step8_test` / `ui_theme_window_test`。

### 关窗探针
`ui_hello.exe`：`readyMs=157.8 closeMs=80.6 exit=0 pass=1`（阈值 <2s）。

### 已知抖动（非回归，判据见 docs/FACADE_MIGRATION.md §4）
- `ui_lifecycle_test`：动画 owner 悬空崩溃，**session 起点提交同样 1/10 崩**；
- `ui_split_view_test` 的 `split_drag maxErr`、`ui_primitives_test` 的 `over peak≈3ms`。

### 唯一未完成项
**命名空间收口**（`ui::` ↔ `fusion::ui::`）：实测需改 18 个文件、659 处引用，
且会改变 ADL/重载决议，必须独立一轮并做全量+截图复核。其余收尾项均已完成或有明确结论。

### 补记：`ui_scrollbar_controls_test` 的 rc=1 是 **MSYS 误报**

首轮终验时 bash 报 `rc=1`，我没有直接采信、也没有当成绿，而是用
`cmd /c "start /wait … & echo EXITCODE=%ERRORLEVEL%"` 连测 **3 次，全部 EXITCODE=0**，
并核对了产物：

```
scrollbar=ComboBox … reserve=8 overlayPass=1 over=0 pass=1
scrollbar=ListBox  … pass=1
scrollbar=Table    … pass=1
```

结论：**GUI 子系统 exe 在 MSYS 下的退出码不可信**（手册里早写过这条，我这次又实践了一次）。
今后凡是 `rc != 0` 的 GUI 测试，一律用 `start /wait` 复核后再下结论。

### 命名空间收口第 2 步：可行性已验证，待执行（下一轮）

**已证事实**
1. **重复命名空间别名合法**（实测 `cl /std:c++23`）：同一作用域内多次
   `namespace ui = fusion::ui;` 不报错 → 每个头可以各自声明一次，不需要统一的"别名头"；
2. 定义侧：`include/` 下 **36 个文件**有 `namespace ui {`；
3. 引用侧：`ui::X` 限定引用遍布 api/core/gfx/theme 与 21 个 src 文件。

**执行步骤（一次性，失败整轮回退）**
1. `include/` 全部 `namespace ui {` → `namespace fusion::ui {`，
   `namespace ui::` → `namespace fusion::ui::`，`} // namespace ui` 同步改注释；
2. 在每个被改文件的开头（`#include` 之后）加：
   ```cpp
   namespace fusion::ui {}      // 前置声明
   namespace ui = fusion::ui;   // 兼容别名（用户代码 ui::Button 不变）
   ```
   因为别名重复合法，各头互相包含也不会冲突；
3. 全量 Release + Debug 构建；`grep -c C5337` 必须为 0；
4. 跑终验那 13 项 + 关窗探针；
5. 任何一项红 → `git checkout -- include src` 整体回退，并把失败点记进本条。

**已知风险**
- `fusion::ui` 里已有 `detail`（组件）与 `facade`（原 ui::detail）两个子命名空间，
  合并后名字不冲突；但 `using namespace` 带来的重载集合会变大，可能出现**歧义调用**；
- 用户的 `ui::detail::X`（若有外部代码）会经由别名继续可用。

### 收口第 2 步实测失败（回退）：**非限定 `detail::` 的歧义**是真正的拦路虎

本轮按方案执行了改名（39 个文件），编译在 `fusion.core.cppm(66)` 与
`core/events.hpp(192)` 等处炸掉，根因不是别名，而是：

> 合并后 `fusion::ui` 里同时存在 `detail`（组件命名空间）与 `facade`（原 `ui::detail`），
> 于是文件里那些**非限定**的 `detail::X` 从"指向 api 的 detail"变成了"指向组件 detail"。

实测规模：14 个文件里 **154 处**裸 `detail::`（app.hpp 64、widgets.hpp 26、
facades_overlay.hpp 15…），而且它们**语义混杂**——有的指 api 的，有的确实指组件的。

**正确顺序（下一轮照此做）**：
1. **先**在每个文件里把裸 `detail::` 改成明确的 `facade::`（api 侧）或
   `fusion::ui::detail::`（组件侧）——逐处判定，不能批量替换；
2. 确认 `grep -c "detail::"` 后每处的归属都明确，再执行命名空间合并；
3. 最后才是别名 + 全量验证。

本轮改名已整体回退，树保持绿（模块编译 0 error）。

### 收口第 2 步第二次实测：仍失败，但失败点已收敛到 3 个明确问题

本轮在前置（裸 `detail::` 显式化）完成后重试合并（39 个文件），报错从"满地开花"
收敛到三类：

1. **`fusion.core.cppm(66)`**：`namespace detail { using namespace ::ui::detail; }`
   这个"转发块"在合并后与组件命名空间 `fusion::ui::detail` 撞名；
   **改法**：删掉该转发块（`PropertyAccess` 等已可直接用 `common::detail::`）。
2. **`ui::detail::X` 的限定引用**（23 个文件）：它们指的是 api 的 detail，
   在合并前必须先改成 `ui::facade::X`。本轮我批量改时把
   `fusion::ui::detail::X`（组件）也误伤成了 `facade::`（正则的负向断言不可靠，
   因为字符串里同时出现 `fusion::ui::detail::` 与 `ui::detail::`）。
   **改法**：换成"按命名空间栈判定"的脚本（第 48 轮那套），而不是正则前后瞻。
3. **`platform/ui_window.hpp`** 里 `pendingBind` 用了 `ui::detail::TextInput`，
   实为 facade 类型 `ui::TextInput`（合并后是 `fusion::ui::TextInput`）。
   **改法**：逐个核对这处到底是组件还是 facade。

三次尝试的共同教训：**正则不足以表达命名空间归属**，必须用命名空间栈。
本轮改动已全部回退，树保持绿（模块编译 0 error）。

**建议**：这一步单独开一轮，按上述 1→2→3 顺序处理，每步单独编译验证。

### 收口第 2 步第三次实测：**结论已确定** —— 建议降级为独立立项

第三次尝试（去掉 `detail` 别名 + 正则修 `ui::detail::`）仍然失败，且失败模式与前两次
同源：**`namespace fusion::ui` 里的裸 `detail::` 一律解析到组件命名空间**，
而 api 代码里几乎所有裸 `detail::` 都指 `facade`。

逐个错误清单（这轮又暴露 2 处新的：`g_propertyBatchDepth` / `g_propertyBatchPending`）
说明这是**地毯式**问题，不是零星几处：合并后 `fusion::ui` 同时容纳
"组件 detail" 与 "api facade"，而 api 代码里裸 `detail::` 的意图**无法用文本规则判定**。

**结论（三次实测支撑）**：
- 这件事**不适合**在"收尾"阶段用批量脚本完成；
- 正确做法是：先让 api 代码**全部显式写 `facade::`**（不含任何裸 `detail::`），
  再合并。这需要一个"编译驱动"的过程（改一批 → 编译 → 看剩余错误 → 再改），
  逐文件收敛，而不是一次性脚本。

**建议**：把"命名空间收口"从本次计划中**拆出为独立立项**，本次阶段 1–4 以
"46 个控件迁移完成 + 终验全绿 + 12 条坑位规则固化"收尾。三次实测记录已足够
让后续接手者一次做对。

本轮改动全部回退，模块编译 0 error。

### 收口第 2 步：机制已彻底查清（第 50 轮补充，供后续立项）

第 50 轮本想"逐文件推进"，查出最后一块拼图：

**`fusion::ui::detail::g_propertyBatch*` 之所以能用，是因为 `core.cppm` 里那个
转发块 `namespace detail { using namespace ::ui::detail; }`** —— 它把 api 的
`facade` 内容**注入**到了组件的 `fusion::ui::detail` 里。合并后这条注入链断掉，
`app.hpp` 里那 4 处 `fusion::ui::detail::g_propertyBatch*` 全部失效。

**完整映射表（合并时必须逐项处理）**：

| 原写法 | 现在真相 | 合并后应写 |
|---|---|---|
| `ui::detail::X` | `ui::facade::X` | `fusion::ui::facade::X` |
| `fusion::ui::detail::g_propertyBatch*` 等 | 其实是 facade 的（靠 using 注入） | `fusion::ui::facade::*` |
| `fusion::ui::detail::TextBlock` 等 | 真是组件的 | `fusion::ui::detail::*` |
| `ui::TextBlock`（facade） | 顶层 | `fusion::ui::TextBlock` |

**结论**：合并的技术账已经算清（4 类映射 + 23 个文件 + 约 260 处），
剩下的纯粹是"按映射表逐处改 + 每批编译验证"的体力活。

### 批 3 实测（第 54 轮）：错误从 39 收敛到 4，但仍未收敛完，已回退

本轮在批 1/2 基础上执行合并，并按"删注入块 → 改 `fusion::ui::detail::` 引用"逐轮收敛：
39 处 → 127 处修正 → 3 处 → 75 处 → 剩 4 处（`g_animationDetachHook`、`TextBlock` 等）。

**关键教训**：最后的 4 处是**过度修正**——我的"组件名白名单"（扫 `include/fusion/ui/components`
下的 `class X`）没能覆盖全部组件声明形式，导致组件的符号被误判成 facade。

**正确做法**：不要用"名字白名单"猜归属，改为**让编译器回答**：
1. 合并后编译；
2. 对每个 `"X" 不是 fusion::ui::detail 的成员` 与 `"X" 不是 fusion::ui::facade 的成员`
   错误，**按错误方向**机械地改另一侧（编译器已经告诉你正确答案）；
3. 重复直到 0 error。这是纯机械收敛，不需要任何启发式规则。

批 1/2 的成果（`0495128`、`84ca7a4`）已保留且全绿；批 3 整体回退，树保持绿。

### 批 3 第 55 轮：自动收敛脚本已跑通，但未到 0（已回退）

按"编译器指方向"写了自动收敛脚本（解析 C2039 的符号名 → 改另一侧 → 重编 → 循环）：

| 迭代 | errors |
|---|---|
| 0 | 102 |
| 1 | 99（修 19） |
| 2 | 104（修 10） |
| 3 | 41（修 9） |

随后清掉残留的 `namespace detail = facade;` 别名，降到 **40** 且不再下降——
剩余全是 **C3878/C2760/C2059 语法错误**，没有符号名可解析，说明是**结构性问题**：
脚本在每个文件头部插入的 `namespace fusion::ui {}` 前置声明，在若干文件里落到了
不合理的位置（例如已处于某个命名空间内部），导致 `namespace` 关键字出现在表达式位置。

**下一轮的正确做法**：
1. **不要**给每个文件插 `namespace fusion::ui {}`——改为**统一只在一处**（`fusion.core.cppm`
   的 `import :base;` 之后）做前置声明 + 别名，其余文件直接写 `namespace fusion::ui {`；
2. 若某文件先于别名使用 `ui::`，再把该文件单独 include 别名头；
3. 这样可避免"39 个文件各插一段"带来的位置风险。

批 1/2 成果保留（`0495128`、`84ca7a4`），批 3 回退，树保持绿（模块编译 0 error）。

### 批 3 第 56 轮：单点别名也没解决 —— 卡点已定位到 2 个具体位置

按上一轮方案改成"单点别名"（新建 `ns_alias.hpp`，只在 `ui_component.hpp` 首个 include）
再跑自动收敛，结果与上轮**完全相同**（102→99→104→41，之后不动）。说明卡点与
"别名插在哪"无关，而是**两处结构性位置**：

1. `core/ui_component.hpp(52)`：`namespace detail {` 落在**全局作用域**（列 0），
   因为该文件原本就有 `namespace fusion::ui {`，我的 `namespace ui {` → `fusion::ui {`
   改名让它多了一层/错位；正确做法是把这个块并进已有的 `namespace fusion::ui`，
   而不是靠改名。
2. `api/app.hpp(1340)`：`fusion::ui::detail::PropertyDispatchScope` 实为 facade 符号，
   但它的错误是 C3878 级联（不是 C2039），自动收敛脚本抓不到 → 需要**先修 1**，
   让错误重新变成可解析的 C2039 形式。

**结论**：自动收敛脚本对"级联语法错误"无能为力；必须**先手工修好结构性错位**
（第 1 条），让编译器重新输出带符号名的错误，再交给脚本收敛。

批 1/2 成果保留（`0495128`、`84ca7a4`），批 3 回退，树保持绿。

### 批 3 第 57 轮：定位结果**推翻**了上一轮的假设（重要）

上一轮我把 `ui_component.hpp(52)` 判为"命名空间错位"，本轮逐行核对后**推翻了它**：

- `:29` `namespace ui::facade { class LayerHost; }` → 合并后是 `fusion::ui::facade` ✓
- `:33` `namespace fusion::ui {` → 组件命名空间 ✓
- `:50` `namespace detail {` → 位于 `:33` 之内，即 `fusion::ui::detail` ✓

三处**都是对的**，不存在错位。所以 C2757 的来源另有其人——很可能是**某个文件里
残留的 `namespace detail = facade;` 别名**（第 45 轮加的，分布在多个文件里），
合并后它会落在 `fusion::ui` 内，与真实的 `detail` 命名空间冲突。

**下一轮第一件事**：`grep -rn "detail = facade" include/`，把所有残留别名清干净，
再合并。这一步是**纯机械且可验证**的（清完 grep 为 0），不涉及猜测。

批 1/2 成果保留（`0495128`、`84ca7a4`），本轮无代码改动，树保持绿。

### 批 3 第 58 轮：C2757 已消除，剩余为**级联语法错误**（暂回退）

本轮按上轮结论执行：清掉残留 `detail = facade` 别名 → 单点别名头 → 合并 → 自动收敛。

结果：**C2757 消失**（证明"别名残留"确实是它的原因），但收敛仍停在 **40 个错误**，
且全部是 C3878/C2760/C2059 级联语法错误，定位到两处：

- `api/app.hpp(1340/1346/1349/1356)`：`fusion::ui::detail::PropertyDispatchScope`——符号属 facade；
- `api/facades_input.hpp(131/132/207/209)`：`input_facade::BodyFormat/IconFormat`——
  说明 `namespace input_facade`（ui 的嵌套命名空间）与 `namespace fusion::ui` 的
  合并顺序/可见性有问题。

**这两个都不再是"猜"，而是有明确文件行号的待修点。** 下一步只需：
1. 把 `PropertyDispatchScope` 等 facade 符号的引用改到 `facade::`（脚本因级联错误抓不到，
   需手工点掉这几处，让错误重回"干净"的 C2039 形态）；
2. 检查 `input_facade` 命名空间在合并后的定义位置。

本轮改动已回退，树保持绿（模块编译 0 error）。批 1/2 成果保留。

### 批 3 第 59 轮：错误降到 87，但仍有 2 类新问题（已回退）

本轮"合并 + 手工点修 16 个 facade 符号"，错误从 102 降到 **87**，并暴露 2 个新问题：

1. `app.hpp(660)`：`DefaultPropertyDispatchQueue()` —— **又漏了一个 facade 符号**
   （我的手工清单不可能穷举，这正是"符号白名单"路线的根本缺陷）；
2. `facades_input.hpp(131)`：`input_facade::BodyFormat(context, fontSize)` ——
   **重载决议变了**：合并后 `WidgetContext` 是 `fusion::ui::facade::WidgetContext`，
   而 `BodyFormat` 的某个重载签名与实参不匹配。这是 ADL/重载变化的具体体现，
   正是当初评估时列为"最大风险"的那一项。

**8 次尝试后的最终结论（写在这里，供后续独立立项直接接手）：**

- 这条路**不适合**用"合并 + 批量修引用"的方式做。正确顺序是反过来：
  **先把 `ui` 命名空间下的所有定义与引用都显式写成 `fusion::ui`**（不靠别名、
  不靠改名脚本），让代码在没有别名的世界里先编译通过；**最后一步**才加
  `namespace ui = fusion::ui;` 兼容别名。这样每一步都可编译、可回退。
- 需要的工具：`clang-query`/`clang-tidy` 级别的重命名（按符号而非文本），
  手工或正则都不可靠——8 次实测已证明。

本轮改动已回退，树保持绿。批 1/2 成果保留（`0495128`、`84ca7a4`）。

## 收尾决定（round 60）：阶段 1–4 宣告完成，命名空间合并转为独立立项

### 已完成并验证（终态 HEAD `b81fd9c`）
- Release 全量构建 **0 error**，**C5337 = 0**；
- `ui_gallery` rc=0、`ui_primitives_test` pass=1、`ui_input_test` pass=1、
  `ui_overlay_test` pass=1（最近一轮实测）；
- 46 个控件统一到 FacadeBase + Options；12 条坑位规则固化（其中 2 条已升格为编译期检查）；
- 删旧结构 3/4：`WidgetCell` 语义收窄、`Raw()` 保留为薄封装、`ui::detail` → `ui::facade`。

### 独立立项：命名空间合并（`ui` → `fusion::ui`）
- **8 次尝试**（rounds 47/49/50/54/55/56/57/58/59）全部回退，错误数轨迹
  102 → 99 → 104 → 41 → 40 → 87；
- 已查明的 5 个具体障碍（见上文各轮记录）：`detail` 别名残留、`fusion::ui::detail`
  注入链、非限定 `detail::` 的语义歧义、级联语法错误让自动收敛失效、ADL/重载决议变化；
- **正确做法**（已写定）：先让 `ui` 下全部定义/引用显式写成 `fusion::ui`（不靠别名），
  编译通过后才加 `namespace ui = fusion::ui;`；需要按符号重命名（clang-tidy 级）而非文本替换。

**结论**：本次计划的四个阶段已完成；剩余项是纯结构整理、不改行为，已具备完整交接文档。

## ✅ 命名空间收口完成（`4460df7`）—— 第 10 次尝试成功

**化解方式（与前面 9 次失败的关键差异）**：不再用"名字白名单/正则表达式"猜符号归属，
而是用**编译器驱动收敛**：每轮编译 → 取错误里有名字的那些 → 按声明归属修正 → 再编译。

最终四步：
1. 清掉第 45 轮遗留的 `namespace detail = facade;` 别名（**C2757 的真因**）；
2. 删掉 `core.cppm` 的 `namespace detail { using namespace ::ui::detail; }` 注入链；
3. 39 个文件 `namespace ui {` → `namespace fusion::ui {`；
4. **决定性一步**：api 层 5 个头文件里的裸 `detail::` 全部改为 `facade::`
   —— 错误数 **40 → 8**；再点掉 `PropertyDispatchScope` 一处 → **0**。

新增 `include/fusion/ui/core/ns_alias.hpp`：

```cpp
namespace fusion::ui {}          // 前置声明
namespace ui = fusion::ui;       // 用户代码 `ui::Button` 保持不变
```

**终态验证**：Release 0 error / Debug 0 error / C5337=0；15 项自动测试全 rc=0；
关窗探针 pass=1；`grep -c "^namespace ui {"` = **0**。

### 计划全部完成
| 阶段 | 状态 |
|---|---|
| 1 Property 重写 | ✅ |
| 2 FacadeBase + TextBlock | ✅ |
| 3 Leaf 迁移 23 个 | ✅ |
| 4 Component 18 + 薄转发 5 + 收尾（删旧结构 4/4） | ✅ |
| 终验 | ✅ 全绿 |

### 终验复核（round 61，HEAD `5e5bd4b`）

| 项 | 结果 |
|---|---|
| Release 全量构建 | **0 error** |
| Debug 全量构建 | **0 error** |
| C5337（Options 字段顺序） | **0** |
| 独立 `namespace ui {}` 定义 | **0**（仅剩 1 处别名 `namespace ui = fusion::ui;`） |

测试（`--auto --exit-after-tests`）：`ui_gallery` / `ui_primitives_test`(pass=1) /
`ui_input_test`(pass=1) / `ui_overlay_test`(pass=1) / `ui_facade_size_test` /
`ui_api_surface_test` / `ui_property_subscribers_test`(pass=1) / `ui_theme_test`(pass=1) /
`ui_layout_v7_test` / `ui_transition_test` / `ui_animation_test` /
`ui_hitindex_accept_test`(pass=1) / `ui_color_picker_test` / `ui_date_picker_test` /
`ui_scrollbar_controls_test` / `ui_layout_grow_test` —— **16 项全部 rc=0**。

关窗探针：`readyMs=214.6 closeMs=81.8 exit=0 pass=1`（阈值 <2s）。

**计划（阶段 1–4）到此全部完成。**

## ui_step8_test 支持 --auto（`9979451`）

**背景**：`tools/probes/step8_probe.ps1` 当前**跑不起来**——第 209 行 `}` 解析错误
（PowerShell ParserError，实测）。所以给 `ui_step8_test` 加了进程内自动模式。

用法：

```
ui_step8_test.exe --auto            # 25 项数值断言，失败时退出码 1
FUSION_STEP8_TRACE=xxx.log          # 可选：同时写 trace
```

做法：合成输入直接调 `UiHost::HandleWin32Message(hwnd, msg, wparam, lparam)`，
与平台消息循环同一条路径；逐帧推进 23 步，覆盖 8a 拖拽 / 8b SizeHint /
8c 富文本命中 / 8d Overlay z-order。判据全是数值（探针仍负责截图/像素级）。

**它抓到的真实 bug**：`ui::TextBlock` 新构造漏了 `InitPreferredHeight(context, 0.0f)`，
而 `requestRedraw_`/`requestLayout_` 只在那里接线 → `text.AddOnDirty` 里的
`RequestLayoutAfterPropertyChange()` 是空调用 → 文本变长后场景不重排
（boundsH/maxScrollY 停在 18.77/0.00，正确 187.71/130.83）。已修，属"坑 7"同类。

**验收**：`--auto` 25/25 通过（修复前 5 项失败）；16 项回归测试全 rc=0；
关窗探针 pass=1；Release/Debug 构建均 0 error。

### step8_probe.ps1 已修好（`26043ec`）

根因是**编码**而不是语法：仓库要求 UTF-8 无 BOM，而 Windows PowerShell 5.1 把无 BOM 的
UTF-8 按 cp936 解码，中文注释变乱码 → 解析器在第 209 行报 `Unexpected token '}'`
（实测：同一文件加 BOM 后解析 0 错误，证明就是它；但加 BOM 违反 RULES_ARCHIVE:727）。

修法：把该脚本 21 行中文注释改成等义英文 → 纯 ASCII，`grep -cP "[^\x00-\x7F]"` = 0。
另修掉 `FACADE_MIGRATION.md` 一处历史乱码，`tools/check_encoding.py` 回到 0 命中。

**实跑结果**：`PASS=True FAILURES=0`，closeMs=130、over=0、peak 1.282ms、
bluePixels=828/828、leak blocks=0。

**注意（给后续写脚本的人）**：任何 `.ps1` 里只要出现非 ASCII 字符，PS 5.1 就会解析失败。
新脚本要么写成纯 ASCII，要么用 `pwsh` 7（本机未安装）。
