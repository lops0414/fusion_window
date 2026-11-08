import sys

def load(path):
    raw = open(path, 'rb').read()
    bom = raw.startswith(b'\xef\xbb\xbf')
    txt = (raw[3:] if bom else raw).decode('utf-8')
    crlf = '\r\n' in txt
    if crlf:
        txt = txt.replace('\r\n', '\n')
    return txt, bom, crlf

def save(path, txt, bom, crlf):
    out = txt.replace('\n', '\r\n') if crlf else txt
    open(path, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))

def patch(path, edits):
    txt, bom, crlf = load(path)
    for old, new, name, expect in edits:
        n = txt.count(old)
        if n != expect:
            print('MISS', path, name, n); sys.exit(1)
        txt = txt.replace(old, new)
        print('ok', name)
    save(path, txt, bom, crlf)

# ---------------- ui_window.hpp ----------------
patch('include/platform/ui_window.hpp', [
('''				// 宿主侧改完文本（回车换行、退格、删除、撤销）要告诉 TSF。
				// 这里只投递一条消息：真正的核对与 sink 通知在窗口线程（TSF 线程）
				// 做——在渲染线程直接回调 ITextStoreACPSink 会把 ctfmon 拖死。
				if (auto* store = TextService::Instance().Store()) {
					store->RequestHostEditSession();
				}
''',
'''				// 这里**不再**对每条消息做 TSF 核对：鼠标移动/定时器每秒上百条，
				// 每条都去抢渲染线程的文本锁 + 比版本号，是纯粹的抖动源。
				// 真正的脏由编辑/选区/布局变化的入口自己置位（见 TextInput）。
''', 'drop per-message dispatch', 1),

('''			case fusion::ui::kWmAppImeReportHostEdit: {''',
'''			case fusion::ui::kWmAppImeGrantQueuedLock: {
				// 把 RequestLock 时排队的文档锁补授出去（TSF 线程、锁外、分批）。
				if (auto* store = TextService::Instance().Store()) {
					store->GrantQueuedLock();
				}
				return 0;
			}
			case fusion::ui::kWmAppImeReportHostEdit: {''', 'grant wndproc', 1),
])

# ---------------- text_input.hpp ----------------
patch('include/ui/components/text_input.hpp', [
# 1) 合成期间宿主编辑：在控件锁内丢弃并计数（Win32 输入框同语义）
('''			void RequestHostEditLocked(HostEdit op) {
				if (!tsfTextStoreActive_ || !hostEditSink_) {''',
'''			void RequestHostEditLocked(HostEdit op) {
				// 合成期间这段文本归输入法：宿主编辑一律丢弃并计数。
				// 闸门必须放在控件锁里（compositionUndo_.tsfComposing 也在同一把锁下写），
				// 放在 TSF 线程判断会读到滞后一帧的旧值，且挡不住"键已转发"的竞态。
				if (compositionUndo_.tsfComposing) {
					++hostEditsDropped_;
					return;
				}
				if (!tsfTextStoreActive_ || !hostEditSink_) {''', 'composition gate', 1),

# 2) 空桩改成"通知平台层来核对"
('''			void PublishSharedTextStoreText() const {}
			void PublishSharedTextStoreSelectionOnly() const {}''',
'''			// 文本/选区变化要能到达 TSF：这两个过去是空桩，于是方向键、点击、拖选
			// 产生的新选区永远传不出去（只剩 DispatchCommand 每消息扫一遍那条粗路）。
			// 现在改成"置脏 + 请平台层核对"，仍然只投递一条消息（合并）。
			void PublishSharedTextStoreText() const { MarkTsfStateDirty(); }
			void PublishSharedTextStoreSelectionOnly() const { MarkTsfStateDirty(); }

			void MarkTsfStateDirty() const {
				if (!tsfTextStoreActive_ || !hostEditSink_) {
					return;
				}
				// sink 只投递一条窗口消息，不回调进控件，持锁调用安全。
				HostEditSink sink = hostEditSink_;
				sink();
			}''', 'publish hooks', 1),

# 3) 0x4C 同步路径不许改文本版本号（它确实没改文本）
('''				desiredCaretX_.reset();
				ensureCaretVisible_ = true;
				++textVersion_;
				MarkSelectionMetricsDirty();
				InvalidateTextLayoutState();
				MarkContentChanged();
				ResetCaretBlink();''',
'''				desiredCaretX_.reset();
				ensureCaretVisible_ = true;
				// 这里**不动 textVersion_**：这个方法不改文本，动版本号会让
				// "版本变了"变成幻影改动，下次核对就补一条根本没发生的 OnTextChange，
				// 输入法会当成"外部改了文本"而重启合成（TSF_IME.md §10 的回声机制）。
				MarkSelectionMetricsDirty();
				InvalidateTextLayoutState();
				MarkContentChanged();
				ResetCaretBlink();''', 'sync no version bump', 1),

# 4) 丢弃计数
('''			uint64_t hostEditsEnqueued_ = 0;''',
'''			uint64_t hostEditsEnqueued_ = 0;
			uint64_t hostEditsDropped_ = 0;''', 'drop counter', 1),
])

print('PATCH 3 DONE')