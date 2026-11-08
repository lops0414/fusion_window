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

# 快照类型 + 发布成员（第 2 步的骨架：先只发布，不消费）
sub('''	class SimpleTextStore final : public ITextStoreACP, public ITfContextOwnerCompositionSink {''',
'''	// 第 2 步：不可变文档快照。TSF 线程构造，渲染线程只读（shared_ptr 发布）。
	// 本轮先只"发布"，消费端（TextInput 以快照为准）下一轮接入。
	struct DocumentSnapshot {
		std::wstring text;
		size_t anchor = 0;
		size_t caret = 0;
		uint64_t revision = 0;
		bool composing = false;
	};

	class SimpleTextStore final : public ITextStoreACP, public ITfContextOwnerCompositionSink {''', 'snapshot type')

sub('''		uint64_t storeRevision_ = 0;''',
'''		uint64_t storeRevision_ = 0;
		// 最近一次发布的不可变快照（TSF 线程写，渲染线程读）。
		std::atomic<std::shared_ptr<const DocumentSnapshot>> published_;
		uint64_t publishedRevision_ = 0;''', 'snapshot member')

# SyncMirrorFromInput 之后顺手发布快照
sub('storeRevision_ = textInput_->TextStoreVersion();',
    'storeRevision_ = textInput_->TextStoreVersion();\n\t\tPublishSnapshotLocked();', 'publish after sync')

sub('''	inline void SimpleTextStore::SyncMirrorFromInput() {''',
'''	// 构造并发布不可变快照（调用点已持 callMutex_、且刚同步过镜像）。
	inline void SimpleTextStore::PublishSnapshotLocked() {
		if (storeRevision_ == publishedRevision_ && published_.load(std::memory_order_acquire)) {
			return;
		}
		auto snapshot = std::make_shared<DocumentSnapshot>();
		snapshot->text = storeText_;
		snapshot->anchor = storeAnchor_;
		snapshot->caret = storeCaret_;
		snapshot->revision = storeRevision_;
		snapshot->composing = compositionActive_;
		published_.store(std::move(snapshot), std::memory_order_release);
		publishedRevision_ = storeRevision_;
		TraceImeLine(std::format("snapshot published rev={} len={}", storeRevision_, storeText_.size()));
	}

	inline void SimpleTextStore::SyncMirrorFromInput() {''', 'publish impl')

sub('''		void SyncMirrorFromInput();''',
'''		void SyncMirrorFromInput();
		// 第 2 步：发布不可变快照（TSF 线程）。
		void PublishSnapshotLocked();''', 'publish decl')

# 需要 <memory>（大概率已有，但显式补）
if '#include <memory>' not in txt:
    sub('#include <deque>', '#include <deque>\n#include <memory>', 'include memory')

out = txt.replace('\n', '\r\n') if crlf else txt
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('SNAPSHOT SKELETON PATCHED')