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

# ---------------- host.hpp ----------------
patch('include/ui/core/host.hpp', [
('''inline constexpr UINT kWmAppImeReportHostEdit = WM_APP + 0x56;''',
'''inline constexpr UINT kWmAppImeReportHostEdit = WM_APP + 0x56;
// 渲染线程 -> 窗口线程：把 RequestLock 期间排队、尚未授予的文档锁补授出去。
// 一次 RequestLock 只授予本次请求的那一个会话，排队的放到消息里授予。
inline constexpr UINT kWmAppImeGrantQueuedLock = WM_APP + 0x57;''', 'grant msg', 1),
])

# ---------------- text_service.hpp ----------------
S = 'include/platform/text_service.hpp'
patch(S, [
# 1) 写位判定
('''		const DWORD wanted = (dwLockFlags & TS_LF_READWRITE) ? TS_LF_READWRITE : TS_LF_READ;''',
'''		// TS_LF_READWRITE == 0x6、TS_LF_READ == 0x2：不能用 `flags & TS_LF_READWRITE` 判写位
		// （0x2 & 0x6 也非零），否则纯读会话会被当成写会话。
		const DWORD wanted = ((dwLockFlags & TS_LF_READWRITE) == TS_LF_READWRITE) ? TS_LF_READWRITE : TS_LF_READ;''',
 'write bit', 1),

# 2) 一次只授一个会话，排队走消息；会话里不改文档
('''		DWORD lockFlags = wanted;
		for (;;) {
			locked_ = true;
			// 宿主编辑在这个会话里落地：和输入法的写入共用同一把文档锁。
			if ((lockFlags & TS_LF_READWRITE) && !compositionActive_ && !cancellingComposition_ && textInput_) {
				textInput_->ApplyPendingHostEdits();
			}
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
		}''',
'''		// 一次调用只授予**本次请求**这一个会话：排队的锁另走消息（GrantQueuedLock），
		// 绝不在同一次调用栈里连授多个会话——那期间消息泵停摆，和死锁同形。
		// 也绝不在会话里改文档：宿主编辑只在消息处理里、锁外落地。
		locked_ = true;
		const HRESULT sessionHr = sink_->OnLockGranted(wanted);
		locked_ = false;
		TraceImeLine(std::format("OnLockGranted hr=0x{:08X}", static_cast<unsigned>(sessionHr)));
		*phrSession = sessionHr;
		if (!lockQueue_.empty()) {
			PostGrantQueuedLock();
		}''', 'single session', 1),

# 3) 补授实现
('''	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::RequestLock(DWORD dwLockFlags, HRESULT* phrSession) {''',
'''	inline void SimpleTextStore::PostGrantQueuedLock() {
		if (!hwnd_ || !sink_) {
			return;
		}
		if (grantPosted_.exchange(true, std::memory_order_acq_rel)) {
			return;
		}
		if (!PostMessageW(hwnd_, fusion::ui::kWmAppImeGrantQueuedLock, 0, 0)) {
			grantPosted_.store(false, std::memory_order_release);
		}
	}

	inline void SimpleTextStore::GrantQueuedLock() {
		grantPosted_.store(false, std::memory_order_release);
		if (!sink_ || locked_) {
			return;
		}
		// 每条消息最多补授 4 个：能排掉积压，又不会长时间不返回消息循环。
		for (int i = 0; i < 4 && !lockQueue_.empty() && !locked_; ++i) {
			const DWORD flags = lockQueue_.front();
			lockQueue_.pop_front();
			locked_ = true;
			const HRESULT hr = sink_->OnLockGranted(flags);
			locked_ = false;
			TraceImeLine(std::format("queued OnLockGranted flags=0x{:X} hr=0x{:08X}",
				flags, static_cast<unsigned>(hr)));
		}
		if (!lockQueue_.empty()) {
			PostGrantQueuedLock();
		}
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::RequestLock(DWORD dwLockFlags, HRESULT* phrSession) {''',
 'grant impl', 1),

# 4) 声明与成员
('''		void ApplyPendingHostEditsNow();''',
'''		void ApplyPendingHostEditsNow();
		// 排队锁的补授（窗口消息处理，TSF 线程、锁外）。
		void GrantQueuedLock();
		void PostGrantQueuedLock();''', 'grant decls', 1),

('''		std::atomic<bool> hostEditPosted_{ false };''',
'''		std::atomic<bool> hostEditPosted_{ false };
		std::atomic<bool> grantPosted_{ false };''', 'grant member', 1),

# 5) 待发快照成员
('''		fusion::ui::SharedTextStoreChange pendingTextChange_{};''',
'''		fusion::ui::SharedTextStoreChange pendingTextChange_{};
		// 通知发出之后才提交到 lastSynced_：先提交后发送的话，发送失败/延后会让
		// "TSF 已知状态"跑到前面，那批改动就再也报不出来（永久丢通知）。
		size_t pendingKnownLength_ = 0;
		uint64_t pendingKnownVersion_ = 0;
		size_t pendingKnownAnchor_ = 0;
		size_t pendingKnownCaret_ = 0;''', 'pending members', 1),

# 6) TSF 写入：已知长度按本次替换推进
('''		// 合成终点的维护已经交给 TextInput::TsfReplaceRange（它知道替换后的 newEnd），
		// 这里再写一遍进程级全局只会让多窗口互相覆盖。
		lastSyncedLength_ = textInput_ ? textInput_->TextLength() : 0;
		lastSyncedVersion_ = textInput_ ? textInput_->TextStoreVersion() : 0;
		PostTextStoreSync();''',
'''		// "TSF 已知长度"只按**这次替换**推进，绝不读实时长度：实时长度里可能已经含
		// 一笔还没上报的宿主编辑，读回来等于把它记成"已知"，那笔通知就永久丢了。
		const LONG knownBefore = static_cast<LONG>(lastSyncedLength_);
		lastSyncedLength_ = static_cast<size_t>((std::max)(0L,
			knownBefore - (change.oldEnd - change.start) + (change.newEnd - change.start)));
		PostTextStoreSync();''', 'known length', 2),

# 7) 已知选区按已知长度钳位
('''		lastSyncedAnchor_ = static_cast<size_t>((std::max)(anchor, 0L));
		lastSyncedCaret_ = static_cast<size_t>((std::max)(caret, 0L));''',
'''		// 越界写进 lastSynced_ 会让下一条通知的 acpOldEnd 超过 TSF 记忆的长度，
		// TSF 校验不过会直接 fail-fast；这里一律钳到"已知长度"。
		const size_t knownLen = lastSyncedLength_;
		lastSyncedAnchor_ = (std::min)(static_cast<size_t>((std::max)(anchor, 0L)), knownLen);
		lastSyncedCaret_ = (std::min)(static_cast<size_t>((std::max)(caret, 0L)), knownLen);''',
 'known selection', 1),

# 8) ReportHostEdits：只记待发快照，不动 lastSynced
('''			notifyTextPending_ = true;
			lastSyncedLength_ = length;
			lastSyncedVersion_ = version;''',
'''			notifyTextPending_ = true;
			pendingKnownLength_ = length;
			pendingKnownVersion_ = version;''', 'report text pending', 1),

('''		if (selectionChanged) {
			lastSyncedAnchor_ = anchor;
			lastSyncedCaret_ = caret;
			notifySelectionPending_ = true;
		}''',
'''		if (selectionChanged) {
			pendingKnownAnchor_ = anchor;
			pendingKnownCaret_ = caret;
			notifySelectionPending_ = true;
		}''', 'report sel pending', 1),

# 9) NotifyNow：断言 + 发送成功后提交
('''	inline void SimpleTextStore::NotifyNow() {
		if (!sink_) {
			return;
		}''',
'''	inline void SimpleTextStore::NotifyNow() {
		if (!sink_) {
			return;
		}
		// R21：这两条是不变量，破坏时已经不可能正确，必须当场停。
		const DWORD tsfTid = TextService::Instance().TsfThreadId();
		if (tsfTid != 0) {
			aver::verify(GetCurrentThreadId() == tsfTid,
				"sink 通知必须在创建 ITfThreadMgr 的线程上发：跨线程回调 ctfmon 会把输入链路拖死");
		}
		aver::verify(!locked_,
			"sink 通知不能在文档锁会话内发：TSF 约定此时返回 TS_E_NOLOCK，较新版本还会直接 fail-fast");''',
 'notify asserts', 1),

('''			if (sinkMask_ & TS_AS_TEXT_CHANGE) {
				sink_->OnTextChange(0, &textChange);
			}
		}''',
'''			if (sinkMask_ & TS_AS_TEXT_CHANGE) {
				sink_->OnTextChange(0, &textChange);
			}
			// 发送成功之后才提交"TSF 已知长度/版本"。
			lastSyncedLength_ = pendingKnownLength_;
			lastSyncedVersion_ = pendingKnownVersion_;
		}''', 'commit text', 1),

('''			if (sinkMask_ & TS_AS_SEL_CHANGE) {
				sink_->OnSelectionChange();
			}
		}''',
'''			if (sinkMask_ & TS_AS_SEL_CHANGE) {
				sink_->OnSelectionChange();
			}
			lastSyncedAnchor_ = pendingKnownAnchor_;
			lastSyncedCaret_ = pendingKnownCaret_;
		}''', 'commit sel', 1),

# 10) 绑定时不归零已知长度；复位合成态；强制补一次核对
('''		textInput_ = ti;
		if (ti) {
			ti->SetTsfTextStoreActive(true);
			// 宿主编辑要落到文档锁会话里：输入框入队后通过这个 sink 请求一次写锁。
			ti->SetHostEditSink([this] { RequestHostEditSession(); });
			// 新绑定的输入框对 TSF 来说是一张白纸：第一次会话整篇报一遍。
			lastSyncedLength_ = 0;
			lastSyncedVersion_ = 0;
		}''',
'''		textInput_ = ti;
		// 换绑必须复位合成态：旧框的 tsfComposing 若悬着，会永久挡住新框的通知。
		compositionActive_ = false;
		cancellingComposition_ = false;
		lockQueue_.clear();
		if (ti) {
			ti->SetTsfTextStoreActive(true);
			ti->SetHostEditSink([this] { RequestHostEditSession(); });
			// 注意：不能把 lastSyncedLength_ 归零。TSF 的文档是**每个 context 一份**，
			// 它记着旧框的长度；归零后报 0..0..newLen 等于告诉它"文档原本是空的"，
			// 它会以为旧内容还在，之后所有 acpOldEnd 都对不上。保留旧长度，
			// 第一次核对自然报成 0..oldLen..newLen。
			lastSyncedVersion_ = 0;
			// 新框的候选窗/光标需要一次选择+布局通知。
			notifySelectionPending_ = true;
			pendingKnownAnchor_ = ti->TextSelection().first;
			pendingKnownCaret_ = ti->TextSelection().second;
			notifyLayoutPending_ = true;
			RequestHostEditSession();
		}''', 'bind fix', 1),
])

print('PATCH 2 DONE')