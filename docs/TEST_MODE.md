# 测试程序模式：默认交互，`--auto` 才自动

> 规则 **R37**。所有 `ui_*_test.exe` 默认必须是**能手动操作**的演示窗口；自动断言只在显式开关下运行。

## 1. 两种模式

| 模式 | 触发 | 行为 |
| --- | --- | --- |
| **交互（默认）** | 无参数，或 `--interactive` | 窗口停留；可鼠标拖拽/键盘/双击/切主题；HUD 显示实时数值；不跑断言、不自动关窗 |
| **自动** | `--auto` 或 `FUSION_TEST_AUTO=1` | 真实窗口跑断言；打印 `mode=auto ... pass=1`；exit code 0/非 0；默认跑完退出 |
| **自动+停留** | `--auto --hold` | 跑完断言后停在窗口，便于看现场 |
| **自动+退出** | `--auto --exit-after-tests`（默认即此） | 跑完即关窗，关窗 <2s |

## 2. 交互模式必须提供

- 真实可拖（R34 绝对跟随）、键盘（R22 调 8DIP/Shift×4/Ctrl+Home）、双击复位；
- HUD：关键状态实时显示（示例：`ratio`、分隔条坐标、pane 尺寸、光标类型、帧耗时、`over`、模式）；
- 操作入口：重置、切换主题、嵌套示例、退出按钮或快捷键；
- **不自动执行断言、不自动拖动、不自动关闭**。

## 3. 自动模式要求

- 必须创建真实窗口（R6），可注入真实鼠标/键盘（R6：`SetProcessDpiAwarenessContext(-4)`、前台、`PrintWindow(2)`）；
- 断言结果打印并写 `artifacts/selftest/*.txt`，首行标注 `mode=auto`；
- 失败 exit≠0 并打印失败项；通过 exit=0；
- 不得依赖人工点击；不得"另写一套无窗口的假测试"。

### 3.1 子系统必须是 WIN32（禁止控制台黑窗）

- **CMake 必须写** `add_executable(<test> WIN32 ...)`，并在源码用 `main()` 时补
  `target_link_options(<test> PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")`。
- **为什么**：`--auto` 会反复启动几十个 exe；console 子系统每个进程弹一个黑色控制台窗
  （标题就是 exe 名），用户看到的是黑窗而不是测试内容，也无法区分测试主窗口。
- **输出**：一律 `utils::console` 或 `artifacts/selftest/*.txt`，禁止依赖 stdout；pass/fail 用 exit code。
- **退出**：`--auto` 成功/失败都必须先销毁 App/关窗再 exit；失败可 `exit≠0`，但不许留窗口/进程。
- **怎么验**：启动进程后枚举其可见顶层窗口，类名不得出现 `ConsoleWindowClass`；`--auto` 连跑后
  `Get-Process <name>` 必须为 0。

## 4. 代码骨架

```cpp
int wmain(int argc, wchar_t** argv) {
    bool autoMode = HasFlag(argc, argv, L"--auto") || EnvIsSet(L"FUSION_TEST_AUTO");
    bool hold = HasFlag(argc, argv, L"--hold");
    App app(config, hooks);
    TestScene scene(app);           // 交互 UI + HUD
    if (!autoMode) {
        scene.EnterInteractive();
        return app.Run();           // 用户手动测试
    }
    scene.EnterAuto(hold);
    return app.Run();               // 跑完按结果 exit
}
```

## 5. 验收

- 双击：窗口停留、可手动拖、HUD 变、无断言输出、不自动关；
- `--auto`：打印 `mode=auto`、exit=0、关窗 <2s；
- 失败注入时 exit≠0；
- 每个 `ui_*_test.exe` 都有 `--auto`，默认交互；
- `artifacts/selftest/test_mode.txt`：`test_mode default=interactive autoFlag=--auto autoExit=0 pass=1`。