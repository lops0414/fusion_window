# 整库模块化试点报告（C++20 modules，2026-11-14）

> 结论：**技术路线已跑通到 33/40 个 TU，但被 MSVC 14.51 的硬限制卡住，未落地。**
> 默认路径不变（PCH，干净全量 152.3 s）。本文件记录原型配方、实测数字、最小复现与下一步，
> 避免下一位专员重复踩坑。

## 1. 目标与做法

把 `include/ui` + `include/platform` + `include/gallery` + `include/demo` + `deps` 的**全部** 106 个头
编成**一个** C++20 模块 `fusion.ui`，39 个 exe 的 TU 只 `import fusion.ui;`，不再文本包含项目头/std 头。

模块接口单元 `modules/fusion.ui.ixx` 的结构（原型已验证可编译）：

```cpp
module;
// 全局模块片段：只放系统头（不导出，避免 C2294 内部链接符号）
#include <windows.h>
#include <windowsx.h>
#include <d2d1.h> <d2d1_1.h> <d2d1helper.h> <d3d11.h> <dcomp.h> <dwmapi.h>
#include <dwrite.h> <dwrite_2.h> <dwrite_3.h> <dxgi1_3.h> <imm.h> <intrin.h>
#include <msctf.h> <timeapi.h> <uianimation.h> <uxtheme.h> <wrl.h> <wrl/client.h>

export module fusion.ui;
export {
// 标准库头：放在导出块里（Windows 头已把 CRT 部分带进 GMF，不会 C2294）；
// importer 因此拿到完整 std，且**不允许**再文本包含 std 头。
#include <algorithm> ... <vector>     // 53 个，仓库里出现过的并集
// 项目头：ui/ platform/ gallery/ demo/ deps/ + tests/hitindex_legacy.hpp
#include "ui/api/app.hpp"
...
}
```

编译（VS 生成器即可，不需要 CMake 的 CXX_MODULES；和 std.ifc 一样走 `/interface` + `/reference`）：

```powershell
cl /c /std:c++latest /EHsc /MD /O2 /bigobj /utf-8 /D UNICODE /D _UNICODE `
   /Iinclude /Ideps /Itests /interface /ifcOutput fusion.ui.ifc modules/fusion.ui.ixx `
   /Fo:fusion.ui.obj
# 消费端
cl /c /std:c++latest /EHsc /MD /O2 /bigobj /utf-8 /D UNICODE /D _UNICODE `
   /Iinclude /Ideps /Itests /reference fusion.ui=fusion.ui.ifc foo.cpp
# 链接时把 fusion.ui.obj 一起链上（inline/模板实例都在里面）
```

消费端源码形态（**不再包含任何项目头/std 头**，只保留用到的系统头拿宏）：

```cpp
#include <windows.h>          // WM_* / GET_X_LPARAM / DPI_AWARENESS_*
#include <windowsx.h>
#include <stdio.h>            // stdout/stderr
#include <d2d1.h> <d2d1_1.h> <d2d1helper.h> <dwrite.h> <wrl.h>  // 公开 API 暴露的 D2D 类型
import fusion.ui;
// ...原 .cpp 主体不变
```

## 2. 实测数据（原型）

| 项 | 数字 |
|---|---|
| 模块接口编译（含 106 个头 + 53 个 std 头） | **29.6–37.8 s**，一次/配置 |
| `fusion.ui.ifc` | **42.2 MB** |
| `fusion.ui.obj` | 40.6 MB |
| 迁移 40 个 TU 后逐个 `cl /c` | 175.9 s 串行（**≈4.4 s/TU，含进程启动**） |
| 对照：当前 PCH 路径单 TU | 6.6–25.9 s（plain 6.6 / tree_view 10.6 / gallery 25.9） |
| 编译通过 | **33 / 40** |
| 失败 | 7 个，全部同一个错误 |

**收益推算**：若 40 个 TU 全部可 import，并行干净全量 ≈ 模块 30 s（串行前置）+ 两波 × ~3.4 s + 链接 ~5 s
≈ **50–70 s**（当前 152.3 s），足以把「≤2 min」拉开一倍余量。

## 3. 卡点：MSVC 的模块 lambda 限制（7 个 TU）

失败样例（`ui_theme_test` / `lifecycle_test` / `tree_view_test` / `split_view_test` / `ui_canvas_test` /
`target_range` / `caption_canvas_window`）：

```
include/ui/api/widgets.hpp(280): error C2440: 无法从“initializer list”转换为
    “ui::WidgetFacade::<lambda_120_4ecaa133_>”
include/ui/theme/theme_service.hpp(117): error C2440: ... “ui::ThemeService::<lambda_306_...>”
```

根因：这些类的**成员初始化器里用了 lambda**：

```cpp
Property<float> preferredHeight = Property<float>(
    [this] { return preferredHeightValue_; },
    [this](float value) { ... RequestLayoutAfterPropertyChange(); });
```

MSVC 14.51 给「模块接口里的 lambda」**模块内部链接**：模块自己编没问题，但 importer（或模块实现单元）
一旦需要重新展开包含这些 lambda 的类定义（隐式构造函数、inline 成员），就报 C2440。

### 3.1 最小复现（12 行）

```cpp
// m.ixx
module; #include <functional>
export module m;
export template <typename T> struct P {
    std::function<T()> g; std::function<void(const T&)> s;
    P(std::function<T()> a, std::function<void(const T&)> b) : g(a), s(b) {}
};
export struct S { P<float> x{ [] { return 1.0f; }, [](float) {} }; };
// use.cpp: import m; int main(){ S s; }   → C2440
```

### 3.2 试过但**无效**的绕法（都已实测）

| 绕法 | 结果 |
|---|---|
| 把默认构造函数声明成 `S();`，在**模块实现单元**里 `S::S() = default;` | 实现单元同样 C2440（看不到接口单元的 lambda） |
| 把 `S::S() = default;` 定义在**模块接口单元**里 | 消费端仍 C2440（编译器仍重新解析成员初始化器） |
| 只声明不定义 | 消费端能编过，但链接缺符号；实现单元又编不过（同上） |
| 接口单元 + 消费端都加 `/experimental:module` | 仍 C2440 |
| 把 lambda 换成 `std::function(...)` / 显式 `P(...)` 构造 | 无效（类型仍是 lambda） |
| 让 TU 成为模块**实现单元**（`module fusion.ui;`） | 仍 C2440 |

唯一可行方向：**让导出的类定义里不再出现 lambda**。

## 4. 需要的改造范围

统计（`Property<T>` 成员初始化器里带 lambda 的站点）：

| 文件 | 站点 |
|---|---|
| `include/ui/api/facades_overlay.hpp` | 42 |
| `include/ui/api/facades_primitives.hpp` | 26 |
| `include/ui/api/facades.hpp` | 23 |
| `include/ui/api/widgets.hpp` | 19 |
| `include/ui/api/facades_input.hpp` | 13 |
| `include/ui/api/layout.hpp` | 7 |
| `include/ui/core/layer.hpp` / `ui/gfx/canvas.hpp` / `ui/api/menu_bar.hpp` / `ui/api/title_bar.hpp` | 7 |
| **合计** | **137 处 / 10 个文件 / 约 40 个 facade 类** |

两种改法（都需要动产品代码，不是构建配置）：

1. **命名函数对象**：把每对 lambda 改成类内嵌套 `struct Getter/Setter`（有外部链接，可被 importer 使用），
   成员初始化器写 `Property<float>{ Getter{this}, Setter{this} }`。137×2 个小结构体，机械但量大。
2. **构造函数外移**：把带这些初始化器的构造函数声明在头里、**定义搬进模块接口单元**（接口单元里 lambda 可见）。
   注意 `= default` 不够（实测 3.2），必须把构造函数体连同成员初始化器显式写在接口单元里。

改完后的风险：facade 是公开 API，构造函数/属性绑定是热路径；需要全量回归（R1 帧预算、R15 命中、
R37 交互/`--auto`、R48 静止零重绘）。这也是本轮**没有直接动**它的原因——不是构建配置问题，
而是一次整库 API 重构。

## 5. 本轮结论与下一步

* **未提交任何模块化代码**（避免半成品：模块/头双轨会直接 ODR 冲突）。
* 默认构建保持 PCH 路线：干净全量 **152.3 s**（见 `docs/BUILD_PERF.md`）。
* 建议的推进顺序：
  1. 先改 `widgets.hpp` + `theme_service.hpp` 两个类（本轮 7 个失败的直接来源），验证 40/40 全绿；
  2. 再按上表逐文件改 facade，每改一个文件跑一次 40 TU 编译（协议已经脚本化，见 §6）；
  3. 全绿后把 `modules/fusion.ui.ixx` + CMake 的 `fusion_ui_module` 目标（custom target + `/reference`）
     落地，默认 `-DFUSION_MODULES=ON`，PCH 退役；
  4. 回归：`ui_gallery --auto`、各 `ui_*_test --auto`、demo 起停、R1 帧预算、R48 静止零重绘。
* 若不想动 137 处产品代码：保持 PCH；等 MSVC 放开「模块接口 lambda 的外部链接」后再评估。

## 6. 复现脚本（本轮用的，均在 `build/` 下，已被 ignore）

* `build/migrate/*.cpp`：40 个 TU 的 import 版（脚本化生成：去项目头/std 头、保留系统头、
  前置 compat 块、去 BOM）。
* `build/migrate/buildall.bat`：逐个 `cl /c ... /reference fusion.ui=...`，输出 `results.txt`（PASS/FAIL）。
* `build/modprobe4/full5.bat`：编译 `fusion.ui.ifc`（实验版）。
* 关键点：迁移脚本按 **Latin1 字节**读写（源码是 GBK），只改 ASCII 行，避免中文注释被转码破坏；
  文件可能有 BOM/CRLF/LF 三种形态，必须都处理。

---

## 2026-11-15 更新：C2440 已被工具链修复，命名 functor 方案作废

- 用户已升级 **MSVC 19.52.37029（toolset 14.52）+ CMake 4.5.0**，模块接口里的 lambda 不再被判成模块内部链接，importer 展开 facade 类不再报 `C2440`（用户已实测）。
- 因此「lambda 批 1/批 2」的**命名 functor 改造全部放弃**：`widgets.hpp` / `theme_service.hpp` 保持原 lambda 写法（基底不动），`wip/modules-lambda` 分支已删除。
- 保留物只有 `modules/fusion.ui.ixx`（模块接口原型，已收进 main）。
- 下一步：用新工具链直接验证 **40/40 TU** 可 `import fusion.ui;`，然后按「主工程最小接法」接入 `FILE_SET CXX_MODULES`，一条 `cmake --build build --config Release --parallel` 出二进制。


---

## 2026-11-15（最终）：已落地，PCH 退役

* 工具链：MSVC **19.52.37029**（14.52.37025）+ CMake **4.5.0**。C2440 已被工具链修复，
  因此 **lambda 原样保留**（不做 functor 改造，`widgets.hpp`/`theme_service.hpp` 未动）。
* 主工程接法（已提交）：
  ```cmake
  add_library(fusion_ui_module STATIC)
  target_link_libraries(fusion_ui_module PUBLIC fusion_ui)
  target_sources(fusion_ui_module PUBLIC FILE_SET CXX_MODULES FILES modules/fusion.ui.ixx)
  target_sources(fusion_ui_module PRIVATE modules/fusion.ui.impl.cpp)   # 模块实现单元
  # 39 个 exe：target_link_libraries(<t> PRIVATE fusion_ui_module)，源码 import fusion.ui;
  ```
* 40 个 TU（36 src + 4 examples）全部迁移为 `import fusion.ui;`（去项目头/std 头，保留系统头）。
* **一条命令**（2026-11-15 起生成器 = `Ninja Multi-Config`，见 `docs/BUILD_PERF.md` §0）：
  一次性 `cmake -S . -B build -G "Ninja Multi-Config" -DCMAKE_MAKE_PROGRAM=<VS 自带 ninja>`，
  之后 `cmake --build build --config Release --parallel`；产物 `build\Release\*.exe`，不需要任何脚本/preset（`--parallel` 不能省，否则退化为串行 560 s）。
  注意 Ninja+MSVC 需要 VS 开发环境（先 `Launch-VsDevShell.ps1` / `vcvars64.bat`）。
* 实测：干净全量 **107.0 s / 0 error / 39 exe**；ifc **35.9 MiB**；40/40 TU 通过；
  `__tlregdtor` 坑用模块实现单元修掉（popup 阴影 thread_local）。
* 未达 50–70 s 的原因与下一步见 `docs/BUILD_PERF.md` §9.5（模块串行前置 + 消费端扫描 + Link）。
