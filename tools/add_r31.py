p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r31 = """
## R31 — 同一进程必须支持**多个 App/窗口**（窗口类重复注册不得 abort）

- **事故**：`ui_date_picker_test.exe`（Debug）启动即 abort，断言在 `App` 构造：
  `RegisterClassExW` 返回失败 → `App` 返回失败。根因是测试里先建 Calendar 的 App，再建 DatePicker 的 App，
  两个 `App` 用同一个 `className`，第二次 `RegisterClassExW` 返回 `ERROR_CLASS_ALREADY_EXISTS`，
  平台把它当成致命错误。
- **要求**：
  1. 窗口类注册失败时，**`ERROR_CLASS_ALREADY_EXISTS` 视为成功**（同一个 `UiWindowProc`/实例，
     复用已有类）；其它错误才算失败；
  2. 同一进程内可以顺序创建/销毁多个 `App` 与多个窗口；每个 `App` 的 D3D/DComp/TSF/主题状态互相独立；
  3. 关闭一个 `App` 不得影响另一个 `App` 的窗口、动画、属性队列（R4/R9 生命周期）；
  4. 任何"进程级单例"（窗口类、动画 Runtime、主题默认、Property 队列）都必须支持多实例或按 App 分区。
- **回归（必须自动化）**：
  a) 单进程顺序创建 **3 个 App**（不同 className 与相同 className 各一组）→ 全部创建成功、都能关窗 exit=0；
  b) 两个 App 同时存在：各自动画/主题/滚动互不干扰（数值 + 截图）；
  c) 关第一个 App 后，第二个 App 继续运行 ≥3s 不崩、`over=0`；
  d) Debug 双配置 exit=0，无 CRT abort；
  e) 记录 `artifacts/selftest/multi_app.txt`：`multi_app created=3 same_class=1 concurrent=1 exit=0 pass=1`。
"""

if '## R31 —' not in t:
    t = t.rstrip('\n') + '\n' + r31
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R31 added')