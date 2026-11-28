// fusion:base —— utils 层分区（aver 断言 / console 异步日志）
//
// 约定（R0 / R57，2026-11-28 改版）：
//   * **std 只走 `import std;`**：本单元 `export import std;`，消费端 `import fusion;` 即得；
//     全仓禁止任何 `#include <std 头>`（同一 TU 里与 import std 并存必然 C1116）。
//   * Win32 / D2D / DWrite / CRT 头只进 GMF（`prelude/win32_prelude.hpp` 一支，永不导出）。
//   * deps/utils 的 aver.hpp / console.hpp / fatal_trap.hpp / property.hpp 是**独立模块单元**
//     （各自 `export module ...`），
//     这里只能 `import` / `export import`，绝不文本包含（否则 C2059/C7760/C7635）。
module;
#include "prelude/win32_prelude.hpp"
export module fusion:base;
export import std;
// C 全局名兼容层：MSVC 的 std 模块把 C 头（stdint.h/stdio.h/…）放在它自己的 GMF 里，
// 因此 `import std;` 只带来 `std::int64_t`，拿不到 C 全局名（`int64_t`/`size_t`/`stderr`）。
// `std.compat` 是 C++23 的标准模块、`std` 的超集，**纯模块导入、不涉及任何文本包含**；
// 本库 1000+ 处 C 定宽整数名与 CRT 全局名靠它继续可用（R0/R57 允许，禁止的是 #include）。
export import std.compat;
export import utils.aver;
export import utils.property;
export import utils.console;
