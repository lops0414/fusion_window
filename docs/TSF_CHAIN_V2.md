# TSF 输入链路 v2（设计草案，经两轮对抗评审并已按 §11 实施）

> 状态：本文件是**设计论证**（含两个评审子代理的对抗结论摘要）；
> 实际落地了什么、踩到哪些坑、证据在哪，看 [TSF_IME.md](TSF_IME.md) §11。
> 结论先行：文档归 store 所有（单写者模型），宿主编辑**不抢文档锁**，只在 TSF 线程、锁外做差量通知；
> `RequestLock` 只授一个会话，排队的锁走消息补授。


> 目标：无论用户在编辑框里怎么折腾（连打、连删、合成中退格、Esc、粘贴、撤销、拖选、切页失焦），
> 输入链路都不崩、不回环死锁，且合成串/候选窗始终正确；同时**不引入多余的文档锁**。

## 0. 现状问题（为什么要重做）

1. 通知出口错了：上一版在**渲染线程**调 `ITextStoreACPSink::OnTextChange`（trace: `tid=7308 tsfTid=2548`），
   ctfmon 只认 TSF 线程，跨线程回调会把输入链路拖死（用户录屏里的"删字符卡死"）。
2. 补救手段错：改成了"每条消息结束补通知"，于是每个消息都过一次 diff + 一次 COM 回调，
   还额外引入"宿主编辑排队 → 再找机会落地"的中间态，卡死概率反而升高（8 次冷启动 4 次停摆）。
3. 锁太多太重：`RequestLock` 尾部还做落地/投递，等于每次 TSF 抢锁都带一次额外工作；
   应用侧又去 `RequestEditSession` 抢文档锁——一次按键牵动多次文档锁，既慢又容易和 TSF 互等。

## 1. 设计原则（自绘框架视角）

- **P1 渲染线程零 COM**：渲染线程只做 `memcpy + 一个原子计数 + 一次 PostMessage`（合并后），
  任何 `sink->*`、任何 TSF 调用一律不在渲染线程发生。帧预算（R15）因此不受输入链路影响。
- **P2 单一写者**：文档文本 `text_` 只在一把短锁 `textMutex_` 内被改；渲染线程是宿主编辑的唯一写者，
  TSF 线程是输入法写入的唯一写者，两者只在临界区内相遇，临界区里**绝不**调用外部代码（sink/COM/回调）。
- **P3 通知一次性、锁外、TSF 线程**：编辑产生的通知按"批"发送——一批最多 3 条
  （Text/Selection/Layout），只在 TSF 线程、且不在任何 store 方法调用栈里发。
- **P4 不主动抢锁**：应用侧**不**调用 `RequestEditSession`，也**不**自己发 `RequestLock`。
  文档锁只由 TSF 授予（IME 读写时），我们只负责按 TSF 的请求授予。
- **P5 锁内零工作**：`RequestLock` 只做"标记持锁 → 回调 sink → 清标记 → 处理排队请求"，
  不 diff、不落地、不投递、不打日志（日志只在开启诊断时打，且不进热路径）。
- **P6 合成是特权状态**：合成会话期间宿主编辑不落地、外部通知不发；合成结束（含取消）后一次性补。

## 2. 与 Chromium 的对照（为什么这样才对）

Chromium 的 `TSFTextStore` 有三条硬规矩，和上面的 P1/P3/P4 一一对应：

1. **文档在别的线程改，TSF 线程只"报告"**：Blink 在渲染/IO 线程改 DOM，改完调
   `TSFTextStore::OnTextChanged()` 记一笔；真正的 `sink_->OnTextChange` 由 TSF 线程在
   `CalculateTextAndSelectionDiffAndNotifyIfNeeded` 里发，**且从不在 store 方法内部发**。
2. **`RequestLock` 只是锁管理**：`current_lock_type_` + `lock_queue_`，已有锁时同步锁请求
   直接 `TS_E_SYNCHRONOUS`，异步锁入队；**绝不递归**调 `OnLockGranted`。
3. **通知有重入闸**：`notifying_`（正在通知）+ `pending_notification_`（延后到下一轮），
   注释里写得很直白：通知会让 TSF 重入 `RequestLock`，没有闸就是无限环。

推论：**"宿主编辑必须放进 TSF 文档锁里做"并不成立**——Chromium 恰恰不这么做。
应用只在需要**读**文档给 IME 用时才申请编辑会话；宿主自己的编辑，走的是
"文档线程直接改 + TSF 线程发差量通知"。这既避免死锁，也把锁的数量压到最少。

## 3. 状态机与数据

```
TextInput（文档 / 渲染线程写）
  text_            std::wstring，textMutex_ 保护
  textVersion_     每次真实变更 +1（含等长替换）
  caret_/anchor_   选区

SimpleTextStore（TSF 线程主导）
  locked_          当前是否在 TSF 文档锁会话里
  lockQueue_       deque<DWORD>：已持锁时到达的异步锁请求
  composing_       OnStartComposition .. OnEndComposition
  endingComposition_  OnEndComposition 回调期间（防重入）
  lastSynced_{version,length,anchor,caret}   TSF 最后一次"知道"的状态
  pendingNotify_{text,selection,layout}     待发通知（合并成一批）
  notifyDirty_     atomic<bool>：有待核对（渲染线程置位，TSF 线程消费）
  notifyPosted_    atomic<bool>：已有核对消息在途（合并投递）
  notifying_       bool：正在发通知（重入闸）
  notifyDeferred_  bool：通知期间又来了请求（延后一轮）
```

## 4. 三条时间线

### 4.1 宿主编辑（打字 / 回车 / 退格 / 删选区 / 撤销 / 粘贴）

```
渲染线程：OnKeyDown/OnChar
  ├─ textMutex_ 内改 text_（RecordEdit / 通知回调 NotifyChanged）  ← 唯一写者，无 COM
  ├─ ++textVersion_
  └─ store->MarkDocumentDirty()：notifyDirty_=true；
       若 notifyPosted_ 由 false 变 true → PostMessage(WM_APP+0x56)（合并：一次编辑一轮最多一条消息）
```
没有排队、没有"等锁落地"、没有第二跳。

### 4.2 核对并发通知（TSF 线程，窗口消息）

```
窗口线程 case 0x56:
  notifyPosted_=false
  if (composing_ || endingComposition_) { notifyDirty_=true; return; }   // P6：合成期间不打扰
  if (!notifyDirty_.exchange(false)) return;
  read (version,length,anchor,caret) under textMutex_
  if (version==lastSynced.version && length==… && anchor/caret==…) return;  // 无变化，零成本
  pendingNotify_ = 一批（Text 报整篇 0..oldLen..newLen；Selection/Layout 按需）
  lastSynced_ = 当前
  NotifyNow():
      if (notifying_) { notifyDeferred_=true; return; }                    // P3 重入闸
      notifying_=true
      sink->OnTextChange / OnSelectionChange / OnLayoutChange（sinkMask_ 过滤）
      notifying_=false
      if (notifyDeferred_) PostMessage(0x56)                               // 下一轮，不递归
```

### 4.3 IME 读写（TSF 线程，TSF 授予的文档锁内）

```
RequestLock(flags, &hr):
  if (!sink_) { *hr=E_FAIL; return S_OK; }
  want = flags & TS_LF_READWRITE ? RW : R
  if (locked_) {                                    // P5：只排队，绝不递归
      if (flags & TS_LF_SYNC) { *hr=TS_E_SYNCHRONOUS; return S_OK; }
      lockQueue_.push_back(want); *hr=TS_S_ASYNC; return S_OK;
  }
  for (;;) {
      locked_=true; hr=sink->OnLockGranted(want); locked_=false;
      if (first) *hrSession=hr;
      if (lockQueue_.empty()) break; want=lockQueue_.front(); lockQueue_.pop_front();
  }
  return S_OK;
```

- `SetText` / `InsertTextAtSelection`：改 `text_`，**立即**把 `lastSynced_` 同步到新状态
  （TSF 自己知道这次改动，不需要我们再通知），返回 `TS_TEXTCHANGE`。
- `SetSelection`：同步 `lastSynced_` 的 anchor/caret，返回。
- `GetText/GetSelection/GetTextExt/…`：只读，`TS_E_NOLOCK` 保护。

## 5. 关键不变量（可以直接写成断言）

- **I1** 渲染线程永不进入 `SimpleTextStore` 的 sink 调用路径（只有 `MarkDocumentDirty`）。
- **I2** `sink->*` 只能在 TSF 线程、且 `locked_==false` 时调用（`NotifyNow` 是唯一出口）。
- **I3** `RequestLock` 内除 `sink->OnLockGranted` 外不做任何功能性工作。
- **I4** 已持锁时绝不递归 `OnLockGranted`；同步锁一律 `TS_E_SYNCHRONOUS`。
- **I5** 合成会话期间 `text_` 不被宿主改、外部通知不发。
- **I6** 每轮通知最多三条，且 `lastSynced_` 与发出的通知一致（不会重复报同一改动）。

## 6. 复杂度与开销

| 事件 | 渲染线程成本 | TSF 线程成本 | 文档锁次数 |
|---|---|---|---|
| 宿主打一个字 | 1 次 `memcpy` + 2 个原子 | 1 条消息 + 1 次 diff（常数） | 0 |
| IME 打一个拼音 | 0 | TSF 授予的 1 次会话 | 1（TSF 自己发起） |
| 合成上屏 | 0 | 1 次会话 + 1 批通知 | 1 |
| 空闲 | 0 | 0 | 0 |

对比旧方案：旧方案每个窗口消息都投递一次、锁尾部还做落地与投递，一次按键 3–5 条消息 + 多次锁；v2 是**一次编辑一条消息、一次 diff、最多三条通知、零额外锁**。

## 7. 合成取消专项（用户录屏里的现场）

- `composing_` 覆盖 `OnStartComposition..OnEndComposition`。
- `OnEndComposition` 里置 `endingComposition_=true`，合并撤销记录，再清 `composing_/endingComposition_`；
  期间到达的宿主编辑只入"dirty"，不落地（P6），避免在输入法取消合成时插改文档
  （Chromium 的 `composition_cancelling_` 就是这道闸）。
- 结束回调之后补一次核对（PostMessage），把合成期间攒下的改动一次报清。