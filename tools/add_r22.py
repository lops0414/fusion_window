p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

r22 = """
## R22 — 视图分割与可拖拽间隔（SplitView）是必备布局能力

- **API**：`ui::SplitView(orientation, {PaneSpec...})`；`PaneSpec{ id, size, minSize, maxSize, weight, collapsible }`；
  `Property<float> ratio`（第一栏占比，拖拽写它）；`ResetToDefaults()`、`AdjustBy(pane, delta)`、
  可选 `SaveState/RestoreState`；可嵌套。
- **尺寸**：固定 `size` → `minSize` → 弹性 `weight` 分配剩余；每栏 ≥ `minSize`；
  **内容尺寸优先**（R16 SizeHint > minSize 时自动抬高下限）。
- **分隔条**：视觉 1px `border` 线，**命中区 8 DIP**（`LocalPoint`/R15）；hover 线 2px + `ring` 色，
  90–120ms 过渡；光标 `IDC_SIZEWE`/`IDC_SIZENS`。
- **拖拽**：按下 `CapturePointer`，拖动实时写 `ratio`（**一帧一次 Arrange**，不许每像素重排），
  越界即停；双击恢复默认（或折叠/展开 150–250ms 动画）；键盘 ←→/↑↓ 调 8DIP、Shift ×4、Ctrl+Home 重置。
- **约束**：拖动帧 `layout ≤0.8ms`（Release）；嵌套 3 层同样满足；栏内滚动容器 `scrollY` 不因比例变化重置；
  分隔条动画不触发栏内容重录。
- **验收**（真实窗口）：
  1. 50%→30% 拖拽，释放后 `ratio=0.30±0.005`，宽度 ±1px；
  2. 拖到 0 停在 `minSize`，另一栏不被挤没；
  3. 双击回 50% 且动画中间值 ≥3、150–250ms；
  4. 键盘 +8/+32DIP、Ctrl+Home 复位；
  5. 嵌套 3 层互不影响；
  6. 分隔条 8DIP 命中区（线外 4px 可拖），内容区不误触；
  7. 拖动 5s：`p99≤20ms / drop<1% / over=0`；
  8. 栏内长文本（SizeHint 200px）时下限自动抬到 200；
  9. `artifacts/selftest/split_accept.txt` 一行记录，双配置 exit=0、关窗 <2s。
- 设计细节见 `docs/SPLIT_VIEW.md`；shadcn 对应组件为 `Resizable`（见 `docs/SHADCN_COVERAGE.md` P1）。
"""

if '## R22 —' not in t:
    t = t.rstrip('\n') + '\n' + r22
    out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
    open(p, 'wb').write(out)
    print('R22 added, bytes =', len(out))