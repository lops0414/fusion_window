import sys

p = 'include/ui/components/text_input.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
txt = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in txt
if crlf:
    txt = txt.replace('\r\n', '\n')

def save():
    out = txt.replace('\n', '\r\n') if crlf else txt
    open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))

def region(start_marker, end_marker, new_text, name):
    global txt
    i = txt.find(start_marker)
    j = txt.find(end_marker, i + 1) if i >= 0 else -1
    if i < 0 or j < 0 or j <= i:
        print('MISS region', name, i, j); sys.exit(1)
    txt = txt[:i] + new_text + txt[j:]
    print('ok region', name)

def sub(old, new, name, expect=1):
    global txt
    n = txt.count(old)
    if n != expect:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

API = '''			// 宿主编辑（打字 / 回车 / 退格 / Delete / 删选区 / 撤销 / 重做 / 粘贴）的
			// 唯一入口。接了 TSF 时只入队，等平台层在**文档锁会话**里统一执行
			// （ApplyPendingHostEdits）——宿主改文本和输入法改文本落在同一把文档锁上，
			// 不存在"绕过 TSF 直接改内存"的旁路。没接 TSF（纯本地控件）时就地执行。
			struct HostEdit {
				enum class Kind { Insert, Backspace, Delete, DeleteSelection, Undo, Redo };
				Kind kind = Kind::Insert;
				std::wstring text;
			};

			using HostEditSink = std::function<void()>;

			// 平台层绑定输入框时注入：请求一次写锁会话（实现里只投递窗口消息）。
			void SetHostEditSink(HostEditSink sink) { hostEditSink_ = std::move(sink); }

			[[nodiscard]] bool HasPendingHostEdits() const {
				std::shared_lock lk(textMutex_);
				return !pendingHostEdits_.empty();
			}

			void ClearPendingHostEdits() {
				std::unique_lock lk(textMutex_);
				pendingHostEdits_.clear();
			}

			// 文本状态版本：每次真正改动都会 +1（含等长替换），平台层靠它发现
			// "宿主改过文本"——只比长度会漏掉覆盖式修改。
			[[nodiscard]] uint64_t TextStoreVersion() const {
				std::shared_lock lk(textMutex_);
				return textVersion_;
			}

			// 在文档锁会话里执行所有排队的宿主编辑（调用点不持 textMutex_）。
			void ApplyPendingHostEdits() {
				std::unique_lock lk(textMutex_);
				while (!pendingHostEdits_.empty()) {
					HostEdit op = std::move(pendingHostEdits_.front());
					pendingHostEdits_.pop_front();
					ApplyHostEditLocked(op);
				}
			}

			'''
region('// 宿主自己改过的一段文本', 'bool IsMultiline', API, 'api block')

HELPERS = '''			// 调用点持有 textMutex_。接了 TSF 就入队并请求一次写锁会话，
			// 否则就地执行（纯本地控件不需要 TSF 参与）。
			void RequestHostEditLocked(HostEdit op) {
				if (!tsfTextStoreActive_ || !hostEditSink_) {
					ApplyHostEditLocked(op);
					return;
				}
				pendingHostEdits_.push_back(std::move(op));
				if (hostEditSink_) {
					// sink 只投递一条窗口消息，不会回调进输入框，持锁调用是安全的。
					HostEditSink sink = hostEditSink_;
					sink();
				}
			}

			void ApplyHostEditLocked(HostEdit& op) {
				switch (op.kind) {
				case HostEdit::Kind::Insert:
					InsertText(op.text);
					break;
				case HostEdit::Kind::Backspace:
					DeleteBackwardLocked();
					break;
				case HostEdit::Kind::Delete:
					DeleteForwardLocked();
					break;
				case HostEdit::Kind::DeleteSelection:
					DeleteSelection();
					break;
				case HostEdit::Kind::Undo:
					Undo();
					break;
				case HostEdit::Kind::Redo:
					Redo();
					break;
				}
			}

			// 退格：先删选区，否则删光标前一个字符。调用点持有 textMutex_。
			void DeleteBackwardLocked() {
				if (DeleteSelection()) {
					return;
				}
				if (caret_ == 0) {
					return;
				}
				RecordEdit(caret_ - 1, std::wstring_view(text_).substr(caret_ - 1, 1), {}, caret_);
				text_.erase(caret_ - 1, 1);
				lastEditAt_ = std::chrono::steady_clock::now();
				--caret_;
				selectionAnchor_ = caret_;
				++textVersion_;
				MarkSelectionMetricsDirty();
				desiredCaretX_.reset();
				NotifyChanged();
			}

			void DeleteForwardLocked() {
				if (DeleteSelection()) {
					return;
				}
				if (caret_ >= text_.size()) {
					return;
				}
				RecordEdit(caret_, std::wstring_view(text_).substr(caret_, 1), {}, caret_);
				text_.erase(caret_, 1);
				lastEditAt_ = std::chrono::steady_clock::now();
				++textVersion_;
				desiredCaretX_.reset();
				NotifyChanged();
			}

			'''
region('			// 调用点都已经持有 textMutex_。这里记的区间只用于自检和诊断：',
       '			// 内容层缓存：只在内容本身变化时重建', HELPERS, 'helpers block')

# 成员
sub('''			CompositionUndoState compositionUndo_;
			TextStoreEdit pendingStoreEdit_;''',
'''			CompositionUndoState compositionUndo_;
			std::deque<HostEdit> pendingHostEdits_;
			HostEditSink hostEditSink_;''', 'members')

if '#include <deque>' not in txt:
    sub('#include <sstream>', '#include <deque>\n#include <sstream>', 'deque include')

save()
print('STEP A DONE')