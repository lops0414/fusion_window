# FusionWindow 外部项目接入（最小）

要求：Windows 10/11、Visual Studio 18 2026（MSVC 19.52）、CMake **≥ 4.5**、C++20 模块。
下面两种接法任选一种，**不会构建本仓库的 39 个 exe**。

## A. add_subdirectory（必须再 include 一次 helper）

```cmake
cmake_minimum_required(VERSION 4.5)
project(my_app LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_SCAN_FOR_MODULES ON)
set(FUSION_BUILD_APPS OFF CACHE BOOL "" FORCE)
set(FUSION_EXTERNAL_MODULE ON CACHE BOOL "" FORCE)

add_subdirectory(path/to/fusion_window "${CMAKE_BINARY_DIR}/_fusion_window" EXCLUDE_FROM_ALL)
include(path/to/fusion_window/cmake/fusion_window.cmake)

add_executable(my_app WIN32 main.cpp)
target_link_options(my_app PRIVATE "/ENTRY:mainCRTStartup")
target_link_libraries(my_app PRIVATE FusionWindow::fusion_ui_module)
```

原因：VS 生成器不会把 `add_subdirectory` 子目录里定义的 C++ 模块 target 的 `/reference` 传到父作用域；
`include` helper 会在**消费端目录作用域**重新定义模块 target（`FUSION_EXTERNAL_MODULE=ON` 时仓库不再定义）。
这是唯一实测通过的 A 写法。

## B. include cmake 文件（推荐）

```cmake
cmake_minimum_required(VERSION 4.5)
project(my_app LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_SCAN_FOR_MODULES ON)
include(path/to/fusion_window/cmake/fusion_window.cmake)

add_executable(my_app WIN32 main.cpp)
target_link_options(my_app PRIVATE "/ENTRY:mainCRTStartup")
target_link_libraries(my_app PRIVATE FusionWindow::fusion_ui_module)
```

两种用法已在父级 / 平级 / 子级目录实测（见 `artifacts/selftest/integration.txt`）。

## 最小 main.cpp

```cpp
#include "prelude/legacy_prelude.hpp"
import fusion;

int main() {
    fusion::platform::UiWindowConfig config{};
    config.title = L"FusionWindow consumer";
    config.logicalWidth = 640;
    config.logicalHeight = 360;

    fusion::platform::UiWindowHooks hooks{};
    fusion::ui::App app(config, hooks);
    app.Root(fusion::ui::Column{ .gap = 8, .padding = 16 })
        .Add<fusion::ui::TextBlock>({ .text = L"Hello from FusionWindow" });
    return app.Run();
}
```

构建：`cmake -S . -B build -G "Visual Studio 18 2026" -A x64`
然后 `cmake --build build --config Release --parallel`。

## ASan 构建

```powershell
cmake -S . -B build_asan -G "Visual Studio 18 2026" -A x64 -DFUSION_ASAN=ON
cmake --build build_asan --config Release --parallel
# 运行时 DLL（MSVC 安装目录）：
# ...\VC\Tools\MSVC\<ver>\bin\Hostx64\x64\clang_rt.asan_dynamic-x86_64.dll
# 放到 PATH 或 exe 旁；否则 0xC0000135 缺 DLL。
```

ASan 只关闭性能/帧时长断言（`FUSION_ASAN_BUILD`），功能断言与 0 ASan 报告要求不变。

## 注意

- `fusion_ui_module` 是 C++20 模块库；消费端也要开 `CMAKE_CXX_SCAN_FOR_MODULES=ON`，并包含
  `include/` 与 `deps/`（`fusion_ui` INTERFACE 已带）。
- 必须用 MSVC（`/utf-8 /bigobj`、`UNICODE/_UNICODE` 已由 target 带）；不支持 MinGW。
- 链接 `fusion_ui_module` 即可，D2D/DWrite/DComp/DWM/UIAnimation 等系统库由 `fusion_ui` 的
  INTERFACE 链接项补齐。
- 外部工程若也要构建本仓库测试，显式 `set(FUSION_BUILD_APPS ON)`。
