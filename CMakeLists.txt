# CMake最低版本要求（C++23 + `import std;`，见 docs/RULES_ARCHIVE.md R0 / R57）
cmake_minimum_required(VERSION 4.5)

# ==================== VS工程美化配置 ====================
set_property(GLOBAL PROPERTY USE_FOLDERS ON)
set_property(GLOBAL PROPERTY PREDEFINED_TARGETS_FOLDER "CMakeTargets")

# ==================== 编译器标准配置 ====================
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ==================== 项目定义 ====================
project(fusion_window)

# ==================== 生成器约束（`import std;` 只有 Ninja 支持） ====================
# CMake 4.5 手册 cmake-cxxmodules(7)「import std Support」写明：
#   "Only the Ninja Generators currently support import std because Visual Studio
#    Generators do not support building BMIs for IMPORTED targets."
# 本仓库的 std 底座就是 `import std;`（R0/R57），所以 VS 生成器必然在建 std 模块时失败；
# 这里提前停下并给出可直接照抄的命令，而不是让 41 个 exe 各报一遍 C1116。
if(PROJECT_IS_TOP_LEVEL AND NOT CMAKE_GENERATOR MATCHES "Ninja")
    message(FATAL_ERROR
        "本仓库要求 `import std;`，CMake 4.5 只允许 Ninja 生成器（VS 生成器不能为 IMPORTED 目标建 BMI）。\n"
        "请用：cmake -S . -B build -G \"Ninja Multi-Config\"\n"
        "并在已 `call vcvars64.bat` 的 shell 里构建，见 docs/HANDOFF.md §3。")
endif()

# 作为子工程被 add_subdirectory 时默认只建库，不建 39 个 exe；顶层保持原行为。
if(PROJECT_IS_TOP_LEVEL)
	set(_fusion_build_apps_default ON)
else()
	set(_fusion_build_apps_default OFF)
endif()
option(FUSION_BUILD_APPS "Build demo/gallery/tests executables" ${_fusion_build_apps_default})
# Debug 全量构建预算见 docs/TODO.md 第 16 条（≤600 s，实测 93–120 s；强制串行 363 s）。
# 默认 /Zi 会让 41 个工程各写一份编译期 PDB（build/<target>.dir/Debug/vc145.pdb，ui_hello 一份 5.2 MB），
# 41 路并发编译时全挤在 mspdbsrv 上；/Z7（CMake 的 Embedded）把调试信息直接写进 .obj，少这一层。
# 数字与 A/B 见 docs/BUILD_PERF.md §10。
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug>:Embedded>")
option(FUSION_ASAN "Enable MSVC AddressSanitizer" OFF)
if(FUSION_ASAN)
	# ASan 插桩放大帧耗时：测试里只关闭性能类断言，功能断言保留。
	add_compile_definitions(FUSION_ASAN_BUILD=1)
	# MSVC ASan：只在编译端插桩；运行时 DLL 由 clang_rt 自动链接，需在 PATH 或复制到 exe 旁。
	add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/fsanitize=address>" "/Zi" "/Oy-")
	add_link_options("/DEBUG")
endif()

# ==================== 目录级编译定义 ====================
# 各测试用 FUSION_SOURCE_DIR 定位 artifacts/ 与自身源码；值就是仓库根，全 target 一致。
add_compile_definitions(FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

# ==================== 目录约定 ====================
# 顶层只保留三处源码相关目录：
#   include/  本项目头文件（ui/ platform/ gallery/）
#   deps/     外部来源代码（utils/：console.hpp、diagnostics/aver.hpp），deps 也是搜索根
#   src/      所有 .cpp（src/demo.cpp、src/gallery.cpp）
# 头文件包含写法不变（"ui/core/host.hpp"），只是搜索根从工程根换成 include/。
set(FUSION_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")
set(FUSION_DEPS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps")
set(FUSION_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")
# 源文件按用途分三个目录（R54）：demo / gallery / tests；src/ 下不允许散文件
# （非 inline 定义写进对应 include/export/*.cppm 的 purview）。
set(FUSION_DEMO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/demo")
set(FUSION_GALLERY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/gallery")
set(FUSION_TESTS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/tests")

# 这里曾经有一个 file(GLOB_RECURSE FUSION_HEADERS CONFIGURE_DEPENDS ...)，只用来把 860 个头
# 塞进每个 exe 的源列表；阶段 1 已经不需要它，阶段 2 顺手删掉：
#   * 它已经没有任何引用（死代码）；
#   * CONFIGURE_DEPENDS 会让每次构建都跑一遍 VerifyGlobs（ZERO_CHECK 的 "Checking File Globs"），
#     纯属白付的工程求值/文件扫描。
# 以后若要"头文件也显示在 VS 工程树里"，请用 target_sources 的 HEADER_FILE_ONLY，不要再回到 glob。

# ==================== 可复用的 UI 库 ====================
# 头文件只作为 include 内容参与编译，不再挂进每个 exe 的源列表：
# 39 个 exe × 860 个头会让 MSBuild 工程求值/tlog 记账凭空多出一大截（BUILD_PERF 阶段 1）。
add_library(fusion_ui INTERFACE)
target_include_directories(fusion_ui INTERFACE ${FUSION_INCLUDE_DIR} ${FUSION_DEPS_DIR})
target_compile_features(fusion_ui INTERFACE cxx_std_23)
target_compile_options(fusion_ui INTERFACE "/utf-8")
# 动画 API 增大后 Debug 对象文件可能超过节数上限：统一加 /bigobj
target_compile_options(fusion_ui INTERFACE "/bigobj")
# 外部消费端链接 fusion_ui_module 时补齐系统库；内部 exe 仍可显式再列。
target_link_libraries(fusion_ui INTERFACE d2d1 dwrite dcomp dwmapi windowscodecs ole32 user32 gdi32 shell32 d3d11 dxgi synchronization winmm)


# ==================== 并行编译 ====================
# 并行编译：生成器 = Visual Studio 18 2026（见 BUILD_PERF.md §0）。
# 项目级并行靠 MSBuild 的 /m：命令行 `--parallel` 会翻译成 /m，另外 configure 时还会在构建目录
# 写一份 Directory.Build.rsp（见下），所以漏写 `--parallel` 也不会退化成串行。
# 实测 Debug 全量：并行 93–120 s，强制串行 363 s（docs/BUILD_PERF.md §10）。
# /MP 是 cl 的"同工程多 .cpp"并行（本工程每个 exe 只有一个 .cpp，主要靠 /m 的项目级并行）；
# /FS 是 MSBuild 并发写 PDB 撞 C1041 的解药。
if(MSVC AND CMAKE_GENERATOR MATCHES "Visual Studio")
    cmake_host_system_information(RESULT FUSION_LOGICAL_CORES QUERY NUMBER_OF_LOGICAL_CORES)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/MP${FUSION_LOGICAL_CORES}>")
    # MSBuild 并行写 PDB 会撞 C1041 → /FS 强制串行写 PDB。
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/FS>")
endif()

# ==================== 并行度兜底（防止漏写 --parallel 退化成串行） ====================
# VS 生成器的并行度只来自 MSBuild 的 /m 开关。漏写 --parallel 后 41 个工程会排队编译，
# Debug 全量从 ~100 s 变成 363 s（串行实测，见 BUILD_PERF §10.4），预算只剩 40% 余量。
# 在**构建目录**（不是仓库根）放一份 Directory.Build.rsp，MSBuild 构建 build/ 下的工程时
# 会自动读它（实测：不带 --parallel 也是 93 s），于是任何入口都并行。
# 只在顶层工程写：被 add_subdirectory 时 CMAKE_BINARY_DIR 是宿主工程的构建目录，
# 往别人的树里塞构建开关不合适（宿主自己决定并行度）。
# 仓库根仍然只有 .gitignore / AGENTS.md / CMakeLists.txt 三个文件。
if(PROJECT_IS_TOP_LEVEL AND CMAKE_GENERATOR MATCHES "Visual Studio")
    file(WRITE "${CMAKE_BINARY_DIR}/Directory.Build.rsp" "/m\n")
endif()

# ==================== 整库 C++23 模块（唯一构建路径） ====================
# include/ui + include/platform + include/gallery + include/demo + deps 全部编进模块
# `fusion`（分区 :base / :core）+ 两支 utils 模块（utils.property / utils.console）；
# 41 个 exe 的 .cpp 只 `import fusion;`，不文本包含项目头，也不 `#include` 任何 std 头。
# CMake 4.5 + **Ninja Multi-Config** + MSVC 19.52 原生支持 FILE_SET CXX_MODULES 与 `import std;`
# （模块扫描、std 模块 BMI、/reference 全自动），构建前 shell 里必须先 `call vcvars64.bat`，
# 于是 `cmake --build build --config Release` 一条命令即可，不需要脚本或 preset。
# 换回 VS 生成器会在建 std 模块时失败（CMake 4.5 限制，见文件顶部生成器约束）。
#
# 注意：PCH 路线已整体退役（PCH 强制前置 std 头，与模块的 std 导出会 C2572 冲突）。
if(NOT FUSION_EXTERNAL_MODULE)
add_library(fusion_ui_module STATIC)
target_link_libraries(fusion_ui_module PUBLIC fusion_ui)
# 模块接口单元 include 了 tests/hitindex_legacy.hpp（只被 ui_hitindex_concurrency_test 用）。
target_include_directories(fusion_ui_module PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
# UNICODE/_UNICODE 由文件末尾的 ADD_DEFINITIONS 给到本目录所有 target；这里再显式给模块
# PUBLIC 一份，保证模块接口单元与 39 个消费端拿到完全一致的宏。
target_compile_definitions(fusion_ui_module PUBLIC UNICODE _UNICODE)
# 真·3 模块（R57）：fusion 主接口 + 两个分区（:base / :core），fusion.testing 独立模块。
# 每个 .cppm 只有一条模块声明（MSVC 一个 TU 只能有一条，C2237）。
# 模块单元可以是任意扩展名，但 CMake 默认把 .hpp 当"头文件"排掉
# （Generate 阶段报 "not scheduled for compilation"），这里显式声明语言。
set_source_files_properties(
    "${CMAKE_CURRENT_SOURCE_DIR}/deps/utils/aver.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/deps/utils/console.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/deps/utils/fatal_trap.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/deps/utils/property.hpp"
    PROPERTIES LANGUAGE CXX)
target_sources(fusion_ui_module PUBLIC FILE_SET CXX_MODULES
    FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/include/export/fusion.cppm"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/export/fusion.base.cppm"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/export/fusion.core.cppm"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/export/fusion.testing.cppm"
        # deps/utils 的两支也是真模块单元（R0/R57：C++23 + `import std;`）。
        # 它们是 fusion:base 的前置：CMake 的模块扫描会按 import 关系自动排编译顺序，
        # 不写死顺序、不引入任何生成步骤（R56）。
        "${CMAKE_CURRENT_SOURCE_DIR}/deps/utils/aver.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/deps/utils/console.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/deps/utils/fatal_trap.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/deps/utils/property.hpp")
endif() # FUSION_EXTERNAL_MODULE

if(FUSION_BUILD_APPS)
# ==================== 生成 Windows 窗口程序（无控制台弹窗） ====================
add_executable(fusion_window WIN32 "${FUSION_DEMO_DIR}/demo.cpp")
target_link_libraries(fusion_window PRIVATE fusion_ui)

# ==================== 控件画廊（仿 WinUI Gallery） ====================
add_executable(ui_gallery WIN32 "${FUSION_GALLERY_DIR}/gallery.cpp")
target_link_libraries(ui_gallery PRIVATE fusion_ui)
# gallery/catalog.hpp 把 17 页的控件工厂都放进 gallery.cpp 这一个 TU，
# Debug 下每个控件的 COMDAT 节叠加会超过对象文件格式上限（C1128），
# 只对 ui_gallery 放开 /bigobj（Release 也一致，避免两配置行为分叉）。
target_compile_options(ui_gallery PRIVATE "/bigobj")
target_link_options(ui_gallery PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
set_property(TARGET ui_gallery PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== v2 影子层示例（App/Theme/Widgets/Events） ====================
add_executable(ui_hello WIN32 "${FUSION_DEMO_DIR}/hello_app.cpp")
target_link_libraries(ui_hello PRIVATE fusion_ui)
target_link_options(ui_hello PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
set_property(TARGET ui_hello PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== 5f-3 Frameless 示例（TitleBar + app 动作） ====================
add_executable(ui_frameless WIN32 "${FUSION_DEMO_DIR}/ui_frameless.cpp")
target_link_libraries(ui_frameless PRIVATE fusion_ui)
target_link_options(ui_frameless PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
set_property(TARGET ui_frameless PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== 第 4 步 WidgetCell 基准（控制台工具，不是产品入口） ====================
# 只测 inbox 的写/提交/读重试，不起窗口；输出走 utils::console。
add_executable(ui_cellbench WIN32 "${FUSION_TESTS_DIR}/widget_cell_bench.cpp")
target_link_libraries(ui_cellbench PRIVATE fusion_ui)

# ==================== 四叉树命中索引：读快照读写并行验收（控制台工具） ====================
# 8 读 1 写并发 + 与 HEAD 单树实现的新旧对比 + 无 UAF / 无堆积 / 无泄漏；
# 表格落 artifacts/selftest/hitindex_compare.txt（用源码目录宏定位）。
# tests/hitindex_legacy.hpp 只被这个测试 target 引用，生产源码里不留旧实现死代码。
add_executable(ui_hitindex_concurrency_test WIN32
    "${FUSION_TESTS_DIR}/hitindex_concurrency_test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/hitindex_legacy.hpp"
   )
target_link_libraries(ui_hitindex_concurrency_test PRIVATE fusion_ui d2d1)
target_compile_definitions(ui_hitindex_concurrency_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(ui_hitindex_concurrency_test PRIVATE "/bigobj")

# ==================== 命中索引验收 6 条（控制台工具） ====================
# 静止帧 / 动画帧 / 每帧只发 1 次 / 10 万控件搬 1 万 / 异步代理指标 / 1 万点正确性；
# 结果逐行写 artifacts/selftest/hitindex_accept.txt（criterion=... target=... actual=... pass=...）。
add_executable(ui_hitindex_accept_test WIN32 "${FUSION_TESTS_DIR}/hitindex_accept_test.cpp")
target_link_libraries(ui_hitindex_accept_test PRIVATE fusion_ui d2d1)
target_compile_definitions(ui_hitindex_accept_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(ui_hitindex_accept_test PRIVATE "/bigobj")

# ==================== 第 5a 步 24 facade 的冒烟窗口（两屏 = 24 个控件） ====================
add_executable(ui_widgets_smoke WIN32 "${FUSION_TESTS_DIR}/widgets_smoke.cpp")
target_link_libraries(ui_widgets_smoke PRIVATE fusion_ui)
target_link_options(ui_widgets_smoke PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
# 24 个 facade 全在一个 TU（组件构造函数/模板实例），Debug 节数超限，与 ui_gallery 同理。
target_compile_options(ui_widgets_smoke PRIVATE "/bigobj")

# ==================== 5f-2g 菜单边缘场景（6c 翻转/上移 + 禁用项） ====================
add_executable(ui_menu_test WIN32 "${FUSION_TESTS_DIR}/ui_menu_test.cpp")
target_link_libraries(ui_menu_test PRIVATE fusion_ui)
target_link_options(ui_menu_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
set_property(TARGET ui_menu_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== 第 7a/7b/7c 步：Canvas 控件 + Layer 分层 ====================
# 独立窗口、真实 DComp/swapchain；两种 Canvas 模式与 Layer API 的验收都在这里。
add_executable(ui_canvas_test WIN32 "${FUSION_TESTS_DIR}/ui_canvas_test.cpp")
target_link_libraries(ui_canvas_test PRIVATE fusion_ui)
target_link_options(ui_canvas_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_canvas_test PRIVATE "/bigobj")
set_property(TARGET ui_canvas_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== 第 5c 步静态段最小复现（A/B/Spinner/C/D） ====================
add_executable(ui_seg_repro WIN32 "${FUSION_TESTS_DIR}/seg_repro.cpp")
target_link_libraries(ui_seg_repro PRIVATE fusion_ui)
target_link_options(ui_seg_repro PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")

# ==================== 第 5c 步布局复现：Row + ScrollView + Spacer（顶条/左列表/右内容） ====================
add_executable(ui_layout_repro WIN32 "${FUSION_TESTS_DIR}/layout_repro.cpp")
target_link_libraries(ui_layout_repro PRIVATE fusion_ui)
target_link_options(ui_layout_repro PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_layout_repro PRIVATE "/bigobj")

# ==================== TODO#15：布局引擎主轴分配（标准 Flexbox）验收 ====================
# 三用例（Spacer 比例 / 多层递归 / Σgrow 归一化），真实窗口 + --auto 自退；
# 结果写 artifacts/selftest/layout_grow.txt，截图 actions 见 tools/probes/shot_window_printwindow.ps1。
add_executable(ui_layout_grow_test WIN32 "${FUSION_TESTS_DIR}/layout_grow_test.cpp")
target_link_libraries(ui_layout_grow_test PRIVATE fusion_ui)
target_link_options(ui_layout_grow_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_layout_grow_test PRIVATE "/bigobj")
target_compile_definitions(ui_layout_grow_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

# ==================== TODO#17：布局引擎 v7 验收（契约 §4） ====================
# 架构分层 / Flex 柔性约束 / Flow / Grid / Anchors + 依赖图 / 边界；
# 结果写 artifacts/selftest/layout_v7.txt。
add_executable(ui_layout_v7_test WIN32 "${FUSION_TESTS_DIR}/layout_v7_test.cpp")
target_link_libraries(ui_layout_v7_test PRIVATE fusion_ui)
target_link_options(ui_layout_v7_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_layout_v7_test PRIVATE "/bigobj")
target_compile_definitions(ui_layout_v7_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

# R62：一等尺寸 width/height 验收（docs/TODO.md 第 14 条）。
add_executable(ui_facade_size_test WIN32 "${FUSION_TESTS_DIR}/facade_size_test.cpp")
target_link_libraries(ui_facade_size_test PRIVATE fusion_ui)
target_link_options(ui_facade_size_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_facade_size_test PRIVATE "/bigobj")
target_compile_definitions(ui_facade_size_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

# ==================== 第 5d 步：App(config, hooks) 组合模式（App 拥有场景） ====================
add_executable(ui_app_scene WIN32 "${FUSION_DEMO_DIR}/app_scene.cpp")
target_link_libraries(ui_app_scene PRIVATE fusion_ui)
target_link_options(ui_app_scene PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_app_scene PRIVATE "/bigobj")

# ==================== v2 第 8 步：拖拽 / SizeHint / 富文本命中 / Overlay z-order ====================
# 一个窗口覆盖 8a/8b/8c/8d 四项；真实窗口 + 真实消息路径，探针在 tools/probes/step8_probe.ps1。
add_executable(ui_step8_test WIN32 "${FUSION_TESTS_DIR}/ui_step8_test.cpp")
target_link_libraries(ui_step8_test PRIVATE fusion_ui)
target_link_options(ui_step8_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_step8_test PRIVATE "/bigobj")
set_property(TARGET ui_step8_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== v2(16/10)：FontRegistry 多字体验收（真实窗口） ====================
# 混排/两 run/自定义 ttf/回退链/200 控件 x 20 FontSpec 缓存 + 截图；探针见 FUSION_FONT_TRACE。
add_executable(ui_font_test WIN32 "${FUSION_TESTS_DIR}/ui_font_test.cpp")
target_link_libraries(ui_font_test PRIVATE fusion_ui d2d1 windowscodecs ole32)
target_link_options(ui_font_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_font_test PRIVATE "/bigobj")
target_compile_definitions(ui_font_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ui_font_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== v2 第 9a/10 步：动画 API（animate + UIAnimation 后端） ====================
# 真实窗口 + 真实消息循环；自检结论全部写数值 trace（R6），探针见 src/animation_test.cpp。
add_executable(ui_animation_test WIN32 "${FUSION_TESTS_DIR}/animation_test.cpp")
target_link_libraries(ui_animation_test PRIVATE fusion_ui)
target_link_options(ui_animation_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_animation_test PRIVATE "/bigobj")
set_property(TARGET ui_animation_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== v2 10/10：极简打靶场（ui_target_range） ====================
# 只用公开 facade + ui::animate；真实窗口 + 真实鼠标命中，trace 见 FUSION_TARGET_TRACE。
add_executable(ui_target_range WIN32 "${FUSION_TESTS_DIR}/target_range.cpp")
target_link_libraries(ui_target_range PRIVATE fusion_ui)
target_link_options(ui_target_range PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_target_range PRIVATE "/bigobj")
set_property(TARGET ui_target_range PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== v2(api/2)：无限循环 iterations + 动态 Remove/Clear 验收 ====================
# 真实窗口：kForever 跑 60s 值连续性 + finish/cancel/reverse 语义；运行时 Add 1000 →
# 每帧 Remove 10 → 0（当帧不可命中、帧边界销毁、动画 owner 墓碑、CRT 堆差 0、关窗 <2s）。
add_executable(ui_lifecycle_test WIN32 "${FUSION_TESTS_DIR}/lifecycle_test.cpp")
target_link_libraries(ui_lifecycle_test PRIVATE fusion_ui)
target_link_options(ui_lifecycle_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_lifecycle_test PRIVATE "/bigobj")
target_compile_definitions(ui_lifecycle_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ui_lifecycle_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== api/1a：Property::OnChanged + Connection 生命周期 + rgb/rgba 重载 ====================
# 控制台工具、无窗口：OnChanged 语义/Connection 移动/析构/LifetimeToken 生命周期/
# 8 线程 Connect-Disconnect-写-派发计数守恒/颜色四重载 + WIC 目标真实渲染色块取色 #C42B1C。
# 只 include ui/core/ui_component.hpp + ui/core/events.hpp + ui/gfx/color.hpp（不碰迁移期的 app.hpp/host.hpp）。
add_executable(ui_api_surface_test WIN32 "${FUSION_TESTS_DIR}/api_surface_test.cpp")
target_link_libraries(ui_api_surface_test PRIVATE fusion_ui d2d1 windowscodecs ole32)
target_compile_options(ui_api_surface_test PRIVATE "/bigobj")

# api/1b：真实窗口的帧尾派发 / 1000x3 去重 / 先销毁 / 关窗 <2s / over=0。
# 独立 exe：include ui/api/app.hpp 的静态初始化会占 CRT 块，会污染 headless 的 0 泄漏判据。
add_executable(ui_api_surface_window_test WIN32 "${FUSION_TESTS_DIR}/api_surface_window_test.cpp")
target_link_libraries(ui_api_surface_window_test PRIVATE fusion_ui d2d1 windowscodecs ole32)
target_compile_options(ui_api_surface_window_test PRIVATE "/bigobj")

# R4：Property 订阅槽无上限（内联 8 + 溢出链）headless 验收。
# 1000 订阅全回调 / 取消 500 后 500 / 8 个以内零堆分配 / 并发零拒绝 residual=0。
# 阶段 1：Facade 骨架自证（headless）—— 三件套继承 / Property 移动语义 / seqlock / 零堆分配。
add_executable(ui_facade_skeleton_test WIN32 "${FUSION_TESTS_DIR}/facade_skeleton_test.cpp")
target_link_libraries(ui_facade_skeleton_test PRIVATE fusion_ui)
target_compile_definitions(ui_facade_skeleton_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(ui_facade_skeleton_test PRIVATE "/bigobj")
target_link_options(ui_facade_skeleton_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")

add_executable(ui_property_subscribers_test WIN32 "${FUSION_TESTS_DIR}/property_subscribers_test.cpp")
target_link_libraries(ui_property_subscribers_test PRIVATE fusion_ui)
target_compile_definitions(ui_property_subscribers_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(ui_property_subscribers_test PRIVATE "/bigobj")

# api/3：隐式过渡（widget.transition / transitionCancel / clearTransition）真实窗口验收。
# 数值 trace（中间值/时长/改向连续性/显式覆盖/取消冻结/100 控件 over）写 ui_transition_trace.txt。
add_executable(ui_transition_test WIN32 "${FUSION_TESTS_DIR}/ui_transition_test.cpp")
target_link_libraries(ui_transition_test PRIVATE fusion_ui d2d1)
target_compile_options(ui_transition_test PRIVATE "/bigobj")

# ==================== v2(19a/10)：主题 facade 核心（headless，无窗口） ====================
# R18 token 逐字节校验 / Theme::With 不可变 / ThemeRegistry / 帧边界切换 /
# System 模式 fake reader / OnThemeChanged 帧尾派发 / HighContrast SystemColors / 对比度。
# 结果写 artifacts/selftest/ui_theme_accept.txt（文本，R12 允许）。
add_executable(ui_theme_test WIN32 "${FUSION_TESTS_DIR}/ui_theme_test.cpp")
target_link_libraries(ui_theme_test PRIVATE fusion_ui)
target_compile_definitions(ui_theme_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(ui_theme_test PRIVATE "/bigobj")

# WIN32 子系统但源码用 main()：显式 CRT 入口，避免 LNK2019 WinMain；绝不弹控制台。
foreach(_fusion_win32_test IN ITEMS
	ui_cellbench ui_hitindex_concurrency_test ui_hitindex_accept_test
	ui_api_surface_test ui_api_surface_window_test ui_transition_test ui_theme_test
	ui_property_subscribers_test)
	target_link_options(${_fusion_win32_test} PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
endforeach()

# 19b：主题运行期切换真实窗口验收（点击 → Light/Dark/brand；耗时/rebuilds/子树作用域/截图）。
add_executable(ui_theme_window_test WIN32 "${FUSION_TESTS_DIR}/ui_theme_window_test.cpp")
target_link_libraries(ui_theme_window_test PRIVATE fusion_ui d2d1 windowscodecs ole32)
target_link_options(ui_theme_window_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_definitions(ui_theme_window_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(ui_theme_window_test PRIVATE "/bigobj")
set_property(TARGET ui_theme_window_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== VS 专属配置 ====================
if(WIN32)
    ADD_DEFINITIONS(-DUNICODE)
    ADD_DEFINITIONS(-D_UNICODE)
endif()

target_compile_options(fusion_window PUBLIC "/utf-8")
target_link_options(fusion_window PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")

set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT fusion_window)

# ==================== 版本资源：属性框里直接看 tag + 6 位哈希 ====================
# 版本戳必须跟着 git 走，不能只在 configure 时生成一次：以前 execute_process 只在
# configure 跑，提交之后照旧编出来的 exe 还带着几天前的旧哈希（属性里显示
# "3d15bc+dirty"，而 HEAD 已经往前走了几十个提交）。
# 现在改成构建期规则，DEPENDS 盯住 .git/HEAD（提交 / 切分支）、索引、tag 目录；
# gen_version.cmake 里已经做了"内容相同就不写文件"，所以 git 没变时它不写，
# 也就不会触发重新编译和重链接。
if(WIN32)
    # refs/tags 是"tag 增删"的哨兵。空仓库/新 clone 上它可能不存在，先补出来，
    # 这样下面的 GLOB 始终有目录可扫。
    #
    # worktree 里 `.git` 是**文件**（内容 `gitdir: <path>`），不是目录；旧写法
    # `if(EXISTS .git)` 在 worktree 里为真，紧接着 `file(MAKE_DIRECTORY .git/refs/tags)`
    # 直接报 "No such file or directory"，整个 configure 失败。这里先把两种形态
    # 都归一到真实的 git dir。
    set(_version_git_dir "${CMAKE_CURRENT_SOURCE_DIR}/.git")
    if(EXISTS "${_version_git_dir}" AND NOT IS_DIRECTORY "${_version_git_dir}")
        file(STRINGS "${_version_git_dir}" _version_gitdir_line LIMIT_COUNT 1)
        if(_version_gitdir_line MATCHES "^gitdir:[ \t]*(.+)$")
            set(_version_git_dir "${CMAKE_MATCH_1}")
            if(NOT IS_ABSOLUTE "${_version_git_dir}")
                set(_version_git_dir "${CMAKE_CURRENT_SOURCE_DIR}/${_version_git_dir}")
            endif()
        endif()
    endif()
    if(IS_DIRECTORY "${_version_git_dir}")
        file(MAKE_DIRECTORY "${_version_git_dir}/refs/tags")
    endif()
    # MSBuild 不把"目录"当有效输入：直接依赖 refs/tags 目录会报 MSB8064
    # （项自定义生成成功但依赖项不存在）。改成依赖目录里的 loose tag ref 文件，
    # 用 CONFIGURE_DEPENDS 让 tag 增删时自动重跑 configure。
    set(_version_tag_refs "")
    if(EXISTS "${_version_git_dir}/refs/tags")
        file(GLOB _version_tag_refs CONFIGURE_DEPENDS "${_version_git_dir}/refs/tags/*")
    endif()
    foreach(_version_target fusion_window ui_gallery ui_hello ui_frameless ui_menu_test)
        if(TARGET ${_version_target})
            set(_version_rc "${CMAKE_CURRENT_BINARY_DIR}/version_${_version_target}.rc")
            # 依赖项要挑"提交时真的会变"的文件：.git/HEAD 里存的是
            # "ref: refs/heads/<branch>"，提交时内容不变、mtime 也不变（只有切分支才变），
            # 单靠它盯不住 commit。真正会变的是 .git/logs/HEAD（每次提交/切分支都追加）
            # 和 .git/index（git add 会重写）；tag 增删靠 refs/tags 下的 loose ref 文件。
            set(_version_deps "${CMAKE_CURRENT_SOURCE_DIR}/cmake/gen_version.cmake")
            foreach(_git_dep logs/HEAD index HEAD packed-refs)
                if(EXISTS "${_version_git_dir}/${_git_dep}")
                    list(APPEND _version_deps "${_version_git_dir}/${_git_dep}")
                endif()
            endforeach()
            list(APPEND _version_deps ${_version_tag_refs})
            add_custom_command(
                OUTPUT "${_version_rc}"
                COMMAND ${CMAKE_COMMAND}
                        "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}"
                        "-DOUT=${_version_rc}"
                        "-DTARGET_NAME=${_version_target}"
                        "-DEXE_NAME=${_version_target}.exe"
                        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/gen_version.cmake"
                DEPENDS ${_version_deps}
                COMMENT "刷新版本资源 ${_version_target}（tag + 6 位哈希）"
                VERBATIM)
            # 无论 rc 是否已存在都挂进 target：第一轮 configure 时它还不存在，
            # 但上面的 add_custom_command 已经把 OUTPUT 登记成"生成文件"，
            # target_sources 会把它接进构建依赖，首次编译就会生成并编进 exe。
            # 旧写法 `if(EXISTS ...)` 会让新 target 永远拿不到版本资源。
            target_sources(${_version_target} PRIVATE "${_version_rc}")
        endif()
    endforeach()
endif()

# ==================== R17.2 TreeView stage 1: VirtualList (R21) + tree acceptance ====================
# Real window; numbers in FUSION_TREE_TRACE (text trace). Artifacts: artifacts/selftest/tree_view_*.txt
add_executable(ui_tree_view_test WIN32 "${FUSION_TESTS_DIR}/tree_view_test.cpp")
target_link_libraries(ui_tree_view_test PRIVATE fusion_ui d2d1 windowscodecs ole32 psapi)
target_link_options(ui_tree_view_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_tree_view_test PRIVATE "/bigobj")
target_compile_definitions(ui_tree_view_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ui_tree_view_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== R21 stage 2: VirtualList / ListBox / Table / VirtualScrollView acceptance ====
add_executable(ui_virtual_list_test WIN32 "${FUSION_TESTS_DIR}/virtual_list_test.cpp")
target_link_libraries(ui_virtual_list_test PRIVATE fusion_ui d2d1 windowscodecs ole32 psapi)
target_link_options(ui_virtual_list_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_virtual_list_test PRIVATE "/bigobj")
target_compile_definitions(ui_virtual_list_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ui_virtual_list_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== v2(17c/10)：SpinButton（R17.3）真实窗口验收 ====================
# 步进精度 / 长按 2s 加速 / 边界 clamp+wrap / 键盘全路径 / 输入校验 / 动效 / 主题 / 双配置。
# 结果写 artifacts/selftest/spin_button_accept.txt 与 motion_SpinButton.txt（文本，R12）。
add_executable(ui_spin_button_test WIN32 "${FUSION_TESTS_DIR}/spin_button_test.cpp")
target_link_libraries(ui_spin_button_test PRIVATE fusion_ui d2d1 windowscodecs ole32)
target_link_options(ui_spin_button_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_spin_button_test PRIVATE "/bigobj")
target_compile_definitions(ui_spin_button_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ui_spin_button_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== v2(17d/10)：DatePicker + Calendar（R17.4）真实窗口验收 ====================
# 跨月/跨年选择、min/max 置灰、键入校验回退、键盘全路径、弹层 Esc/点外关闭 + 压诊断（z 顺序）、
# 月份 150ms cross-fade / 选中日 120ms trace、light/dark token 取色、双配置 exit=0/关窗 <2s。
# 结果写 artifacts/selftest/date_picker_accept*.txt 与 motion_DatePicker.txt（文本，R12）。
add_executable(ui_date_picker_test WIN32 "${FUSION_TESTS_DIR}/date_picker_test.cpp")
target_link_libraries(ui_date_picker_test PRIVATE fusion_ui d2d1 windowscodecs ole32)
target_link_options(ui_date_picker_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_date_picker_test PRIVATE "/bigobj")
target_compile_definitions(ui_date_picker_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ui_date_picker_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
# ==================== v2(17e/10)：ColorPicker（R17.5）真实窗口验收 ====================
# hex 往返 / HSV↔RGB ΔE / SV·hue·alpha 拖动像素 / 键盘（Tab/方向键/Enter/Esc）/
# 最近色 / light-dark token 取色 / popover 160ms + hover 100ms + thumb 跟手 trace /
# 弹层压诊断（像素 + Pick id）/ 双配置 exit=0、over=0、关窗 <2s、Debug CRT 操作级 0。
# 结果写 artifacts/selftest/color_picker_accept*.txt 与 motion_ColorPicker.txt（文本，R12）。
add_executable(ui_color_picker_test WIN32 "${FUSION_TESTS_DIR}/color_picker_test.cpp")
target_link_libraries(ui_color_picker_test PRIVATE fusion_ui d2d1 windowscodecs ole32)
target_link_options(ui_color_picker_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_color_picker_test PRIVATE "/bigobj")
target_compile_definitions(ui_color_picker_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ui_color_picker_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== v2(22/10)：SplitView（R22）真实窗口验收 ====================
# 拖拽 50%->30% / 下限 minSize / 双击 200ms 动画 / 键盘 ±8/±32 / 嵌套 3 层 /
# 8DIP 命中 / 5s 拖动 p99 / 内容尺寸下限 / light-dark token 取色 / 双配置。
# 结果写 artifacts/selftest/split_accept*.txt 与 motion_SplitView.txt（文本，R12）。
add_executable(ui_split_view_test WIN32 "${FUSION_TESTS_DIR}/split_view_test.cpp")
target_link_libraries(ui_split_view_test PRIVATE fusion_ui d2d1 windowscodecs ole32)
target_link_options(ui_split_view_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_split_view_test PRIVATE "/bigobj")
target_compile_definitions(ui_split_view_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ui_split_view_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== v2(17i/10)：五控件统一 ScrollBar 验收（R24/R35/R38）====================
# 自动隐藏淡入淡出 / thumb 比例 / 拖动↔滚轮 / 点轨道翻页 / hover 10→12 / 预留 10DIP /
# overlay 命中穿透 / 100 万行拖条 5s。R37：默认交互窗口，--auto 才跑断言。
add_executable(ui_scrollbar_controls_test WIN32 "${FUSION_TESTS_DIR}/scrollbar_controls_test.cpp")
target_link_libraries(ui_scrollbar_controls_test PRIVATE fusion_ui d2d1 windowscodecs ole32 psapi)
target_link_options(ui_scrollbar_controls_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_scrollbar_controls_test PRIVATE "/bigobj")
target_compile_definitions(ui_scrollbar_controls_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ui_scrollbar_controls_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# A6：横向滚动数值探针（Row{overflowX=Auto} + 横条 + ScrollBarLane），写 artifacts/selftest/scrollbar_horizontal.txt。
add_executable(ui_scrollbar_h_probe WIN32 "${FUSION_TESTS_DIR}/scrollbar_horizontal_probe.cpp")
target_link_libraries(ui_scrollbar_h_probe PRIVATE fusion_ui d2d1 windowscodecs ole32)
target_link_options(ui_scrollbar_h_probe PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_scrollbar_h_probe PRIVATE "/bigobj")
target_compile_definitions(ui_scrollbar_h_probe PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ui_scrollbar_h_probe PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# R31/R26：两个 App 各自动画（AnimationRuntime 按宿主分区）数值探针，写 artifacts/selftest/multi_app.txt。
add_executable(ui_multi_app_probe WIN32 "${FUSION_TESTS_DIR}/multi_app_probe.cpp")
target_link_libraries(ui_multi_app_probe PRIVATE fusion_ui d2d1 windowscodecs ole32)
target_link_options(ui_multi_app_probe PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_multi_app_probe PRIVATE "/bigobj")
target_compile_definitions(ui_multi_app_probe PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ui_multi_app_probe PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== P0 primitives（Label/Kbd/Skeleton/Empty/Alert/Toast/Tooltip/Card/Pagination/Breadcrumb）（并行 track：primitives）====================
add_executable(ui_primitives_test WIN32 "${FUSION_TESTS_DIR}/primitives_test.cpp")
target_link_libraries(ui_primitives_test PRIVATE fusion_ui d2d1 windowscodecs ole32)
target_link_options(ui_primitives_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_primitives_test PRIVATE "/bigobj")
target_compile_definitions(ui_primitives_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ui_primitives_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== overlay 体系（Popover/Dialog/AlertDialog/DropdownMenu/ContextMenu/Command）（并行 track：overlay）====================
add_executable(ui_overlay_test WIN32 "${FUSION_TESTS_DIR}/overlay_test.cpp")
target_link_libraries(ui_overlay_test PRIVATE fusion_ui d2d1 windowscodecs ole32)
target_link_options(ui_overlay_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_overlay_test PRIVATE "/bigobj")
target_compile_definitions(ui_overlay_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ui_overlay_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== inputs（Input/Textarea/Select/Combobox/Field）（并行 track：input）====================
add_executable(ui_input_test WIN32 "${FUSION_TESTS_DIR}/input_test.cpp")
target_link_libraries(ui_input_test PRIVATE fusion_ui d2d1 windowscodecs ole32)
target_link_options(ui_input_test PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_input_test PRIVATE "/bigobj")
target_compile_definitions(ui_input_test PRIVATE FUSION_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ui_input_test PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== R52：标题+菜单 band + DWM 三键 + Canvas 内容 模板示例 ====================
# 单文件、可复制：examples/caption_canvas_window.cpp。复制文件后只需照抄这一行 target。
add_executable(ui_caption_canvas WIN32 "${CMAKE_CURRENT_SOURCE_DIR}/examples/caption_canvas_window.cpp")
target_link_libraries(ui_caption_canvas PRIVATE fusion_ui)
target_link_options(ui_caption_canvas PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_caption_canvas PRIVATE "/bigobj")
set_property(TARGET ui_caption_canvas PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== R53：App pipe 装饰器 facade 示例 ====================
# ChromeWindow：System + 扩展帧 + DWM 三键；FramelessWindow：自绘三键。
add_executable(ui_chrome_demo WIN32 "${CMAKE_CURRENT_SOURCE_DIR}/examples/chrome_window_demo.cpp")
target_link_libraries(ui_chrome_demo PRIVATE fusion_ui)
target_link_options(ui_chrome_demo PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_chrome_demo PRIVATE "/bigobj")
set_property(TARGET ui_chrome_demo PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(ui_frameless_demo WIN32 "${CMAKE_CURRENT_SOURCE_DIR}/examples/frameless_window_demo.cpp")
target_link_libraries(ui_frameless_demo PRIVATE fusion_ui)
target_link_options(ui_frameless_demo PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_frameless_demo PRIVATE "/bigobj")
set_property(TARGET ui_frameless_demo PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# 默认路径回归（无装饰器）：普通 App 窗口，原生 caption、客户区从 caption 下方开始。
add_executable(ui_plain_demo WIN32 "${CMAKE_CURRENT_SOURCE_DIR}/examples/plain_app_demo.cpp")
target_link_libraries(ui_plain_demo PRIVATE fusion_ui)
target_link_options(ui_plain_demo PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
target_compile_options(ui_plain_demo PRIVATE "/bigobj")
set_property(TARGET ui_plain_demo PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== 所有 exe 链接整库模块 ====================
# 每个 exe 的源码都 `import fusion.ui;`，自己不产出模块。链接 fusion_ui_module 后，CMake 的
# FILE_SET CXX_MODULES 支持会为每个消费端完成模块扫描并注入 /reference，不需要手写任何参数。
if(TARGET fusion_ui_module)
    get_property(_fusion_all_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_fusion_t IN LISTS _fusion_all_targets)
        get_target_property(_fusion_t_type ${_fusion_t} TYPE)
        if(_fusion_t_type STREQUAL "EXECUTABLE")
            target_link_libraries(${_fusion_t} PRIVATE fusion_ui_module)
        endif()
    endforeach()
endif()

endif() # FUSION_BUILD_APPS
