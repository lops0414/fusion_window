# FusionWindow 外部项目接入（最小）

要求：Windows 10/11、Visual Studio 18 2026（MSVC 19.52）、CMake >= 4.5、C++20 模块。
下面两种接法任选一种，**不会构建本仓库的 39 个 exe**。

## A. add_subdirectory（必须再 include 一次 helper）

```cmake
cmake_minimum_required(VERSION 4.5)
project(my_app LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(FUSION_BUILD_APPS OFF CACHE BOOL "" FORCE)
set(FUSION_EXTERNAL_MODULE ON CACHE BOOL "" FORCE)

add_subdirectory(path/to/fusion_window "${CMAKE_BINARY_DIR}/_fusion_window" EXCLUDE_FROM_ALL)
include(path/to/fusion_window/cmake/fusion_window.cmake)

add_executable(my_app WIN32 main.cpp)
target_link_options(my_app PRIVATE "/ENTRY:mainCRTStartup")
target_link_libraries(my_app PRIVATE FusionWindow::fusion_ui_module)
```

原因：VS 生成器不会把 `add_subdirectory` 子目录里定义的 C++ 模块 target 的 `/reference`
传到父作用域；`include` helper 会在**消费端目录作用域**重新定义模块 target
（`FUSION_EXTERNAL_MODULE=ON` 时仓库不再定义）。这是唯一实测通过的 A 写法。

## B. include cmake 文件（推荐）

```cmake
cmake_minimum_required(VERSION 4.5)
project(my_app LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
include(path/to/fusion_window/cmake/fusion_window.cmake)

add_executable(my_app WIN32 main.cpp)
target_link_options(my_app PRIVATE "/ENTRY:mainCRTStartup")
target_link_libraries(my_app PRIVATE FusionWindow::fusion_ui_module)
```

helper 会自动打开 `CMAKE_CXX_SCAN_FOR_MODULES`，不必手写。

两种用法已在父级 / 平级 / 子级目录实测（见 `artifacts/selftest/integration.txt`）。

## 最小 main.cpp

```cpp
import fusion;

int main() {
    fusion::platform::UiWindowConfig config{};
    config.title = L"FusionWindow consumer";
    config.logicalWidth = 640;
    config.logicalHeight = 360;

    fusion::platform::UiWindowHooks hooks{};
    ui::App app(config, hooks);
    app.Root(ui::Column{ .gap = 8, .padding = 16 })
        .Add<ui::TextBlock>({ .text = L"Hello from FusionWindow" });
    return app.Run();
}
```

注意命名空间：**UI 类型在全局 `ui`**（`ui::App`/`ui::Column`/`ui::TextBlock`），
不是 `fusion::ui`；只有平台配置是 `fusion::platform`。
这是外部工程出现 `C2039: "App": 不是 "fusion::ui" 的成员` 的常见原因。

helper 会用 `/FI` 自动注入 `prelude/win32_prelude.hpp`，消费端只写 `import fusion;` 即可；
只有**不用 helper、手写 target** 时才需要自己 `#include "prelude/win32_prelude.hpp"`。
std 一律由 `import std;` 提供（R0），**禁止** `#include <标准库头>`。

构建：先 `call vcvars64.bat`，再 `cmake -S . -B build -G "Ninja Multi-Config"`，
然后 `cmake --build build --config Release`（`import std;` 只有 Ninja 生成器支持）。

## ASan 构建

```powershell
cmake -S . -B build_asan -G "Visual Studio 18 2026" -A x64 -DFUSION_ASAN=ON
cmake --build build_asan --config Release --parallel
# 运行时 DLL（MSVC 安装目录）：
# ...\VC\Tools\MSVC\<ver>\bin\Hostx64\x64\clang_rt.asan_dynamic-x86_64.dll
# 放到 PATH 或 exe 旁；否则 0xC0000135 缺 DLL。
```

ASan 只关闭性能/帧时长断言（`FUSION_ASAN_BUILD`），功能断言与 0 ASan 报告要求不变。
