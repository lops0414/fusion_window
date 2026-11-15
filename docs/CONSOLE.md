# 附加控制台：静默最小化

两个 WIN32 可执行文件都要一个控制台来收日志：demo 直接 `AllocConsole`，gallery 先试 `AttachConsole(ATTACH_PARENT_PROCESS)`（挂到父 shell 时**不分配**新的），失败才 `AllocConsole`。它不该出现在屏幕上，
也不该在启动时被人看见"一冒一收"，但用户又要能手动找到它看日志。
这三个要求（不闪、不藏、可找）只有一种做法能同时满足：**静默最小化**。

## 需求

| 诉求 | 反例 |
|---|---|
| 启动时看不到任何窗口动作 | `ShowWindow(SW_SHOWMINNOACTIVE)`：先显示再收起，必然看到一闪 |
| 窗口不能被藏掉 | `ShowWindow(SW_HIDE)`：任务栏、Alt+Tab 里都没有，手动找不到 |
| 窗口要能手动打开 | 直接不 `AllocConsole()`：连日志去哪了都不知道 |

## 实现

`AllocConsole()` 之后立刻用 `SetWindowPlacement` 写窗口状态：

```cpp
AllocConsole();
wchar_t visibleFlag[8] = {};
const DWORD flagLen = GetEnvironmentVariableW(L"FUSION_CONSOLE", visibleFlag, 8);
const bool keepConsoleVisible = flagLen > 0 &&
    (visibleFlag[0] == L'1' || visibleFlag[0] == L'y' || visibleFlag[0] == L'Y');
if (!keepConsoleVisible) {
    if (HWND consoleWindow = GetConsoleWindow()) {
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(WINDOWPLACEMENT);
        if (GetWindowPlacement(consoleWindow, &placement)) {
            placement.showCmd = SW_SHOWMINNOACTIVE;
            SetWindowPlacement(consoleWindow, &placement);
        }
    }
}
```

## 为什么这样就没有动画

`ShowWindow(hwnd, SW_MINIMIZE)` 会走窗口管理器的显示路径：先显示、再播最小化动画、
再落到任务栏——动画是这一步的一部分，`SW_SHOWMINNOACTIVE` 只是不抢焦点，动画照播。

`SetWindowPlacement` 是**直接写窗口位置状态**，不经过显示路径，
所以既没有显示帧也没有动画：窗口一出生就是最小化状态。
它仍然是一个正常的、可见的（`IsWindowVisible == TRUE`）最小化窗口，
任务栏和 Alt+Tab 里都在。

## 两个入口的差异

| 位置 | 行为 |
|---|---|
| `src/demo.cpp` `Console_Res` | 总是 `AllocConsole()`，静默最小化 |
| `src/gallery.cpp` `AttachOrCreateConsole` | 先 `AttachConsole(ATTACH_PARENT_PROCESS)`；挂上了就是用户的 shell，不动它；只有自己 `AllocConsole()` 时才静默最小化 |

## 调试开关

`FUSION_CONSOLE=1`（或 `y`/`Y`）启动，控制台保持展开，不最小化。
两个程序都认这个变量。

## 验证方法

启动程序后枚举它自己的顶层窗口，看控制台窗口的可见性与最小化状态：

```powershell
# 期望：ConsoleWindowClass visible=True minimized=True
[WinEnum2]::For([uint32]$p.Id)
```

实测（`build\Release\fusion_window.exe`）：

```
MainClass           visible=True   minimized=False
ConsoleWindowClass  visible=True   minimized=True
```

`visible=True` 证明没被藏掉，`minimized=True` 证明是最小化而非正常显示。

## 踩过的坑

1. **`SW_SHOWMINNOACTIVE` 不是静默的**——它只是不激活，显示动画照旧。
2. **`SW_HIDE` 过度修正**：屏幕干净了，但用户手动找不到窗口，属于把问题改成另一个问题。
3. 用 PowerShell 的 here-string 拼 C++ 代码时，`$ind` 这类缩进变量会把它后面紧邻的
   标识符一起吞掉（`$indWINDOWPLACEMENT`），导致类型名消失、编译报未声明。
   改代码请按行索引替换或全部用单引号字面量，别用插值拼代码。
