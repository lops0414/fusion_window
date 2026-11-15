// fusion.ui 的模块实现单元（BUILD_PERF 阶段 4）。
//
// 只放"必须编译在模块内部"的非 inline 定义。当前唯一一项：popup 阴影的线程局部缓存
// （inline 函数体里的 thread_local 在 importer 重新展开时会把 __tlregdtor 按 C++ 链接
// 引用，而 CRT 只有 C 链接版本 → LNK2019；把定义搬到这里后 importer 只调用访问器）。
module;
#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <d2d1_1.h>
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

module fusion.ui;

fusion::ui::detail::PopupShadowRenderer& fusion::ui::detail::ThreadLocalPopupShadow() {
	thread_local fusion::ui::detail::PopupShadowRenderer shadow;
	return shadow;
}
