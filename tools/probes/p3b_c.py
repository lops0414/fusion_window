import sys

p = 'include/ui/components/text_input.hpp'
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

# ---- 2) RecordEdit 的 push ----
sub('''				redoStack_.clear();
				undoStack_.push_back(std::move(record));
				if (undoStack_.size() > kUndoLimit) {
					undoStack_.erase(undoStack_.begin());
				}''',
'''				PushUndoRecord(std::move(record));''', 'record edit push', 2)

# ---- 3) Undo / Redo 的 take 与对侧 push ----
sub('''				EditRecord record = std::move(undoStack_.back());
				undoStack_.pop_back();''',
'''				EditRecord record;
				if (!TakeUndoRecord(record)) {
					return;
				}''', 'take undo')

sub('''				EditRecord record = std::move(redoStack_.back());
				redoStack_.pop_back();''',
'''				EditRecord record;
				if (!TakeRedoRecord(record)) {
					return;
				}''', 'take redo')

sub('''				redoStack_.push_back(std::move(record));
				if (redoStack_.size() > kUndoLimit) {
					redoStack_.erase(redoStack_.begin());
				}''',
'''				PushRedoRecord(std::move(record));''', 'push redo', 1)

# ---- 4) clear() 与深度 ----
sub('''				undoStack_.clear();
				redoStack_.clear();''', '''				ClearHistory();''', 'clear history', 1)
sub('				return undoStack_.size();', '				return UndoDepth();', 'depth test', 1)
sub('''<< " undo=" << undoStack_.size() << " redo=" << redoStack_.size()''',
'''<< " undo=" << UndoDepth() << " redo=" << RedoDepth()''', 'dump depth', 1)

# ---- 5) 成员 ----
sub('			ThreadGuard undoThreadGuard_;',
'''			ThreadGuard undoThreadGuard_;
			PushRecordSink pushUndoSink_;
			PushRecordSink pushRedoSink_;
			TakeRecordSink takeUndoSink_;
			TakeRecordSink takeRedoSink_;
			ClearSink clearSink_;
			ClearSink clearRedoSink_;
			DepthSink undoDepthSink_;
			DepthSink redoDepthSink_;''', 'members')

# ---- 1) 公开 sink 接口 ----
sub('			using ThreadGuard = std::function<bool()>;',
'''			using ThreadGuard = std::function<bool()>;

			// 3b：撤销栈的真实持有者是 store（TSF 线程独占）。没有 TSF 时（纯本地控件）
			// 回落到本地栈，行为与以前一致。
			using PushRecordSink = std::function<void(EditRecord)>;
			using TakeRecordSink = std::function<bool(EditRecord&)>;
			using ClearSink = std::function<void()>;
			using DepthSink = std::function<size_t()>;

			void SetUndoSinks(PushRecordSink pushUndo, PushRecordSink pushRedo, TakeRecordSink takeUndo,
				TakeRecordSink takeRedo, ClearSink clearAll, ClearSink clearRedo, DepthSink undoDepth, DepthSink redoDepth) {
				pushUndoSink_ = std::move(pushUndo);
				pushRedoSink_ = std::move(pushRedo);
				takeUndoSink_ = std::move(takeUndo);
				takeRedoSink_ = std::move(takeRedo);
				clearSink_ = std::move(clearAll);
				clearRedoSink_ = std::move(clearRedo);
				undoDepthSink_ = std::move(undoDepth);
				redoDepthSink_ = std::move(redoDepth);
			}

			void PushUndoRecord(EditRecord record) {
				if (pushUndoSink_) {
					pushUndoSink_(std::move(record));
					return;
				}
				undoStack_.push_back(std::move(record));
				if (undoStack_.size() > kUndoLimit) {
					undoStack_.erase(undoStack_.begin());
				}
				redoStack_.clear();
			}
			void PushRedoRecord(EditRecord record) {
				if (pushRedoSink_) {
					pushRedoSink_(std::move(record));
					return;
				}
				redoStack_.push_back(std::move(record));
				if (redoStack_.size() > kUndoLimit) {
					redoStack_.erase(redoStack_.begin());
				}
			}
			[[nodiscard]] bool TakeUndoRecord(EditRecord& out) {
				if (takeUndoSink_) {
					return takeUndoSink_(out);
				}
				if (undoStack_.empty()) {
					return false;
				}
				out = std::move(undoStack_.back());
				undoStack_.pop_back();
				return true;
			}
			[[nodiscard]] bool TakeRedoRecord(EditRecord& out) {
				if (takeRedoSink_) {
					return takeRedoSink_(out);
				}
				if (redoStack_.empty()) {
					return false;
				}
				out = std::move(redoStack_.back());
				redoStack_.pop_back();
				return true;
			}
			void ClearHistory() {
				if (clearSink_) {
					clearSink_();
					return;
				}
				undoStack_.clear();
				redoStack_.clear();
			}
			void ClearRedoHistory() {
				if (clearRedoSink_) {
					clearRedoSink_();
					return;
				}
				redoStack_.clear();
			}
			[[nodiscard]] size_t UndoDepth() const {
				return undoDepthSink_ ? undoDepthSink_() : undoStack_.size();
			}
			[[nodiscard]] size_t RedoDepth() const {
				return redoDepthSink_ ? redoDepthSink_() : redoStack_.size();
			}''', 'sinks api')


out = txt.replace('\n', '\r\n') if crlf else txt
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('3B TEXTINPUT DONE')