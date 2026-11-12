p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

# 删掉旧的 R30（从 "## R30 —" 到文件末尾），追加正确版本
idx = t.find('## R30 —')
if idx != -1:
    t = t[:idx].rstrip('\n') + '\n'

r30 = """
## R30 — 终极验收目标**只有三个**：Markdown 编辑器、空当接龙、注册表编辑器

- 终极目标 = 三个产品级程序（`docs/ULTIMATE_ACCEPTANCE.md` 是唯一清单）：
  1. **U1 Markdown 编辑器**：`TextInput` 多行（R5）、富文本 run（R16）、`SplitView`（R22）、
     `ScrollArea`+`ScrollBar`（R24）、IME/TSF、撤销/查找、1MB 文档虚拟化（R21）、主题（R19）；
     硬指标：输入 p50≤8ms/max≤30ms、1MB 滚动 `over=0`、`caretVis=1`、exe 关窗 <2s。
  2. **U2 空当接龙 FreeCell**：拖拽（CapturePointer/4DIP/多指针/取消，第 8 步）、布局/z 顺序、
     发牌/移动/翻牌/胜利动画（R23）、撤销 ≥100 步、规则与 Windows FreeCell 逐张对拍；
     硬指标：发牌 52 张 `p99≤18/drop=0/over=0`、无效移动回弹 ≤200ms、拖拽 delta 误差 ≤1px。
  3. **U3 注册表编辑器 regedit**：**真实注册表**（Win32 API，禁 mock）、TreeView/Table/SplitView/
     ScrollBar/Dialog 实战、与 `reg.exe query /s` 对拍 **0 差异**、万级展开 `over=0`、
     沙箱闭环真实落盘、导入导出 roundtrip。
- **其余程序（demo/gallery/canvas/target range/lifecycle/step8/font/theme/hitindex 等）是回归/特性测试，
  不是终极目标**；但任何控件/框架改动后，三个终极目标必须重跑。
- **验收要求**：每个终极目标逐条对照"验证控件 / UI 特性 / 硬指标"，缺一项即不通过；
  证据落 `artifacts/selftest/` 文本 + `artifacts/<目标>/` 截图/录屏（gitignore）。
- **通过顺序**：U1 → U2 → U3（U3 依赖控件全部收口，是控件的"终极考试"）。
"""

t = t.rstrip('\n') + '\n' + r30
open(p, 'w', encoding='utf-8', newline='\n').write(t)
print('R30 replaced: 3 targets only')