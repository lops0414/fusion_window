import sys

p = 'include/platform/text_service.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
txt = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in txt
if crlf:
    txt = txt.replace('\r\n', '\n')

def cut(old, name, expect=1):
    global txt
    n = txt.count(old)
    if n != expect:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, '')
    print('cut', name)

def sub(old, new, name, expect=1):
    global txt
    n = txt.count(old)
    if n != expect:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

# ---- 1) 删掉"整篇拷贝"的镜像与快照 ----
cut('''		// ===== 镜像第 1 步：文档镜像（只由 TSF 线程写） =====
		// IME 的读路径只读这份镜像，不再去抢渲染线程的 textMutex_；
		// 每次 TSF 写入 / 宿主 op 落地 / 选区变化之后都 SyncMirrorFromInput()。
		std::wstring storeText_;
		size_t storeAnchor_ = 0;
		size_t storeCaret_ = 0;
		uint64_t storeRevision_ = 0;
''', 'mirror members')

cut('''		// 最近一次发布的不可变快照（TSF 线程写，渲染线程读）。
		std::atomic<std::shared_ptr<const DocumentSnapshot>> published_;
		uint64_t publishedRevision_ = 0;
''', 'snapshot members')

cut('''		// 文档镜像同步（TSF 线程、callMutex_ 内）。
		void SyncMirrorFromInput();
		// 第 2 步：发布不可变快照（TSF 线程）。
		void PublishSnapshotLocked();
''', 'decls')

# 删除两个函数实现
i = txt.find('	// 第 2 步：不可变文档快照。')
j = txt.find('	// 3b：撤销栈搬进 store')
if i >= 0 and j > i:
    txt = txt[:i] + txt[j:]
    print('cut snapshot type')

i = txt.find('	// 构造并发布不可变快照（调用点已持 callMutex_、且刚同步过镜像）。')
j = txt.find('	inline void SimpleTextStore::PostGrantQueuedLock() {')
if i >= 0 and j > i:
    txt = txt[:i] + txt[j:]
    print('cut publish+sync impl')

# 删掉所有 SyncMirrorFromInput 调用
for n in range(5):
    if txt.count('\t\tSyncMirrorFromInput();\n'):
        txt = txt.replace('\t\tSyncMirrorFromInput();\n', '', 1)
        print('cut sync call', n + 1)
    elif txt.count('\t\tSyncMirrorFromInput();\n\t\t'):
        txt = txt.replace('\t\tSyncMirrorFromInput();\n\t\t', '\t\t', 1)
        print('cut sync call (mid)', n + 1)
    else:
        print('no more sync calls')
        break

# ---- 2) 读路径回到"直接读同一份文档"（不拷贝、不加锁外副本） ----
sub('''		// 读镜像：不再碰渲染线程的 textMutex_。
		const LONG anchor = static_cast<LONG>(storeAnchor_);
		const LONG caret = static_cast<LONG>(storeCaret_);
		TextService::Instance().Trace(std::format("GetSelection -> anchor={} caret={} len={}",
			anchor, caret, static_cast<LONG>(storeText_.size())));''',
'''		// 直接读唯一那份文档（不做整篇拷贝；锁只覆盖这次读取）。
		auto r = textInput_->LockRead();
		const LONG anchor = static_cast<LONG>(r.Anchor());
		const LONG caret = static_cast<LONG>(r.Caret());
		TextService::Instance().Trace(std::format("GetSelection -> anchor={} caret={} len={}",
			anchor, caret, static_cast<LONG>(r.Length())));''', 'GetSelection direct')

sub('''		// 读镜像：IME 的整篇/分段读不再和渲染线程抢锁。
		const LONG total = static_cast<LONG>(storeText_.size());''',
'''		auto r = textInput_->LockRead();
		const LONG total = static_cast<LONG>(r.Length());''', 'GetText direct head')

sub('''			wmemcpy(plainText, storeText_.data() + orderedStart, copied);''',
'''			wmemcpy(plainText, r.Text().data() + orderedStart, copied);''', 'GetText copy direct')

sub('''		const LONG len = static_cast<LONG>(storeText_.size());''',
'''		const LONG len = textInput_ ? static_cast<LONG>(textInput_->TextLength()) : 0;''', 'QueryInsert direct')

sub('''		*p = static_cast<LONG>(storeText_.size());''',
'''		*p = textInput_ ? static_cast<LONG>(textInput_->TextLength()) : 0;''', 'GetEndACP direct')

sub('''		*p = static_cast<LONG>(storeCaret_);''',
'''		*p = textInput_ ? static_cast<LONG>(textInput_->TextCaret()) : 0;''', 'GetACPFromPoint direct')

# ---- 3) 绑定处不再注入快照拉取 ----
i = txt.find('			// 第 2 步消费端：控件从已发布快照拉数据')
j = txt.find('			ti->SetUndoThreadGuard([] {') if i >= 0 else -1
if i >= 0:
    end = txt.find('});', txt.find('ti->SetSnapshotPullSink', i))
    if end > i:
        end = txt.find('\n', end) + 1
        txt = txt[:i] + txt[end:]
        print('cut pull sink wiring')

out = txt.replace('\n', '\r\n') if crlf else txt
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('SERVICE PATCHED; storeText_ refs left =', txt.count('storeText_'), '; snapshot refs =', txt.count('DocumentSnapshot'))