// Win32 / D2D / DWrite / DComp / TSF 系统头（只给模块 GMF 与消费端 TU 用，永不导出）。
//
// 这些是老式头：内部大量 #ifdef 宏分支 + 命名空间级 static 函数，与"导出为模块接口"
// 天然冲突（d2d1helper.h 的 static FLOAT FloatMax 若同时出现在两个 BMI 里会 C2129）。
// 因此它们只允许出现在全局模块片段里。
#ifndef FUSION_PRELUDE_WIN32_PRELUDE_HPP
#define FUSION_PRELUDE_WIN32_PRELUDE_HPP

#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1_1helper.h>
#include <d2d1helper.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <dwrite_2.h>
#include <dwrite_3.h>
#include <dxgi1_3.h>
#include <imm.h>
#include <intrin.h>
#include <msctf.h>
#include <timeapi.h>
#include <uianimation.h>
#include <uxtheme.h>
#include <wrl.h>
#include <wrl/client.h>

#endif // FUSION_PRELUDE_WIN32_PRELUDE_HPP
