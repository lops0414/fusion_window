p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

old = "- 完整矩阵与落地顺序见 `docs/REGEDIT_ACCEPTANCE.md`。"
add = """- **控件实战验收映射（这个项目的真正目的：用 regedit 场景验收控件实际效果）**：
  | 控件 | regedit 中必须验证的实际行为 |
  | --- | --- |
  | TreeView（R17.2/R25/R28） | 五根键懒加载、展开/收起动画**每个节点都有**、10 层缩进、可组合行（图标+键名+值数 Badge）、复选/多选不适用但行选中与键盘 ↑↓←→ 必须正确、命中随滚动 |
  | Table（R21/R28） | 名称/类型/数据三列、列宽可拖、行高 28、类型与数据格式化、多选删除、行命中与列命中 |
  | SplitView（R22） | 左树/右表分栏拖拽、最小 160DIP、双击复位、比例持久化 |
  | ScrollBar（R24） | 树与表各自滚动条：thumb 公式、拖动/滚轮双向同步、150/200ms 淡入出、overlay 不挡行点击 |
  | Dialog / 输入框（R17/R18） | 编辑值对话框（字符串/DWORD 十进制+十六进制/二进制 hex/MULTI_SZ）、新建项/值、确认删除 |
  | Popover / Menu / ContextMenu | 右键菜单（新建/重命名/删除/导出）、菜单快捷键列、禁用项（只读时） |
  | Input / Button / Badge | 地址栏跳转、工具栏按钮、值类型 Badge、只读标识 |
  | Toast / 状态栏 | 保存/导入/权限错误提示、状态栏实时计数 |
  | Tab/主题（R19） | 多标签页（可选）与 Light/Dark 切换后全控件颜色/裁剪正确（R27） |
  | 虚拟化（R21） | `HKLM\\SOFTWARE\\Classes` 万级子键展开/滚动不卡、内存 O(可见) |
- 验收时**每一条控件行为都要有数值/截图证据**（不是"窗口能开就行"）；这就是终极验收的意义：
  **用真实注册表数据把 TreeView/Table/SplitView/ScrollBar/Dialog 等控件逼到极限**。
- 完整矩阵与落地顺序见 `docs/REGEDIT_ACCEPTANCE.md`。"""
assert t.count(old) == 1
t = t.replace(old, add)
open(p, 'w', encoding='utf-8', newline='\n').write(t)
print('R29 control mapping added')