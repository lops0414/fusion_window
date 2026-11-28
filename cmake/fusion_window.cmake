# FusionWindow external consumer helper (CMake >= 4.5, MSVC 19.52)
#
# 用法 B（推荐，模块 target 在消费端目录作用域创建，/reference 可传递）：
#   include(path/to/fusion_window/cmake/fusion_window.cmake)
#   target_link_libraries(app PRIVATE FusionWindow::fusion_ui_module)
#
# 用法 A（add_subdirectory，必须额外 include 本文件，让模块 target 落在消费端作用域）：
#   set(FUSION_BUILD_APPS OFF CACHE BOOL "" FORCE)
#   set(FUSION_EXTERNAL_MODULE ON CACHE BOOL "" FORCE)
#   add_subdirectory(path/to/fusion_window "${CMAKE_BINARY_DIR}/_fusion_window" EXCLUDE_FROM_ALL)
#   include(path/to/fusion_window/cmake/fusion_window.cmake)
#   target_link_libraries(app PRIVATE FusionWindow::fusion_ui_module)# 本文件不会构建仓库的 39 个 exe。

set(FUSION_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
# 消费端可能没显式打开；必须在建 target 前打开，否则 CL 不会生成 /reference。
set(CMAKE_CXX_SCAN_FOR_MODULES ON)

if(NOT TARGET fusion_ui)
    add_library(fusion_ui INTERFACE)
    target_include_directories(fusion_ui INTERFACE
        "${FUSION_ROOT}/include" "${FUSION_ROOT}/deps")
    target_compile_features(fusion_ui INTERFACE cxx_std_23)
    target_compile_options(fusion_ui INTERFACE "/utf-8" "/bigobj")
    target_compile_definitions(fusion_ui INTERFACE UNICODE _UNICODE)
    target_link_libraries(fusion_ui INTERFACE
        d2d1 dwrite dcomp dwmapi windowscodecs ole32 user32 gdi32 shell32
        d3d11 dxgi synchronization winmm)
endif()

# 消费端只写 `import fusion;` 即可：Win32 预置由构建系统 /FI 注入，
# std 一律由 `import std;` 提供（R0/R57：禁止任何 std 文本包含文件）。
target_compile_options(fusion_ui INTERFACE
    "SHELL:/FI\"${FUSION_ROOT}/include/prelude/win32_prelude.hpp\"")

if(NOT TARGET fusion_ui_module)
    add_library(fusion_ui_module STATIC "${FUSION_ROOT}/tests/hitindex_legacy.hpp")
    target_link_libraries(fusion_ui_module PUBLIC fusion_ui)
    target_include_directories(fusion_ui_module PRIVATE "${FUSION_ROOT}/tests")
    target_compile_definitions(fusion_ui_module PUBLIC UNICODE _UNICODE)
    target_sources(fusion_ui_module PUBLIC FILE_SET CXX_MODULES
        BASE_DIRS "${FUSION_ROOT}/include/export"
        FILES
            "${FUSION_ROOT}/include/export/fusion.cppm"
            "${FUSION_ROOT}/include/export/fusion.base.cppm"
            "${FUSION_ROOT}/include/export/fusion.core.cppm"
            "${FUSION_ROOT}/include/export/fusion.testing.cppm"
            "${FUSION_ROOT}/deps/utils/property.hpp"
            "${FUSION_ROOT}/deps/utils/console.hpp")
endif()

if(NOT TARGET FusionWindow::fusion_ui)
    add_library(FusionWindow::fusion_ui ALIAS fusion_ui)
endif()
if(NOT TARGET FusionWindow::fusion_ui_module)
    add_library(FusionWindow::fusion_ui_module ALIAS fusion_ui_module)
endif()
