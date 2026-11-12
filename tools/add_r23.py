p = r'D:\contribute\fusion_window\AGENTS.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
t = t.replace('\r\n', '\n')

r23 = """
## R23 — **所有控件必须有过渡与动画**（状态变化禁止瞬变）

- **适用范围**：所有新增控件（P0/P1/P2）与原有控件补齐；动效 token / 逐控件矩阵见 `docs/MOTION.md`（唯一规范）。
- **动效 token**：`motionHover 100ms EaseOut`、`motionPress 70ms`、`motionFocus 90ms`、`motionFast 120ms`、
  `motionBase 160ms`、`motionPopover 160ms`、`motionExit 120ms`、`motionPage 220ms`、`motionShimmer 1200ms`；
  一律走 `AnimateSlot`/`transition`/`ui::animate`（UIAnimation 后端），**禁止 `std::this_thread` 或每帧手写插值**。
- **硬件要求（逐控件矩阵见文档）**：hover/press/focus/选中/展开/弹层/错误/加载/删除态**都必须有过渡**；
  唯一允许瞬时的是 `reduced-motion` 开启时（直接跳终值）。
- **中断与反向**：动画中途状态反转必须从**当前进度**反向（`AnimateSlot` 语义），不许跳回起点。
- **布局 vs 视觉**：hover/press/focus 只改视觉、不动布局；展开/收起是布局动画，必须走 R21 的行区间/高度模型。
- **命中同步**：几何动画命中同帧跟随（R15）；纯颜色动画不得重建命中索引。
- **性能**：单控件动画 ≤0.05ms/帧；同屏 100 个动画控件 `over=0`（R1）。
- **可观测**：每个新增控件必须给 `artifacts/selftest/motion_<control>.txt`：
  `motion=<control> property=opacity from=0 to=1 samples=5 span=98ms reduced=0 pass=1`。
- **验收（每控件）**：≥3 个中间值、时长 token ±20%、终值精确；hover 中途移出从当前值回落；`reduced-motion` 无中间帧；
  几何动画 50% 时点新位置命中；100 个同屏动画 `over=0`；双配置 exit=0、关窗 <2s。
- **顺序**：先 `ui::MotionTokens` + `App.reducedMotion`；新控件实现时同步接入；原 22 个控件逐项补齐并出 trace；
  `ui_gallery` 增 "Motion" 页。
"""

if '## R23 —' not in t:
    t = t.rstrip('\n') + '\n' + r23
    out = (b'\xef\xbb\xbf' if bom else b'') + (t.replace('\n', '\r\n') if crlf else t).encode('utf-8')
    open(p, 'wb').write(out)
    print('R23 added, bytes =', len(out))