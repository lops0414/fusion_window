import os


def read(p):
    raw = open(p, 'rb').read()
    bom = raw.startswith(b'\xef\xbb\xbf')
    t = (raw[3:] if bom else raw).decode('utf-8')
    crlf = '\r\n' in t
    return (t.replace('\r\n', '\n') if crlf else t), bom, crlf


def write(p, t, bom, crlf):
    out = t.replace('\n', '\r\n') if crlf else t
    open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))


p = r'D:\contribute\fusion_window\AGENTS.md'
t, bom, crlf = read(p)

r38 = """
## R38 — 子菜单必须**右侧折叠展开**弹出，hover 必须有**平滑动画**（不许瞬变）

### 38.1 子菜单（有 children 的条目）

- 有子项的父条目必须在**右侧显示箭头指示**（v1 是 `▶`/`›`，位置：条目右内边距内，垂直居中）；
- **子菜单必须是右侧独立的弹出层（flyout），不许把子项缩进展开在父弹层里**（v1 截图就是右侧独立浮层）；
- 展开时机：**鼠标悬停即展开**（与 v1 一致），键盘 `→` 也展开；父条目点击**不触发命令**，只保持/切换展开；
- 锚点与翻转：flyout 左上角贴父条目右侧、垂直对齐父条目顶部；若右侧空间不足则**翻转到左侧**；
  若底部溢出则向上平移，保证完整可见；
- 层级：flyout 与父弹层同一最高层（Popup lane），**在诊断浮层之上**（R37.2）；
  支持任意深度链式展开，`Esc` **逐级关闭**（先关最深层），点击外部关闭全部；
- 命中：flyout 内条目可 hover / 点击；父条目 hover 高亮保持；移到兄弟条目时旧 flyout 关闭、新 flyout 打开。

### 38.2 hover / 展开 / 收起的动画（不许生硬瞬变）

- 所有菜单相关视觉变化都必须走 `RegisterAnimationSlot` + 帧驱动，**禁止直接改 alpha/位置后立即生效**：
  1. **条目 hover 高亮**：淡入/淡出（建议 90–120ms，`ease-out`），移出时反向淡出，**不许**瞬间跳变；
  2. **弹层出现/消失**：透明度 + 极小的位移（建议 140–180ms），关闭时反向淡出；
  3. **子菜单 flyout**：与父弹层同节奏淡入，切换时旧 flyout 淡出、新 flyout 淡入（可重叠）；
  4. **标题淡出/菜单出现**（R35 的 band 行为）：同样走动画，不许瞬时切换。
- 反向操作必须平滑：快速移入移出时动画**从当前进度反向**，不许重置到 0 再开始（会看到闪一下）。
- 动画期间**不得**改变布局（只改 alpha / 偏移），且**不得**触发静态段重录（`ids` 里不应出现 `#1/#2` 成片）。

### 38.3 验收（全部要证据）

1. 子菜单截图：父条目右侧有箭头；hover 后**右侧独立 flyout** 出现（不是缩进）；
2. 右键边缘场景：右侧空间不足时 flyout **翻转到左侧**（截图）；
3. 动画：hover 进入/移出的 **t=0 与 t=+80ms** 两帧截图 + 像素差（证明是渐变不是瞬变）；
   弹层出现/消失同样两帧；
4. 链式深度 ≥2 层时 `Esc` **逐级关闭**（三张截图：两级展开 → Esc → 一级 → Esc → 全关）；
5. `peakMs` 与 `over=0`：动画帧不得超预算（R15）。
"""

if '## R38 —' not in t:
    t = t.rstrip('\n') + '\n' + r38
    write(p, t, bom, crlf)
    print('R38 added')