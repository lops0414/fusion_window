import sys

p = 'docs/TSF_IME.md'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
txt = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in txt
if crlf:
    txt = txt.replace('\r\n', '\n')

section = '''
---

## 11. 输入链路 v2：锁协议 + 已知状态（对标 Chromium，附子代理对抗评审结论）

### 症状

多行输入框里连续退格/反复编辑：**输入链路停摆**——窗口还活着（ProgressBar 还在跑、`Dirty redraws` 还在涨），
但宿主再也收不到按键；用户录屏（`WinUI 3 Gallery Dev · Fusion UI 2026-11-07 13-18-14.mp4`）里
「第二行」删到「第」之后画面静止 2.5s。工程内同样可复现：同一脚本 8 次冷启动里 4 次只生效 3–4 次退格就停。

### 根因（两条硬 bug + 一条被放大的设计问题）

1. **写位判定错**。`TS_LF_READWRITE == 0x6`、`TS_LF_READ == 0x2`，而代码用 `flags & TS_LF_READWRITE` 判写位
   （`0x2 & 0x6` 非零）→ 输入法的**纯读**会话被当成写会话：既把 `0x6` 传给 `OnLockGranted`（多给了写权限），
   又在"绝不该改文档"的只读会话里执行宿主编辑落地。
2. **"TSF 已知长度"被写成了实时长度**。`SetText` / `InsertTextAtSelection` 原先在改完后
   `lastSyncedLength_ = TextLength()`；此刻的实时长度可能已经含一笔**还没上报**的宿主编辑，
   于是那笔编辑被记成"TSF 已知"，它的 `OnTextChange` 永久丢失 → TSF 的文档长度与真实文档差一段 →
   之后每次合成的 ACP 端点整体偏移。越界请求还被 clamp 成成功（契约应为 `TS_E_INVALIDPOS`）。
3. **被放大的设计问题**：一次 `RequestLock` 里连授 N 个排队会话（消息泵停摆期间与死锁同形）、
   每条转发消息都做一次核对（鼠标移动也在抢渲染线程的文本锁）、通知没发出去就先推进 `lastSynced`。
   这三件事把上面两个 bug 从"偶发错乱"放大成"整条链路停摆"。

### 改法（对应对抗评审的 blocker）

| # | 改法 | 位置 |
|---|---|---|
| 1 | 写位判定改 `(flags & TS_LF_READWRITE) == TS_LF_READWRITE`；任何锁都含读位 | `RequestLock` |
| 2 | **一次 `RequestLock` 只授一个会话**；排队的锁走新消息 `WM_APP+0x57` 分批补授（每条最多 4 个） | `RequestLock` / `GrantQueuedLock` |
| 3 | 会话里**绝不改文档**；宿主编辑只在消息处理里、锁外落地 | `RequestLock` / `RunHostEditSession` |
| 4 | "已知长度"只按**本次替换**推进（`known - replaced + inserted`）；已知选区按已知长度钳位 | `SetText` / `InsertTextAtSelection` / `SetSelection` |
| 5 | 通知**发出成功之后**才提交 `lastSynced`（失败/延后不会让已知状态跑到前面） | `NotifyNow` |
| 6 | 合成期间宿主编辑在**控件锁内**丢弃并计数（Win32 输入框同语义）；换绑/失焦复位合成态 | `TextInput::RequestHostEditLocked` |
| 7 | 换绑**不**把已知长度归零（TSF 的文档是 per-context，不是 per-control），否则 `0..0..newLen` 会让它以为旧内容还在 | `BindTextInput` |
| 8 | 删掉"每条转发消息都核对"；编辑 / 选区 / 布局三个入口自己置脏（把原来空着的 `PublishSharedTextStore*` 实现成置脏） | `DispatchCommand` / `TextInput` |
| 9 | `SyncFromSharedTextStore` 不再 `++textVersion_`（它不改文本；动了就会造出幻影 `OnTextChange`，输入法当成外部改动重启合成） | `TextInput` |
| 10 | `NotifyNow` 加两条不变量断言：必须在 TSF 线程、必须不在锁内（R21） | `NotifyNow` |

对照 Chromium 的三条硬规矩（`TSFTextStore`）：通知只由 TSF 线程在锁外发（我们做到：`notifying_` 闸 + 消息驱动）；
`RequestLock` 只做锁管理（我们做到：只授一个会话 + 队列消息补授）；文档改动与通知不得互相递归（我们做到：
`aver::verify` + 延迟重投）。**应用侧不抢文档锁**：宿主编辑不需要 `RequestEditSession`——
本项目里 store 自己就是文档持有者，Chromium 同样是"文档线程改、TSF 线程报"。

### 证据

- `artifacts/frames_ime/delete_regression_16x.txt`：16 次冷启动 × (End + 6 次退格) **16/16 全部生效**；
  修复前同一脚本 8 次里 4 次停摆。
- demo 回车后连打 `nihao`：3 轮 `N=1 I=1 H=1 A=1 O=1`（合成链未被这些改动破坏）。
- 画廊自检（R15）：Release `firstMs=0.41 peakMs=1.33 wallPeakMs=1.52 over=0 failures=0`；
  Debug `firstMs=1.02 peakMs=2.07 wallPeakMs=2.18 over=0 failures=0`。
- 自检内的机制断言：`gallery: host edit queue queuedOnly=true appliedOk=true requests=3 ok=true`。
- 诊断：`FUSION_TSF_LOG` 里可见 `host-edit applied tid=… tsfTid=…`（同线程）、`queued OnLockGranted`（补授路径）
  与 `notify OnTextChange … tid==tsfTid`（通知线程正确）。

### 已知未完成（下一步，不混进本次）

- `TextInput` 与 store 之间仍是裸指针绑定（切页/析构存在极窄的 UAF 窗口）：应改成代际句柄 + 延迟销毁。
- `Render()` 整帧持 `textMutex_` 共享锁：应改成"短锁取快照 → 锁外绘制"，否则 IME 写入要等一整帧。
- 整篇上报仍是 O(N)：应在控件侧记真实区间，报 `start..oldEnd..newEnd` 的非空 delta。
'''

txt = txt.rstrip('\n') + '\n' + section
out = txt.replace('\n', '\r\n') if crlf else txt
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('docs §11 written')