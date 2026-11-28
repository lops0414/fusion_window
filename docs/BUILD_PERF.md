# 构建性能（fusion_window，2026-11-15，整库模块化版）

## 0. 当前构建入口：Ninja Multi-Config + `import std;`（2026-11-28 改定）

- 生成器 = **`Ninja Multi-Config`**（多配置，一个 `build/` 同时支持 Release/Debug）。
- **必须先在 shell 里 `call vcvars64.bat`**：Ninja 不做工具链装配，`cl/rc/mt` 与 `INCLUDE/LIB`
  全来自 VS 开发环境。这一点就是 2026-11-15 当初回退 Ninja 的原因，现在由"入口必须进开发环境"取代。
- 为什么必须换：R0 把 std 底座改成 `import std;`，而 CMake 4.5 手册 `cmake-cxxmodules(7)`
  写明 *"Only the Ninja Generators currently support `import std` because Visual Studio
  Generators do not support building BMIs for `IMPORTED` targets."*
  VS 生成器会在建 std 模块时直接失败；`CMakeLists.txt` 顶部有 FATAL_ERROR 守门。
- 命令（Git Bash 里用 `cmd //c xxx.bat` 调同样的内容）：

  ```bat
  call "D:\Apps\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
  cmake -S . -B build -G "Ninja Multi-Config"
  cmake --build build --config Release
  cmake --build build --config Debug
  ```

- 实测（本机 22 逻辑核，2026-11-28，干净 `build/`）：
  - 配置 **11.4 s**；Release 全量 **179.9 s / 0 error / 43 exe**；Debug 全量 **92.7 s / 0 error / 43 exe**。
  - 产物仍是 `build\Release\*.exe` / `build\Debug\*.exe`（Ninja Multi-Config 的默认输出目录），
    R10「测试 exe 只从 `build\Release` / `build\Debug` 启动」不变。
- 旧入口（`Visual Studio 18 2026` + `--parallel` + `build/Directory.Build.rsp`）**作废**；
  `Directory.Build.rsp` 现在只在 VS 生成器下才写，留着只是给外部宿主工程用。

> **2026-11-15 历史（作废但保留对照）**：生成器曾是 `Visual Studio 18 2026`，`--parallel` 映射
> MSBuild `/m`，并在构建目录写 `Directory.Build.rsp`（`/m`）兜底；当时"为什么不用 Ninja"的结论是
> "Ninja+MSVC 需要 VS 开发环境"，干净全量 129.1 s。以下是那一段的原始记录。
- 实测（本机 22 逻辑核）：
  - `cmake --build build --config Release --parallel --clean-first`：**155.6 s / 0 error / 39 exe**
  - 单 TU 增量（改 `hello_app.cpp` → `--target ui_hello`）：**11.8 s / exit=0**
  - 对照：串行默认命令 **560.1 s（9.33 min）**；VS+`.rsp(/m)` 125.6 s；Ninja 129.1 s。
  - 结论：`--parallel` 是**必须**的；漏加就退化成 9 分钟。
- 下面 §1–§8 是 2026-11-14 PCH 时代的历史记录，其 `build.ps1` / `--preset` 命令已不适用。

> **2026-11-15 更新（PCH 已退役）**：PCH 已**整体退役**，构建改走 **C++20 modules**（`fusion.ui`）。
> 干净全量（删 `build/` 重配 + `cmake --build build --config Release`）实测
> **107.0 s / 0 error / 39 exe**；`fusion.ui.ifc` **35.9 MiB**；40/40 TU 全部 `import fusion.ui;`。
> 详见文末 §9。以下 §1–§8 是 2026-11-14 的 PCH 时代记录，保留作历史对照。
>
> 旧结论（2026-11-14）：PCH 共享一份，干净全量 152.3 s；串行 560.1 s。


> **结论先行**
>
> 1. **硬指标「一次干净全量 Release ≤5 分钟」达标**：默认一条命令
>    `.\build.ps1 -Config Release -Clean`（VS 生成器 + 项目级并行 22 + **全 target 共享一份 PCH**）
>    实测 **152.3 s = 2.54 min**（提交后重验；提交前同配置 157.3 s），0 error
>    （对照：串行 560.1 s / 并行无 PCH 170.7 s）。
> 2. **「压到 ≤2 min」未达标**。本机测得的最好配置是 **Ninja + 共享 PCH = 147.8 s（2.46 min）**；
>    再往下不是编译开关能解决的，卡在 **40 个 TU × 22 路并行下单 TU 膨胀 5–7 倍** +
>    **PCH 自身的串行前置（~26 s）** + **gallery.cpp 的关键路径（118–140 s）**，见 §4。
> 3. **PCH 收益有限但方向正确**：CL 总工作量 3710 s → 2658–2906 s（**-22~28%**），墙钟从 180.8 s 降到
>    152.3–157.3 s（**-13~16%**）。
>    单 TU 冷编译 plain 14.03→6.58 s、tree_view 20.45→10.60 s、gallery 29.31→25.91 s；
>    但 PCH 只生成一份（12.7 s / 655 MB），在 22 路并行下这次生成要 ~26 s，所有 TU 都得等它。
> 4. **`import std;` 试点：工具链可行，架构不兼容 → 回退、未提交代码**（§5）。
>    MSVC 禁止「标准库头 + std 模块」混用；当前 106 个 UI 头全部文本包含 std 头，所以任何 UI TU 都用不了
>    `import std;`。CMake 4.2.1 的 `CMAKE_CXX_MODULE_STD` 还明确**不支持 VS 生成器**。
> 5. **内部模块：试到 ifc 生成，卡在边界 → 未提交半成品**（§6）。
>    `export module fusion.ui.core; export { #include property/ui_component }` 能编（14.3 s / **40 MB** ifc），
>    但 importer 一旦再文本包含 std 头就 C2572 重定义；要真正用起来必须整库改造（106 个头全部去 std 包含）。

---

## 1. 环境与命令

| 项 | 值 |
|---|---|
| 仓库 / HEAD | `D:\contribute\fusion_window` / `10435c1`（阶段 2 PCH + 死 glob 清理 + 本文件） |
| 编译器 | MSVC `19.51.36260.0`（VS 18 Community，工具集 `14.51.36231`） |
| CMake / 生成器 | CMake `4.2.1` / `Visual Studio 18 2026`（MSBuild `18.10.1`），Ninja `1.13.2`（VS 自带） |
| CPU | Intel Core Ultra 7 155H：6P + 8E + 2LPE = 16 核 / 22 逻辑（**45 W 级移动芯片**，全核负载掉频明显） |
| 内存 | 31.6 GB |
| 磁盘 | NVMe SSD |
| Defender | 实时防护开启；**非管理员，读不到也改不了排除项**（`Must be an administrator`） |
| 目标数 | 39 个 exe + `fusion_ui`(INTERFACE) + `fusion_pch`(OBJECT) |

**唯一验收命令（默认路径）**：

```powershell
.\build.ps1 -Config Release -Clean
# 等价：cmake --build build --config Release --clean-first --parallel 22
# （已删除 CMakePresets.json：统一用 cmake --build build --config Release）
```

回退到无 PCH（A/B 或怀疑 PCH 时）：

```powershell
cmake -S . -B build -DFUSION_PCH=OFF
```

---

## 2. 基线（阶段 0，2026-11-14 早先实测，保留）

| 基线 | 墙钟 | MSBuild 自报 | 并行度 / CPU | 说明 |
|---|---|---|---|---|
| A. 串行 `--clean-first` | **560.1 s = 9.33 min** | — | 1 核 | 默认命令，无 `/m` |
| B. 并行 `--clean-first -- -m`（22 节点） | **170.7 s = 2.84 min** | 2:47.92 | 平均 CPU **81.4%** → 17.9/22 核 | 满足 ≤5 min |

串行任务汇总：`CL` 538,045 ms / 39 次 = 13.8 s/TU；`Link` 13,251 ms / 39 次。
另：37 个 `vc145.pdb` 574 MB **全是 Debug 产物**；Release 不写 PDB（见 §4.4）。

---

## 3. 阶段 2：全 target 共享一份 PCH（已提交 `635d69c`）

### 3.1 做法

* `cmake/ui_pch.hpp`：收 `include/ui` + `include/platform` **全部头**（2.2 MB，不含 gallery 私有头），
  一份 PCH/配置，**655 MB**，烘一次约 12.7 s。
* `fusion_pch`（OBJECT 库，`cmake/pch_stub.cpp`）用 `/Yc` 生成；**39 个 exe 全部
  `target_precompile_headers(<t> REUSE_FROM fusion_pch)`**，共享同一份 `.pch`。
* `FUSION_SOURCE_DIR` 提到目录级 `/D`：`REUSE_FROM` 要求各 target 编译选项/定义完全一致
  （原先 17 个测试各自定义，值本来就是同一个仓库根）。
* `-DFUSION_PCH=OFF` 一键回退。

### 3.2 为什么不是「每 target 一份 PCH」（任务要求的 A/B，实测否决）

| 方案 | 单 TU 成本 | 结论 |
|---|---|---|
| 不挂 PCH | plain **14.03 s** / tree_view 20.45 s / gallery 29.31 s | 基准 |
| 每 target 各烘一份（INTERFACE 传播） | 烘 PCH 8.93 s + TU 6.58 s = **15.5 s** | **比不挂更慢**，小 TU 净亏 |
| 全项目一份 + REUSE_FROM | 12.7 s 只付一次；TU 6.58 / 10.60 / 25.91 s | 采用 |

### 3.3 实测（同机、同脚本 `build/_perf2.ps1`、干净全量 Release）

| 配置 | 墙钟 | avg CPU | CL 合计 | Link 合计 | 备注 |
|---|---|---|---|---|---|
| 无 PCH（同 HEAD） | 180.8 s | 78.6% | 3710 s | 131 s | CL 工作量大 |
| 共享 PCH | 173.5 s | 55.6% | 2842 s | 146 s | **-4% 墙钟 / -23% CL** |
| 共享 PCH（最终 HEAD，含死 glob 清理） | 157.3 s | 56.5% | 2658 s | 134 s | **-13% 墙钟 / -28% CL** |
| 共享 PCH（提交后重验，HEAD） | **152.3 s** | 69.5% | 2906 s | 186 s | **-16% 墙钟**（同机波动 ±5%） |

> 后两行的差异主要来自机器状态（同配置多次在 157–174 s 之间波动，±5%）。
> **PCH 的真实价值**：CL 工作量稳定降 ~23–28%；单 TU 冷编译减半（增量开发快一倍）；
> CPU 从 80% 降到 56%（更少过热降频）。干净全量的墙钟收益被 §4.3 的串行前置吃掉了大半。

### 3.4 `/FS` + `/MP` 共存实测

* Release **不写 PDB**（`build/**/Release/*.pdb` 数量 = 0，CL 行里没有 `/Zi`，只有 `/Fd`），
  所以 `/FS` 在 Release 是**空操作**，不是瓶颈；Debug 才写 PDB（37 × ~15 MB），`/FS` 保留用于防 C1041。
* `/MP22` 对本项目（每 exe 1 个 .cpp）无收益，真正起作用的是 MSBuild 的项目级并行；保留它只是为了以后拆 TU。
* `--clean-first` 的删除量约 1.3 GB（655 MB PCH + 578 MB obj + 47 MB exe），**不构成秒级瓶颈**。

---

## 4. 地板分析：为什么「CL -23%」换不来「墙钟 -23%」

> 方法：用 Ninja 的 `.ninja_log`（每条 edge 的 start/end，毫秒级）做**逐编译单元时间线**，
> 再用 MSBuild 的 `-clp:PerformanceSummary` 做任务类型汇总。Ninja 与 MSBuild 的墙钟差
> 只反映生成器开销，CL 本身一致。

### 4.1 固定/空转成本（不是地板）

| 项 | 实测 | 说明 |
|---|---|---|
| 全量已最新时的空转构建 | **6.3 s** | 45 个工程的求值 + tlog 检查（MSBuild） |
| `CustomBuild`（含每工程 `cmake --check-stamp-file`） | 36.4 s 合计 / 40 次 | 每个工程 ~0.9 s，并行后墙钟 ~2 s |
| 版本资源 `gen_version.cmake` | **1.39 s × 5 个 target** | 并行跑，墙钟 ~1.4 s；不是瓶颈 |
| `RC` | 7.6 s / 5 次 | 可忽略 |
| `Link` | 134 s 合计 / 39 次 = 3.4 s | 并行后 ~5 s 尾巴 |
| `MSBuild` 任务本体 | 1650 s 合计 / 166 次 | 是"包住 CL 的外壳"，不是独立成本 |
| `--clean-first` 删除 | 1.3 GB | 秒级 |

**结论：固定成本合计 < 10 s，地板不在这里。**

### 4.2 一次干净构建的逐编译单元时间线（Ninja，无 PCH，干净全量 161.4 s）

| 类别 | 次数 | 合计 | 最长 |
|---|---|---|---|
| `.obj`（编译） | 40 | **2851 s** | 140.0 s（`gallery.cpp.obj`） |
| `.exe`（链接） | 39 | 72 s | 4.9 s |
| `.rc/.res` | 15 | 13 s | 1.4 s |

Top（含排队，单条 edge 的墙钟）：

| # | TU | 时长 |
|---|---|---|
| 1 | `gallery.cpp` | **140.0 s** |
| 2 | `widgets_smoke.cpp` | 107.8 s |
| 3 | `target_range.cpp` | 107.0 s |
| 4 | `ui_font_test.cpp` | 106.0 s |
| 5 | `ui_transition_test.cpp` | 104.4 s |
| 6 | `layout_repro.cpp` | 104.4 s |
| 7 | `demo.cpp` | 102.6 s |
| 8 | `lifecycle_test.cpp` | 101.8 s |
| 9 | `scrollbar_controls_test.cpp` | 80.2 s |
| 10 | `split_view_test.cpp` | 65.1 s |

**关键数字**：同一条 TU 单独冷编译是 14–30 s，22 路并行下变成 **65–140 s（5–7 倍膨胀）**。
原因三者叠加：16 物理核跑 22 个 CL（含 c1xx+c2 双线程）→ 超订；45 W 功耗墙 → 全核频率腰斩；
P/E 核调度 + 内存带宽争用。

### 4.3 两波 + PCH 串行前置（PCH 版 Ninja，147.8 s）

* 第 1 波：22 个 TU **在 t=26.7 s 才开始**——它们在等 `fusion_pch` 把 655 MB PCH 烘出来
  （单线程 12.7 s，22 路并行下 ~26 s）。这是 PCH 的**串行前置税**。
* 第 2 波：t=71–102 s 陆续开始，跑 50–80 s。
* 收尾：`gallery.cpp`（118.1 s，第 1 波）在 **t=144.8 s** 结束 → 链接 → **t=147.8 s 墙钟**。
* 即 `墙钟 ≈ PCH 前置(26 s) + 第 2 波最晚结束者`；无 PCH 时 `墙钟 ≈ 第 2 波结束(158 s)`。

**为什么 PCH 降了 23% 工作量却只快 4%**：省下的单 TU 时间被 26 s 串行前置 + 每 TU 读 655 MB PCH 的
I/O/反序列化成本抵消。Ninja+PCH 仍比 Ninja 无 PCH 快 13.6 s（161.4→147.8），但远小于 23%。

### 4.4 PDB / `/Z7` / `/FS`

* Release：`DebugInformationFormat` 为空，CL 只有 `/Fd` 没有 `/Zi`，**实测 0 个 Release PDB**。
  → `/FS` 在 Release 是空操作；`/Z7`（调试信息进 obj）会**新增**信息、拖慢编译，Release 不需要。
  **本项无可优化空间**，574 MB PDB 是 Debug 既有产物，与干净全量 Release 无关。

### 4.5 Defender

实时防护开启；**当前会话非管理员**，`Get-MpPreference` 返回 `Must be an administrator to view exclusions`，
无法查看/新增排除项（未尝试任何绕过安全策略的手段）。CPU 采样里 CL 只占约一半 CPU 时间、
其余被系统/扫描占用，**高度怀疑 Defender 是并行效率只有 3–4 倍的主因之一**，但无权限给出 A/B。

### 4.6 生成器与并行度

| 配置 | 墙钟 | avg CPU | 说明 |
|---|---|---|---|
| MSBuild 无 PCH | 180.8 s | 78.6% | 基线路径 |
| MSBuild + PCH | 157.3 s | 56.5% | **当前默认** |
| Ninja 无 PCH | 161.4 s | 85.5% | 生成器省 ~19 s |
| Ninja + PCH | **147.8 s** | 74.7% | **本机最好** |
| Ninja 无 PCH `-j12` | 173.6 s | 74.4% | 降并行度**不利**（3.3 波） |

→ 不是 MSBuild 求值的问题（Ninja 只快 10–19 s），**地板在 cl 里**；
`-j` 在 12–22 之间基本平坦，22 已是本机最优点。

### 4.7 地板结论

> 干净全量的墙钟 ≈ **PCH 前置（0–26 s）+ 两波 × 单 TU 膨胀时间**。
> 要把 157 s 压到 ≤132 s（-16%），只有三条路：
> 1. **继续砍单 TU 工作量**（PCH 已把头部税砍到极限，剩下的 60–75% 是模板实例化/codegen）——
>    内部模块（§6）是唯一能再砍一刀的机制；
> 2. **拆 gallery.cpp**（关键路径 118–140 s）：把 catalog 页工厂拆成第二个 TU 并行编，
>    理论墙钟可到 ~110 s，但要动产品代码（17 页工厂/像素对齐回归），本轮未做；
> 3. **去掉 PCH 串行前置**：需要预烘 PCH / 缓存 ifc，干净构建语义下不可行。
>
> 纯构建开关（`/MP`、`/FS`、`/Z7`、`-j`、生成器）已经探完，**没有更多余量**。

---

## 5. 阶段 3：`import std;` 试点（结论：回退，不提交）

### 5.1 CMake 侧硬限制

CMake 4.2.1 configure 后 `build/CMakeFiles/4.2.1/CMakeCXXCompiler.cmake` 写死：

```
set(CMAKE_CXX_COMPILER_IMPORT_STD "")
set(CMAKE_CXX23_COMPILER_IMPORT_STD_NOT_FOUND_MESSAGE "Unsupported generator: Visual Studio 18 2026")
```

→ `CMAKE_CXX_MODULE_STD` / `set_property(TARGET ... CXX_MODULE_STD ON)` **在 VS 生成器下不可用**，
只能用 Ninja（需独立 build 目录 + VsDevCmd 环境）。这是 CMake 的能力边界，不是配置问题。

### 5.2 手搓 std.ifc（VS 生成器下可行）

```powershell
cl /c /std:c++latest /EHsc /MD /O2 /nologo /interface `
   "<toolset>\modules\std.ixx" /ifcOutput std.ifc /Fo:std.obj
# 实测：6.3 s，std.ifc = 37.5 MB
```

消费端：`cl /std:c++latest /reference std=std.ifc`（**不要用 `/stdIfcDir`**：MSBuild 的 CL 任务会把它
当成自己的 `StdIfcDirectory` 元数据吃掉，生成出来是空值，目录反而被当成源文件 → C1083/LNK1181）。
纯 std TU（`import std;` + `std::vector`）**编译、链接、运行全部通过**。

### 5.3 与现有架构不兼容（否决原因）

MSVC 14.51 不支持「标准库头 + std 模块」混用，两种顺序都实测失败：

| 测试 | 结果 |
|---|---|
| `#include <vector>` → `import std;`（玩具 TU） | 通过 |
| 真实 UI TU（`ui/api/app.hpp` 等，含 windows/string/format…）+ `import std;` | **C2011 / C2953 / C2995 / C2374 重定义** |
| `import std;` → `#include <windows.h> / <string>` | **C2374 / C2995 重定义**（`__msvc_bit_utils.hpp` 等） |
| 内部模块 importer + 文本 `<string>` | **C2572 重定义默认参数**（见 §6） |

当前 **所有 106 个 `include/ui` 头都文本包含 std 头**，因此任何 UI TU 都无法 `import std;`；
强行只在 2 个 target 上打开会直接编译失败（已实测）。**没有可提交的代码**，`CMakeLists.txt` /
`CMakePresets.json` / 两个源文件的试点改动已 `git checkout` 回退。

### 5.4 下一步（依赖阶段 4）

只有把 UI 变成模块、让 importer **不再文本包含 std 头**，`import std;`（或模块内 `export import std;`）
才有意义。顺序应是：内部模块 → std 模块，而不是反过来。

---

## 6. 阶段 4：内部模块（试到哪一步 / 卡在哪 / 下一步）

### 6.1 试到哪一步（有实测）

在 `build/modprobe/` 里做了**一次性可行性探针**（未进仓库）：

```cpp
module;
#include "cmake/ui_pch.hpp"          // 把 std/windows/D2D 全放进全局模块片段
export module fusion.ui.core;
export {                              // MSVC 扩展：整体导出已有头
#include "ui/core/property.hpp"
#include "ui/core/ui_component.hpp"
}
```

* 编译命令：`cl /c /std:c++latest /EHsc /MD /O2 /utf-8 /D UNICODE /D _UNICODE /interface ...`
* **ifc 生成成功：14.3 s，`fusion.ui.core.ifc` = 40.1 MB**（对比 PCH 655 MB，小 16 倍）。

### 6.2 卡在哪

| 卡点 | 证据 |
|---|---|
| importer 一旦再文本包含 std 头就炸 | `import fusion.ui.core; #include <string>` → **C2572 重定义默认参数**（`basic_ios`/`basic_streambuf`/`type_traits`…） |
| 根因 | 模块的全局模块片段里的 std 声明与 importer 自己再解析的 std 头**合并冲突**；MSVC 要求 std 只从一个来源来（模块或头，二选一） |
| 边界不是 2 个头 | `ui/core/{property,ui_component}.hpp` 被 **40+ 个组件头直接/间接包含**；只要还有任何头文本包含它们，importer 就会拿到两份实体（ODR） |
| 需要的工作量 | 106 个 `include/ui` 头全部改成「模块内 import std、不再文本包含 std」+ 所有 consumer 改 `import`；这是一次整库边界重构，不是构建配置改动 |

### 6.3 下一步（给后续专员的路线）

1. 先做一个**叶子模块**（不依赖其它 UI 头、也不被其它头 include 的，例如 `ui/gfx/color.hpp`）
   验证 CMake `CXX_MODULES` + MSBuild 的 file-set/扫描边界（CMake VS 生成器支持 C++20 模块扫描，
   但本项目尚未有任何 `CXX_MODULES` 源）。
2. 再按依赖拓扑自底向上：`property` → `events` → `theme` → `ui_component` → `widgets`，
   每层都要求「模块内 `import std;`，模块外不再文本包含 std」。
3. 全部完成后再谈 `import std;` 与 PCH 的替换关系；在那之前 PCH 是净收益。
4. **不要提交半成品**：模块文件 + 头文件双轨并存会造成 ODR 冲突，比不做好。

---

## 7. 验收（本轮最终数字）

```
配置   : HEAD 10435c1（阶段 2 PCH + 死 glob 清理），默认路径（VS 18 + 共享 PCH + /MP /bigobj /FS + 并行 22）
命令   : .\build.ps1 -Config Release -Clean
结果   : exit=0，0 error
墙钟   : 152.3 s（2.54 min）        <- 基线 170.7 s / 串行 560.1 s（同配置提交前 157.3 s）
CL     : 2905.6 s 合计 / 41 次      <- 无 PCH 3710 s（-22%）
Link   : 185.9 s 合计 / 39 次
avg CPU: 69.5%（PCH 版；无 PCH 78.6%）
回归   : ui_gallery --auto  exit=0 pass=1（leafSwitch=54/54）
         fusion_window        exit=0 WM_CLOSE 后 6 ms
         ui_hello             exit=0 WM_CLOSE 后 6 ms
Debug  : ui_hello / ui_gallery 增量编译通过（PCH 同样生效，40 s 含 Debug PCH 生成）
```

**最好但未设为默认的配置**（需要 VsDevCmd 环境 + 独立 build 目录，且测试 exe 不在 `build\Release`，
与 R10 的启动路径约定冲突，故只作为数据给出）：

```powershell
# 在 VsDevCmd 里：
cmake -S . -B build-ninja -G Ninja -DCMAKE_BUILD_TYPE=Release `
      -DCMAKE_MAKE_PROGRAM="<VS>\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
cmake --build build-ninja -j 22 --clean-first     # 实测 147.8 s（PCH）/ 161.4 s（无 PCH）
```

---

## 8. 复现资料

| 文件 | 内容 |
|---|---|
| `build/_perf2.ps1` | 干净全量计时 + CPU/内存采样 + MSBuild 任务汇总（本文件所有 MSBuild 数字） |
| `build/_perf_cmd.ps1` | 任意命令计时（Ninja 对照、单 target） |
| `build/_regress.ps1` | `ui_gallery --auto` + 起停回归（结果写 `build/`） |
| `build/perf2_final2.*` | 最终验收构建的 stdout/binlog/log |
| `.ninja_log`（临时目录） | Ninja 逐 edge 时间线（§4.2/§4.3 的来源；临时目录已删，命令见 §7） |


---

## 9. 2026-11-15：PCH 退役，整库 C++20 模块落地（当前默认）

### 9.1 一条命令

```powershell
cmake -S . -B build -G "Visual Studio 18 2026"   # 首次/换工具链；9–10 s
cmake --build build --config Release             # 日常构建（本文件所有“模块墙钟”都是这一条）
```

不需要 `build.ps1`、不需要 preset、不需要开发者命令行；产物在 `build\Release\*.exe`（R10 路径不变）。
`build.ps1` / `CMakePresets.json` 已于 2026-11-15 删除，唯一入口就是 CMakeLists.txt。

### 9.2 实测（干净全量：删 build → CMake 4.5 重配 → 一条命令）

| 项 | 数字 |
|---|---|
| 配置（首次，含工具链探测） | 6.4–10.0 s |
| **干净全量构建墙钟** | **107.0 s = 1.78 min**（对照：PCH 152.3 s / 串行 560.1 s） |
| 错误 / 产物 | **0 error / 39 个 exe** |
| `fusion.ui.ifc` | **35.9 MiB（37,691,556 B）** |
| 模块接口编译（`cl /interface`，C++20） | **32.4 s** |
| CMake 模块目标（扫描+编译+lib） | ~35–39 s（串行前置） |
| `MultiToolTask`（扫描+编译）合计 | 1007.6 s / 40 次 |
| `SetModuleDependencies`（消费端模块扫描）合计 | 369.4 s / 40 次 |
| `Link` 合计 | 106.3 s / 39 次 |
| avg CPU | 44% |

**40/40 TU 验证**（新工具链直接编，逐 TU 计时）：

| 项 | 数字 |
|---|---|
| 通过 | **40 / 40**（36 个 src + 4 个 examples；0 失败） |
| 单 TU | min 1.84 s / avg 5.61 s（不含进程启动约 4–5 s）/ max 15.19 s（gallery） |
| 40 TU 串行合计 | 247.4 s（并行构建下被 22 路摊薄） |

### 9.3 做了什么

* 删除 PCH 全套：`fusion_pch` OBJECT 库、`target_precompile_headers(... REUSE_FROM ...)`、
  `cmake/ui_pch.hpp`、`cmake/pch_stub.cpp`、`FUSION_PCH` 选项与所有分支注释（`git grep` 在代码里为 0，
  仅本文件/历史文档保留说明）。
* `fusion_ui_module`（STATIC）+ `FILE_SET CXX_MODULES FILES modules/fusion.ui.ixx`；
  另加 **模块实现单元** `modules/fusion.ui.impl.cpp`（见 9.4）。
* 40 个 TU 机械迁移：删项目头/std 头，保留系统头（`windows.h / windowsx.h / stdio.h / d2d1*.h /
  dwrite.h / wrl.h`）+ `import fusion.ui;`。**没有改任何 facade 内部写法/公开 API**（lambda 原样保留）。
* 39 个 exe：`target_link_libraries(<t> PRIVATE fusion_ui_module)`；CMake 自动做模块扫描 + `/reference`。

### 9.4 两个必须记住的坑

1. **`__tlregdtor`（已修）**：`popup_shadow.hpp` 的 `inline` 函数里有 `thread_local`；模块 importer
   重新展开该 inline 体时，把 TLS 辅助函数按 C++ 链接引用（`?__tlregdtor@@YAHXZ`），CRT 只有 C 链接
   版本 → `ui_overlay_test` LNK2019。修法：把线程局部缓存的**定义**搬进模块实现单元
   （`ThreadLocalPopupShadow()` 非 inline 访问器），语义仍是每线程一个缓存。
2. **不要在模块里 `#include` std 头到 purview 之外的地方**：本工程把 std 头放在导出块里（GMF 只放系统头），
   importer 因此不允许再文本包含 std 头——这就是 40 个 TU 必须删 std include 的原因。

### 9.5 与 50–70 s 目标的差距（下一步）

当前 107 s，未达 50–70 s。已定位的大头：

* 模块接口单元是**串行前置**（扫描 + 编译 ≈ 35–39 s，其中 `cl /interface` 本身 32 s）；
* 39 个消费端各自还会跑一次模块扫描（`SetModuleDependencies` 369 s 合计，每次要加载 35.9 MiB ifc）；
* 剩下的 `Link` 106 s 合计（39 次）。

候选优化（按性价比）：
1. 消费端跳过模块扫描、改显式 `/reference`（本轮试过 `CXX_SCAN_FOR_MODULES OFF` + `/reference`，
   与 CMake 注入的引用冲突报 C7684，需要更细的方案）；
2. 拆分 `fusion.ui` 模块（例如把 3D/gallery 私有头拆出去）以缩小 ifc 和扫描量；
3. 链接侧（`/OPT:REF`、减少静态库重复对象）。

### 9.6 回归（HEAD 二进制）

| 项 | 结果 |
|---|---|
| `ui_gallery --auto` | exit=0 **pass=1**（leafSwitch=54/54） |
| `fusion_window` 起停 | exit=0，WM_CLOSE 后 **9 ms** |
| `ui_hello` 起停 | exit=0，WM_CLOSE 后 **9 ms** |
| R1（gallery 自检 2 次） | `firstMs=0.45/0.47`、`peakMs=2.22–2.34`、`wallPeak=2.36–2.62`、**over=0** |

> 注：本机自动化环境里 gallery 自检的滚轮注入没被窗口接住（`scroll sweep offset=0→0`），所以“滚动”
> 单独口径没测到；`peakMs` 是包含切页的全局峰值，仍 < 3 ms 且 over=0。R1 静止基线 0.63–0.85 ms 未退化。

## 10. 2026-11-17：Debug 全量构建预算（≤600 s）+ 并行度兜底

### 10.1 现象

2026-11-17 11:52 的 `cmake --build build --config Debug --parallel` 跑了 **15 分 32 秒**仍未结束
（42 个工程里只剩 `ui_canvas_test` / `ui_frameless` / `ui_theme_test` / `ui_virtual_list_test`
没链接完）。此前每次「提交后双配置重建」都被 Debug 拖住，Release 只用 2–3 分钟。

新判据（`docs/TODO.md` 第 16 条）：**Debug 全量（clean-first）墙钟 ≤600 s**。

### 10.2 时间花在哪

`/clp:PerformanceSummary`（22 逻辑核，2026-11-17，41 exe）：

| 项 | 累计 | 次数 |
|---|---|---|
| `ClCompile` | 1015 s | 42 |
| `Link` | 228 s | 41 |
| `SetModuleDependencies`（消费端模块扫描） | 406 s | 42 |
| `MSBuild`（含工程引用递归） | 1755 s | 256 |

分步计时：

| 场景 | 墙钟 |
|---|---|
| 只建 `fusion_ui_module`（4 个 `.cppm`，`--target`） | **41 s** |
| 单消费端 TU + 链接（`ui_hello`，`--target`） | **10 s** |
| 全量 clean Debug（并行，`--parallel`） | **93 s**（另四次 105 / 120 / 105 / 108 s） |
| 全量 clean Debug（**强制串行**，`-- "-m:1"`） | **363 s** |
| 全量 clean Debug（并行，**不写 `--parallel`**，靠 rsp） | **93 s** |
| 全量 clean Release（并行） | 177–206 s |

Debug 全量 ≈ 模块串行前置 41 s + 41 个消费端（各 8–10 s，22 路摊薄）+ 41 次链接/PDB。
**并行 93–120 s，强制串行 363 s，两种口径都在 600 s 预算内。**

所以 15 分 32 秒那次不是"Debug 天生慢"，而是当次叠加了额外开销：

* 上一次调试前刚跑完 Release 全量，紧接着 8 个 `--auto` 全屏测试同跑，GPU/CPU 被吃满；
* 编译期每个工程都写一份 `vc145.pdb`（实测 `ui_hello` 一份 5.2 MB，大 TU 更大），41 份全走
  `mspdbsrv`——MSVC 并发编译里最容易卡住的位置；
* 首次往 2.7 GB 新 PDB 写入，触发杀软实时扫描。

> 注意：`/clp:PerformanceSummary` 的累计值（`ClCompile 1015 s`）**不能**用"累计 ÷ 并发"去推串行墙钟：
> 它把每个消费端的模块扫描与编译各算一次，且并行时单 TU 会因超线程/降频膨胀。串行口径只认实测值 363 s。

### 10.3 修复

1. **并行度兜底**：CMake configure 时在**构建目录**写 `build/Directory.Build.rsp`（内容 `/m`）。
   MSBuild 构建 `build/` 下的工程会自动读它（日志里能看到
   `从以下响应文件中读取了一些命令行开关: ... build\Directory.Build.rsp`），
   于是**任何入口都并行**：`cmake --build build --config Debug`（不写 `--parallel`）实测 **93 s**，
   与带 `--parallel` 完全相同。仓库根仍然只有 `.gitignore` / `AGENTS.md` / `CMakeLists.txt`，
   rsp 落在已被 gitignore 的 `build/`。
2. **Debug 调试信息 `/Z7`**：`set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug>:Embedded>")`。
   编译期不再为每个工程各写一份 PDB（A/B 实测：默认 `/Zi` 会在 `build/<target>.dir/Debug/` 生成
   `vc145.pdb`，`ui_hello` 一份 5.2 MB；改 `/Z7` 后该目录下 0 份），`build/Debug` 总量 **3.0 GB → 2.8 GB**，
   41 路并发编译时不再挤在 `mspdbsrv` 上。代价是调试信息进了 `.obj`，链接后的 exe PDB 略大
   （`ui_hello` 59 MB → 97 MB），总量持平。
   （`/DEBUG:FASTLINK` 在 VS 2022+ 工具链已废弃，实测 `LNK4315` 并回退到 FULL，不能用。）
3. **预算门禁**：`python tools/build_time.py` 跑一轮 Debug clean 全量并写
   `artifacts/selftest/build_perf.txt`：
   `build_perf config=Debug clean=1 elapsed_s=108 exes=41 cores=22 budget_s=600 pass=1`。

### 10.4 串行口径（对照）

`cmake --build build --config Debug --clean-first -- "-m:1"`（强制单节点，41 个 exe 齐）实测 = **363 s**。
即使完全不并行也在 600 s 预算内；并行只是把 363 s 压到 ~100 s。串行也远慢于预算 15 分钟，
说明 15 分 32 秒那次的主因是 10.2 列出的叠加项，而不是"Debug 编译量本身超预算"。

### 10.5 红线和残余风险

- **同一时刻只允许一个构建**（R6/R10）；构建期间不要跑 `--auto` 全屏测试（吃满 GPU/CPU）。
  两者叠加能把 ~100 s 变成 15 分钟——这正是本次要修的现象。
- 预算按 22 逻辑核测得；探针把 `cores=` 写进证据，换机器/降频按比例看。串行（1 核）口径 363 s，
  仍是预算的 60%，所以即使环境只给单核也有余量。
- 剩下的地板：41 次模块扫描（406 s 合计）+ 41 次链接。要再压到 60 s 以内只能拆模块分区
  （R57 现在是 3 分区，动之前先改规则）。
