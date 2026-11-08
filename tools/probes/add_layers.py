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

# 1) AGENTS.md: R31
p = os.path.join(root, 'AGENTS.md')
t, bom, crlf = read(p)
r31 = """
## R31 — Layer 模型：有 swapchain 才叫 Layer，控件可放到任意 Layer

- **定义**：一个 `Layer` = 一个 swapchain + 一个 DComp visual。**窗口自身就是 Layer 0**
  （它的 swapchain 就是主层）。任何 `CanvasMode::Swapchain` 的 Canvas **也是一个 Layer**。
- **必须能承载控件**：Layer 上可以直接 `Add<控件>`，控件坐标是该层的**层内坐标**；
  不接受"Canvas 走 swapchain 后控件放不上去"——那等于把分层能力和控件体系割裂。
- **合成顺序**由 DComp visual 树决定（`layer.z` / `MoveAbove/MoveBelow`）；不用的层跳过绘制与 Present。
- **命中测试**仍走场景树，跨层按 z 从上到下派发，第一层消费（`return true`）即止；拖拽可跨层。
- **预算**：R15 的 3ms 是**所有可见层之和**，`sum(layer.drawMs) + 同步开销 ≤ 3ms`，
  每层单独记账并打印 `layer: id= mode= draw= present=`；同步点只等本帧已提交的层（超时 1ms，R23）。
- **迁移**：`Composited ⇄ Swapchain` 切换时，该 Canvas 及其子控件整体迁移到新层/迁回父层，
  保留最后一帧，不许闪白；`widget.layer` 运行期可改（帧边界生效）。
- **销毁顺序**（违反会崩）：`visible=false` → detach visual → 释放 swapchain/D2D target →
  处理层内控件 → 最后拆 Layer 0。日志必须能看到 `layer detach` → `swapchain release`。
- 依据与验收：`docs/LAYERS.md`（含 API 形状、5 项验收：控件能落在 Swapchain 层并被点击、
  主层静止时该层仍动、`sum(layer.drawMs)` 记账、跨层拖拽、关窗 <2s）。
"""
if '## R31 —' not in t:
    t = t.rstrip('\n') + '\n' + r31
    write(p, t, bom, crlf)
    print('R31 added')

# 2) docs/CANVAS.md: 指向 LAYERS.md
p2 = os.path.join(root, 'docs', 'CANVAS.md')
t2, bom2, crlf2 = read(p2)
old = '| `CanvasMode::Swapchain` | **自己的 DXGI flip swapchain + DComp visual**，作为窗口 visual 的子节点 | 独立帧节奏、独立分辨率、与主场景解耦（主场景重绘不影响它）；可做视频/仪表盘/波形 | 需要与主帧同步点、自己的 Present、DPI/尺寸变更要重建、被裁剪只能靠 DComp 裁剪 |'
new = '| `CanvasMode::Swapchain` | **自己的 DXGI flip swapchain + DComp visual = 一个 Layer**（见 `docs/LAYERS.md`），作为窗口 visual 的子节点 | 独立帧节奏、独立分辨率、与主场景解耦；**该层上可以继续 `Add<控件>`**（HUD/小地图/按钮） | 需要与主帧同步点、自己的 Present、DPI/尺寸变更要重建、被裁剪只能靠 DComp 裁剪 |'
if old in t2:
    t2 = t2.replace(old, new)
if 'docs/LAYERS.md' not in t2:
    t2 = t2.rstrip('\n') + '\n\n> 分层模型（窗口=Layer 0、Canvas=Layer、控件可放到任意 Layer）见 `docs/LAYERS.md`（R31）。\n'
write(p2, t2, bom2, crlf2)
print('CANVAS.md updated')

# 3) docs/README.md 索引 LAYERS
p3 = os.path.join(root, 'docs', 'README.md')
t3, bom3, crlf3 = read(p3)
if 'LAYERS.md' not in t3:
    lines = t3.split('\n')
    idx = next(i for i, l in enumerate(lines) if l.startswith('| [CANVAS.md]'))
    lines.insert(idx + 1, '| [LAYERS.md](LAYERS.md) | Layer 模型：窗口=Layer 0、Swapchain Canvas=Layer、控件可放到任意 Layer、跨层命中/拖拽/预算/销毁顺序 |')
    t3 = '\n'.join(lines)
    write(p3, t3, bom3, crlf3)
    print('README indexed LAYERS')