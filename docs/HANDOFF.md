# 交接文档（2026-11-28 · 新会话接力必读）

> 这份文档只回答一件事：**下一个人（或 agent）接手时，先看什么、不许碰什么、从哪继续**。
> 规则本体不在这里——唯一来源是 `docs/RULES_ARCHIVE.md` 的「现行规则 R0–R61」。

---

## 0. 三十秒版本

| 项 | 值 |
|---|---|
| 仓库 | `D:\contribute\fusion_window` |
| 远端 | `origin`，两个分支 **`main`** 与 **`wip-next`**，必须保持同提交 |
| 当前 HEAD | 见 `git log -1`；本文件提交时是 `66289ac` 之后 |
| 构建产物 | **`build/` 目录当前不存在**，新会话第一次必须 configure（见 §3） |
| 目标产物 | 每个配置 41 个 exe（`build\Release\*.exe` / `build\Debug\*.exe`） |
| 语言/工具 | C++20 modules、MSVC 19.52、VS 18 2026 生成器、CMake |
| 规则入口 | `AGENTS.md` 只有两行 → 指向 `docs/RULES_ARCHIVE.md` |

---

## 1. 必读顺序（别跳）

1. **`AGENTS.md`**（两行）：唯一要求就是去读 `docs/RULES_ARCHIVE.md`。
2. **`docs/RULES_ARCHIVE.md` 的「现行规则（R0–R61）」**：这是验收标准，冲突时以它为准。
   文件后半「附录 A」是**旧版编号**的历史归档，只当病例看，**引用只认现行编号**。
3. **`docs/TODO.md`**：未完成清单（§2）+ 验收命令（§3）。第 1–6 条与第 12 条是当前真正开着的口子。
4. **`docs/README.md`**：文档索引，按主题查设计说明。
5. 最近两次结构性大改，动布局/控件前必读：
   - `docs/LAYOUT_V7.md`（布局引擎 v7：Flex / Flow / Grid / Anchors / 依赖图）
   - `docs/LAYOUT_FLEX.md`（`grow` 语义：扣除固定项 → 按比例瓜分剩余 → 递归下传）
   - `docs/FACADE_SIZE.md`（`width`/`height` 的 数字 / `ui::Size::Auto` / `ui::Size::Inherit` 语义）

---

## 2. 硬约束（违反即判不合格，逐条都能在规则里找到出处）

这些是**最容易被新 agent 踩坏**的几条，抄在这里当红线；完整判据仍以规则为准。

### 2.1 流程类
- **不许改需求**：觉得"能不能简单点"→ **先停下来问用户**（R0）。
- **不许绕过验收**：装证书、换目录、关测试、删功能一律禁止；失败就修代码（R0/R11）。
- **结论必须有实测证据**：截图/日志/数字；"应该是吧"不算（R0）。
- **提交后必须重建再验**：验收数字必须来自 HEAD 的二进制，禁止用提交前的 exe 取证（R10）。
- **长任务后台跑 + 轮询**：构建/自检/压测/录屏不许前台干等；同时只允许一个构建在跑（R10）。
- **一个工作流复用一个子代理**：不许反复新开；要换人必须写明理由与起点（R10）。
- **根目录只允许 3 个文件**：`.gitignore`、`AGENTS.md`、`CMakeLists.txt`。
- **`AGENTS.md` 只许两行**：禁止往里加任何别的条目（这是用户 2026-11 明确要求）。

### 2.2 代码类（最近改过、极易回退的）
- **`Property` 订阅槽禁止固定上限**：内联 8 槽 + 溢出链，**永不拒绝**；不许退回"8 槽上限/超限拒绝"（R4）。
- **尺寸类型只有一个名字 `ui::Size`**：取值只用 `ui::Size::Unset/Auto/Inherit` 或数字；
  禁止 `ui::size::xxx` 这类小写别名或第二套枚举入口（R54）。
- **`ui/core/` 不许再新增"单类型小文件"**：新类型并进 `align.hpp` / `grid_track.hpp`（R54）。
- **`Add` 一律带模板**：`Add<ui::Row>` / `Add<ui::Column>` / `Add<ui::ScrollView>` / `Add<ui::Overlay>`；
  旧的不带模板重载**已删**，禁止加回来；也**禁止**把四个容器改造成 `Component`。
- **`grow` 是"比例瓜分剩余"，不是"在测量宽上叠加"**：`finalWidth = remaining * grow / Σgrow`，
  禁止再加初始测量宽（`docs/LAYOUT_FLEX.md`）。
- **`src/demo/hello_app.cpp` 的 semaphore 是用户指定的实现**：它按指定时长睡眠，atomic 做不到；
  任何 agent **不许**再把它换成 atomic / 轮询（R4 白名单豁免，见规则）。
- **窗口上屏路径**：1 块 swapchain（只作离屏渲染目标，**不 Present**）+ 1 个 `IDCompositionVirtualSurface`
  上屏；**禁止**改回"swapchain 直接 Present"、禁止擦 alpha、禁止拆两块 swapchain（R59/R60）。
- **DWM 三键**：由 DWM 画，必须可见可点且不透出后窗；不许涂盖、不许 `DESTINATION_OUT` 挖洞（R14/R59）。
- **demo 两条红线**：左栏 Win32 经典面板必须在、System 三键必须在（R49）。
- **静止帧零重绘**：非 demo 窗口静置后 `drawDelta=0`（R48/R50）；不许用"关动画/砍功能"过验收。
- **文本唯一副本**：只在 `TextInput::text_`，platform 侧不许影子文本/快照（R5）。
- **禁止同步 IO**：一律 `utils::console`，不许 `std::cout`/`printf`/就地 `ofstream`（R2）。

### 2.3 取证类（这些坑都真踩过）
- **TSF 输入不许用 `WM_CHAR` 假测**：必须真实点击输入框聚焦后由 TSF 链路输入（R5/R6）。
- **三键命中坐标**：`screenX = windowRect.left + buttonBounds.left + buttonWidth*(i+0.5)`、
  `screenY = windowRect.top + buttonBounds.top + buttonHeight/2`；每次点击前断言窗口在前台。
  （曾因公式写错得出"最大化无效/关闭无响应"的假结论。）
- **`PrintWindow` 判可见性用像素计数**（如三键区 `inkPx`），不许"看着像有"。
- **截图证据放 `artifacts/<其它目录>`**（已 gitignore）；`artifacts/selftest/` 里**只许文本/脚本**，
  禁止任何 png/jpg/mp4（R12）。

---

## 3. 新会话第一次跑（`build/` 不存在）

> **2026-11-28 起生成器换成 Ninja Multi-Config**：std 底座改成 `import std;`（R0），
> 而 CMake 4.5 手册 cmake-cxxmodules(7) 写明 `import std` **只有 Ninja 生成器支持**
> （VS 生成器不能为 IMPORTED 目标建 BMI）。`CMakeLists.txt` 顶部对 VS 生成器有 FATAL_ERROR 守门。

```bat
:: 必须在已 call vcvars64.bat 的 shell 里跑（Ninja 从开发环境拿 cl/rc/mt 与 INCLUDE/LIB）
call "D:\Apps\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"

cd /d D:\contribute\fusion_window
git fetch origin & git status --short & git log --oneline -5

:: 1) 配置（Ninja Multi-Config；目录里的旧 VS 缓存要先删）
rmdir /s /q build
cmake -S . -B build -G "Ninja Multi-Config"

:: 2) 构建（Ninja 自己并行，不需要 --parallel；产物落在 build\Release / build\Debug）
cmake --build build --config Release      :: 全量实测 2m59s
cmake --build build --config Debug        :: 全量实测 1m33s，预算 ≤600 s
```

说明：`CMakePresets.json` / `build.ps1` / `Directory.Build.rsp` 都**故意不在根目录**（根目录只 3 个文件），
别再把它们加回来。`build/Directory.Build.rsp` 只在 VS 生成器下才写；Ninja 下并行度由 Ninja 自己决定。
Windows 侧最省事的入口是一个 `.bat`（内容 = 上面两段），Git Bash 里用 `cmd //c xxx.bat` 调。

---

## 4. 当前真正开着的口子（按建议顺序）

来源 `docs/TODO.md` §2：

| # | 事项 | 状态/建议 |
|---|---|---|
| 12 | `fusion_window`（demo）关闭退出码 `0xC000013A` | **未复核**。先用干净 HEAD 复现并记 exit/耗时，再 `git bisect`；其余 5 窗口与 hello/gallery 均 0。注意：这条属既有问题，别把它当新回归 |
| 1 | 同进程双窗口 | `WindowState` 与 `UiWindowLoop::Instance()` 仍是进程级单例；R31 的真实双窗口验收未过（`multi_app.txt` 只验了两个 runtime） |
| 2 | 横向滚动 Lane | `scrollbar_horizontal.txt` 仍 `laneCreated=0`；横滚本身可用，自动接管待接 |
| 3 | R1 性能数字陈旧 | 架构重构后未重测「静止/滚动/切页」三态 |
| 4 | Debug 全量 | 未跑全量 41 exe（clean 预算 ≤600 s，见第 16 条） |
| 5 | `split_accept.txt` 偶发 `pass=0` | 需在干净 HEAD 上复跑归因（环境抖动还是真回归） |
| 6 | `ui_scrollbar_controls_test` 的 R36 静态段断言 | 现在量的是"有动画的 5s"；若改回静止窗口需同步改断言口径 |

已完成但**别回退**的：第 7–11、13–17 条（R4 mutex 清零、启动第 2 帧偶发、R50 idle 口径、
TSF 打字链路、三键区、Property 订阅槽无上限、facade 尺寸、布局引擎 v7、Debug 构建预算）。

---

## 5. 验收命令（最小集，全在 `docs/TODO.md` §3）

```powershell
python tools/check_encoding.py                                   # files with mojibake: 0
cmake --build build --config Release --parallel
build\Release\ui_layout_v7_test.exe --auto                       # 布局 v7 契约
build\Release\ui_layout_grow_test.exe --auto                     # grow 语义 7 条
build\Release\ui_gallery.exe --auto --exit-after-tests
build\Release\ui_animation_test.exe --auto --exit-after-tests
build\Release\ui_scrollbar_controls_test.exe --auto --exit-after-tests
```

改动涉及窗口/三键/上屏时，额外要：
`tools/probes/chrome_caption_probe.ps1`（品红底窗 + 三键可见 + `leakPx` + 命中表）、
`tools/probes/step8_smoke.ps1`（布局敏感 target 冒烟）。

---

## 6. 提交与推送约定

- 提交信息用中文，写清"改了什么 + 关键数字"；只 `git add` 自己的文件。
- 推两个分支，且**保持同一个提交**：
  ```powershell
  git push origin main
  git branch -f wip-next main
  git push origin wip-next
  ```
- 本机 git 身份**只在仓库本地**配置过（`xiaoyi1972 <xiaoyi19722006@126.com>`），
  换机器若无身份会报 `Author identity unknown`，按上面作者补 `--local` 配置即可，别动 `--global`。
- 半成品不要提交：编不过立刻 `git checkout` 回绿；工作区必须 `dirty=0` 才算收口。

---

## 7. 交给新 agent 的开场提示词（可直接粘贴）

```text
你在 D:\contribute\fusion_window 接手这个 C++20 Win32/D2D1.1/DirectWrite/DirectComposition UI 库。
先按顺序读，别跳：
1) AGENTS.md（两行入口）
2) docs/RULES_ARCHIVE.md 的「现行规则（R0–R61）」——这是唯一验收标准；附录 A 是旧编号归档，只当病例
3) docs/HANDOFF.md（交接文档：红线、当前开口、构建/验收命令）
4) docs/TODO.md（未完成清单 + 验收命令）
然后：build/ 目录当前不存在，先按 HANDOFF §3 configure 再构建。
约束：不许改需求（先问）；不许假探针/假数字；提交后必须重建再验；长任务后台跑；
改动只做一件事，做完给"改了什么 + 四项数字 + HEAD"，通过后推 main 与 wip-next。
本次任务：<在这里写具体任务，一条>
```

---

## 8. 一句话总结

**规则全在 `docs/RULES_ARCHIVE.md`（现行 R0–R61），现状全在 `docs/TODO.md`，红线与坑在本文件 §2；
先 configure 再构建，一次只改一件事，用数字说话，交完推两个分支。**