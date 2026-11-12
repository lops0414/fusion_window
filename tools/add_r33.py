p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r33 = """
## R33 — 可拖拽/可调整的命中区**必须换系统光标**（并给 hover 视觉反馈）

- **事故**：SplitView 分隔条可以拖，但鼠标指针始终是箭头，用户不知道这里能拖；平台 `CursorKind` 里
  根本没有尺寸调整光标，`SplitView` 也无从返回。
- **要求**：
  1. `ui::CursorKind` 必须包含 `SizeWE / SizeNS / SizeNWSE / SizeNESW`，平台映射到
     `IDC_SIZEWE / IDC_SIZENS / IDC_SIZENWSE / IDC_SIZENESW`；
  2. 任何可拖拽/可调整的控件必须实现 `CursorAt(point)`：**命中调整区即返回对应光标**，
     拖拽过程中保持该光标，离开后恢复 `Arrow`；
     - 分隔条（R22）→ `SizeWE`/`SizeNS`；表头列宽（Table）→ `SizeWE`；窗口边缘 resize 由平台负责；
     - 可拖拽卡片/节点 → `Hand`（拖动中 `SizeAll` 可选）；
  3. **hover 视觉反馈**：调整区 hover 时有可见变化（分隔条 1px→2px + `ring` 色 90–120ms，
     R23 同 alpha），不能只换光标不换视觉；
  4. 命中区必须 ≥8DIP（外扩 2px），`LocalPoint` 计算（R15），缩放/DPI 下一致；
  5. 禁止"光标只在按下后变"或"只在某一小段像素上变"；进入命中区即变。
- **验收**：
  a) 左右分栏分隔条：指针移入 8DIP → `SizeWE`，移出 → `Arrow`；拖动全程 `SizeWE`；
  b) 上下分栏分隔条：`SizeNS` 同理；
  c) 表头列边界：`SizeWE`；卡片 hover：`Hand`；
  d) hover 线加粗可见（截图）且过渡 90–120ms；
  e) 记录 `artifacts/selftest/split_cursor.txt`：
     `split_cursor axis=h divider=(x,y) hit=1 cursor=SizeWE outside=Arrow dragHold=1 pass=1`。
"""

if '## R33 —' not in t:
    t = t.rstrip('\n') + '\n' + r33
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R33 added')