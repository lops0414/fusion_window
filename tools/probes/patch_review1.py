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

# ============================================================
# host.hpp：新增"补授排队锁"消息
# ============================================================
patch('include/ui/core/host.hpp', [
('''inline constexpr UINT kWmAppImeReportHostEdit = WM_APP + 0x56;''',
'''inline constexpr UINT kWmAppImeReportHostEdit = WM_APP + 0x56;
// 渲染线程 -> 窗口线程：把 RequestLock 期间排队、尚未授予的文档锁补授出去。
// 一次 RequestLock 只授予本次请求的那一个会话，排队的放到消息里授予，
// 避免一次调用里连授 N 个会话把消息泵堵住（TSF 死循环的第二种形态）。
inline constexpr UINT kWmAppImeGrantQueuedLock = WM_APP + 0x57;''', 'grant msg', 1),
])

# ============================================================
# text_service.hpp
# ============================================================
S = 'include/platform/text_service.hpp'
patch(S, [
# --- 1) RequestLock：写位判定 + 只授一个会话 + 排队走消息 ---
('''		const DWORD wanted = (dwLockFlags & TS_LF_READWRITE) ? TS_LF_READWRITE : TS_LF_READ;''',
'''		// 注意：TS_LF_READWRITE == 0x6，而 TS_LF_READ == 0x2，所以不能用 `flags & TS_LF_READWRITE`
		// 判写位（0x2 & 0x6 也是真）——那会把纯读会话当成写会话，既多给了权限，
		// 又会在只读会话里去改文档。
		const DWORD wanted = ((dwLockFlags & TS_LF_READWRITE) == TS_LF_READWRITE) ? TS_LF_READWRITE : TS_LF_READ;''',
 'write bit', 1),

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

# --- 2) 排队锁补授 ---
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
		// 每条消息最多补授 4 个：既能把积压排掉，又不会长时间不返回消息循环。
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

# --- 3) 声明 + 成员 ---
('''		void ApplyPendingHostEditsNow();''',
'''		void ApplyPendingHostEditsNow();
		// 排队锁的补授（消息处理，TSF 线程、锁外）。
		void GrantQueuedLock();
		void PostGrantQueuedLock();''', 'grant decls', 1),

('''		std::atomic<bool> hostEditPosted_{ false };''',
'''		std::atomic<bool> hostEditPosted_{ false };
		std::atomic<bool> grantPosted_{ false };''', 'grant member', 1),

# --- 4) TSF 写入：已知长度只按本次替换推进（不读实时长度）---
('''		// 合成终点的维护已经交给 TextInput::TsfReplaceRange（它知道替换后的 newEnd），
		// 这里再写一遍进程级全局只会让多窗口互相覆盖。
		lastSyncedLength_ = textInput_ ? textInput_->TextLength() : 0;
		lastSyncedVersion_ = textInput_ ? textInput_->TextStoreVersion() : 0;
		PostTextStoreSync();''',
'''		// "TSF 已知长度"只按**这次替换**推进，绝不能读实时长度：
		// 实时长度里可能已经含一笔还没上报的宿主编辑，读回来等于把它记成"已知"，
		// 那笔编辑的 OnTextChange 就永久丢了，之后所有 ACP 端点整体偏移。
		const LONG knownBefore = static_cast<LONG>(lastSyncedLength_);
		const LONG replaced = change.oldEnd - change.start;
		const LONG inserted = change.newEnd - change.start;
		lastSyncedLength_ = static_cast<size_t>((std::max)(0L, knownBefore - replaced + inserted));
		PostTextStoreSync();''', 'known length SetText', 2),

# --- 5) SetSelection：已知选区按"已知长度"钳位 ---
('''		lastSyncedAnchor_ = static_cast<size_t>((std::max)(anchor, 0L));
		lastSyncedCaret_ = static_cast<size_t>((std::max)(caret, 0L));''',
'''		// 已知选区也要按"TSF 已知长度"钳位：越界写进 lastSynced_ 会让下一条通知的
		// acpOldEnd 超过 TSF 记忆的长度，TSF 校验不过会直接 fail-fast。
		const size_t knownLen = lastSyncedLength_;
		lastSyncedAnchor_ = (std::min)(static_cast<size_t>((std::max)(anchor, 0L)), knownLen);
		lastSyncedCaret_ = (std::min)(static_cast<size_t>((std::max)(caret, 0L)), knownLen);''',
 'known selection', 1),

# --- 6) ReportHostEdits：待发快照与 lastSynced 分离（提交点放到 NotifyNow）---
('''		if (textChanged) {
			// 区间一律报整篇：多次编辑合并出来的端点可能和 TSF 记的长度对不上
			// （旧端点比它记的长度还大），TSF 校验不过会直接 fail-fast。
			// 整篇长度一定合法，输入法按通知重读一遍文本即可。
			pendingTextChange_ = fusion::ui::SharedTextStoreChange{ 0,
				static_cast<LONG>(lastSyncedLength_), static_cast<LONG>(length) };
			notifyTextPending_ = true;
			lastSyncedLength_ = length;
			lastSyncedVersion_ = version;
			TraceImeLine(std::format("host-edit text 0-{}-{}", pendingTextChange_.oldEnd,
				pendingTextChange_.newEnd));
		}
		if (selectionChanged) {
			lastSyncedAnchor_ = anchor;
			lastSyncedCaret_ = caret;
			notifySelectionPending_ = true;
		}''',
'''		if (textChanged) {
			// 区间一律报整篇：多次编辑合并出来的端点可能和 TSF 记的长度对不上
			// （旧端点比它记的长度还大），TSF 校验不过会直接 fail-fast。
			// 整篇长度一定合法，输入法按通知重读一遍文本即可。
			pendingTextChange_ = fusion::ui::SharedTextStoreChange{ 0,
				static_cast<LONG>(lastSyncedLength_), static_cast<LONG>(length) };
			pendingKnownLength_ = length;
			pendingKnownVersion_ = version;
			notifyTextPending_ = true;
			TraceImeLine(std::format("host-edit text 0-{}-{}", pendingTextChange_.oldEnd,
				pendingTextChange_.newEnd));
		}
		if (selectionChanged) {
			pendingKnownAnchor_ = anchor;
			pendingKnownCaret_ = caret;
			notifySelectionPending_ = true;
		}''', 'pending snapshot', 1),

('''		notifyLayoutPending_ = true;
		NotifyNow();
	}''',
'''		notifyLayoutPending_ = true;
		NotifyNow();
	}

	// 通知发出之后才把"TSF 已知状态"推到新值：先提交后发送的话，发送失败/延后
	// 会让 lastSynced 跑到前面去，那批改动就再也报不出来了。
	inline void SimpleTextStore::CommitKnownState() {
		if (notifyTextPending_ == false && pendingKnownLength_ != lastSyncedLength_) {
			lastSyncedLength_ = pendingKnownLength_;
		}
		lastSyncedLength_ = pendingKnownLength_ == std::numeric_limits<size_t>::max()
			? lastSyncedLength_ : pendingKnownLength_;
		lastSyncedVersion_ = pendingKnownVersion_;
		lastSyncedAnchor_ = pendingKnownAnchor_;
		lastSyncedCaret_ = pendingKnownCaret_;
	}''', 'commit known', 1),

# --- 7) NotifyNow：断言 + 提交点 ---
('''	inline void SimpleTextStore::NotifyNow() {
		if (!sink_) {
			return;
		}''',
'''	inline void SimpleTextStore::NotifyNow() {
		if (!sink_) {
			return;
		}
		// R21：这两条是不变量，破坏时程序已经不可能正确——必须当场停，别留"日志里翻不到"。
		const DWORD tsfTid = TextService::Instance().TsfThreadId();
		if (tsfTid != 0) {
			aver::verify(GetCurrentThreadId() == tsfTid,
				"sink 通知必须在创建 ITfThreadMgr 的线程上发：跨线程回调 ctfmon 会把输入链路拖死");
		}
		aver::verify(!locked_,
			"sink 通知不能在文档锁会话内发：TSF 约定此时返回 TS_E_NOLOCK，新版还会直接 fail-fast");''',
 'notify asserts', 1),
])

print('PATCH 1 DONE')