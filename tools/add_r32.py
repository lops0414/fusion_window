p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r32 = """
## R32 — 控件内部 **Tab 必须可被消费**（焦点作用域 / Focus Scope），宿主不得抢走

- **事故**：ColorPicker 内部 Tab 应在 SV→Hue→Alpha→Hex→SV 间循环，但宿主 `HandleKeyDown` 先把
  `VK_TAB` 用于"控件间焦点遍历"，组件只能在 `OnKeyDown` 里验证——实机上按 Tab 会直接跳走，
  组件内部键盘路径**不可用**。
- **要求**：
  1. `UIComponent` 增加 `virtual bool WantsTab() const { return false; }`；焦点控件 `WantsTab()==true` 时，
     **先派发给它**（`OnKeyDown`），未被消费才走宿主焦点遍历；
  2. `Shift+Tab` 反向同理；`Ctrl+Tab` 永远留给宿主（切页/切窗口）；
  3. **焦点作用域**：Dialog/Sheet/Drawer/ColorPicker 弹层等模态或复合控件设置 `FocusScope`，
     其内部 Tab 只在作用域内循环，不逃逸到作用域外；关闭作用域后焦点回到打开者；
  4. 可访问性：Tab 顺序 = 视觉顺序；禁用控件跳过；`focus-visible` 环只在键盘操作时出现；
  5. 宿主必须提供 `FocusScope` 栈（或 `BeginFocusScope/EndFocusScope`），嵌套作用域按栈生效。
- **验收（真实窗口）**：
  a) ColorPicker 聚焦后按 Tab 5 次，焦点顺序 SV→Hue→Alpha→Hex→SV，**不离开控件**；Shift+Tab 反向；
  b) Dialog 打开后 Tab 在对话框内循环（≥3 个可聚焦元素），Esc 关闭后焦点回打开它的按钮；
  c) 普通页面 Tab 仍按布局顺序遍历所有控件（无 `WantsTab` 时行为不变）；
  d) Ctrl+Tab 仍触发宿主切页；
  e) 记录 `artifacts/selftest/tab_scope.txt`：`tab_scope colorpicker=5 dialog=cycle back=1 pass=1`。
"""

if '## R32 —' not in t:
    t = t.rstrip('\n') + '\n' + r32
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R32 added')