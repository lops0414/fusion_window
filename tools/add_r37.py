p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r37 = """
## R37 — 测试程序默认必须**可手动操作**；自动跑测试必须显式开关（`--auto` / `FUSION_TEST_AUTO=1`）

- **事故**：`ui_split_view_test.exe` 双击/启动后自动跑断言、窗口一闪而过或自己乱动，用户无法手动拖分隔条验证。
- **要求**：
  1. **默认交互模式**：不带参数启动 = 可手动测试的演示窗口：
     - 真实可拖（R34）、可键盘调（R22）、可双击复位、可切主题；
     - HUD 实时显示关键状态（`ratio`、分隔条坐标、pane 尺寸、光标类型、帧耗时、`over`）；
     - 有"重置/切换主题/嵌套示例/退出"按钮或快捷键；
     - **不自动执行断言、不自动关窗、不自动拖动**；
  2. **自动模式**：仅当传入 `--auto`（或环境变量 `FUSION_TEST_AUTO=1`）时运行断言脚本，
     跑完打印结果并以 exit code 返回（0 通过 / 非 0 失败），**自动模式不得成为默认**；
  3. 两种模式共用同一份代码与控件，自动模式不得"另写一套假窗口"；自动模式也要真实窗口（R6），
     可以注入真实鼠标/键盘，但必须在窗口创建后由显式开关触发；
  4. 自动模式的证据文本必须写明 `mode=auto`，交互模式不得写 `pass=1` 之类的假结论；
  5. 所有 `ui_*_test.exe` 一律遵守（TreeView/DatePicker/ColorPicker/SpinButton/SplitView/ScrollBar…），
     新测试程序从第一天就这么写；
  6. 自动模式必须支持 `--auto --exit-after-tests`（跑完退出）与 `--auto --hold`（跑完停在窗口，便于看现场）。
- **验收**：
  a) 双击 `ui_split_view_test.exe`：窗口停留、可手动拖动分隔条（鼠标真实拖动跟手，R34）、HUD 数值跟着变；
  b) 无任何自动断言输出、不自动关闭（除非用户关窗）；
  c) `ui_split_view_test.exe --auto`：自动跑完、打印 `mode=auto ... pass=1`、exit=0、<2s 关窗；
  d) `--auto` 失败时 exit≠0 且打印失败项；
  e) 所有 `ui_*_test.exe` 都具备 `--auto`，默认交互（给 `grep` 或统一 helper 证据）；
  f) 记录 `artifacts/selftest/test_mode.txt`：`test_mode default=interactive autoFlag=--auto autoExit=0 pass=1`。
- 说明见 `docs/TEST_MODE.md`。
"""

if '## R37 —' not in t:
    t = t.rstrip('\n') + '\n' + r37
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R37 added, bytes =', len(t.encode('utf-8')))