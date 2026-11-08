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

p = 'include/platform/text_service.hpp'
txt, bom, crlf = load(p)

def sub(old, new, name, expect=1):
    global txt
    n = txt.count(old)
    if n != expect:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

# ---------- 1) 公开接口：把两个 Notify* 改成"只置 pending + 投递"，并新增报告接口 ----------
sub('''		void NotifySelectionChange() {
			TraceImeLine(std::format("OnSelectionChange delivered (locked={})", locked_ ? 1 : 0));
			if (sink_ && (sinkMask_ & TS_AS_SEL_CHANGE)) {
				sink_->OnSelectionChange();
			}
		}

		void NotifyLayoutChange() {
			TraceImeLine(std::format("OnLayoutChange delivered (locked={})", locked_ ? 1 : 0));
			if (sink_ && (sinkMask_ & TS_AS_LAYOUT_CHANGE)) {
				sink_->OnLayoutChange(TS_LC_CHANGE, 0);
			}
		}

		void NotifyTextChange(const fusion::ui::SharedTextStoreChange& change) {
			TraceImeLine(std::format("OnTextChange delivered {}-{}-{} (locked={})",
				change.start, change.oldEnd, change.newEnd, locked_ ? 1 : 0));
			if (sink_ && (sinkMask_ & TS_AS_TEXT_CHANGE)) {
				TS_TEXTCHANGE textChange{};
				textChange.acpStart = change.start;
				textChange.acpOldEnd = change.oldEnd;
				textChange.acpNewEnd = change.newEnd;
				sink_->OnTextChange(0, &textChange);
			}
		}
''',
'''		// 外部要求"选区 / 布局变了，请告诉输入法"：只置 pending 并投递窗口消息。
		// 真正的 sink 调用在窗口线程（TSF 线程）的消息处理里做——绝不在调用方
		// 的调用栈里直接回调 TSF（那会形成"通知 → TSF 重入 RequestLock → 再通知"的环）。
		void NotifySelectionChange() {
			notifySelectionPending_ = true;
			RequestHostEditReport();
		}

		void NotifyLayoutChange() {
			notifyLayoutPending_ = true;
			RequestHostEditReport();
		}
''', 'notify requesters')

sub('''		// 把宿主侧（非 TSF）改过的文本/选区/布局补通知给输入法。
		// 每条消息派发完之后调用一次（ui_window.hpp 的 DispatchCommand）。
		// 只能在锁外调用：ITextStoreACPSink 的通知不许出现在别的 ITextStoreACP 方法里。
		void SyncHostEditsToSink();
''',
'''		// 渲染线程调用：宿主侧可能改了文本/选区，请 TSF 线程核对并通知。
		// 只投递一条窗口消息（自动合并），不碰 sink、不碰 TSF。
		void RequestHostEditReport();
		// 窗口线程（TSF 线程）调用：核对宿主侧改动，在锁外把通知发出去。
		void ReportHostEdits();
''', 'public decls')

# ---------- 2) 成员 ----------
sub('''	private:
		void PostTextStoreSync() const;
		size_t lastSyncedLength_ = 0;
		size_t lastSyncedAnchor_ = 0;
		size_t lastSyncedCaret_ = 0;
		bool syncingHostEdits_ = false;
''',
'''	private:
		void PostTextStoreSync() const;
		// 通知的三种 pending：由 ReportHostEdits / Notify* 置位，NotifyNow 消费。
		void ReadInputState(size_t& length, size_t& anchor, size_t& caret) const;
		void NotifyNow();
		size_t lastSyncedLength_ = 0;
		size_t lastSyncedAnchor_ = 0;
		size_t lastSyncedCaret_ = 0;
		fusion::ui::SharedTextStoreChange pendingTextChange_{};
		bool notifyTextPending_ = false;
		bool notifySelectionPending_ = false;
		bool notifyLayoutPending_ = false;
		// 闸门二：正在通知时又来的通知不递归派发，记下来延后一条消息。
		bool notifying_ = false;
		bool notifyDeferred_ = false;
		// 合成会话：会话期间（含结束/取消回调）不核对宿主改动、不发通知。
		bool compositionActive_ = false;
		bool cancellingComposition_ = false;
		std::atomic<bool> hostEditReportPosted_{ false };
''', 'private members')

sub('''		bool locked_ = false;
		DWORD pendingLockFlags_ = 0;
''',
'''		bool locked_ = false;
		// 闸门一：已持锁时到达的异步锁请求排队，绝不在已持锁时递归回调 OnLockGranted。
		std::deque<DWORD> lockQueue_;
''', 'lock queue member')

# ---------- 3) 实现：替换 SyncHostEditsToSink + RequestLock 整段 ----------
start = txt.find('\t// 宿主侧编辑（回车换行')
end = txt.find('\tinline HRESULT STDMETHODCALLTYPE SimpleTextStore::QueryInsert')
if start < 0 or end < 0 or end <= start:
    print('MISS impl region', start, end); sys.exit(1)

impl = '''	// ---------------- 会话、锁队列与通知 ----------------
	//
	// TSF 的编辑链路只有一条：RequestLock 授予文档锁 → OnLockGranted 里做事 → 锁释放。
	// 这里把它做严：改文本、读文本、报通知都必须落在同一次会话里，并且**绝不**在已持锁
	// 时递归回调 OnLockGranted——"通知 → TSF 重入 RequestLock → 再通知"的环就是卡死源头。
	//
	// 通知（OnTextChange / OnSelectionChange / OnLayoutChange）必须同时满足三条：
	//   1) 只在 TSF 线程上发（跨线程回调 ctfmon 会把它拖死，删字符必现）；
	//   2) 只在任何 ITextStoreACP 方法之外发（文档明确禁止在 store 方法内部调 sink）；
	//   3) 通知过程中再来的通知不递归派发，延后到下一次消息循环。
	// 所以通知统一"置 pending + 投递窗口消息"：窗口线程就是 TSF 线程，消息处理点不在
	// 任何 store 调用栈里。

	inline void SimpleTextStore::ReadInputState(size_t& length, size_t& anchor, size_t& caret) const {
		length = 0;
		anchor = 0;
		caret = 0;
		if (!textInput_) {
			return;
		}
		auto r = textInput_->LockRead();
		length = r.Length();
		anchor = r.Anchor();
		caret = r.Caret();
	}

	inline void SimpleTextStore::RequestHostEditReport() {
		if (!hwnd_ || !sink_) {
			return;
		}
		if (hostEditReportPosted_.exchange(true, std::memory_order_acq_rel)) {
			return;
		}
		if (!PostMessageW(hwnd_, fusion::ui::kWmAppImeReportHostEdit, 0, 0)) {
			hostEditReportPosted_.store(false, std::memory_order_release);
		}
	}

	inline void SimpleTextStore::ReportHostEdits() {
		hostEditReportPosted_.store(false, std::memory_order_release);
		if (!sink_ || !textInput_) {
			return;
		}
		// 合成会话期间（含结束/取消回调）不核对也不通知：输入法此刻正在写自己那段文本，
		// 任何"文档被别人改了"的通知都会让它重入 SetText / RequestLock。
		if (compositionActive_ || cancellingComposition_) {
			return;
		}
		size_t length = 0;
		size_t anchor = 0;
		size_t caret = 0;
		ReadInputState(length, anchor, caret);
		const bool textChanged = length != lastSyncedLength_;
		const bool selectionChanged = anchor != lastSyncedAnchor_ || caret != lastSyncedCaret_;
		if (textChanged) {
			// 区间一律报整篇：多次编辑合并出来的端点可能和 TSF 记的长度对不上
			// （旧端点比它记的长度还大），TSF 校验不过会直接 fail-fast。
			// 整篇长度一定合法，输入法按通知重读一遍文本即可。
			pendingTextChange_ = fusion::ui::SharedTextStoreChange{ 0,
				static_cast<LONG>(lastSyncedLength_), static_cast<LONG>(length) };
			notifyTextPending_ = true;
			lastSyncedLength_ = length;
			TraceImeLine(std::format("host-edit text 0-{}-{}", pendingTextChange_.oldEnd,
				pendingTextChange_.newEnd));
		}
		if (selectionChanged) {
			lastSyncedAnchor_ = anchor;
			lastSyncedCaret_ = caret;
			notifySelectionPending_ = true;
		}
		if (!notifyTextPending_ && !notifySelectionPending_ && !notifyLayoutPending_) {
			return;
		}
		notifyLayoutPending_ = true;
		NotifyNow();
	}

	inline void SimpleTextStore::NotifyNow() {
		if (!sink_) {
			return;
		}
		if (notifying_) {
			// 闸门二：通知过程中又有通知请求 —— 不许在同一调用栈里递归派发。
			notifyDeferred_ = true;
			return;
		}
		notifying_ = true;
		if (notifyTextPending_) {
			notifyTextPending_ = false;
			TS_TEXTCHANGE textChange{};
			textChange.acpStart = pendingTextChange_.start;
			textChange.acpOldEnd = pendingTextChange_.oldEnd;
			textChange.acpNewEnd = pendingTextChange_.newEnd;
			TraceImeLine(std::format("notify OnTextChange {}-{}-{} tid={} tsfTid={}",
				textChange.acpStart, textChange.acpOldEnd, textChange.acpNewEnd,
				static_cast<unsigned>(GetCurrentThreadId()),
				static_cast<unsigned>(TextService::Instance().TsfThreadId())));
			if (sinkMask_ & TS_AS_TEXT_CHANGE) {
				sink_->OnTextChange(0, &textChange);
			}
		}
		if (notifySelectionPending_) {
			notifySelectionPending_ = false;
			TraceImeLine("notify OnSelectionChange");
			if (sinkMask_ & TS_AS_SEL_CHANGE) {
				sink_->OnSelectionChange();
			}
		}
		if (notifyLayoutPending_) {
			notifyLayoutPending_ = false;
			TraceImeLine("notify OnLayoutChange");
			if (sinkMask_ & TS_AS_LAYOUT_CHANGE) {
				sink_->OnLayoutChange(TS_LC_CHANGE, 0);
			}
		}
		notifying_ = false;
		if (notifyDeferred_) {
			notifyDeferred_ = false;
			RequestHostEditReport();
		}
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::RequestLock(DWORD dwLockFlags, HRESULT* phrSession) {
		if (!phrSession) return E_INVALIDARG;
		TextService::Instance().Trace(std::format("RequestLock flags=0x{:X} locked={} sink={} tid={} tsfTid={}",
			dwLockFlags, locked_ ? 1 : 0, sink_ ? 1 : 0,
			static_cast<unsigned>(GetCurrentThreadId()),
			static_cast<unsigned>(TextService::Instance().TsfThreadId())));
		if (!sink_) {
			*phrSession = E_FAIL;
			return S_OK;
		}
		const DWORD wanted = (dwLockFlags & TS_LF_READWRITE) ? TS_LF_READWRITE : TS_LF_READ;
		if (locked_) {
			// 闸门一/三：已经有会话在跑时，绝不递归回调 OnLockGranted。
			// 同步锁直接拒（调用方必须改走异步），异步锁入队，等当前会话结束再授予。
			if (dwLockFlags & TS_LF_SYNC) {
				TraceImeLine("RequestLock rejected TS_E_SYNCHRONOUS");
				*phrSession = TS_E_SYNCHRONOUS;
				return S_OK;
			}
			lockQueue_.push_back(wanted);
			TraceImeLine(std::format("RequestLock queued depth={}", lockQueue_.size()));
			*phrSession = TS_S_ASYNC;
			return S_OK;
		}
		DWORD lockFlags = wanted;
		for (;;) {
			locked_ = true;
			const HRESULT sessionHr = sink_->OnLockGranted(lockFlags);
			locked_ = false;
			TraceImeLine(std::format("OnLockGranted hr=0x{:08X}", static_cast<unsigned>(sessionHr)));
			if (phrSession) {
				*phrSession = sessionHr;
				phrSession = nullptr;
			}
			if (lockQueue_.empty()) {
				break;
			}
			lockFlags = lockQueue_.front();
			lockQueue_.pop_front();
		}
		// 会话结束后再过一遍宿主侧改动：通知只能在锁外、在 TSF 线程的消息处理里发。
		RequestHostEditReport();
		return S_OK;
	}

'''
txt = txt[:start] + impl + txt[end:]
print('ok impl region')

# ---------- 4) SetSelection / SetText / InsertTextAtSelection 去掉会话内通知 ----------
sub('''		lastSyncedAnchor_ = static_cast<size_t>((std::max)(anchor, 0L));
		lastSyncedCaret_ = static_cast<size_t>((std::max)(caret, 0L));
		PostTextStoreSync();
		NotifySelectionChange();
		NotifyLayoutChange();
		return S_OK;''',
'''		lastSyncedAnchor_ = static_cast<size_t>((std::max)(anchor, 0L));
		lastSyncedCaret_ = static_cast<size_t>((std::max)(caret, 0L));
		PostTextStoreSync();
		return S_OK;''', 'SetSelection notify removal')

sub('''		lastSyncedLength_ = textInput_ ? textInput_->TextLength() : 0;
		PostTextStoreSync();
		NotifyTextChange(change);
		NotifySelectionChange();
		NotifyLayoutChange();''',
'''		lastSyncedLength_ = textInput_ ? textInput_->TextLength() : 0;
		PostTextStoreSync();''', 'TSF write notify removal', 2)

# ---------- 5) 合成会话闸门 ----------
sub('''		if (textInput_) textInput_->TsfCompositionStarted(static_cast<size_t>(caret));
		PostTextStoreSync();
		return S_OK;''',
'''		if (textInput_) textInput_->TsfCompositionStarted(static_cast<size_t>(caret));
		// 合成会话开始：期间不核对宿主改动、不发外部通知（见 ReportHostEdits）。
		compositionActive_ = true;
		PostTextStoreSync();
		return S_OK;''', 'OnStartComposition gate')

sub('''		// 合成结束：把整段合成合并成一条撤销记录，撤销一次就能去掉上屏内容。
		if (textInput_) textInput_->TsfCompositionEnded();
		PostTextStoreSync();
		return S_OK;''',
'''		// 合成结束：把整段合成合并成一条撤销记录，撤销一次就能去掉上屏内容。
		// 结束回调（含 Esc / 退格删空导致的上屏或取消）期间禁止外部改动插进来：
		// 输入法会在这个回调里回调 SetText / RequestLock，重入 SetText 会让它把
		// 上一次合成当成"被提交"而不是"被取消"（Chromium 记过同一条坑）。
		cancellingComposition_ = true;
		if (textInput_) textInput_->TsfCompositionEnded();
		cancellingComposition_ = false;
		compositionActive_ = false;
		PostTextStoreSync();
		// 合成期间攒下的宿主改动在这里补一次核对（延迟到消息里，不在锁内通知）。
		RequestHostEditReport();
		return S_OK;''', 'OnEndComposition gate')

save(p, txt, bom, crlf)
print('ok text_service.hpp')

# ---------- 6) ui_window：派发后请求核对；窗口线程处理消息 ----------
p = 'include/platform/ui_window.hpp'
txt, bom, crlf = load(p)

def sub2(old, new, name):
    global txt
    n = txt.count(old)
    if n != 1:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

sub2('''				// 宿主侧改完文本（回车换行、退格、删除、撤销）在这里补通知 TSF。
				// 不能在编辑现场通知：那里还握着文本锁，而通知会同步回调进
				// GetText/GetSelection；也不能等到输入法下一次抢锁——那时它已经
				// 按旧文档模型把合成挂起了，第一键必丢。
				if (auto* store = TextService::Instance().Store()) {
					store->SyncHostEditsToSink();
				}
''',
'''				// 宿主侧改完文本（回车换行、退格、删除、撤销）要告诉 TSF。
				// 这里只投递一条消息：真正的核对与 sink 通知在窗口线程（TSF 线程）
				// 做——在渲染线程直接回调 ITextStoreACPSink 会把 ctfmon 拖死。
				if (auto* store = TextService::Instance().Store()) {
					store->RequestHostEditReport();
				}
''', 'dispatch request')

sub2('''		case kSyncCaretMessage: {''',
'''		case fusion::ui::kWmAppImeReportHostEdit: {
				// 窗口线程就是创建 ITfThreadMgr 的线程：在这里核对宿主改动并发通知。
				if (auto* store = TextService::Instance().Store()) {
					store->ReportHostEdits();
				}
				return 0;
			}
			case kSyncCaretMessage: {''', 'wndproc handler')

save(p, txt, bom, crlf)
print('ok ui_window.hpp')
print('PATCH DONE')