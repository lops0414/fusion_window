# CMake最低版本要求（适配C++20）
cmake_minimum_required(VERSION 3.20)

# ==================== VS工程美化配置 ====================
# 开启VS文件夹分组功能
set_property(GLOBAL PROPERTY USE_FOLDERS ON)
# 【修正拼写】收纳CMake内置目标（ZERO_CHECK等）到 CMakeTargets 文件夹
set_property(GLOBAL PROPERTY PREDEFINED_TARGETS_FOLDER "CMakeTargets")

# ==================== 编译器标准配置 ====================
# 强制使用C++20标准
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ==================== 项目定义 ====================
project(fusion_window)

# ==================== 源文件 ====================
set(SOURCES
    demo/main.cpp
    ui/native_ui.hpp
)

# ==================== 可复用的 UI 库（头文件 + 共享的控制台日志） ====================
# 组件库在 ui/ 下，异步控制台打印在 utils/ 下；应用与控件画廊都只依赖这个 INTERFACE 目标，
# 不再各自抄一份窗口/日志代码。
add_library(fusion_ui INTERFACE)
target_include_directories(fusion_ui INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(fusion_ui INTERFACE cxx_std_20)
target_compile_options(fusion_ui INTERFACE "/utf-8")

# ==================== 生成Windows窗口程序（无控制台弹窗） ====================
add_executable(fusion_window WIN32 ${SOURCES})
target_link_libraries(fusion_window PRIVATE fusion_ui)

# ==================== 控件画廊（仿 WinUI Gallery） ====================
add_executable(ui_gallery WIN32
    gallery/main.cpp
    gallery/gallery_scene.hpp
    gallery/winui_icons.hpp
    ui/components/common.hpp
    ui/components/text_layout_cache.hpp
    ui/components/text_block.hpp
    ui/components/expandable_note.hpp
    ui/components/scroll_bar.hpp
    ui/components/scroll_area.hpp
    ui/components/button.hpp
    ui/components/image_frame.hpp
    ui/components/image_button.hpp
    ui/components/checkbox.hpp
    ui/components/radio_button.hpp
    ui/components/slider.hpp
    ui/components/progress_bar.hpp
    ui/components/text_input.hpp
    ui/components/list_box.hpp
    ui/components/chip_strip.hpp
    ui/components/combo_box.hpp
    ui/components/knob.hpp
    ui/components/switch_toggle.hpp
    ui/components/badge.hpp
    ui/components/separator.hpp
    ui/components/tabs.hpp
    ui/components/spinner.hpp
    ui/components/avatar.hpp
    ui/components/toggle_button.hpp
    ui/components/table.hpp
    ui/core/ui_component.hpp
    ui/core/layout.hpp
    ui/core/scene_graph.hpp
    ui/core/host.hpp
    ui/core/default_host.hpp
    platform/ui_window.hpp
    ui/native_ui.hpp
    utils/console.hpp
)
target_link_libraries(ui_gallery PRIVATE fusion_ui)
target_link_options(ui_gallery PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
set_property(TARGET ui_gallery PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== 你要求的VS专属配置 ====================
# 1. 开启UTF-8编码（解决中文乱码）
if(WIN32)
    ADD_DEFINITIONS(-DUNICODE)
    ADD_DEFINITIONS(-D_UNICODE)
    #[[
    if (MSVC)
    target_compile_options(${library} PUBLIC "/utf-8")
    endif()
    #]]
    cmake_host_system_information(RESULT CPU_NUMBER_OF_LOGICAL_CORES QUERY NUMBER_OF_LOGICAL_CORES)
    add_compile_options($<$<CXX_COMPILER_ID:MSVC>:/MP${CPU_NUMBER_OF_LOGICAL_CORES}>)
endif()

target_compile_options(fusion_window PUBLIC "/utf-8")

# 2. Windows窗口程序链接配置（屏蔽控制台）
target_link_options(fusion_window PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")

set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT fusion_window)

# ==================== 版本资源：属性框里直接看 tag + 6 位哈希 ====================
# 目的：右键 exe → 属性 → 详细信息，"文件说明"里就是 <target>  <tag>  <hash>，
# 免得对着 build\Release 里一堆同名 exe 猜"刚才录的是哪一版"。
# 哈希在 cmake 配置阶段读取：打了新 tag 或新提交之后要重跑一次配置（cmake -S . -B build）。
if(WIN32)
    foreach(_version_target fusion_window ui_gallery)
        if(TARGET ${_version_target})
            set(_version_rc "${CMAKE_CURRENT_BINARY_DIR}/version_${_version_target}.rc")
            execute_process(
                COMMAND ${CMAKE_COMMAND}
                        "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}"
                        "-DOUT=${_version_rc}"
                        "-DTARGET_NAME=${_version_target}"
                        "-DEXE_NAME=${_version_target}.exe"
                        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/gen_version.cmake")
            if(EXISTS "${_version_rc}")
                target_sources(${_version_target} PRIVATE "${_version_rc}")
            else()
                message(WARNING "版本资源没生成: ${_version_rc}")
            endif()
        endif()
    endforeach()
endif()
