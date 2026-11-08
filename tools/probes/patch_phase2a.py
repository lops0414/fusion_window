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

def patch(path, edits):
    txt, bom, crlf = load(path)
    for old, new, name, expect in edits:
        n = txt.count(old)
        if n != expect:
            print('MISS', path, name, n); sys.exit(1)
        txt = txt.replace(old, new)
        print('ok', name)
    save(path, txt, bom, crlf)

# =====================================================================
# 1) text_input.hpp：析构时解绑 + 真实增量记录
# =====================================================================
patch('include/ui/components/text_input.hpp', [
('''			using HostEditSink = std::function<void()>;''',
'''			using HostEditSink = std::function<void()>;

			// 析构钩子：平台层在绑定时注入，用来把 store 里的裸指针同步作废。
			// 不用"投递消息再解绑"——那一定晚于析构，TSF 线程会悬垂访问（切页必踩）。
			using DetachSink = std::function<void()>;

			TextInput() = default;
			~TextInput() {
				if (detachSink_) {
					detachSink_();
				}
			}

			TextInput(const TextInput&) = delete;
			TextInput& operator=(const TextInput&) = delete;''', 'detach sink decl', 1),

('''			// 平台层绑定输入框时注入：请求一次写锁会话（实现里只投递窗口消息）。
			void SetHostEditSink(HostEditSink sink) { hostEditSink_ = std::move(sink); }''',
'''			// 平台层绑定输入框时注入：请求一次写锁会话（实现里只投递窗口消息）。
			void SetHostEditSink(HostEditSink sink) { hostEditSink_ = std::move(sink); }
			void SetDetachSink(DetachSink sink) { detachSink_ = std::move(sink); }

			// 宿主侧真实改动区间：只记"自上次上报以来恰好一次编辑"的情形，
			// 多次编辑合并后区间语义会变得不合法（TSF 校验不过会 fail-fast），
			// 这时调用方回退成"整篇上报"。
			void RecordHostTextChange(size_t start, size_t oldEnd, size_t newEnd) {
				if (pendingHostChangeCount_ == 0) {
					pendingHostChange_ = fusion::ui::SharedTextStoreChange{
						static_cast<LONG>(start), static_cast<LONG>(oldEnd), static_cast<LONG>(newEnd) };
				}
				if (pendingHostChangeCount_ < 2) {
					++pendingHostChangeCount_;
				}
			}

			[[nodiscard]] bool ConsumeHostTextChange(fusion::ui::SharedTextStoreChange& out) {
				std::unique_lock lk(textMutex_);
				const bool single = pendingHostChangeCount_ == 1;
				pendingHostChangeCount_ = 0;
				if (!single) {
					return false;
				}
				out = pendingHostChange_;
				return true;
			}''', 'delta api', 1),

('''			HostEditSink hostEditSink_;''',
'''			HostEditSink hostEditSink_;
			DetachSink detachSink_;
			fusion::ui::SharedTextStoreChange pendingHostChange_{};
			int pendingHostChangeCount_ = 0;''', 'delta members', 1),

# 退格 / 删除 / 删选区 / 撤销 / 重做 / 替换：记录真实区间
('''				RecordEdit(caret_ - 1, std::wstring_view(text_).substr(caret_ - 1, 1), {}, caret_);
				text_.erase(caret_ - 1, 1);''',
'''				RecordEdit(caret_ - 1, std::wstring_view(text_).substr(caret_ - 1, 1), {}, caret_);
				text_.erase(caret_ - 1, 1);
				RecordHostTextChange(caret_ - 1, caret_, caret_ - 1);''', 'delta backspace', 1),

('''				RecordEdit(caret_, std::wstring_view(text_).substr(caret_, 1), {}, caret_);
				text_.erase(caret_, 1);''',
'''				RecordEdit(caret_, std::wstring_view(text_).substr(caret_, 1), {}, caret_);
				text_.erase(caret_, 1);
				RecordHostTextChange(caret_, caret_ + 1, caret_);''', 'delta delete', 1),

('''				text_.erase(start, SelectionLength());
				lastEditAt_ = std::chrono::steady_clock::now();''',
'''				const size_t removedEndForNotify = start + SelectionLength();
				text_.erase(start, SelectionLength());
				RecordHostTextChange(start, removedEndForNotify, start);
				lastEditAt_ = std::chrono::steady_clock::now();''', 'delta delete selection', 1),

('''				text_.replace(record.start, record.inserted.size(), record.removed);''',
'''				text_.replace(record.start, record.inserted.size(), record.removed);
				RecordHostTextChange(record.start, record.start + record.inserted.size(),
					record.start + record.removed.size());''', 'delta undo', 1),

('''				text_.replace(record.start, record.removed.size(), record.inserted);''',
'''				text_.replace(record.start, record.removed.size(), record.inserted);
				RecordHostTextChange(record.start, record.start + record.removed.size(),
					record.start + record.inserted.size());''', 'delta redo', 1),

('''				text_.replace(start, length, replacement.data(), replacement.size());''',
'''				text_.replace(start, length, replacement.data(), replacement.size());
				RecordHostTextChange(start, start + length, start + replacement.size());''', 'delta replace', 1),
])

print('PATCH A DONE')