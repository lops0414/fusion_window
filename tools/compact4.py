import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')

def repl(text, start, end, new):
    i = text.find(start); j = text.find(end, i + len(start))
    assert i != -1 and j != -1, (start, i, j)
    return text[:i] + new + text[j:]

r22 = """## R22 — 视图分割与可拖拽间隔（SplitView）

- `ui::SplitView(orientation, {PaneSpec...})`；`PaneSpec{id,size,minSize=120,maxSize,weight,collapsible}`；
  `Property<float> ratio`；`ResetToDefaults()/AdjustBy(pane,delta)`；可嵌套。
- 尺寸：固定 `size` → `minSize` → 弹性 `weight`；每栏 ≥ `minSize`；**内容 SizeHint 优先**。
- 分隔条：视觉 1px `border`，命中 8DIP；hover 2px + `ring`（90–120ms）；光标 `SizeWE/SizeNS`。
- 拖拽（R34）：`CapturePointer` + **grabOffset 绝对跟随**（误差 ≤1px），一帧一次 Arrange；
  双击复位（150–250ms）、键盘 8DIP/Shift×4/Ctrl+Home。
- 拖动帧 `layout≤0.8ms`；嵌套 3 层同样；栏内 `scrollY` 不因比例重置；条动画不重录内容。
- 验收：50%→30% `ratio=0.30±0.005`；min 夹紧；双击动画中间值 ≥3；键盘；嵌套独立；8DIP 命中；
  5s `p99≤20ms/over=0`；`split_accept.txt`；双配置 exit=0、关窗 <2s。细节见 `docs/SPLIT_VIEW.md`。

"""

r26 = """## R26 — 动画数量不设固定上限（槽池/队列必须可增长）

- `AnimationRuntime` 旧"256 槽 + 32 持久 + 队列 16 + 活跃 250"与 TreeView 8 槽**全部作废**。
- 槽池初始 64、1.5× 增长（或 chunk 链表）+ free-list；每个动画独立 `IUIAnimationVariable`+storyboard；
  任意 N 个可同时存在，只受内存限制。
- 入队不得因容量 `Rejected`：chunked ring/MPSC 满则扩容；扩容失败才报 `OutOfMemory`（不静默）。
- 持久/短分区可保留但都可增长；`softLimit`（默认 4096）超限允许**合并/降频**（同属性轨道融合、30Hz），
  必须 `softLimited` 计数与日志，不得 `Rejected`/静默停。
- 禁止固定槽数、禁止"8 行动画"；行高动画由**行高进度**驱动，不需要每行一槽。Track 紧凑+复用，1 万动画线性。
- 验收：5000 opacity 并发全部有中间值/`rejected=0/over=0`/关窗 <2s；1 万创建取消 100 轮 `residual=0`；
  1 万同帧入队全生效；TreeView 1000 节点随机展开 20 个每个 ≥3 中间值；软预算触发仍推进。
  记录 `animation_capacity.txt`：`active=5000 rejected=0 softLimited=.. peakTrackBytes=.. over=0 pass=1`。

"""

r41 = """## R41 — 滚动条外观必须**对齐原 gallery 截图**（禁止深色粗条）

- **事故**：统一后的条画成深色、粗、几乎占满预留带；原 gallery 是**细、浅灰、圆角 full、track 不可见**。
- **基准**：`artifacts/gallery/*.png` 里的滚动条为唯一外观基准，必须量出来而不是凭印象：
  量 thumb 宽（DIP，±1px）、thumb 中心 3 点与 hover 3 点取色、确认 track 是否可见（应≈不可见）、圆角 full、无描边。
- **要求**：
  1. 数值写成具名常量（`kThumbWidthDip/kThumbColor/kThumbHoverColor/kTrackColor/kThumbRadius`）并记入
     `docs/SCROLLBAR.md`；light/dark 两套分别对齐 gallery 对应主题；
  2. **禁止**深色（`#3F3F46`/`#27272A`）作常态 thumb；thumb 宽不得 ≥预留带 80%；thumb 居中两侧留空；
  3. hover 只变亮/变深，不改宽、不出现 track 底；
  4. 像素对拍：控件条 vs gallery 条 `color_delta≤2/255`、`width_delta≤1px`、radius 一致、`diff_px=0`；
  5. gallery 若已换新实现，先恢复 gallery 原外观（从历史提交取参数），再让控件对齐它。
- 验收：`scrollbar_visual.txt`：`thumbWidth=..px color=#RRGGBB hover=#RRGGBB track=a0 radius=full galleryDiff=0 pass=1`
  + light/dark 裁剪对比图；深色粗条形态必须消失。

"""

t = repl(t, '## R22 —', '## R23 —', r22)
t = repl(t, '## R26 —', '## R27 —', r26)
t = repl(t, '## R41 —', '## R41 END —', r41) if '## R41 END —' in t else (t[:t.find('## R41 —')] + r41)
p.write_text(t, encoding='utf-8', newline='\n')
print('bytes =', p.stat().st_size)
print('tail ok =', t.rstrip().endswith('深色粗条形态必须消失。'))