# BUG 报告：MSVC 模块化 TU 下 `using` 引入的间接基类数据成员地址错位（漏 8 字节基类偏移）

> **已提交**：Visual Studio Developer Community #11189382
> <https://developercommunity.visualstudio.com/t/MSVC-C20-modules-omit-base-offset-for/11189382>
>
> 本地发现与调查记录（2026-12-02）。**可以直接粘贴到 Visual Studio Developer Community
> 的 "Report a Problem"**；最小复现在 [`repro/modules_using_offset/`](repro/modules_using_offset/)。
> 检索结论：GitHub `microsoft/STL` issues、GitHub 全局搜索、Bing 均未找到同类报告；
> Developer Community 的搜索页是 SPA，HTTP 抓不到结果，**提交前请在 DC 网页里再人工搜一次**
> 关键词 `modules using declaration offset` / `C2230` / `module using base class member`。

---

## 英文报告正文（粘贴用）

### Title

**C++20 modules: a `using`-declaration that re-exposes an indirect base class data member generates a wrong member address (missing base offset) in the consuming TU — silent memory corruption**

### Summary

When a class in a module interface re-exposes a data member of an *indirect* base class with a
`using`-declaration, the consuming translation unit computes the address of that member as
`<derived> + <offset inside the base>` and **omits the offset of the intermediate base subobject**.
The member-pointer type is correct, so no diagnostic is produced; writes go to the wrong address
(in our case, the intermediate base's vtable slot) and reads return garbage.

The same source, compiled **without** modules (single TU), behaves correctly.

### Environment

| item | value |
|---|---|
| Visual Studio | 2026, version 18.12.0 (installation version 18.12.12405.243) |
| MSVC toolset | 14.52.37025 |
| `cl.exe` | 19.52.37029.0 |
| Windows SDK | 10.0.26100.0 |
| OS | Windows 11, 10.0.22631 |
| Language | C++20 (`/std:c++20`), modules via `/interface` |
| Build system | standalone `cl.exe` repro; original project uses CMake 4.5 + Ninja Multi-Config (reproduces there too) |

### Steps to reproduce

Two files (full contents in the repo directory
`docs/repro/modules_using_offset/`).

`m.cppm`:

```cpp
export module m;

export struct FacadeRoot {
    virtual ~FacadeRoot() = default;
    virtual int impl() { return 1; }
};

export struct DragTarget {
    virtual ~DragTarget() = default;
    virtual void drag() {}
};

export struct WF : DragTarget {
    int widthValue = 0;
};

export struct Comp : WF {};

export struct Opt {
    int widthValue = 0;
};

export struct Slots {};
export struct Events {};

export struct B : FacadeRoot, Comp, Opt, Slots, Events {
    using WF::widthValue;   // indirect base class data member
};
```

`main.cpp`:

```cpp
import m;
#include <stdio.h>
#include <type_traits>

static_assert(std::is_same_v<decltype(&B::widthValue), int WF::*>,
    "member-pointer identity is correct");

int main() {
    B b{};
    WF& wf = static_cast<WF&>(b);
    printf("b=%p wf=%p bw=%p wfw=%p deltaB=%lld deltaWF=%lld\n",
        (void*)&b, (void*)&wf, (void*)&b.widthValue, (void*)&wf.widthValue,
        (long long)((char*)&b.widthValue - (char*)&b),
        (long long)((char*)&wf.widthValue - (char*)&wf));
    b.widthValue = 240;
    printf("after: viaUsing=%d viaBase=%d\n", b.widthValue, wf.widthValue);
    return 0;
}
```

Commands (from an x64 Developer Prompt):

```bat
cl /nologo /std:c++20 /EHsc /utf-8 /c /interface /Tp m.cppm /Fo:m.obj
cl /nologo /std:c++20 /EHsc /utf-8 /reference m.ifc main.cpp m.obj /Fe:probe.exe
probe.exe
```

### Expected

`&b.widthValue` and `&wf.widthValue` are the same address, and `b.widthValue = 240` is visible
through `wf`:

```
after: viaUsing=240 viaBase=240
```

### Actual

`&b.widthValue` is 8 bytes too low — exactly the offset of the `WF` subobject inside `B`.
The write lands in the `WF` subobject's vtable slot, and the real member stays 0:

```
sizeof(B)=32 sizeof(WF)=16
b=0000005F3AEFF8C0 wf=0000005F3AEFF8C8 bw=0000005F3AEFF8C8 wfw=0000005F3AEFF8D0 deltaB=8 deltaWF=8
after: viaUsing=240 viaBase=0
```

Note `deltaB=8` (via the derived-class name, wrong) vs `deltaWF=8` (via the base reference,
correct); the two must agree.

### Control (same code, no modules)

Compiled as a single TU with `#include`-style definitions (`control_no_module.cpp`):

```
b=000000D71DD2F9E0 wf=000000D71DD2F9E8 bw=000000D71DD2F9F0 wfw=000000D71DD2F9F0 deltaB=16 deltaWF=8
after: viaUsing=240 viaBase=240
```

`bw == wfw` and both reads see 240 — no modules, no bug.

### Analysis

* The member-pointer type is already correct in the consuming TU
  (`decltype(&B::widthValue)` is `int WF::*`, asserted at compile time), so this is not a name lookup
  failure: the compiler knows *which* member it is, but emits the wrong base offset for the access
  through the derived class.
* The missing delta equals the offset of the intermediate base subobject (`WF` is at `+8` of `B`
  because `FacadeRoot` occupies the first 8 bytes).
* The bug disappears when the same class definitions are compiled without modules; only the
  module-interface/consumer split triggers it.
* We also reproduced it in a real project (`fusion_window`): `cdb dt -v` shows the member exists
  exactly once (`WidgetFacade::width` at absolute `+0xB30`), while `&b.width` evaluates to `+0xB28`;
  the write corrupts the neighbouring property and the layout never updates.

### Workaround

Do not re-expose the member with a `using`-declaration across a module boundary; instead bind an
explicit reference member in the constructor:

```cpp
Property<Size&>& width;   // bound to Base::width in the ctor init list
```

### Impact

Silent memory corruption with no diagnostic and a correct member-pointer type; hard to find without
address-level checks. Any module-based library that re-exposes base-class data members via `using`
is affected.

### Additional context

We could not find an existing report in GitHub `microsoft/STL` issues, GitHub global issue search,
or Bing. The Developer Community search page could not be queried over plain HTTP (SPA); please
double-check there before filing.

---

## 中文说明（本地记录）

- 触发条件（三条同时成立）：
  1. 类定义在**模块接口单元**（`.cppm` / `export struct`），消费端在另一个 TU `import` 它；
  2. 派生类用 `using Base::member;` 重新暴露**间接**基类的**数据成员**（不是函数）；
  3. 该间接基类不是派生类的第一个基类（前面还有带 vtable 的基类），所以它的子对象偏移非 0。
- 现象：`&d.member` 少了中间基类的偏移；写入进错内存，读回旧值/垃圾；无任何编译期诊断。
- 本轮调查路径：真实项目 `fusion_window` 的 `ui_facade_size_test` 的 `width_identity` 判据 →
  cdb 布局核对（`D:\Windows Kits\10\Debuggers\x64\cdb.exe`）→ 最小复现（本文档）。
- 项目侧处置：保留引用成员方案，并在 `docs/TODO.md` 第 18 条记账；守卫判据已入库。
