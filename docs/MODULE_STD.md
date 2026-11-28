# std 底座：C++23 + `import std;`（2026-11-28）

> 本文记录一次**底座级**改造：std 从"GMF 里文本包含一大堆 `<xxx>`"改成"只有 `import std;`"。
> 规则出处：`docs/RULES_ARCHIVE.md` R0 / R57。验收证据：`artifacts/selftest/module_std.txt`。

---

## 1. 起点：HEAD 编不过

`5480e3c`（"console.hpp 改为模块单元并依赖 utils.property"）把 `deps/utils/console.hpp` 改成了
`export module utils.console;`，但两个上游没跟上：

| 报错 | 根因 |
|---|---|
| `console.hpp(22): error C2059: 语法错误:"module"` | `fusion.base.cppm` 仍把它 `#include` 在 `export { }` 里；模块单元不能文本包含 |
| `C7760 / C7635` | 同上：`export module` / `import` 出现在 `export` 声明序列里 |
| `fusion.core.cppm(8): C7621 找不到模块分区 "base"` | `:base` 挂了 → `:core` 连带挂 → 41/43 个 exe 全挂 |

**结论**：`build/` 从零 configure + 构建，Release 10.7 s 后中止，**134 个 error、0/43 个 exe**。

## 2. 三个绕不开的硬事实（都实测过）

### 2.1 `import std;` 只有 Ninja 生成器支持

CMake 4.5 手册 `cmake-cxxmodules(7)` §"import std Support"：

> Only the Ninja Generators currently support `import std` because Visual Studio Generators
> do not support building BMIs for `IMPORTED` targets.

所以生成器从 `Visual Studio 18 2026` 换成 **`Ninja Multi-Config`**，代价是 shell 里必须先
`call vcvars64.bat`（这正是 2026-11-15 当初回退 Ninja 的理由）。`CMakeLists.txt` 顶部加了
FATAL_ERROR 守门，用 VS 生成器会在 configure 阶段就停下并给出可照抄的命令。

### 2.2 `import std;` 与任何 std 文本包含不能共存

最小复现（`module; export module m; export import std; export { #include "hdr.hpp" }`，
`hdr.hpp` 里 `#include <string>`）：

```
error C2011: "std::_Uninitialized": "enum" 类型重定义
fatal error C1116: 导入模块 "std" 时出现无法恢复的错误
```

**std 头必须清零**：全仓 703 处（123 个文件）一次删干净。工具 `tools/strip_std_includes.py`
（`--check` 模式进今日验收命令，要求 `removed=0`）。

### 2.3 宏和 C 全局名不会被模块导出

MSVC 的 `std.ixx` 把 C 头（`stdint.h`/`stdio.h`/…）放在它**自己的 GMF** 里，因此：

- `int64_t` / `uint32_t` / `size_t` / `uintptr_t` **不在** `import std;` 的名字空间里
  （1000+ 处使用，改 `std::` 前缀是纯噪音）→ 用 C++23 的 **`std.compat`** 模块：
  `export import std.compat;`，纯模块导入、不是文本包含，一次解决。
- 真正的宏（`stdout`/`stderr`/`errno`/`ERANGE`/`SIZE_MAX`/`ATOMIC_FLAG_INIT`）
  `std.compat` 也给不了（标准规定宏不导出）→ 逐个改标准库等价物：

| 用例 | 原写法 | 现写法 |
|---|---|---|
| 断言失败输出 | `fflush(stderr)` | `std::cerr.flush()` |
| 测试诊断行 | `std::fprintf(stderr, "%d", v)` | `std::cerr << std::format("{}", v)` |
| 数值上限 | `SIZE_MAX` | `(std::numeric_limits<size_t>::max)()`（括号防 `max` 宏） |
| 原子标志 | `= ATOMIC_FLAG_INIT` | `{}`（C++20 起默认构造即清零） |
| 格式化 | `swprintf_s(buf, L"%.1f", v)` | `std::swprintf(buf, std::size(buf), L"%.1f", v)` |
| 十进制解析 | `errno == ERANGE` | 只判 `!std::isfinite`（下溢得 0，随后按 min/max 夹紧） |
| 控制台附加 | `freopen_s(&s, "CONOUT$", "w", stdout)` | `utils::attach_console_streams()`（iostream rdbuf 重定向） |

`utils::attach_console_streams()` 的由来：`utils::console` 的输出去向是 `std::cout`/`std::cerr`，
而 `stdout` 是宏；函数内静态的 `Redirect` 在构造时把 `rdbuf` 换成 `CONOUT$` 的 `filebuf`，
析构时先还原再析构缓冲区，退出期 `std::cout` 不会持有悬垂指针。

## 3. 落地清单

1. **CMake**：`CMAKE_CXX_STANDARD 23`、`cxx_std_23`；生成器守门；`utils.*` 四支加入
   `FILE_SET CXX_MODULES`（`.hpp` 名字要 `set_source_files_properties(... LANGUAGE CXX)`，
   否则 Generate 阶段报 *"not a scheduled compilation"*）。
2. **模块单元**：`fusion:base` = `export import std;` + `export import std.compat;` +
   `export import utils.aver/console;`；`:core` 只 `import :base`；`fusion.testing` 同样
   `export import std;`。
3. **prelude 收窄**：删 `std_prelude.hpp` 与 `legacy_prelude.hpp`，只剩 `win32_prelude.hpp`
   （Win32/D2D/DWrite/DComp/TSF 头，仍只进 GMF，由 `/FI` 注入）。
4. **调用点**：703 处 std 文本包含清零；上面的宏用例逐个改写；`fatal_trap.hpp` 从
   `#include` 改成 `import utils.fatal_trap;`（34 个测试 TU）。
5. **文档**：R0/R54/R57/R58、HANDOFF §3、TODO §0/§3、BUILD_PERF §0、UI_TREE、INTEGRATION 同步。

## 4. 验收（`artifacts/selftest/module_std.txt`）

| 项 | 数字 |
|---|---|
| 双配置构建 | Release **43/43 exe、0 error、179.9 s**；Debug **43/43 exe、0 error、92.7 s** |
| std 文本包含 | 删除 **703** 处 / 123 文件，`--check` 现存 **0** |
| 编码 | 664 文件、mojibake **0**、BOM **0** |
| 回归 | `ui_gallery --auto` pass=1；`ui_property_subscribers_test` 19/19；`ui_layout_v7/ui_layout_grow/ui_animation/ui_scrollbar_controls` rc=0；另 10 个 `--auto` rc=0 |
| 性能（R1） | gallery 54 页切页+滚动：`firstMs=0.60 peakMs=2.18 wallPeakMs=11.80 over=0 budget=3.00` |
| 关窗（R0④） | hello 78.0 ms、gallery 139.3 ms、animation 114.0 ms（内部口径）、scrollbar_controls 207.1 ms、layout_v7 53.7 ms、tree_view 212.6 ms |

## 5. 已知口径 / 没做的事

- **旧版 `FUSION_GALLERY_SELFTEST=1` 自检**在非前台环境下会报 `keys-not-dispatched`×30 /
  `ime-not-ready` / `scroll-not-swept`——这正是 R6 写明的"依赖真实前台键盘"的老路径，
  R44 规定的 `--auto` 自驱动路径才是验收口径（本次 `--auto` pass=1）。
  同一构建在前台启动时性能行为 `peakMs=2.18 over=0`。
- `ui_tree_view_test` 手动关窗 `exit=1`：关窗耗时 212.6 ms 合格，退出码是"没跑完自检"的语义，
  与本次底座改造无关（基线编不过，无法 A/B）。
- `ui_animation_test` 由探针测出的"进程退出"约 5.9 s > 窗口关闭；内部口径
  `quit_to_run_return_ms=114.0` 才是"关窗"数字。**未改**，只记账。
