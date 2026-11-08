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

def sub(old, new, name, expect=1):
    global txt
    n = txt.count(old)
    if n != expect:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

# ---------- 调用点：Ctrl+X ----------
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

# ---------- Ctrl+V ----------
sub('''					case 'V':
					case 'v':
						InsertText(GetClipboardText());
						return;''',
'''					case 'V':
					case 'v':
						RequestHostEditLocked(HostEdit{ HostEdit::Kind::Insert, GetClipboardText() });
						return;''', 'ctrl+v')

# ---------- Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y ----------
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

# ---------- VK_BACK / VK_DELETE ----------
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
					break;''', 'vk back/delete')

# ---------- OnChar ----------
sub('''				if (ch == L'\\r') {
					if (multiline_) {
						InsertText(L"\\n");
					}
					return;
				}''',
'''				if (ch == L'\\r') {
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

# ---------- 去掉剩余 MarkHostTextEdit ----------
sub('''				const size_t removedEnd = start + SelectionLength();
				text_.erase(start, SelectionLength());
				MarkHostTextEdit(start, removedEnd, start);''',
'''				text_.erase(start, SelectionLength());''', 'deletesel')

sub('''				text_.replace(record.start, record.inserted.size(), record.removed);
				MarkHostTextEdit(record.start, record.start + record.inserted.size(),
					record.start + record.removed.size());''',
'''				text_.replace(record.start, record.inserted.size(), record.removed);''', 'undo')

sub('''				text_.replace(record.start, record.removed.size(), record.inserted);
				MarkHostTextEdit(record.start, record.start + record.removed.size(),
					record.start + record.inserted.size());''',
'''				text_.replace(record.start, record.removed.size(), record.inserted);''', 'redo')

sub('''				text_.replace(start, length, replacement.data(), replacement.size());
				MarkHostTextEdit(start, start + length, start + replacement.size());''',
'''				text_.replace(start, length, replacement.data(), replacement.size());''', 'replace')

sub('''				const size_t previousLength = text_.size();
				text_.assign(text.begin(), text.end());
				MarkHostTextEdit(0, previousLength, text_.size());''',
'''				text_.assign(text.begin(), text.end());''', 'setstate')

# ---------- 自检场景 4 改写 ----------
old_selftest_start = '				// 场景 4：宿主侧改文本必须留下待补的通知区间。'
i = txt.find(old_selftest_start)
j = txt.find('				Undo();\n				aver::verify(TextLength() == textBefore,', i) if i >= 0 else -1
if i < 0 or j < 0:
    print('MISS selftest region', i, j); sys.exit(1)
new_block = '''				// 场景 4：宿主编辑必须"入队 → 文档锁会话里执行"，不能就地改内存。
				// 接了 TSF 时按键只入队；平台层在锁会话里调 ApplyPendingHostEdits 落地。
				const size_t lengthBeforeQueue = TextLength();
				const uint64_t versionBeforeQueue = TextStoreVersion();
				int requests = 0;
				SetTsfTextStoreActive(true);
				SetHostEditSink([&requests] { ++requests; });
				RequestHostEditLocked(HostEdit{ HostEdit::Kind::Insert, L"x" });
				aver::verify(HasPendingHostEdits(),
					"接了 TSF 时宿主插入必须只入队：在按键回调里直接改 text_ 就又成了绕开 TSF 的旁路");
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
					"执行后版本号必须变化：平台层靠它发现宿主改过文本（等长替换也要能发现）");
				SetHostEditSink({});
				SetTsfTextStoreActive(false);
'''
txt = txt[:i] + new_block + txt[j:]
print('ok selftest region')

save()
print('STEP B DONE')