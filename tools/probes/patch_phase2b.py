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

# ---- 序列化锁成员 + 声明 ----
sub('''		std::atomic<bool> grantPosted_{ false };''',
'''		std::atomic<bool> grantPosted_{ false };
		// TSF 线程的每一次 store 调用与"解绑 / 控件析构"互斥：
		// 控件在渲染线程析构，而 TSF 线程可能正在 GetText/SetText 里用它，
		// 裸指针没有任何同步的话切页必踩悬垂。递归锁是因为 OnLockGranted
		// 会回调进 store（同线程重入）。
		std::recursive_mutex callMutex_;''', 'call mutex', 1)

sub('''		void GrantQueuedLock();''',
'''		void GrantQueuedLock();
		// 控件析构前调用（由 TextInput 的析构钩子同步触发）：作废裸指针。
		void DetachInput(ui_detail::TextInput* ti);
		[[nodiscard]] std::unique_lock<std::recursive_mutex> SerializeCalls() {
			return std::unique_lock<std::recursive_mutex>(callMutex_);
		}''', 'detach decl', 1)

# ---- 各入口加锁 ----
LEAD = '		auto call = SerializeCalls();'

def add_guard(sig, name):
    sub(sig, sig + '\n' + LEAD, name)

add_guard('''	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::QueryInsert(LONG s, LONG e, ULONG, LONG* rs, LONG* re) {''', 'guard QueryInsert')
add_guard('''	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetSelection(ULONG, ULONG cnt, TS_SELECTION_ACP* pSel, ULONG* pFetched) {''', 'guard GetSelection')
add_guard('''	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::SetSelection(ULONG count, const TS_SELECTION_ACP* selection) {''', 'guard SetSelection')
add_guard('''	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::SetText(DWORD, LONG start, LONG end, const WCHAR* text, ULONG length, TS_TEXTCHANGE* p) {''', 'guard SetText')
add_guard('''	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::InsertTextAtSelection(DWORD flags, const WCHAR* text, ULONG length, LONG* ps, LONG* pe, TS_TEXTCHANGE* p) {''', 'guard InsertText')
add_guard('''	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetEndACP(LONG* p) {''', 'guard GetEndACP')
add_guard('''	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetACPFromPoint(TsViewCookie, const POINT*, DWORD, LONG* p) {''', 'guard GetACPFromPoint')
add_guard('''	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetTextExt(TsViewCookie, LONG, LONG, RECT* prc, BOOL* pfClipped) {''', 'guard GetTextExt')
add_guard('''	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::OnStartComposition(ITfCompositionView*, BOOL* pfOk) {''', 'guard OnStartComposition')
add_guard('''	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::OnUpdateComposition(ITfCompositionView*, ITfRange*) {''', 'guard OnUpdateComposition')
add_guard('''	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::OnEndComposition(ITfCompositionView*) {''', 'guard OnEndComposition')

add_guard('''	inline void SimpleTextStore::ReportHostEdits() {''', 'guard ReportHostEdits')
add_guard('''	inline void SimpleTextStore::ApplyPendingHostEditsNow() {''', 'guard ApplyNow')
add_guard('''	inline void SimpleTextStore::RunHostEditSession() {''', 'guard RunHostEditSession')
add_guard('''	inline void SimpleTextStore::GrantQueuedLock() {''', 'guard GrantQueuedLock')

# GetText 是多行的签名，单独处理
sub('''	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetText(LONG acpStart, LONG acpEnd, WCHAR* plainText, ULONG plainTextCapacity, ULONG* plainTextCopied,
		TS_RUNINFO* runInfo, ULONG runInfoCapacity, ULONG* runInfoCopied, LONG* nextAcp) {''',
'''	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetText(LONG acpStart, LONG acpEnd, WCHAR* plainText, ULONG plainTextCapacity, ULONG* plainTextCopied,
		TS_RUNINFO* runInfo, ULONG runInfoCapacity, ULONG* runInfoCopied, LONG* nextAcp) {
		auto call = SerializeCalls();''', 'guard GetText')

# ---- DetachInput 实现 ----
sub('''	inline void SimpleTextStore::PostGrantQueuedLock() {''',
'''	// 控件析构时同步作废裸指针：拿到 callMutex_ 说明所有在飞的 store 调用都已返回，
	// 之后再进来的调用看到 textInput_ == nullptr 就直接走"未绑定"分支。
	inline void SimpleTextStore::DetachInput(ui_detail::TextInput* ti) {
		auto call = SerializeCalls();
		if (textInput_ != ti) {
			return;
		}
		textInput_ = nullptr;
		lockQueue_.clear();
		compositionActive_ = false;
		cancellingComposition_ = false;
		TraceImeLine("DetachInput (control destroyed)");
	}

	inline void SimpleTextStore::PostGrantQueuedLock() {''', 'detach impl', 1)

# ---- BindTextInput：注入 detach sink ----
sub('''			ti->SetHostEditSink([this] { RequestHostEditSession(); });''',
'''			ti->SetHostEditSink([this] { RequestHostEditSession(); });
			ti->SetDetachSink([this, ti] { DetachInput(ti); });''', 'bind detach sink', 1)

# ---- ReportHostEdits：真实增量优先 ----
sub('''		if (textChanged) {
			// 区间一律报整篇：多次编辑合并出来的端点可能和 TSF 记的长度对不上
			// （旧端点比它记的长度还大），TSF 校验不过会直接 fail-fast。
			// 整篇长度一定合法，输入法按通知重读一遍文本即可。
			pendingTextChange_ = fusion::ui::SharedTextStoreChange{ 0,
				static_cast<LONG>(lastSyncedLength_), static_cast<LONG>(length) };''',
'''		if (textChanged) {
			// 优先报**真实增量**（一次编辑一次区间）：整篇上报是 O(N)，而且输入法要整篇回读。
			// 只有"合并了多次编辑"或"区间与 TSF 记的长度对不上"时才退回整篇——
			// 越界区间会让 TSF 直接 fail-fast（§10 的 0x675 就是这么来的）。
			fusion::ui::SharedTextStoreChange exact{};
			const bool single = textInput_->ConsumeHostTextChange(exact);
			const bool valid = single
				&& exact.start >= 0
				&& exact.start <= exact.oldEnd
				&& static_cast<size_t>(exact.oldEnd) <= lastSyncedLength_
				&& static_cast<size_t>(exact.newEnd) <= length;
			if (valid) {
				pendingTextChange_ = exact;
				TraceImeLine(std::format("host-edit exact {}-{}-{}", exact.start, exact.oldEnd, exact.newEnd));
			}
			else {
				pendingTextChange_ = fusion::ui::SharedTextStoreChange{ 0,
					static_cast<LONG>(lastSyncedLength_), static_cast<LONG>(length) };
			}''', 'exact delta', 1)

save(p, txt, bom, crlf)
print('PATCH B DONE')