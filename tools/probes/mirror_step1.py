import sys

p = 'include/platform/text_service.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
txt = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in txt
if crlf:
    txt = txt.replace('\r\n', '\n')

def sub(old, new, name, expect=1):
    global txt
    n = txt.count(old)
    if n != expect:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

# 1) 镜像成员
sub('		std::recursive_mutex callMutex_;',
'''		std::recursive_mutex callMutex_;
		// ===== 镜像第 1 步：文档镜像（只由 TSF 线程写） =====
		// IME 的读路径只读这份镜像，不再去抢渲染线程的 textMutex_；
		// 每次 TSF 写入 / 宿主 op 落地 / 选区变化之后都 SyncMirrorFromInput()。
		std::wstring storeText_;
		size_t storeAnchor_ = 0;
		size_t storeCaret_ = 0;
		uint64_t storeRevision_ = 0;''', 'members')

# 2) 声明
sub('		void GrantQueuedLock();',
'''		void GrantQueuedLock();
		// 文档镜像同步（TSF 线程、callMutex_ 内）。
		void SyncMirrorFromInput();''', 'decl')

# 3) 实现（放在 PostGrantQueuedLock 之前）
sub('	inline void SimpleTextStore::PostGrantQueuedLock() {',
'''	inline void SimpleTextStore::SyncMirrorFromInput() {
		if (!textInput_) {
			storeText_.clear();
			storeAnchor_ = 0;
			storeCaret_ = 0;
			storeRevision_ = 0;
			return;
		}
		auto r = textInput_->LockRead();
		storeText_.assign(r.Text().begin(), r.Text().end());
		storeAnchor_ = r.Anchor();
		storeCaret_ = r.Caret();
		storeRevision_ = textInput_->TextStoreVersion();
	}

	inline void SimpleTextStore::PostGrantQueuedLock() {''', 'sync impl')

# 4) 同步点
sub('			lastSyncedVersion_ = 0;', '			lastSyncedVersion_ = 0;\n			SyncMirrorFromInput();', 'sync on bind')
sub('			knownBefore - (change.oldEnd - change.start) + (change.newEnd - change.start)));',
    '			knownBefore - (change.oldEnd - change.start) + (change.newEnd - change.start)));\n\t\tSyncMirrorFromInput();',
    'sync on TSF writes', 2)
sub('		lastSyncedCaret_ = (std::min)(static_cast<size_t>((std::max)(caret, 0L)), knownLen);',
    '		lastSyncedCaret_ = (std::min)(static_cast<size_t>((std::max)(caret, 0L)), knownLen);\n\t\tSyncMirrorFromInput();',
    'sync on SetSelection')
sub('		input->ApplyPendingHostEdits();',
    '		input->ApplyPendingHostEdits();\n\t\tSyncMirrorFromInput();', 'sync after host ops')

# 5) 读路径：GetSelection / GetText 读镜像
sub('''		auto r = textInput_->LockRead();
		const LONG anchor = static_cast<LONG>(r.Anchor());
		const LONG caret = static_cast<LONG>(r.Caret());
		TextService::Instance().Trace(std::format("GetSelection -> anchor={} caret={} len={}",
			anchor, caret, static_cast<LONG>(r.Length())));''',
'''		// 读镜像：不再碰渲染线程的 textMutex_。
		const LONG anchor = static_cast<LONG>(storeAnchor_);
		const LONG caret = static_cast<LONG>(storeCaret_);
		TextService::Instance().Trace(std::format("GetSelection -> anchor={} caret={} len={}",
			anchor, caret, static_cast<LONG>(storeText_.size())));''', 'GetSelection mirror')

sub('''		auto r = textInput_->LockRead();
		const LONG total = static_cast<LONG>(r.Length());''',
'''		// 读镜像：IME 的整篇/分段读不再和渲染线程抢锁。
		const LONG total = static_cast<LONG>(storeText_.size());''', 'GetText mirror head')

sub('''		if (copied > 0) {
			wmemcpy(plainText, r.Text().data() + orderedStart, copied);
		}''',
'''		if (copied > 0) {
			wmemcpy(plainText, storeText_.data() + orderedStart, copied);
		}''', 'GetText copy')

out = txt.replace('\n', '\r\n') if crlf else txt
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('MIRROR STEP1 PATCHED')