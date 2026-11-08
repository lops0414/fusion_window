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
# 1) text_input.hpp：宿主编辑改为"入队 + 锁会话里执行"
# ============================================================
p = 'include/ui/components/text_input.hpp'
txt, bom, crlf = load(p)

def sub(old, new, name, expect=1):
    global txt
    n = txt.count(old)
    if n != expect:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

# 1.1 公共 API：TextStoreEdit -> HostEdit
sub('''			// 宿主自己改过的一段文本。TSF 只知道自己发起的那几次编辑，宿主侧
			// （回车、退格、删除、撤销、整体赋值）改完必须由平台层补发
			// ITextStoreACPSink::OnTextChange，否则输入法维护的文档影子副本会
			// 漂移——微软拼音会因此把合成挂起：候选窗照弹，合成串一个字不写。
			struct TextStoreEdit {
				bool hasText = false;
				size_t start = 0;
				size_t oldEnd = 0;
				size_t newEnd = 0;
			};

			// 渲染线程只读这个判断要不要投递"请报告"消息（不加锁竞争，和写方互斥即可）。
			[[nodiscard]] bool HasPendingTextStoreEdit() const {
				std::shared_lock lk(textMutex_);
				return pendingStoreEdit_.hasText;
			}

			bool ConsumeTextStoreEdit(TextStoreEdit& out) {
				std::unique_lock lk(textMutex_);
				if (!pendingStoreEdit_.hasText) {
					return false;
				}
				out = pendingStoreEdit_;
				pendingStoreEdit_ = TextStoreEdit{};
				return true;
			}
''',
'''			// 宿主编辑（打字 / 回车 / 退格 / Delete / 删选区 / 撤销 / 重做 / 粘贴）的
			// 唯一入口。接了 TSF 时只入队，等平台层在**文档锁会话**里统一执行
			// （ApplyPendingHostEdits）——宿主改文本和输入法改文本落在同一把锁上，
			// 不存在"绕过 TSF 直接改内存"的旁路。没接 TSF（纯本地控件）时就地执行。
			struct HostEdit {
				enum class Kind { Insert, Backspace, Delete, DeleteSelection, Undo, Redo };
				Kind kind = Kind::Insert;
				std::wstring text;
			};

			// 平台层绑定输入框时注入：请求一次写锁会话（实现里只投递窗口消息）。
			void SetHostEditSink(std::function<void()> sink) { hostEditSink_ = std::move(sink); }

			[[nodiscard]] bool HasPendingHostEdits() const {
				std::shared_lock lk(textMutex_);
				return !pendingHostEdits_.empty();
			}

			void ClearPendingHostEdits() {
				std::unique_lock lk(textMutex_);
				pendingHostEdits_.clear();
			}

			// 文本状态版本：每次真正改动都会 +1（含等长替换），平台层拿它判断
			// "宿主是不是改过文本"——只比长度会漏掉覆盖式修改。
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
''', 'HostEdit api')

# 1.2 私有：入队/就地执行 + 退格/删除抽取
sub('''			// 调用点都已经持有 textMutex_。这里记的区间只用于自检和诊断：
			// 真正补通知时平台层按"整篇长度"报（合并出来的端点可能和 TSF 记的长度对不上，
			// TSF 校验不过会 fail-fast），所以合并规则只要单调覆盖即可。
			void MarkHostTextEdit(size_t start, size_t oldEnd, size_t newEnd) {
				if (!pendingStoreEdit_.hasText) {
					pendingStoreEdit_ = TextStoreEdit{ true, start, oldEnd, newEnd };
					return;
				}
				pendingStoreEdit_.start = (std::min)(pendingStoreEdit_.start, start);
				pendingStoreEdit_.oldEnd = (std::max)(pendingStoreEdit_.oldEnd, oldEnd);
				pendingStoreEdit_.newEnd = (std::max)(pendingStoreEdit_.newEnd, newEnd);
			}
''',
'''			// 调用点持有 textMutex_。接了 TSF 就入队并请求一次写锁会话，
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
''', 'edit helpers')

sub('''			CompositionUndoState compositionUndo_;
			TextStoreEdit pendingStoreEdit_;
''',
'''			CompositionUndoState compositionUndo_;
			std::deque<HostEdit> pendingHostEdits_;
			HostEditSink hostEditSink_;
''', 'members')

# 1.3 调用点：Ctrl+X / Ctrl+V / Ctrl+Z / Ctrl+Y
sub('''					case 'X':
					case 'x':
						if (HasSelection()) {
							WriteClipboardText(std::wstring_view(text_.data() + SelectionStart(), SelectionLength()));
							DeleteSelection();
						}
						return;''',
'''					case 'X':
					case 'x':
						if (HasSelection()) {
							WriteClipboardText(std::wstring_view(text_.data() + SelectionStart(), SelectionLength()));
							RequestHostEditLocked(HostEdit{ HostEdit::Kind::DeleteSelection, {} });
						}
						return;''', 'ctrl+x')

sub('''					case 'V':
					case 'v':
						InsertText(GetClipboardText());
						return;''',
'''					case 'V':
					case 'v':
						RequestHostEditLocked(HostEdit{ HostEdit::Kind::Insert, GetClipboardText() });
						return;''', 'ctrl+v')

sub('''						if (modifiers.shift) {
							Redo();
						}
						else {
							Undo();
						}
						return;''',
'''						if (modifiers.shift) {
							RequestHostEditLocked(HostEdit{ HostEdit::Kind::Redo, {} });
						}
						else {
							RequestHostEditLocked(HostEdit{ HostEdit::Kind::Undo, {} });
						}
						return;''', 'ctrl+z')

sub('''					case 'Y':
					case 'y':
						Redo();
						return;''',
'''					case 'Y':
					case 'y':
						RequestHostEditLocked(HostEdit{ HostEdit::Kind::Redo, {} });
						return;''', 'ctrl+y')

# 1.4 调用点：VK_BACK / VK_DELETE
sub('''				case VK_BACK:
					if (DeleteSelection()) {
						return;
					}
					if (caret_ > 0) {
						RecordEdit(caret_ - 1, std::wstring_view(text_).substr(caret_ - 1, 1), {}, caret_);
						text_.erase(caret_ - 1, 1);
						MarkHostTextEdit(caret_ - 1, caret_, caret_ - 1);
						lastEditAt_ = std::chrono::steady_clock::now();
						--caret_;
						selectionAnchor_ = caret_;
						++textVersion_;
						MarkSelectionMetricsDirty();
						desiredCaretX_.reset();
						NotifyChanged();
					}
					break;
				case VK_DELETE:
					if (DeleteSelection()) {
						return;
					}
					if (caret_ < text_.size()) {
						RecordEdit(caret_, std::wstring_view(text_).substr(caret_, 1), {}, caret_);
						text_.erase(caret_, 1);
						MarkHostTextEdit(caret_, caret_ + 1, caret_);
						lastEditAt_ = std::chrono::steady_clock::now();
						++textVersion_;
						desiredCaretX_.reset();
						NotifyChanged();
					}
					break;''',
'''				case VK_BACK:
					RequestHostEditLocked(HostEdit{ HostEdit::Kind::Backspace, {} });
					break;
				case VK_DELETE:
					RequestHostEditLocked(HostEdit{ HostEdit::Kind::Delete, {} });
					break;''', 'backspace/delete')

# 1.5 调用点：OnChar
sub('''				std::unique_lock textLk(textMutex_);
				if (ch == L'\\r') {
					if (multiline_) {
						InsertText(L"\\n");
					}
					return;
				}''',
'''				std::unique_lock textLk(textMutex_);
				if (ch == L'\\r') {
					if (multiline_) {
						RequestHostEditLocked(HostEdit{ HostEdit::Kind::Insert, L"\\n" });
					}
					return;
				}''', 'onchar cr')

sub('''				if (std::iswprint(ch) || (multiline_ && ch == L'\\n')) {
					std::wstring value(1, ch);
					InsertText(value);
				}''',
'''				if (std::iswprint(ch) || (multiline_ && ch == L'\\n')) {
					RequestHostEditLocked(HostEdit{ HostEdit::Kind::Insert, std::wstring(1, ch) });
				}''', 'onchar printable')

# 1.6 DeleteSelection / Undo / Redo / ReplaceRange / TsfSetState 去掉 MarkHostTextEdit
sub('''				const size_t removedEnd = start + SelectionLength();
				text_.erase(start, SelectionLength());
				MarkHostTextEdit(start, removedEnd, start);''',
'''				text_.erase(start, SelectionLength());''', 'deletesel mark')

sub('''				text_.replace(record.start, record.inserted.size(), record.removed);
				MarkHostTextEdit(record.start, record.start + record.inserted.size(),
					record.start + record.removed.size());''',
'''				text_.replace(record.start, record.inserted.size(), record.removed);''', 'undo mark')

sub('''				text_.replace(record.start, record.removed.size(), record.inserted);
				MarkHostTextEdit(record.start, record.start + record.removed.size(),
					record.start + record.inserted.size());''',
'''				text_.replace(record.start, record.removed.size(), record.inserted);''', 'redo mark')

sub('''				text_.replace(start, length, replacement.data(), replacement.size());
				MarkHostTextEdit(start, start + length, start + replacement.size());''',
'''				text_.replace(start, length, replacement.data(), replacement.size());''', 'replace mark')

sub('''				const size_t previousLength = text_.size();
				text_.assign(text.begin(), text.end());
				MarkHostTextEdit(0, previousLength, text_.size());''',
'''				text_.assign(text.begin(), text.end());''', 'setstate mark')

# 1.7 selftest：把 TextStoreEdit 场景换成 HostEdit 队列场景
sub('''				// 场景 4：宿主侧改文本必须留下待补的通知区间。
				// TSF 只知道自己发起的那几次编辑；回车换行、退格、删除、撤销都是宿主
				// 自己改的。这些改动不通知输入法，它维护的文档影子副本就会漂移，
				// 微软拼音会把合成挂起——候选窗照弹、合成框里一个字都没有。
				TextStoreEdit edit{};
				aver::verify(!ConsumeTextStoreEdit(edit),
					"自检开始前不该有挂起的宿主编辑记录");
				InsertText(L"x");
				aver::verify(ConsumeTextStoreEdit(edit) && edit.hasText,
					"宿主插入一个字符后必须留下一条待补的 OnTextChange 记录");
				aver::verify(edit.oldEnd + 1 == edit.newEnd,
					"宿主插入的记录里 newEnd 必须比 oldEnd 大 1，否则报给输入法的区间是错的");
				aver::verify(!ConsumeTextStoreEdit(edit),
					"记录只能被消费一次，重复补通知会让输入法把同一次改动处理两遍");
				// TSF 自己写的文本不能再记成宿主编辑：那是回声，会让输入法
				// 把刚写进去的拼音当成外部改动，合成反复重启。
				TsfCompositionStarted(caret0);
				TsfReplaceRange(static_cast<LONG>(caret0), static_cast<LONG>(caret0), L"ni");
				TsfCompositionEnded();
				aver::verify(!ConsumeTextStoreEdit(edit),
					"TSF 自己的写入不许被记成宿主编辑，否则输入法会收到自己编辑的回声");
				Undo();
				aver::verify(TextLength() == textBefore,
					"自检收尾：文本必须回到自检前的长度");''',
'''				// 场景 4：宿主编辑必须走"入队 → 文档锁会话里执行"，不能就地改内存。
				// 接了 TSF 时按键只入队；平台层在锁会话里调 ApplyPendingHostEdits 落地。
				const size_t lengthBeforeQueue = TextLength();
				const uint64_t versionBeforeQueue = TextStoreVersion();
				TsfSetTextStoreActive(true);
				HostEditSink requests{};
				SetHostEditSink([&requests] { ++requests; });
				RequestHostEditLocked(HostEdit{ HostEdit::Kind::Insert, L"x" });
				aver::verify(HasPendingHostEdits(),
					"接了 TSF 时宿主插入必须只入队，不能在按键回调里直接改 text_（否则又成了绕开 TSF 的旁路）");
				aver::verify(TextLength() == lengthBeforeQueue,
					"入队阶段文本不许变化——真正的修改只能发生在文档锁会话里");
				aver::verify(requests == 1,
					"入队后必须请求一次写锁会话（平台层据此申请文档锁）");
				ApplyPendingHostEdits();
				aver::verify(!HasPendingHostEdits(),
					"锁会话里执行完必须清空队列，否则同一个字符会被插入多次");
				aver::verify(TextLength() == lengthBeforeQueue + 1,
					"锁会话执行后文本必须真的多出一个字符");
				aver::verify(TextStoreVersion() != versionBeforeQueue,
					"执行后版本号必须变化，平台层靠它发现宿主改过文本（等长替换也要能发现）");
				SetHostEditSink({});
				TsfSetTextStoreActive(false);
				Undo();
				aver::verify(TextLength() == textBefore,
					"自检收尾：文本必须回到自检前的长度");''', 'selftest')

# 1.8 成员类型别名 + deque 头
sub('''		class TextInput final : public UIComponent {
		public:''',
'''		class TextInput final : public UIComponent {
		public:
			using HostEditSink = std::function<void()>;''', 'sink typedef')

if '#include <deque>' not in txt:
    sub('#include <functional>', '#include <deque>\n#include <functional>', 'deque include')

save(p, txt, bom, crlf)
print('ok text_input.hpp')
print('STEP1 DONE')