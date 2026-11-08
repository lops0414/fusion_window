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

r46 = """
## R46 — 标题/菜单带：**整宽可拖**、**单次 toggle**、**背景与文字同 alpha**、**标题图标必须恢复**、**原有动画演示不得丢**

用户实测判定迁移后的 demo 不合格，逐条立规：

1. **整条标题/菜单带全宽可拖动**（不是只有菜单项那一段）：
   `WM_NCHITTEST` 的"可拖动 band"必须是**窗口客户区顶部的整行**——
   从 x=0 到 **三键左边界**（`CaptionButtonBounds().left`），包含**左侧原生面板上方那段**、
   标题文字、菜单项之间与两侧空白。给的 `captionContentRect` 只用于"菜单点击命中"，
   **不得**再被当作"可拖动区域"。R37.1 的"任意位置拖动"按整宽实现。
2. **菜单点击必须单次 toggle、立即生效**：一次点击只允许"开一次"或"关一次"，
   不允许出现"开了又被第二条路径再开/先关再开"的双次弹层；状态切换必须在**同一次消息处理内**
   完成（不许等动画），动画只是视觉过渡。
3. **弹层背景与世界文字必须同一 alpha**：`RenderPopup`/`RenderFlyout` 里背景、描边、文字、
   快捷键、分隔线、hover 高亮必须**乘同一个 slot 值**（`popupAlpha`/`flyoutAlpha`），
   不许出现"文字先出现、背景后出现"的脱节；位移偏移也只作用一次。
4. **标题/程序图标不得因菜单交互消失**：菜单展开时标题可淡出，但**图标必须常驻**；
   菜单收起后标题与图标必须**立即恢复到原透明度**（同一帧内），不允许残留淡出态。
5. **原有动画演示不得丢**：v1 里会动的至少包括 ① 左栏"UIAnimation 硬件加速"进度条
   （`hooks.onFrame` 驱动 `progress.value`）、② 标题/菜单淡入淡出、③ 卡片 hover 过渡。
   迁移后每一条都必须仍然在动；**"变静态"算回归**，用 R45 的数值 trace 或两点像素差证明在动。
- 验收：真实鼠标 + 真实键盘，四条缺陷各给"修复前后"对比与断言：
  a) 在红圈位置（左侧面板上方 band）按下拖 60px → 窗口位移；
  b) 点一次菜单 → 只出现一次弹层；再点一次 → 关闭（不许闪现两次）；
  c) 展开过程中抓两帧：背景与文字亮度同步变化（同一 alpha）；
  d) 展开→收起后标题与图标像素与初始态 diff 为 0；
  e) 进度条在 2 秒内出现至少两个不同值（trace 或像素差）。
"""

if '## R46 —' not in t:
    t = t.rstrip('\n') + '\n' + r46
    write(p, t, bom, crlf)
    print('R46 added')