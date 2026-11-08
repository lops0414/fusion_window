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

# ---------------- 1) host.hpp：新增"宿主编辑报告"窗口消息 ----------------
p = 'include/ui/core/host.hpp'
txt, bom, crlf = load(p)
old = 'inline constexpr UINT kWmAppSyncTextStoreState = WM_APP + 0x4C;\n'
new = ('inline constexpr UINT kWmAppSyncTextStoreState = WM_APP + 0x4C;\n'
       '\n'
       '// 渲染线程 -> 窗口线程：宿主侧改了文本，请窗口线程（TSF 线程）在文档锁会话里\n'
       '// 把改动报给输入法。跨线程直接回调 ITextStoreACPSink 会把 ctfmon 拖死。\n'
       '// 0x55 已经被 demo 的"模拟合成"测试消息占用了，这里用 0x56。\n'
       'inline constexpr UINT kWmAppImeReportHostEdit = WM_APP + 0x56;\n')
if txt.count(old) != 1:
    print('MISS host constant', txt.count(old)); sys.exit(1)
txt = txt.replace(old, new)
save(p, txt, bom, crlf)
print('ok host.hpp')

# ---------------- 2) text_service.hpp ----------------
p = 'include/platform/text_service.hpp'
txt, bom, crlf = load(p)

def sub(old, new, name):
    global txt
    n = txt.count(old)
    if n != 1:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

sub('	using fusion::ui::kWmAppSyncTextStoreState;\n',
    '	using fusion::ui::kWmAppSyncTextStoreState;\n'
    '	using fusion::ui::kWmAppImeReportHostEdit;\n', 'using')

# 公开声明替换
sub('''		// 把宿主侧（非 TSF）改过的文本/选区/布局补通知给输入法。
		// 每条消息派发完之后调用一次（ui_window.hpp 的 DispatchCommand）。
		// 只能在锁外调用：ITextStoreACPSink 的通知不许出现在别的 ITextStoreACP 方法里。
		void SyncHostEditsToSink();
''',
'''		// 宿主侧还有没有"没报给输入法"的改动。渲染线程只读这个 bool，
		// 它不碰 sink、也不碰 TSF：真正的报告在窗口线程的文档锁会话里做。
		[[nodiscard]] bool HasPendingHostEdits() const;
		// 输入框没绑到 TSF 时把待报改动丢掉，免得每条消息都空投一次。
		void DropPendingHostEdits();
		[[nodiscard]] bool Locked() const { return locked_; }
''', 'public decls')

sub('''	private:
		void PostTextStoreSync() const;
''',
'''	private:
		void PostTextStoreSync() const;
		// 在文档锁会话里把宿主侧改动报给输入法（调用点已经持锁、且在 TSF 线程上）。
		void ReportHostEditsLocked();
''', 'private decl')

# 私有成员补一个"正在报告"的重入闸（沿用 syncingHostEdits_）
sub('''		size_t lastSyncedLength_ = 0;
''',
'''		size_t lastSyncedLength_ = 0;
''', 'member check')

# 实现整体替换
start = txt.find('\t// 宿主侧编辑（回车换行')
end = txt.find('\tinline HRESULT STDMETHODCALLTYPE SimpleTextStore::RequestLock')
if start < 0 or end < 0 or end <= start:
    print('MISS impl block', start, end); sys.exit(1)
impl = '''	// 宿主侧编辑（回车换行 / 退格 / 删除 / 撤销 / 整体赋值）不经过 TSF：TSF 只知道自己
	// 发起的那几次写入，宿主改的文本它一概不知道。输入法（微软拼音）自己维护一份文档
	// 影子副本，发现存储里的文本对不上就把合成挂起——候选窗照弹、合成串一个字都不写，
	// 下一键再把上一个合成结束掉重来。所以宿主改完必须"报告"给 TSF。
	//
	// 报告的时机和位置都不能随便选：
	//   * 不能在渲染线程调 sink：ITextStoreACPSink 只认 TSF 自己那个线程，跨线程回调会
	//     把 ctfmon 拖死（症状：输入法彻底不响应，窗口本身还活着，删字符必现）。
	//   * 不能塞进 RequestLock 之外的 store 方法里，也不能等输入法下一次抢锁才报——
	//     那时它已经按旧模型把合成挂起了。
	// 正确做法：渲染线程只投递"请报告"的窗口消息，窗口线程（就是 TSF 线程）申请一次
	// 文档锁，在这个锁会话里把改动报出去——全程走 TSF 的编辑链路，没有旁路。
	//
	// 只报宿主侧改动：TSF 自己的写入在 SetText / InsertTextAtSelection 里已经通知过，
	// 这里再报一次等于把输入法的编辑原样回声给它自己，反而让合成重启。
	inline void SimpleTextStore::ReportHostEditsLocked() {
		if (!textInput_ || !sink_ || syncingHostEdits_) {
			return;
		}
		fusion::ui::detail::TextInput::TextStoreEdit edit{};
		const bool hasEdit = textInput_->ConsumeTextStoreEdit(edit);
		size_t length = 0;
		size_t anchor = 0;
		size_t caret = 0;
		{
			auto r = textInput_->LockRead();
			length = r.Length();
			anchor = r.Anchor();
			caret = r.Caret();
		}
		const bool textChanged = hasEdit || length != lastSyncedLength_;
		const bool selectionChanged = anchor != lastSyncedAnchor_ || caret != lastSyncedCaret_;
		lastSyncedAnchor_ = anchor;
		lastSyncedCaret_ = caret;
		if (!textChanged && !selectionChanged) {
			return;
		}
		syncingHostEdits_ = true;
		if (textChanged) {
			// 区间一律报整篇：多次宿主编辑合并出来的端点可能和 TSF 记的长度对不上
			// （旧端点比它记的长度还大），TSF 校验不过会直接 fail-fast。
			// 整篇长度一定合法，输入法按通知重读一遍文本即可。
			TraceImeLine(std::format("host-edit OnTextChange 0-{}-{} tid={} tsfTid={}",
				lastSyncedLength_, length,
				static_cast<unsigned>(GetCurrentThreadId()),
				static_cast<unsigned>(TextService::Instance().TsfThreadId())));
			NotifyTextChange(fusion::ui::SharedTextStoreChange{ 0,
				static_cast<LONG>(lastSyncedLength_), static_cast<LONG>(length) });
		}
		lastSyncedLength_ = length;
		if (selectionChanged) {
			TraceImeLine(std::format("host-edit OnSelectionChange {}/{}", anchor, caret));
			NotifySelectionChange();
		}
		NotifyLayoutChange();
		syncingHostEdits_ = false;
	}

	inline bool SimpleTextStore::HasPendingHostEdits() const {
		return textInput_ && textInput_->HasPendingTextStoreEdit();
	}

	inline void SimpleTextStore::DropPendingHostEdits() {
		if (!textInput_) {
			return;
		}
		fusion::ui::detail::TextInput::TextStoreEdit discarded{};
		(void)textInput_->ConsumeTextStoreEdit(discarded);
		lastSyncedLength_ = textInput_->TextLength();
		TraceImeLine("host-edit dropped (no TSF context)");
	}

'''
txt = txt[:start] + impl + txt[end:]
print('ok impl block')

# RequestLock：授予锁之后先报告，再让输入法回调
sub('''		do {
			locked_ = true;
			pendingLockFlags_ = 0;
			const HRESULT sessionHr = sink_->OnLockGranted(lockFlags);''',
'''		do {
			locked_ = true;
			pendingLockFlags_ = 0;
			// 宿主侧改动就在这个会话里报：此刻在 TSF 线程、文档锁已授予，
			// sink 通知合法；报完再让输入法进入它自己的回调，它读到的就是最新文本。
			ReportHostEditsLocked();
			const HRESULT sessionHr = sink_->OnLockGranted(lockFlags);''', 'requestlock report')

# TextService 声明
sub('''		void BindTextInput(ui_detail::TextInput* ti);
''',
'''		void BindTextInput(ui_detail::TextInput* ti);
		// 渲染线程调用：宿主侧改了文本就投递一次窗口消息（自动合并）。
		void RequestHostEditReport();
		// 窗口线程调用：申请一次文档锁，在锁会话里把宿主侧改动报给输入法。
		void ReportHostEdits();
''', 'TextService decls')

sub('''		std::atomic<bool> syncPosted_{ false };
''',
'''		std::atomic<bool> syncPosted_{ false };
		std::atomic<bool> hostEditReportPosted_{ false };
''', 'atomic member')

# TextService 实现
sub('''	inline bool TextService::Init(HWND hwnd) {''',
'''	// 渲染线程：只投递，不碰 sink、不碰 TSF。
	inline void TextService::RequestHostEditReport() {
		SimpleTextStore* store = textStore_.Get();
		if (!store || !store->HasPendingHostEdits()) {
			return;
		}
		if (hostEditReportPosted_.exchange(true, std::memory_order_acq_rel)) {
			return;
		}
		if (!associatedHwnd_ || !PostMessageW(associatedHwnd_, fusion::ui::kWmAppImeReportHostEdit, 0, 0)) {
			hostEditReportPosted_.store(false, std::memory_order_release);
		}
	}

	// 窗口线程（TSF 线程）：申请文档锁，报告在 RequestLock 会话里完成。
	// TSF 延后授予（TS_S_ASYNC）也不用管——锁一授予，RequestLock 里会再报一次。
	inline void TextService::ReportHostEdits() {
		hostEditReportPosted_.store(false, std::memory_order_release);
		SimpleTextStore* store = textStore_.Get();
		if (!store || !store->HasPendingHostEdits()) {
			return;
		}
		if (!context_) {
			store->DropPendingHostEdits();
			return;
		}
		if (store->Locked()) {
			// 已经在锁会话里：这一轮的 RequestLock 会顺手报掉，不能嵌套申请。
			return;
		}
		HRESULT sessionHr = S_OK;
		const HRESULT hr = context_->RequestLock(TS_LF_READWRITE, &sessionHr);
		Trace(std::format("ReportHostEdits hr=0x{:08X} session=0x{:08X} tid={} tsfTid={}",
			static_cast<unsigned>(hr), static_cast<unsigned>(sessionHr),
			static_cast<unsigned>(GetCurrentThreadId()), static_cast<unsigned>(TsfThreadId())));
	}

	inline bool TextService::Init(HWND hwnd) {''', 'TextService impls')

save(p, txt, bom, crlf)
print('ok text_service.hpp')

# ---------------- 3) ui_window.hpp ----------------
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
'''				// 宿主侧改完文本（回车换行、退格、删除、撤销）要把改动报给 TSF。
				// 渲染线程只投递，不动 sink：跨线程回调 ITextStoreACPSink 会把 ctfmon
				// 拖死（输入法彻底不响应，删字符必现）。报告由窗口线程在文档锁会话里做。
				TextService::Instance().RequestHostEditReport();
''', 'dispatch post')

sub2('''		case kSyncCaretMessage: {''',
'''		case fusion::ui::kWmAppImeReportHostEdit: {
				// 窗口线程就是 TSF 线程：在这里申请文档锁，把宿主侧改动报给输入法。
				TextService::Instance().ReportHostEdits();
				return 0;
			}
			case kSyncCaretMessage: {''', 'wndproc case')

save(p, txt, bom, crlf)
print('ok ui_window.hpp')

# ---------------- 4) text_input.hpp ----------------
p = 'include/ui/components/text_input.hpp'
txt, bom, crlf = load(p)

def sub3(old, new, name):
    global txt
    n = txt.count(old)
    if n != 1:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

sub3('''			bool ConsumeTextStoreEdit(TextStoreEdit& out) {''',
'''			// 渲染线程只读这个判断要不要投递"请报告"消息（不加锁竞争，和写方互斥即可）。
			[[nodiscard]] bool HasPendingTextStoreEdit() const {
				std::shared_lock lk(textMutex_);
				return pendingStoreEdit_.hasText;
			}

			bool ConsumeTextStoreEdit(TextStoreEdit& out) {''', 'HasPending')

save(p, txt, bom, crlf)
print('ok text_input.hpp')
print('ALL DONE')