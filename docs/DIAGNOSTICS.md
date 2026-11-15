# 断言与运行期诊断（aver::verify）

> 铁律 R21：**一切断言与运行期诊断必须走 `aver::verify`**。
> 本文是使用说明；规则本体的验收口径见 `AGENTS.md`。

## 1. 它是什么

`deps/utils/aver.hpp`（`deps/` 是搜索根，包含写法仍是 `#include "utils/aver.hpp"`），来自 ThreadTimer 项目测试套件的断言助手，
原样引入（只去掉了对 `stackdump.hpp` 的依赖）。核心就一个函数：

```cpp
namespace aver {
    constexpr void verify(bool condition, source_msg msg = "Assertion failed");
}
```

失败时打印并终止：

```
[ASSERTION FAILED] <你写的那句说明>
  at [host.hpp:1475:12 fusion::ui::detail::UiHost::TraceStream]
```

文件名/行/列/函数名由 `std::source_location` 在**调用点**自动捕获，
不需要手写 `__FILE__`/`__LINE__`，所以第二个参数只用写"为什么这里必须成立"。

## 2. 怎么用

```cpp
#include "utils/aver.hpp"

aver::verify(hwnd != nullptr, "onCreated: hwnd 为空");
aver::verify(index < pages.size(), "切页: 目标页索引越界");
aver::verify(ms > 0.0 && ms < 10000.0, "超预算回调: cpuMs 不在物理可能区间");
```

第二个参数是**中文、具体、能定位问题**的说明。反例：

```cpp
aver::verify(p != nullptr, "failed");     // 等于没写，不许
aver::verify(p != nullptr, "assert");     // 不许
```

## 3. 什么该断言，什么不该

| 该断言（不变量被破坏 = 程序已无法正确运行） | 不该断言（业务判断） |
|---|---|
| 指针 / 句柄 / COM 接口非空 | 用户输入是否合法 |
| 索引、范围在界内 | 自检里某个功能项是否通过 |
| 计数非负、耗时/尺寸在物理可能区间 | 网络/文件是否可读（外部状态，可重试） |
| 状态机顺序（未 Init 就 Shutdown） | 性能是否达标（那是 R15 的 `over` 计数） |
| 大小、容量、DPI 换算结果自洽 | 配色、字号等可调参数 |

自检项失败必须走 `failures` 计数并如实报告——**不许把"测试没过"变成"进程崩了"**。

## 4. 不要放热路径

`verify` 的失败分支是 `std::terminate()`，不适合当每帧报警器。
渲染循环里每帧都跑的判断，要么走计数器，要么在初始化/切换时断言一次。

## 5. 与 R16 的关系

`aver.hpp` 内部用 `std::cerr` 同步输出，这在 R16 里是禁止的——
**这是唯一豁免**：只在断言失败路径触发，此刻进程即将终止，不存在掉帧问题。
别把这个写法抄到别处。

## 6. 现有落点

| 位置 | 断言 |
|---|---|
| `src/gallery.cpp` `onCreated` | `hwnd != nullptr` |
| `src/gallery.cpp` 超预算回调 | `cpuMs ∈ (0, 10000)`、`rebuilds/rendered/segments >= 0` |
| `src/gallery.cpp` 自检 | 五处：Knob 绘制边界不越 slot、ComboBox 箭头落在内缩矩形内、`onCreated` 的 `hwnd` 非空、超预算回调里 `cpuMs` 在物理可能区间、三个计数非负 |

新增不变量时就近加，不要攒。
