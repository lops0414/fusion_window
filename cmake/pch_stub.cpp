// fusion_pch 的占位翻译单元（BUILD_PERF 阶段 2）。
//
// MSVC 的 PCH 机制要求"某个 target 用 /Yc 生成 .pch，其它 target 用 /Yu 复用它"，
// 而生成 PCH 必须有一次真实编译。CMake 会为本 target 生成 cmake_pch.hxx（内容 =
// cmake/ui_pch.hpp）并强制包含它，因此这里不需要任何 #include。
//
// 这个函数没有任何调用者：它只用来避免"空翻译单元"警告，也方便在 dumpbin 里确认
// 这份 PCH 真的编过。
namespace fusion::build {

	void pch_anchor() {}

} // namespace fusion::build
