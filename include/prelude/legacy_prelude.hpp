// 遗留头文件预置（legacy prelude）—— 消费端 TU 与需要全套系统头的模块单元用。
//
// 背景（MSVC 19.52 实测）：模块单元只要通过 BMI 送出 std/CRT 声明（不管导出还是在
// GMF 里文本包含），另一个 TU 再文本包含同一批头就会 C2011/C2572/C1117 重定义。
// 本项目 111 个框架头仍是"靠包含顺序"的老式头，所以约定：
//   **std / Win32 头只允许进全局模块片段（GMF），永不导出。**
// 消费端（src/*.cpp）也必须自己包含本文件，才能用 std::string 这类类型。
//
// 维护：新增系统头只改 win32_prelude.hpp / std_prelude.hpp 两支。
#ifndef FUSION_PRELUDE_LEGACY_PRELUDE_HPP
#define FUSION_PRELUDE_LEGACY_PRELUDE_HPP

#include "prelude/win32_prelude.hpp"
#include "prelude/std_prelude.hpp"

#endif // FUSION_PRELUDE_LEGACY_PRELUDE_HPP
