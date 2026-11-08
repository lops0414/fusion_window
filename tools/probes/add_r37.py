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

r37 = """
## R37 — 标题+菜单整条带必须**整行可拖动**，点击菜单项仍要展开；弹层必须压过诊断浮层

### 37.1 拖动行为（不可妥协，必须与 v1 完全一致）

- v1 的行为是：**在整条"标题+菜单"带内按下并移动，任何位置都能拖动窗口**（含菜单项文字上），
  而**原地点击菜单项则展开菜单**。迁移后不许退化成"只有空白区能拖"。
- 实现（唯一路径）：
  1. `WM_NCHITTEST`：整条 band（标题+菜单所在行）一律返回 **`HTCAPTION`**（不要为了菜单点击返回 `HTCLIENT`）；
  2. `WM_NCLBUTTONDOWN`（`HTCAPTION` 分支）：记录按下点、按下的菜单项索引、窗口起始 rect，
     然后交 `DefWindowProc` 走系统移动循环；
  3. `WM_EXITSIZEMOVE`：若窗口 rect **未变化**（位移 < 3 DIP），且按下点落在某个菜单项上 →
     **打开该菜单**（等价于一次点击）；
  4. `WM_MOVING`/`WM_SIZE`：移动过就**不**打开菜单（拖动优先）；
  5. 右键 / `Alt` / 键盘路径不受影响，仍走各自的菜单打开逻辑。
- 验收：真实鼠标
  a) 在菜单项文字上按下并拖动 60px → 窗口位移、**菜单不展开**；
  b) 在菜单项文字上原地按下抬起 → 菜单展开；
  c) 在标题文字/空白处拖动 → 窗口位移；
  d) 双击 → 最大化/还原。
  每条给窗口 rect 前后值与截图（R36 的探针脚本扩展）。

### 37.2 弹层必须**压过诊断浮层**（渲染顺序，不是只改 z 值）

- 事故：菜单弹层 `z=2000`、诊断浮层 `z=1000`，但**实际绘制顺序**仍是诊断后画，
  于是弹层被诊断条压住（截图可见"关于 D2D 引擎"被 `Dirty redraws …` 盖住）。
- 硬要求：宿主必须**按 z 排序绘制**，且 **Popup lane 最后画**；
  诊断浮层属于普通 overlay lane（z 固定 1000），**不许**在 popup 之后绘制。
  验收：`grep` 证明宿主绘制循环按 z 排序；截图证明同一帧里弹层文字完整可见、诊断条在弹层之下。
- 弹层还要：不被任何 lane 的裁剪矩形截断（弹层内容若超出宿主可视区，需要自己的裁剪域），
  打开时 `CapturePointer`、点外部关闭、`Esc` 关闭。
"""

if '## R37 —' not in t:
    t = t.rstrip('\n') + '\n' + r37
    write(p, t, bom, crlf)
    print('R37 added')