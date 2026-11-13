# 构建性能基线（fusion_window，2026-11-14）

> 结论先行：**全量 Release 构建在"项目级并行"下已经 ≤5 分钟**。
> 实测同一台机、同一份 HEAD（`e824820`）：
> - 串行（`cmake --build build --config Release` 原样）：**9.33 min**
> - 并行（`cmake --build build --config Release -- -m`）：**2.84 min**（MSBuild 自报 2:47.9）
>
> "~30 min" 在本机未复现；最接近的是**串行 + 冷缓存**路径（9.33 min）。
> 因此第一优先级不是上 modules，而是把"并行构建"变成默认/可复制命令；modules/PCH 是第二阶段优化。

---

## 1. 环境与命令

| 项 | 值 |
|---|---|
| 仓库 / HEAD | `D:\contribute\fusion_window` / `e824820`（含 dirty，编译器版本资源可见 `e82482+dirty`） |
| 编译器 | MSVC `19.51.36260.0`（VS 18 Community，工具集 `14.51.36231`） |
| CMake / 生成器 | CMake `4.2.1` / `Visual Studio 18 2026`（MSBuild `18.10.1`） |
| Ninja | 未安装（`ninja --version` 无输出） |
| CPU | Intel Core Ultra 7 155H：16 核 / **22 逻辑处理器** |
| 内存 | 31.6 GB |
| 磁盘 | NVMe SSD（UMIS RPJYJ1T24MLR1HWY，1 TB，`MediaType=Fixed hard disk`，SCSI/NVMe 栈） |
| Defender | 实时防护开启（`DisableRealtimeMonitoring=False`）；非管理员，读不到排除项 |
| 目标数 | **39 个 exe**（`add_executable` 计数），另有 `fusion_ui` **INTERFACE** 库 |

复现命令（Release，干净全量）：

```powershell
# 串行（baseline A）——就是默认写法
cmake --build build --config Release --clean-first

# 并行（baseline B）——项目级并行
cmake --build build --config Release --clean-first -- -m
```

计时脚本：`build/_perf_full.ps1`（并行，含 CPU 采样）、`build/_perf_serial.ps1`（串行）；
日志：`build/build/perf_full.log`、`build/build/perf_serial.log`、`build/build/perf*.binlog`。

---

## 2. 基线数字

| 基线 | 墙钟 | MSBuild 自报 | 并行度 / CPU | 说明 |
|---|---|---|---|---|
| A. 串行 `--clean-first` | **560.1 s = 9.33 min** | — | 1 核（串行调度） | 默认命令，无 `/m` |
| B. 并行 `--clean-first -- -m`（22 节点） | **170.7 s = 2.84 min** | 2:47.92 | 平均 CPU **81.4%** → 有效 **17.9 / 22** 核；峰值 92.3% | 满足 ≤5 min |

MSBuild 任务汇总（binlog `-clp:PerformanceSummary`，串行构建）：

| Task | 总耗时 | 次数 | 均值 |
|---|---|---|---|
| `CL`（编译） | **538,045 ms** | 39 | **13.8 s / TU** |
| `Link` | 13,251 ms | 39 | 0.34 s / 链接 |
| `IncrementalClean` 等 | < 100 ms | 41 | — |

即串行 560 s ≈ 编译 538 s + 链接 13 s + 调度/资源 rc 9 s。**时间几乎全在 39 个 TU 的编译上**，
链接侧（无 `/GL`/`/LTCG`、`/INCREMENTAL:NO`、Release 不产 PDB）不是瓶颈。

### 2.1 单 TU 冷编译（`cl /c`，`/Bt+ /d1reportTime`）

| TU | 墙钟 | c1xx（前端：头解析/模板） | c2（后端：代码生成） | 说明 |
|---|---|---|---|---|
| `src/gallery.cpp`（2489 行） | **30.31 s** | 13.95 s（46%） | 15.10 s（50%） | 最大 TU |
| `examples/plain_app_demo.cpp`（29 行） | **18.03 s** | 11.15 s（62%） | 5.46 s（30%） | 几乎空 main，只 include `ui/api/app.hpp` |
| `src/hello_app.cpp`（~250 行） | **17.89 s** | 9.69 s（54%） | 6.92 s（39%） | 同上 |

**关键判断：头文件成本是主税。** 一个 29 行的空 demo 也要 18 s：`app.hpp` → `host.hpp` → `widgets/facades/canvas`
整条链被重复解析/实例化 39 次（29/39 个 TU 直接 include `ui/api/app.hpp`）。前端占 46–62%，
后端 30–50%（模板实例化把后端也拖大了）。

---

## 3. 39 个 target 的完成顺序（并行构建，含排队）

> 并行构建下 MSBuild 只保留了尾部控制台日志，这里是"**从构建开始到该项目完成**"的墙钟，
> 包含排队；不是纯编译时间。用于看**谁在关键路径末尾**，精确 TU 时间见 §2.1 与 `CL` 汇总。

| 完成时刻(s) | target | | 完成时刻(s) | target |
|---|---|---|---|---|
| 167.8 | ALL_BUILD | | 140.5 | ui_menu_test |
| 167.6 | ui_widgets_smoke | | 129.7 | ui_hitindex_concurrency_test |
| 165.5 | ui_theme_window_test | | 127.4 | ui_frameless |
| 163.3 | ui_lifecycle_test | | 126.0 | ui_scrollbar_h_probe |
| 162.7 | ui_date_picker_test | | 125.2 | ui_split_view_test |
| 162.2 | ui_color_picker_test | | 121.2 | ui_font_test |
| 161.5 | ui_transition_test | | 118.6 | ui_hello |
| 161.2 | ui_chrome_demo | | ~118 | 其余 20+ target（见 `perf_serial.binlog`） |
| 160.5 | ui_tree_view_test | | | |
| 155.6 | ui_gallery | | | |
| 148.8 | ui_api_surface_window_test | | | |
| 147.3 | ui_virtual_list_test | | | |
| 146.4 | ui_animation_test | | | |

并行度只有 3.15×（170.7 s vs 串行 560 s），而 CL 总工作量 538 s：22 节点并没有线性摊薄，
原因是 22 个 `CL.exe` 同跑（每个还有 c1/c2 线程）+ Defender 实时扫描，形成 CPU/IO 争用；
平均 CPU 81% 但有效并行只有 ~18 核，说明还有调度/内存/IO 空转。

---

## 4. 当前编译/链接开关审计

来自 `build/*.vcxproj` 与 `CL` 命令行：

| 项 | 现状 | 评价 |
|---|---|---|
| `/MP` | `/MP22`（每个工程） | 本项目每 exe 仅 1 个 .cpp，`/MP` 实际无收益；项目级并行才有效 |
| 优化 | `/O2 /Ob2 /DNDEBUG` | 正常 |
| 运行库 / 标准 | `/MD` `/std:c++20` `/permissive-`（VS 默认） | 正常 |
| `/bigobj` `/FS` `/utf-8` | 全 target 开启 | `/FS` 在并行写 PDB 时串行化，不是瓶颈 |
| `/GL` + `/LTCG` | **未启用** | 好事（链接仅 13 s） |
| 调试信息 | Release `DebugInformationFormat` 空、链接 `GenerateDebugInformation=false` | 但编译器仍按 `/Fd` 生成 **37 个 `vc145.pdb`，合计 574 MB**（≈15 MB/TU），纯 I/O 税 |
| PCH | **无**（`PrecompiledHeader=NotUsing`） | 最大可优化项之一 |
| Unity Build | **无** | 每 target 1 TU，无意义 |
| 增量链接 | `/INCREMENTAL:NO`（Release） | 正常 |
| `/analyze` `/RTC` `/JMC` | 未启用 | 正常 |
| `FUSION_HEADERS` | 860 个 `.hpp` 作为 **每个 exe 的源文件**（`file(GLOB_RECURSE)`） | 39×860 项工程求值/tlog 记账，非编译但拖慢 MSBuild 启动与增量检查 |
| 库形态 | `fusion_ui` 是 **INTERFACE** 库 | 39 个 TU 各自重编整套头 —— 根因 |

---

## 5. 候选优化（按性价比排序，含预计收益/风险）

> 收益估计基于 §2 的 538 s CL、13.8 s/TU、前端 46–62% 与并行墙钟 170.7 s。

| # | 方案 | 预计收益（实测/推算） | 风险 | 结论 |
|---|---|---|---|---|
| 0 | **项目级并行变成默认**（`-- -m` / CMakePresets `jobs=22` / 文档脚本） | **9.33 min → 2.84 min（实测，-70%）** | 低；内存峰值 ~22 个 CL，31.6 GB 足够 | **立即做**；已满足 ≤5 min |
| 1 | 把 `FUSION_HEADERS` 从 `add_executable` 源列表移除（只留 .cpp；头仍可被 include） | 估 5–20 s（工程求值/tlog 少 39×860 项） | 低（VS 工程树少显示头文件） | 第 1 阶段 |
| 2 | **PCH**：`target_precompile_headers(<target> PRIVATE pch.h)`，pch.h = `<windows.h>/d2d1_1/dwrite/wrl` + `ui/core/property.hpp`、`ui_component.hpp`、`theme.hpp`、`events.hpp`（或 REUSE_FROM 单一接口 target） | 前端 10–14 s → 2–4 s/TU；CL 538 s → 估 300–380 s；并行墙钟估 **2.84 → ~1.8–2.2 min** | 中：每 target 一份 PCH；Debug/Release 必须分开；`/FS`+`/MP` 需验证；头改动会重编 PCH（一次 ~10 s） | 第 2 阶段（首选） |
| 3 | `import std;`（MSVC 标准库模块）试点 1–2 个 target（`/std:c++latest` + CMake `CMAKE_CXX_MODULE_STD`，MSVC 已带 `modules/std.ixx`，`ComputeStdModulesCompileInputs` 已在工程里出现） | 前端里 std 头占比估 20–30%；共享 `std.ifc` 后单 TU 估省 2–4 s；39 TU → 估 80–150 s CL | 中：`/std:c++latest` 与 C++20 语义差异、PDB/IntelliSense、首次 std.ifc 构建 ~1–2 min（可缓存） | 第 3 阶段试点 |
| 4 | 内部模块分区：把 `ui/core/{property,ui_component,host,app}` 抽 `export module fusion.ui.core`（1–2 个模块） | 前端可再降 50–70%（头解析变 IFC 读取）；长期并行墙钟估 **<1.5 min** | 高：~15k 行 inline 头要拆接口/实现；MSBuild+CMake modules 支持、`/interface`、ABI、IntelliSense、增量边界都要重建；出错难定位 | 第 4 阶段，先 1 个模块验证 |
| 5 | 去掉编译期 PDB（`/Fd` 指向临时/共享或 `/Z7`） | 574 MB PDB 写入 → 估 5–15 s 墙钟 + 磁盘寿命 | 中低：调试体验下降；`/FdNUL` 非官方 | 可与 PCH 同批做 A/B |
| 6 | 合并 39 个测试 exe 为 1–2 个多入口 exe | TU 39→2，理论墙钟接近 2×30 s + 链接；**可能 <1 min** | **高/不建议**：违反 R37（每个 `ui_*_test.exe` 默认交互、`--auto` 独立退出码）；CI 兼容性差 | 只在 CI 侧提供可选聚合 target |
| 7 | 链接侧（去 `/GL`、关 PDB、FASTLINK） | 链接已仅 13 s，收益≈0 | 低但无意义 | 不做 |

---

## 6. 到 ≤5 min 的路线图（阶段化、每阶段可回退）

> **当前状态：阶段 0 已达标（2.84 min）**。下列阶段用于把余量做大、并为 C++20 modules 铺路。

### 阶段 0（已实测，无需改代码）
- 命令：`cmake --build build --config Release --clean-first -- -m`
- 验收：170.7 s（2.84 min），有效并行 17.9/22 核；`ui_gallery --auto` pass、demo/hello 起停 exit=0。
- 回退：无代码改动。

### 阶段 1：让并行"默认" + 削减工程求值税（build: commit）
1. 加 `CMakePresets.json`：`buildPresets` = `release`（`jobs: 22`，`configuration: Release`）、`debug`；
   文档写 `cmake --build --preset release`（VS 生成器下 presets 的 jobs 会转成 `/m:22`）。
2. `CMakeLists.txt`：`add_executable(... ${FUSION_HEADERS})` 改为只加 `.cpp`（保留 glob 仅用于 IDE 分组可选）。
3. 验收：一次干净全量计时，目标 **≤2.8 min**；gallery/demo/hello 回归。
4. 回退：还原 CMakeLists / 删 presets 即恢复。

### 阶段 2：PCH（预计 1.8–2.2 min）
1. 新增 `include/pch/ui_pch.hpp`（或 `cmake/ui_pch.hpp`，不进 `include/ui` 目录，避免 R54 顶层裸文件）：
   `<windows.h> <d2d1_1.h> <dwrite.h> <wrl.h> <imm.h> <msctf.h> <uianimation.h>` + `ui/core/property.hpp`、
   `ui/core/ui_component.hpp`、`ui/theme/theme.hpp`、`ui/core/events.hpp`。
2. 所有 exe：`target_precompile_headers(<t> PRIVATE <path>/ui_pch.hpp)`（先 2–3 个代表 target 试点，
   再全量；或用单一 `ui_pch` interface + `REUSE_FROM` 共享，前提是编译开关一致）。
3. 验收：干净全量计时 + `cl /Bt+` 复测 gallery/plain_demo 前端秒数；Debug 同样跑一次。
4. 回退：删 `target_precompile_headers` 一行即可。

### 阶段 3：`import std;` 试点（估再省 80–150 s CL）
1. 只对 `ui_hello`/`ui_plain_demo` 打开：`set_property(TARGET ... PROPERTY CXX_MODULE_STD ON)`、
   `/std:c++latest`；源码加 `import std;`（去掉对应 std 头）。
2. 记录首帧 std.ifc 构建时间（一次性）与增量时间；确认 MSBuild/VS 工程可打开、PDB/调试可用。
3. 验收：单 target 冷编译对比；全量计时；回退只需改回 `/std:c++20` 与去掉 `import std;`。
4. 风险闸门：C++20 语义差异编译失败 → 停止，退回 PCH 路线。

### 阶段 4：内部模块分区（长期，目标 <1.5 min）
1. 先切 `ui/core/property.hpp` + `ui/core/ui_component.hpp` 为 `export module fusion.ui.core;`
   （`ui_component` 依赖 property/theme/events，可做 1 个模块 + 少量 `export import`）。
2. 其余头 `import fusion.ui.core;`；宿主/app 暂留头文件，形成混合边界。
3. 每步用单 target 冷编译计时验收；全量 ≤2 min 再继续切 `host/app`。
4. 回退：模块文件保留、头文件保留，切换 include/import 的宏级开关（不建议 `#ifdef` 长期存在，
   回退用 git revert）。

### 阶段 5（可选，仅 CI）
- 提供 `ui_tests_aggregate`（把测试源编成 static lib + 1 个 dispatcher exe，`--case <name>`）供 CI；
  **不替代** R37 的独立交互 exe。

---

## 7. 验收口径（每阶段只跑一次干净全量）

```
before: 串行 560.1 s (9.33 min) / 并行 170.7 s (2.84 min)
after : 记录 wallSec、avgCpuPct、有效核数、CL/Link 汇总、Top TU 变化
回归  : ui_gallery --auto pass=1、fusion_window/ui_hello 起停 exit=0
```

底线：**并行全量 Release ≤5 min**（当前 2.84 min 已达标）；任何阶段不得删/停用测试。

---

## 8. 复现资料

- 计时脚本：`build/_perf_full.ps1`、`build/_perf_serial.ps1`
- 单 TU 探针：`build/_tu_probe.ps1`，日志 `build/tu_probe/*.log`
- 日志/二进制：`build/build/perf_full.log`、`build/build/perf_serial.log`、
  `build/build/perf.binlog`、`build/build/perf_serial.binlog`
- 解析脚本：`build/_parse_perf.py`、`build/_parse_spill2.py`