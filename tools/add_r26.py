p = r'D:\contribute\fusion_window\AGENTS.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')

r26 = """
## R26 — 动画数量**不得有固定上限**（槽池必须可增长；禁止 8/64/250/256 这类硬上限）

- **问题**：`AnimationRuntime` 曾用"256 槽 + 32 持久/224 短动画 + 队列 16 + 活跃 250"的固定池，
  超出即 `Rejected`；TreeView 又用 8 槽固定池，导致"前 8 行有动画、后面瞬变"。**这些都是错的**。
- **要求**：
  1. **槽池可增长**：初始容量 64，按 1.5× 增长（或 chunk 链表），用 free-list 复用；
     每个动画独立 `IUIAnimationVariable` + storyboard；**任意 N 个动画都必须能同时存在**，只受内存限制；
  2. **队列可增长**：入队不得因固定容量返回 `Rejected`；用 chunked ring / MPSC growable，
     满时扩容而不是丢弃（扩容失败才报 `OutOfMemory`，不静默）；
  3. **持久/短动画分区可保留，但两区都可增长**，分区只影响淘汰优先级，不是数量上限；
  4. **软预算**：可配置 `softLimit`（默认 4096 活跃）——超过时允许**合并/降频**（例如同属性轨道融合、
     30Hz 步进），但必须计数 `softLimited` 并打日志；**不得** `Rejected` 或静默停掉；
  5. **禁止**：任何"固定槽数 + 超限拒绝/静默丢弃"的实现；禁止把"8 行动画"写进 TreeView/虚拟列表
     （行高动画应由 **行高进度**驱动，不需要每行一个槽）；
  6. **内存**：Track 用紧凑结构 + 复用；1 万动画的内存增量必须线性可测，不许每帧分配。
- **验收（真实窗口）**：
  a) 同时启动 **5000** 个 opacity 动画（5000 个控件）：全部有中间值、无 `Rejected`、`over=0`、
     关窗 <2s；内存增量线性且无泄漏；
  b) 1 万个动画创建/取消混合 100 轮：`residual=0`、无崩溃；
  c) 队列压满：1 万次 `animate()` 在同一帧入队 → 全部生效（队列扩容），无丢失；
  d) TreeView 1000 节点随机展开 20 个：**每个**都有动画中间值（不许 8 槽截断）；
  e) 软预算触发：`softLimited>0` 且动画仍在推进（降频而非停止）。
- **记录**：`artifacts/selftest/animation_capacity.txt`：
  `anim capacity active=5000 rejected=0 softLimited=.. peakTrackBytes=.. over=0 pass=1`。
"""

if '## R26 —' not in t:
    t = t.rstrip('\n') + '\n' + r26
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R26 added')

# 修正 R25 中"槽池 ≥ visible"的提法 -> 任意数量/行高进度驱动
t2 = open(p, 'r', encoding='utf-8').read()
old = "  或动画槽池 ≥ 可见行数（`pool ≥ visible + overscan`），池不足时必须降级为\"整段高度插值\"而不是直接跳变；"
if old in t2:
    t2 = t2.replace(old, "  或动画槽池**可增长**（R26：不得固定 8/64 槽），行数超过初始容量时按需扩容，"
                          "绝不允许\"前 N 行有动画、后面瞬变\"；")
    open(p, 'w', encoding='utf-8', newline='\n').write(t2)
    print('R25 wording updated')