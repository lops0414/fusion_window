# CMake最低版本要求（适配C++20）
cmake_minimum_required(VERSION 3.20)

# ==================== VS工程美化配置 ====================
set_property(GLOBAL PROPERTY USE_FOLDERS ON)
set_property(GLOBAL PROPERTY PREDEFINED_TARGETS_FOLDER "CMakeTargets")

# ==================== 编译器标准配置 ====================
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ==================== 项目定义 ====================
project(fusion_window)

# ==================== 目录约定 ====================
# 顶层只保留三处源码相关目录：
#   include/  本项目头文件（ui/ platform/ gallery/）
#   deps/     外部来源代码（utils/：console.hpp、diagnostics/aver.hpp），deps 也是搜索根
#   src/      所有 .cpp（src/demo.cpp、src/gallery.cpp）
# 头文件包含写法不变（"ui/core/host.hpp"），只是搜索根从工程根换成 include/。
set(FUSION_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")
set(FUSION_DEPS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps")
set(FUSION_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")

file(GLOB_RECURSE FUSION_HEADERS CONFIGURE_DEPENDS
    "${FUSION_INCLUDE_DIR}/*.hpp"
    "${FUSION_DEPS_DIR}/*.hpp")

# ==================== 可复用的 UI 库 ====================
add_library(fusion_ui INTERFACE)
target_include_directories(fusion_ui INTERFACE ${FUSION_INCLUDE_DIR} ${FUSION_DEPS_DIR})
target_compile_features(fusion_ui INTERFACE cxx_std_20)
target_compile_options(fusion_ui INTERFACE "/utf-8")

# ==================== 生成 Windows 窗口程序（无控制台弹窗） ====================
add_executable(fusion_window WIN32 "${FUSION_SRC_DIR}/demo.cpp" ${FUSION_HEADERS})
target_link_libraries(fusion_window PRIVATE fusion_ui)

# ==================== 控件画廊（仿 WinUI Gallery） ====================
add_executable(ui_gallery WIN32 "${FUSION_SRC_DIR}/gallery.cpp" ${FUSION_HEADERS})
target_link_libraries(ui_gallery PRIVATE fusion_ui)
target_link_options(ui_gallery PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
set_property(TARGET ui_gallery PROPERTY VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

# ==================== VS 专属配置 ====================
if(WIN32)
    ADD_DEFINITIONS(-DUNICODE)
    ADD_DEFINITIONS(-D_UNICODE)
    cmake_host_system_information(RESULT CPU_NUMBER_OF_LOGICAL_CORES QUERY NUMBER_OF_LOGICAL_CORES)
    add_compile_options($<$<CXX_COMPILER_ID:MSVC>:/MP${CPU_NUMBER_OF_LOGICAL_CORES}>)
endif()

target_compile_options(fusion_window PUBLIC "/utf-8")
target_link_options(fusion_window PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")

set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT fusion_window)

# ==================== 版本资源：属性框里直接看 tag + 6 位哈希 ====================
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