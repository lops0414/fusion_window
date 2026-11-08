p = r'D:\contribute\fusion_window\docs\THREADING.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

section = """
## 8. 终审必查项（用户点名的"重中之重"）

任何 API 方案到我这里终审，下面两条是**一票否决项**，没有"看起来还行"的余地。

### 8.1 `std::atomic<std::shared_ptr<const T>>` 的引用计数开销会不会顶穿 3ms

这是把 `std::wstring` 这类非平凡属性做成"无锁快照"的代价所在，必须给数字，不许给感觉：

- **写侧**：一次 `exchange` 要动两个原子（指针 + 控制块引用计数），MSVC 的实现里
  还可能有控制块自旋。要实测：单线程连续写属性的 p50 / p99（ns），
  以及 4 线程争抢同一属性时的 p99 与重试次数。
- **读侧**：渲染线程每帧读属性的次数是固定的（控件数 × 每控件读取次数），
  要给出"每帧读侧总成本"的估算与实测。判据：
  **读侧每帧总成本 ≤ 0.1ms**，且 `peakMs` 相对基线（1.32~1.80ms）涨幅 ≤ 0.15ms。
- 不达标的备选（按优先级）：
  1. 属性值改成**可拷贝 POD + 双缓冲索引**（`std::atomic<uint32_t> index_`，
     写方写另一槽再翻转索引；读方一次原子 load 拿索引），彻底避开引用计数；
  2. 每帧一次"属性快照"（帧首把脏属性聚合拷进渲染快照），写方只置脏；
  3. 只有真正需要跨线程传递的大对象才用原子 `shared_ptr`，小对象一律走 1。
- **禁止**的"优化"：为了省引用计数就用裸指针 + `delete`（UAF）；
  或者退回 mutex（违反 R27 属性路径无锁）。

### 8.2 `Add`/`Remove` 投递到帧边界会不会把 17 页画廊自检弄红

现有 gallery 是**静态构建**（`AddPage(id, component, height, focusable)` 一次性搭好 17 页），
自检会做：17 页切页 × 真实滚轮 × 前台门禁 × caret 校验 × 绘制预算。
把结构变更改成"入队 + 帧首合并"后，必须逐条确认没有被打破：

- 首帧：入队后**第一帧**就要能画出内容（不许出现"第一帧空白/少一个控件"），
  且首帧耗时仍单独记账（`FirstFrameCpuMs`），不计入预算但也不许拿它抵消超预算帧。
- 焦点链：新增控件若声明 `focusable`，Tab 顺序、`focusFails=0`、`imeFocus=true` 必须不变。
- 静态段缓存：结构变更应只让**受影响段**重录，不许整页重录。
  如果自检日志的 `ids` 里出现大量 `#3`（压根没缓存）/`#4`（尺寸变了），就是没做好。
- 切页：`page=N ... ok=true` 全绿；`peakMs` 不超过基线（Release ≤ 1.93ms / Debug ≤ 2.58ms）；
  `over=0`、`failures=0`。
- 撤销/删除控件：延迟销毁必须保证"回调批次结束前不析构"，且析构发生在**没有持锁**的地方；
  否则又会踩到 R23 那条"渲染线程不许等"。
- 多线程压测：一个线程疯狂 `Add/Remove`、另一个线程读布局快照、渲染线程照常出帧，
  固定轮次不触发 `aver::verify`，`over=0`。
"""

if '8. 终审必查项' not in t:
    t = t.rstrip('\n') + '\n' + section
    out = t.replace('\n', '\r\n') if crlf else t
    open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
    print('review gate added')
else:
    print('already present')