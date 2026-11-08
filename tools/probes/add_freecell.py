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


root = r'D:\contribute\fusion_window'

# 1) EVENTS.md 增加拖拽一节（Web 对齐：pointer capture + dragstart/drag/dragend）
p = os.path.join(root, 'docs', 'EVENTS.md')
t, bom, crlf = read(p)
anchor = '### 滚轮'
assert t.count(anchor) == 1
drag = """### 拖拽（本次新增，FreeCell 需要）

Web 上"拖动元素"有两套：HTML5 DnD（`dragstart/drag/dragend` + `DataTransfer`）与
Pointer Events + `setPointerCapture`。我们采用**后者**（更适合游戏/画布），
并把两个阶段性的语义暴露出来：

| Web | 这里 | 参数 | 说明 |
| --- | --- | --- | --- |
| `pointerdown` + `setPointerCapture` | `widget.CapturePointer()` / `ReleasePointer()` | — | 动作（方法，允许括号）；捕获后所有 move/up 都发给该控件 |
| （阈值后开始拖） | `OnDragStart` | `DragEvent` → `bool` | 按下后位移超过 4 DIP 才触发（可配置 `dragThreshold`），返回 `false` 取消本次拖拽 |
| `drag` | `OnDrag` | `DragEvent` → `bool` | 拖拽中每个 move 一次，`delta` 为相对上一次的增量 |
| `dragend` | `OnDragEnd` | `DragEvent` | `cancelled=true` 表示被 `Esc`/捕获丢失/控件销毁终止 |
| `dragover`/`drop` | `OnDropTarget`（可选扩展） | `DragEvent` | 第一阶段只做"自己拖自己"，跨控件投放留到第二阶段 |

`DragEvent` 字段（与 PointerEvent 对齐）：`clientX/clientY`、`offsetX/offsetY`（相对本控件）、
`startX/startY`（按下点）、`deltaX/deltaY`（相对上一次）、`totalX/totalY`（相对起点）、
`button`、`buttons`、`ctrlKey/shiftKey/altKey/metaKey`、`captureLost`。

规则：

- 捕获期间即使指针移出控件，`OnDrag` 仍发给捕获者（这就是 FreeCell 拖牌能跟手的原因）；
- 捕获是**每指针**的：左键拖拽中右键按下不会打断（`button` 区分）；
- `ReleasePointer()` 或 `OnDragEnd` 后自动释放；控件销毁时自动释放并给一次
  `OnDragEnd{ cancelled=true }`；
- 拖拽不产生隐式重排：`OnDrag` 里改属性/位置只置脏，帧边界统一生效（R27）。

"""
t = t.replace(anchor, anchor + '\n' + drag)
write(p, t, bom, crlf)
print('EVENTS.md: drag section added')

# 2) docs/README.md 索引 FREECELL
p2 = os.path.join(root, 'docs', 'README.md')
t2, bom2, crlf2 = read(p2)
if 'FREECELL_ACCEPTANCE.md' not in t2:
    lines = t2.split('\n')
    idx = next(i for i, l in enumerate(lines) if l.startswith('| [MARKDOWN_ACCEPTANCE.md]'))
    lines.insert(idx + 1, '| [FREECELL_ACCEPTANCE.md](FREECELL_ACCEPTANCE.md) | **终极验收 2**：用本库拼空当接龙（需要拖拽事件 + 自由布局/Overlay） |')
    t2 = '\n'.join(lines)
    write(p2, t2, bom2, crlf2)
    print('README indexed FREECELL')

# 3) API_DESIGN 的步骤表加一条"终极验收 2"
p3 = os.path.join(root, 'docs', 'API_DESIGN.md')
t3, bom3, crlf3 = read(p3)
if 'FREECELL_ACCEPTANCE' not in t3:
    anchor3 = '## 7. 终审判定（决定性结论）'
    assert t3.count(anchor3) == 1
    add = """### 6.2 两个终极验收（都必须用公开 API 拼）

1. **Markdown 渲染编辑器** —— `docs/MARKDOWN_ACCEPTANCE.md`；
2. **空当接龙 (FreeCell)** —— `docs/FREECELL_ACCEPTANCE.md`。

两者都是"库能力不够就改库"的判定项，都要求 `grep detail::` 为空。
FreeCell 额外要求补 **拖拽事件（pointer capture + OnDragStart/OnDrag/OnDragEnd）**
与 **自由布局/Overlay + z-order**（见 `EVENTS.md` §2.5、`FREECELL_ACCEPTANCE.md` §2）。

"""
    t3 = t3.replace(anchor3, add + anchor3)
    write(p3, t3, bom3, crlf3)
    print('API_DESIGN: dual ultimate acceptance')