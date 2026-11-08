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

# ============================================================
# text_service.hpp
# ============================================================
p = 'include/platform/text_service.hpp'
txt, bom, crlf = load(p)

def sub(old, new, name, expect=1):
    global txt
    n = txt.count(old)
    if n != expect:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

# 1) 公开接口：请求/执行写锁会话
sub('''		// 渲染线程调用：宿主侧可能改了文本/选区，请 TSF 线程核对并通知。
		// 只投递一条窗口消息（自动合并），不碰 sink、不碰 TSF。
		void RequestHostEditReport();
		// 窗口线程（TSF 线程）调用：核对宿主侧改动，在锁外把通知发出去。
		void ReportHostEdits();
''',
'''		// 任何线程调用：请 TSF 线程处理一次宿主编辑/状态核对（只投递一条窗口消息，自动合并）。
		void RequestHostEditSession();
		// 窗口线程（TSF 线程）调用：申请文档锁，在会话里执行宿主编辑，锁外再发通知。
		void RunHostEditSession();
		// 窗口线程调用：核对宿主侧改动，在锁外把通知发出去（RunHostEditSession 内部用）。
		void ReportHostEdits();
''', 'public decls')

# 2) 成员：版本戳
sub('''		size_t lastSyncedLength_ = 0;
		size_t lastSyncedAnchor_ = 0;
		size_t lastSyncedCaret_ = 0;''',
'''		size_t lastSyncedLength_ = 0;
		size_t lastSyncedAnchor_ = 0;
		size_t lastSyncedCaret_ = 0;
		// 文本版本：宿主改文本不一定改长度（覆盖式替换），只比长度会漏。
		uint64_t lastSyncedVersion_ = 0;''', 'version member')

sub('''		std::atomic<bool> hostEditReportPosted_{ false };''',
'''		std::atomic<bool> hostEditPosted_{ false };''', 'rename atomic')

# 3) RequestHostEditReport -> RequestHostEditSession / RunHostEditSession
sub('''	inline void SimpleTextStore::RequestHostEditReport() {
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
''',
'''	inline void SimpleTextStore::RequestHostEditSession() {
		if (!hwnd_ || !sink_) {
			return;
		}
		if (hostEditPosted_.exchange(true, std::memory_order_acq_rel)) {
			return;
		}
		if (!PostMessageW(hwnd_, fusion::ui::kWmAppImeReportHostEdit, 0, 0)) {
			hostEditPosted_.store(false, std::memory_order_release);
		}
	}

	inline void SimpleTextStore::RunHostEditSession() {
		hostEditPosted_.store(false, std::memory_order_release);
		if (!sink_ || !textInput_) {
			return;
		}
		const bool needApply = textInput_->HasPendingHostEdits();
		if (needApply) {
			// 合成会话（含结束/取消回调）期间不执行宿主编辑：输入法正在写自己那段文本，
			// 此时插进去会把它的合成状态机打乱。OnEndComposition 会再投递一次。
			if (compositionActive_ || cancellingComposition_) {
				return;
			}
			if (locked_) {
				// 已经在会话里：RequestLock 尾部会再投递，不能嵌套申请。
				return;
			}
			if (!context_) {
				// 没绑 TSF：就地执行（纯本地控件路径，不经过 TSF 也不需要通知）。
				textInput_->ApplyPendingHostEdits();
				return;
			}
			// 宿主编辑也走 TSF 的编辑链路：申请写锁 → 会话里落地（见 RequestLock）。
			HRESULT sessionHr = S_OK;
			const HRESULT hr = context_->RequestLock(TS_LF_READWRITE | TS_LF_ASYNC, &sessionHr);
			Trace(std::format("host-edit session hr=0x{:08X} session=0x{:08X} tid={} tsfTid={}",
				static_cast<unsigned>(hr), static_cast<unsigned>(sessionHr),
				static_cast<unsigned>(GetCurrentThreadId()),
				static_cast<unsigned>(TsfThreadId())));
		}
		// 锁外、TSF 线程上把改动报给输入法。
		ReportHostEdits();
	}
''', 'session impls')

# 4) ReportHostEdits：用版本戳判定，不再消费 TextStoreEdit
sub('''		size_t length = 0;
		size_t anchor = 0;
		size_t caret = 0;
		ReadInputState(length, anchor, caret);
		const bool textChanged = length != lastSyncedLength_;
		const bool selectionChanged = anchor != lastSyncedAnchor_ || caret != lastSyncedCaret_;''',
'''		size_t length = 0;
		size_t anchor = 0;
		size_t caret = 0;
		ReadInputState(length, anchor, caret);
		const uint64_t version = textInput_->TextStoreVersion();
		const bool textChanged = version != lastSyncedVersion_ || length != lastSyncedLength_;
		const bool selectionChanged = anchor != lastSyncedAnchor_ || caret != lastSyncedCaret_;''',
    'report version')

sub('''			pendingTextChange_ = fusion::ui::SharedTextStoreChange{ 0,
				static_cast<LONG>(lastSyncedLength_), static_cast<LONG>(length) };
			notifyTextPending_ = true;
			lastSyncedLength_ = length;''',
'''			pendingTextChange_ = fusion::ui::SharedTextStoreChange{ 0,
				static_cast<LONG>(lastSyncedLength_), static_cast<LONG>(length) };
			notifyTextPending_ = true;
			lastSyncedLength_ = length;
			lastSyncedVersion_ = version;''', 'report version update')

# 5) 会话里执行宿主编辑
sub('''			locked_ = true;
			const HRESULT sessionHr = sink_->OnLockGranted(lockFlags);''',
'''			locked_ = true;
			// 宿主编辑在这个会话里落地：和输入法的写入共用同一把文档锁。
			if ((lockFlags & TS_LF_READWRITE) && !compositionActive_ && !cancellingComposition_ && textInput_) {
				textInput_->ApplyPendingHostEdits();
			}
			const HRESULT sessionHr = sink_->OnLockGranted(lockFlags);''', 'apply in session')

# 6) 会话结束后投递
sub('''		// 会话结束后再过一遍宿主侧改动：通知只能在锁外、在 TSF 线程的消息处理里发。
		RequestHostEditReport();''',
'''		// 会话结束后再过一遍宿主侧改动：通知只能在锁外、在 TSF 线程的消息处理里发。
		RequestHostEditSession();''', 'tail request')

# 7) 绑定：注入 sink + 重置版本戳 + 清旧队列
sub('''	inline void SimpleTextStore::BindTextInput(ui_detail::TextInput* ti) {
		// 只设置新指针：textInput_ 是裸指针，旧输入框在切页时可能已经销毁，
		// 对它回调等于悬垂访问，会直接破坏堆内存。
		textInput_ = ti;
		if (ti) {
			ti->SetTsfTextStoreActive(true);
		}''',
'''	inline void SimpleTextStore::BindTextInput(ui_detail::TextInput* ti) {
		// 换绑时清掉旧输入框的待执行编辑：那些按键属于旧控件，落到新控件上就是错位。
		if (textInput_ && textInput_ != ti) {
			textInput_->ClearPendingHostEdits();
			textInput_->SetHostEditSink({});
		}
		// 只设置新指针：textInput_ 是裸指针，旧输入框在切页时可能已经销毁，
		// 对它回调等于悬垂访问，会直接破坏堆内存。
		textInput_ = ti;
		if (ti) {
			ti->SetTsfTextStoreActive(true);
			// 宿主编辑要落到文档锁会话里：输入框入队后通过这个 sink 请求一次写锁。
			ti->SetHostEditSink([this] { RequestHostEditSession(); });
			// 新绑定的输入框对 TSF 来说是一张白纸：第一次会话整篇报一遍。
			lastSyncedLength_ = 0;
			lastSyncedVersion_ = 0;
		}''', 'bind sink')

# 8) TSF 写入后同步版本戳
sub('''		lastSyncedLength_ = textInput_ ? textInput_->TextLength() : 0;
		PostTextStoreSync();''',
'''		lastSyncedLength_ = textInput_ ? textInput_->TextLength() : 0;
		lastSyncedVersion_ = textInput_ ? textInput_->TextStoreVersion() : 0;
		PostTextStoreSync();''', 'write bookmarks', 2)

save(p, txt, bom, crlf)
print('ok text_service.hpp')

# ============================================================
# ui_window.hpp
# ============================================================
p = 'include/platform/ui_window.hpp'
txt, bom, crlf = load(p)

def sub2(old, new, name):
    global txt
    n = txt.count(old)
    if n != 1:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

sub2('''				if (auto* store = TextService::Instance().Store()) {
					store->RequestHostEditReport();
				}''',
'''				if (auto* store = TextService::Instance().Store()) {
					store->RequestHostEditSession();
				}''', 'dispatch request')

sub2('''				if (auto* store = TextService::Instance().Store()) {
					store->ReportHostEdits();
				}''',
'''				if (auto* store = TextService::Instance().Store()) {
					store->RunHostEditSession();
				}''', 'wndproc run')

save(p, txt, bom, crlf)
print('ok ui_window.hpp')
print('STEP C DONE')