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

# ============ text_service.hpp：store 侧撤销栈 ============
p = 'include/platform/text_service.hpp'
txt, bom, crlf = load(p)

def sub(old, new, name, expect=1):
    global txt
    n = txt.count(old)
    if n != expect:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

sub('''	class SimpleTextStore final : public ITextStoreACP, public ITfContextOwnerCompositionSink {''',
'''	// 3b：撤销栈搬进 store（TSF 线程独占）。记录类型沿用 TextInput::EditRecord，
	// 语义不动（起点 / 被删 / 插入 / 光标），只把"谁持有"从控件换成 store。
	class TextUndoStack final {
	public:
		using Record = fusion::ui::detail::TextInput::EditRecord;

		void PushUndo(Record record) {
			undo_.push_back(std::move(record));
			Trim(undo_);
			redo_.clear();
		}
		void PushRedo(Record record) {
			redo_.push_back(std::move(record));
			Trim(redo_);
		}
		[[nodiscard]] bool TakeUndo(Record& out) {
			if (undo_.empty()) {
				return false;
			}
			out = std::move(undo_.back());
			undo_.pop_back();
			return true;
		}
		[[nodiscard]] bool TakeRedo(Record& out) {
			if (redo_.empty()) {
				return false;
			}
			out = std::move(redo_.back());
			redo_.pop_back();
			return true;
		}
		void Clear() {
			undo_.clear();
			redo_.clear();
		}
		void ClearRedo() { redo_.clear(); }
		[[nodiscard]] size_t UndoDepth() const { return undo_.size(); }
		[[nodiscard]] size_t RedoDepth() const { return redo_.size(); }

	private:
		static constexpr size_t kLimit = 200;
		static void Trim(std::vector<Record>& stack) {
			if (stack.size() > kLimit) {
				stack.erase(stack.begin(), stack.begin() + static_cast<std::ptrdiff_t>(stack.size() - kLimit));
			}
		}
		std::vector<Record> undo_;
		std::vector<Record> redo_;
	};

	class SimpleTextStore final : public ITextStoreACP, public ITfContextOwnerCompositionSink {''', 'undo stack class')

sub('''		uint64_t storeRevision_ = 0;''',
'''		uint64_t storeRevision_ = 0;
		TextUndoStack undoStack_;''', 'store member')

save(p, txt, bom, crlf)
print('STEP A DONE')