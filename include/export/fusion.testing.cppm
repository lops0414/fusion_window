// fusion.testing —— 测试支撑模块（只给 src/*_test.cpp 用，产品程序禁止 import，见 R56）
//
// 只包含 windows.h（test_mode.hpp 用 GetAsyncKeyState/VK_*），不拉整套 Win32 预置：
// 与 :core 的 GMF 重叠面越小越好（两套 Win32 头各进一个 BMI 会 C2129）。
// std 与其他单元一致：`export import std;`，禁止文本包含（R0/R57）。
module;
#include <windows.h>
export module fusion.testing;
export import std;
export {
#include "fusion/ui/detail/test_mode.hpp"
}
