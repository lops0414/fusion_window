p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r44 = """
## R44 — 自动化测试必须**自驱动帧**，禁止依赖/劫持物理鼠标键盘

- **事故**：`ui_scrollbar_controls_test --auto` 只有鼠标在窗口上移动时才继续跑（帧靠 OS 输入驱动）；
  为了压住 hover 还 `ParkCursor` 把用户鼠标强行挪到窗口角落——既跑不完，又劫持用户输入。
- **要求**：
  1. **自驱动帧**：`--auto` 每帧结束若未完成，必须主动请求下一帧（`UiWindowLoop::Instance().RequestRedraw()`
     或等价公开 API）；**不允许**依赖 OS 鼠标/键盘消息推进状态机；
  2. **禁止劫持物理输入**：自动化里**禁止** `SetCursorPos`/`ClipCursor`/`SendInput`/`mouse_event`；
     synthetic 指针必须走内部路径（直接命中/`LocalPoint`/组件 `OnPointer*` 或显式 `ui::Post`），
     不得移动、锁定或捕获用户的真实指针；不得抢焦点；
  3. **可复现完成**：`--auto` 在无人操作、窗口未聚焦、鼠标不动的情况下必须自行跑完；
     **60s 看门狗**：超时立即记失败、关窗、`exit≠0`，禁止挂死；
  4. **退出契约**：`--auto` 完成打印 `mode=auto ... pass=1` 并 `exit=0`；失败 `exit≠0`、关窗 <2s；
  5. 若确实需要真实鼠标（R34 这类精度验收），必须显式 `--auto --real-mouse`（默认关闭），
     结束后恢复原光标位置；默认自动化一律内部注入；
  6. 新测试从第一天遵守；违反者按"测试不合格"处理。
- **验收**：
  a) 不动鼠标、不聚焦窗口跑 `--auto`：自驱完成、`exit=0`、≤60s；
  b) 全程 `GetCursorPos` 前后一致（±0px）、无 `ClipCursor` 生效；
  c) 注入失败时 `exit≠0` 且 60s 内退出；
  d) 记录 `artifacts/selftest/auto_drive.txt`：
     `auto_drive selfDriven=1 cursorMoved=0 clip=0 elapsedMs=.. exit=0 pass=1`。
"""

if '## R44 —' not in t:
    t = t.rstrip('\n') + '\n' + r44
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R44 added, bytes =', len(t.encode('utf-8')))