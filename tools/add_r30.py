p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r30 = """
## R30 — 终极验收目标共 **9 个**（U1–U9），清单见 `docs/ULTIMATE_ACCEPTANCE.md`

- **U1 `fusion_window`（demo）**：窗口/扩展帧标题带/菜单带/原生面板/TSF/Canvas 桥/ProgressBar 动画/主题。
- **U2 `ui_gallery` + shadcn parity**：全部控件、19 页分类、27 页 PDF 1:1、虚拟化、统一 ScrollBar、主题。
- **U3 `ui_canvas_test`**：Canvas 2D 1:1、Layer/交换链/z 合成/跨层命中。
- **U4 `ui_target_range`**：`animate`/`transition`/`reverse`/`cancel`、移动目标命中（R15）、64 目标 60Hz。
- **U5 `ui_lifecycle_test`**：动画容量（R26 5000 并发/队列扩容）、动态增删（R4/R9）、流畅度（60Hz）。
- **U6 Markdown 编辑器**：多行 `TextInput`（R5）、富文本 run（R16）、滚动/IME/撤销、1MB 文档。
- **U7 空当接龙 FreeCell**：拖拽（CapturePointer/4DIP/多指针）、布局/z 顺序、发牌与移动动画、撤销/规则。
- **U8 `ui_regedit`**：**真实注册表**（禁 mock）、TreeView/Table/SplitView/ScrollBar/Dialog 实战、
  与 `reg.exe query /s` 对拍 0 差异、万级展开性能。
- **U9 主题与裁剪回归（R19/R27）**：切换 <100ms、无半帧混色、20 次切换 × 3 滚动位置 `outOfViewportPixels=0`。
- **规矩**：任何控件/框架能力改动后，**9 个目标全部重跑**；每个目标必须有数值/截图/录屏证据；
  状态列（✅/🟡/⬜）在 `docs/ULTIMATE_ACCEPTANCE.md` 维护，不许口头宣称"完成"。
- **通过顺序**：U1/U3/U4 已过 → 收 U2/U9 → 补 U5 → 做 U6/U7 → 最后 U8（用 regedit 把
  TreeView/Table/SplitView/ScrollBar/Dialog 一次考穿）。
"""

if '## R30 —' not in t:
    t = t.rstrip('\n') + '\n' + r30
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R30 added')