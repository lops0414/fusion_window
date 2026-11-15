# FusionWindow external consumer helper (CMake >= 4.5, MSVC 19.52)
#
# Usage A (add_subdirectory):
#   set(FUSION_BUILD_APPS OFF CACHE BOOL "" FORCE)
#   add_subdirectory(path/to/fusion_window)
#   target_link_libraries(app PRIVATE fusion_ui_module)
#
# Usage B (include this file):
#   include(path/to/fusion_window/cmake/fusion_window.cmake)
#   target_link_libraries(app PRIVATE FusionWindow::fusion_ui_module)
#
# This file never builds the 39 demo/gallery/test executables.

if(NOT TARGET fusion_ui_module)
    set(FUSION_BUILD_APPS OFF CACHE BOOL "Build demo/gallery/tests" FORCE)
    set(CMAKE_CXX_SCAN_FOR_MODULES ON)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/.." "${CMAKE_BINARY_DIR}/_fusion_window" EXCLUDE_FROM_ALL)
endif()

if(NOT TARGET FusionWindow::fusion_ui)
    add_library(FusionWindow::fusion_ui ALIAS fusion_ui)
endif()
if(NOT TARGET FusionWindow::fusion_ui_module)
    add_library(FusionWindow::fusion_ui_module ALIAS fusion_ui_module)
endif()
