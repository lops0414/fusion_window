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

r36 = """
## R36 — 迁移必须**功能一个不落**：标题栏/菜单栏的每一条交互都要对拍

- R33 管"像素一致"，**R36 管"交互一致"**。两者都过才算迁移完成。
  只有"长得一样"但点不动、拖不动、hover 没反应、弹层点不到 —— 视为失败。
- 标题栏/菜单栏的**功能清单**（逐条对拍，缺一条算失败）：
  1. **可点击**：菜单项左键点击触发命令（点击后状态栏/视图有可观察变化）；
  2. **可拖动**：按住标题空白拖动整窗（真实鼠标事件，测完把窗口位置复原，R26 例外注记）；
  3. **双击最大化 / 再双击还原**；
  4. **边缘 resize**（四边 + 四角，命中 `HTLEFT/HTTOP/…`）；
  5. **hover**：标题带与菜单项都要有 hover 态（视觉可分辨）；
  6. **动画**：hover/展开/收起要有过渡（不是瞬间出现/消失），动画必须走 `RegisterAnimationSlot` + 帧驱动；
  7. **展开/收起**：点击展开、点同项收起、悬停切到别项、点击外部收起、`Esc` 收起；
  8. **键盘**：`Alt` 聚焦菜单、`Alt+字母` 加速键、`←→` 切顶级、`↑↓` 选条目、`Enter` 触发；
  9. **弹层在最顶**：菜单弹层必须压在**诊断浮层之上**，不许被诊断面板/其它 lane 挡住；
  10. **弹层内条目可 hover + 点击**，且禁用项可见但不可点。
- 命中测试的硬要求：标题带里**属于我们控件的区域必须 `HTCLIENT`**（走场景命中），
  只有**空白区**才返回 `HTCAPTION`；给出的 `captionContentRect` 必须是**根据控件实际 bounds 动态算的**，
  不许写死一个矩形（写死就会"标题盖住菜单，hover 进不去"）。
- 弹层层级：菜单属于**最高层**（`Popup`/最高 `floatingLane`），必须在诊断浮层之上；
  弹层打开时获取指针捕获，点击外部关闭（`CapturePointerOutsidePopup`），`Esc` 关闭。
- 验收方式（不许用"看起来能点"）：写交互探针脚本，用**真实鼠标/键盘事件**按控件几何定位，
  逐条断言：点击触发命令（状态行文本变化）、拖动后窗口 rect 位移、双击后 `IsZoomed` 翻转、
  hover 后该区域像素与静止态不同（取两点比色）、弹层 bbox 的 z 高于诊断浮层（截图分层验证）。
  每条给证据文件路径。
"""

if '## R36 —' not in t:
    t = t.rstrip('\n') + '\n' + r36
    write(p, t, bom, crlf)
    print('R36 added')