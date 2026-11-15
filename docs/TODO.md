# TODO / 未完成事项（2026-11-14 收工快照）

> 本文件记录**已落地**与**未完成/进行中**的工作，避免下次接手重新考古。
> 基线：`main` = `ee768fd`（含模块接口原型 `modules/fusion.ui.ixx`）；WIP 分支已清空。
> 归档：本轮被清理的临时探针/一次性脚本已移到 `artifacts/_wip_2026-11-14/`（被 gitignore，只在本机）。

## 0.1 2026-11-15 工具链升级（重要）

- 用户已升级 **MSVC 19.52.37029**（toolset 14.52）与 **CMake 4.5.0**，**模块内 lambda 的 C2440 已被工具链修复**（用户已实测）。
- 因此 **「lambda → 命名 functor」改造全部作废**，不采用；`widgets.hpp` / `theme_service.hpp` **保持原 lambda 写法（基底不动）**。
- 作废的改造分支 `wip/modules-lambda` 已删除（本地 + 远端），其中唯一保留物是 `modules/fusion.ui.ixx` 原型（已收进 main）。
- 下一步不是改写法，而是**用新工具链直接验证 40/40**，再按 §1.3 接进 CMake。
- **工程已把 `cmake_minimum_required` 提到 4.5**（`CMakeLists.txt`，presets 同步 `4.5.0`）：旧 `build/` 缓存是 CMake 3.x 生成的，**首次必须重配**（`cmake -S . -B build -G "Visual Studio 18 2026"` 或删 `build/CMakeCache.txt`+`CMakeFiles`）；新配一次实测 **18.3 s**，并自动选中 toolset `14.52.37025`（cl 19.52.37029）。

## 0. 当前能力与构建现状

| 项 | 状态 |
|---|---|
| 默认构建 | **整库 C++20 模块**（`fusion_ui_module` + `FILE_SET CXX_MODULES`），Release 干净全量 **107.0 s = 1.78 min**，0 error，39 exe |
| 构建命令 | `.\build.ps1 -Config Release -Clean`，或 `cmake --build --preset release --clean-first` |
| 串行原样 | 560.1 s（对照） |
| 单 TU | plain 14.03→6.58 s；tree_view 20.45→10.60 s；gallery 29.31→25.91 s |
| Modules | **未接主工程**；最小工程已证明「VS 生成器 + CMake `CXX_MODULES` + 一条 `cmake --build build --config Release`」可行 |
| 已知失败 | `ui_scrollbar_controls_test --auto` 的 `R36: lane redrew during hover (laneDraws=0)`（`c8d42b7` 遗留） |

## 1. 进行中：整库模块化（C++20 modules）

**目标**：`cmake --build build --config Release` 一条命令走模块构建并产出 `build\Release\*.exe`；预计干净全量 **50–70 s**。

**已完成**
- 原型：106 个项目头 + 53 个 std 头编成单个 `export module fusion.ui`（`modules/fusion.ui.ixx`，在 `wip/modules-lambda` 分支）；VS 生成器原生 `cl /interface` 路径跑通；40 个 TU 里 **33/40** 可 `import`。
- 「一条命令」验证（scratch，未进仓）：`add_library` + `FILE_SET CXX_MODULES` → `cmake --build build --config Release` 即可，普通 PowerShell，无需 vcvars/Ninja/脚本；产物落 `build\Release`。
- lambda 批 1（**已作废**）：早期在 MSVC 14.51 上把 `widgets.hpp` 19 处 + `theme_service.hpp` 2 处改成类内 functor；随工具链升级**全部回退**，不采用（见 §0.1）。

**未完成（按顺序）**
1. **新工具链验证 40/40**：用 MSVC 19.52.37029 + CMake 4.5 直接编 `modules/fusion.ui.ixx`，确认 40 个 TU 全部 `import fusion.ui;` 通过（**保持原 lambda 写法**，不改任何 facade 内部实现）。
2. ~~lambda 批 2~~ **取消**（不再需要改写法）。
3. **主工程接入**（约 3 行式）：
   ```cmake
   add_library(fusion_ui_module STATIC)
   target_link_libraries(fusion_ui_module PUBLIC fusion_ui)
   target_sources(fusion_ui_module PUBLIC FILE_SET CXX_MODULES FILES modules/fusion.ui.ixx)
   # 39 个 exe：link fusion_ui_module，源码改为 import fusion.ui;
   ```
   R10 路径不变（产物仍在 `build\Release`）。
4. **退役 PCH**：模块开启时 PCH 必须关（PCH 强制包含 std 头 → 混用 C2572）；用 `FUSION_MODULES` 选项门控，**默认仍是 PCH**，直到 40/40 + 回归全绿才切默认。
5. **`import std;`**：当前工具链**不可行**（CMake VS 生成器不支持 + MSVC 14.51 禁止 std 头与 std 模块混用，实测 C2011/C2953/C2995/C2374）。不要重复尝试，除非换 Clang-cl 或 MSVC 放开限制。
6. 收尾：更新 `docs/BUILD_PERF.md` 与 `docs/BUILD_PERF_MODULES.md` 的最终数字；把「一条命令」写进文档首页。

## 2. 已知缺陷 / 待修（非本轮引入或本轮绕过）

1. **`ScrollBarLane` 层坐标系 0.5× 偏移**（DPI 192）：条经 `SetHostBounds→SetBounds→DComp visual offset` 后画到期望位置的一半。demo 已改为「两栏显式走内容层」（`SetScrollBarLaneAutoAttach(false)`），视觉与基线逐像素一致；**lane 未默认启用**（R36 只被 `ui_scrollbar_controls_test` 用到）。
   待修：`include/ui/core/canvas_layer.hpp` 层原点/DPI 换算 + `Container::SyncScrollBarLane` 调用链，修好后重开自动接管并跑 `scrollbar_layer.txt`。
2. **`ui_scrollbar_controls_test` R36 检查失败**（`laneDraws=0`，`c8d42b7` 引入）：与上一条同源，需一起修。
3. **横滚的 lane 未接入**：`scrollbar_horizontal.txt` 里 `laneCreated=0 laneDraw=0 lane=off(P0-coord)`；横滚本身（`RowLayout` 按 `scrollX` 偏移、`contentWidth_`、`NeedsHorizontalScrollBar`）已可用。
4. **真实双窗口被平台单例挡住**：`platform/ui_window.hpp:350` 进程级 `WindowState` + `UiWindowLoop::Instance()`，第二个 App 实测 `0xC0000409`。R31 未过；`multi_app.txt` 只验证了「两个 runtime + 两个 UIAnimationSystem」的动画分区。
   待修：platform 单例按 App 分区或改多实例（较大）。
5. **R1 性能数字陈旧**：架构重构（裁剪链/LayoutPolicy/卡片删除）后未重测三态（静止/滚动/切页），只有旧基线。
6. **Debug 全量构建未重跑**（本轮只增量编过 Debug 的 hello/gallery）。
7. **`split_accept.txt` 曾出现 `pass=0`**（本地运行产物，未归因）：需在干净 HEAD 上重跑并确认是环境还是回归。

## 3. 已交付（勿重复做）

- 宿主纯引擎化：卡片/双栏/`leftCard_/rightCard_/ArrangeCard/TryApplyFastSizeLayout/SetCardSurfaces/...` **全仓 0 命中**；`host.hpp` 3389→~2984 行。
- 裁剪链：`ClipViewport` + 组件内联链（≤4）+ 段 key 含链/滚动/代数；`componentClipOwners_` 已删。
- 布局：`Container` + `LayoutPolicy`（Column/Row/Scroll/Overlay）+ `Overflow`/`scrollOffsetX/Y`。
- 横滚能力（`RowLayout` scrollX + 适配器，`ScrollableContent` 接口未改）。
- 动画分区：每 `UiHost` 一个 `AnimationRuntime`，`Bind` 不再清全局（`ui::animate_for` 优先宿主 runtime）。
- 构建提速：阶段 1（presets/并行/去 860 头）+ 阶段 2（共享 PCH，CL −22%、墙钟 −16%）。
- demo 视觉：`fb8d167`/`652dbfd` 与基线（`98670b6`、tag `compared-base-before-migrate`）逐区域 diff=0；caption 带 title/hover 与基线墨迹/高亮 bbox 一致。

## 4. 接手第一步建议

1. 在 `main` 上直接跑模块路径：用 **MSVC 19.52.37029 + CMake 4.5** 编 `modules/fusion.ui.ixx`，确认 40/40 TU 可 `import fusion.ui;`（**基底写法不动**，不要再改 lambda）。
2. 40/40 绿后按 §1.3 接主工程（`FILE_SET CXX_MODULES`，一条 `cmake --build build --config Release`）。
3. 并行推进 §2.1/§2.2（lane 坐标系），这一条同时修掉 R36 的已知失败。
4. 每次改动后至少跑：Release 干净全量（≤3 min 可接受）、`ui_gallery --auto`、demo/hello 起停。


## 5. 2026-11-15 已落地：整库模块化（PCH 退役）

* **一条命令**：`cmake -S . -B build -G "Visual Studio 18 2026"` → `cmake --build build --config Release`；
  不需要 `build.ps1`/preset/vcvars，产物在 `build\Release\*.exe`。
* **数字**：干净全量 **107.0 s / 0 error / 39 exe**；`fusion.ui.ifc` 35.9 MiB；模块接口 `cl /interface` 32.4 s；
  40/40 TU 全部 `import fusion.ui;`。
* **PCH 已删干净**：`fusion_pch`、`target_precompile_headers`、`cmake/ui_pch.hpp`、`cmake/pch_stub.cpp`、
  `FUSION_PCH` 全部移除（`git ls-files cmake` 只剩 `gen_version.cmake`）。
* **lambda 原样保留**（工具链 19.52 已修 C2440，不做 functor 改造）。
* **`__tlregdtor` 坑**：popup 阴影的 `thread_local` 定义搬进模块实现单元 `modules/fusion.ui.impl.cpp`
  （`ThreadLocalPopupShadow()`），语义不变。
* **回归**：gallery --auto pass=1；fusion_window/ui_hello 关窗 9 ms；R1 peak 2.22–2.34 ms、over=0。
* **下一步（性能，非阻塞）**：107 s → 目标 50–70 s。大头是模块串行前置（35–39 s）+ 消费端模块扫描
  （369 s 合计）+ Link（106 s 合计）。详见 `docs/BUILD_PERF.md` §9.5。
