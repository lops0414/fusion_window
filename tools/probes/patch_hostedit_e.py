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

# ---------------- text_service.hpp ----------------
p = 'include/platform/text_service.hpp'
txt, bom, crlf = load(p)

def sub(old, new, name, expect=1):
    global txt
    n = txt.count(old)
    if n != expect:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

sub('RequestHostEditReport();', 'RequestHostEditSession();', 'rename requests', 4)
sub('hostEditReportPosted_', 'hostEditPosted_', 'rename atomic uses', 1)

sub('''			if (!context_) {
				// 没绑 TSF：就地执行（纯本地控件路径，不经过 TSF 也不需要通知）。
				textInput_->ApplyPendingHostEdits();
				return;
			}
			// 宿主编辑也走 TSF 的编辑链路：申请写锁 → 会话里落地（见 RequestLock）。
			HRESULT sessionHr = S_OK;
			const HRESULT hr = context_->RequestLock(TS_LF_READWRITE | TS_LF_ASYNC, &sessionHr);
			Trace(std::format("host-edit session hr=0x{:08X} session=0x{:08X} tid={} tsfTid={}",
				static_cast<unsigned>(hr), static_cast<unsigned>(sessionHr),
				static_cast<unsigned>(GetCurrentThreadId()),
				static_cast<unsigned>(TsfThreadId())));''',
'''			TextService& service = TextService::Instance();
			if (!service.Context()) {
				// 没绑 TSF：就地执行（纯本地控件路径，不经过 TSF 也不需要通知）。
				textInput_->ApplyPendingHostEdits();
				return;
			}
			// 宿主编辑也走 TSF 的编辑链路：申请写锁 → 会话里落地（见 RequestLock）。
			ui_detail::TextInput* input = textInput_;
			HRESULT sessionHr = S_OK;
			const HRESULT hr = service.Context()->RequestLock(TS_LF_READWRITE | TS_LF_ASYNC, &sessionHr);
			service.Trace(std::format("host-edit session hr=0x{:08X} session=0x{:08X} tid={} tsfTid={} pending={}",
				static_cast<unsigned>(hr), static_cast<unsigned>(sessionHr),
				static_cast<unsigned>(GetCurrentThreadId()),
				static_cast<unsigned>(service.TsfThreadId()),
				input && input->HasPendingHostEdits()));''', 'session call via service')

save(p, txt, bom, crlf)
print('ok text_service.hpp')

# ---------------- gallery.cpp 自检 ----------------
p = 'src/gallery.cpp'
txt, bom, crlf = load(p)

old_start = '								// 宿主侧改文本必须留下待补的 TSF 通知。回归现场：回车换行、退格、'
i = txt.find(old_start)
j = txt.find('								// 复原：清空文本，免得后面的切页/滚动相位被这段长文本干扰。', i) if i >= 0 else -1
if i < 0 or j < 0:
    print('MISS gallery block', i, j); sys.exit(1)
new = '''								// 宿主编辑必须走"入队 → 文档锁会话里执行"，不能就地改内存。
								// 回归现场：宿主改完文本不通知 TSF，输入法的影子副本漂移，
								// 微软拼音把合成挂起（回车后头两键没有合成串）；反过来若在
								// 渲染线程直接回调 ITextStoreACPSink，ctfmon 会卡死。
								const size_t lengthBeforeQueue = multiInput->TextLength();
								const uint64_t versionBeforeQueue = multiInput->TextStoreVersion();
								int sessionRequests = 0;
								multiInput->SetHostEditSink([&sessionRequests] { ++sessionRequests; });
								multiInput->SetTsfTextStoreActive(true);
								multiInput->RequestHostEditForTest(fusion::ui::detail::TextInput::HostEdit{
									fusion::ui::detail::TextInput::HostEdit::Kind::Insert, L"x" });
								const bool queuedOnly = multiInput->HasPendingHostEdits()
									&& multiInput->TextLength() == lengthBeforeQueue && sessionRequests == 1;
								multiInput->ApplyPendingHostEdits();
								const bool appliedOk = !multiInput->HasPendingHostEdits()
									&& multiInput->TextLength() == lengthBeforeQueue + 1
									&& multiInput->TextStoreVersion() != versionBeforeQueue;
								multiInput->SetHostEditSink({});
								multiInput->SetTsfTextStoreActive(false);
								const bool hostEditOk = queuedOnly && appliedOk;
								log("gallery: host edit queue queuedOnly={} appliedOk={} requests={} ok={}\\n",
									queuedOnly, appliedOk, sessionRequests, hostEditOk);
								if (!hostEditOk) {
									++g_selftest.failures;
									log("gallery: selftest FAIL reason=host-edit-not-in-lock queuedOnly={} appliedOk={}\\n",
										queuedOnly, appliedOk);
								}
'''
txt = txt[:i] + new + txt[j:]
save(p, txt, bom, crlf)
print('ok gallery.cpp')
print('STEP E DONE')