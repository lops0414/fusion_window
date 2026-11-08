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

p = 'include/platform/text_service.hpp'
txt, bom, crlf = load(p)

def sub(old, new, name, expect=1):
    global txt
    n = txt.count(old)
    if n != expect:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

# 把"申请编辑会话"换成"在 TSF 线程、会话之外落地"
old = '''			TextService& service = TextService::Instance();
			if (!service.Context()) {
				// 没绑 TSF：就地执行（纯本地控件路径，不经过 TSF 也不需要通知）。
				textInput_->ApplyPendingHostEdits();
				return;
			}
			// 宿主编辑也走 TSF 的编辑链路：申请编辑会话（异步、不阻塞），
			// TSF 授予文档锁后回调 DoEditSession，编辑在锁里落地。
			if (!hostEditSession_) {
				hostEditSession_.Attach(new TextStoreEditSession([this] {
					if (textInput_) {
						textInput_->ApplyPendingHostEdits();
					}
				}));
			}
			ui_detail::TextInput* input = textInput_;
			HRESULT sessionHr = S_OK;
			const HRESULT hr = service.Context()->RequestEditSession(
				service.ClientId(), hostEditSession_.Get(), TF_ES_READWRITE | TF_ES_ASYNC, &sessionHr);
			service.Trace(std::format("host-edit session hr=0x{:08X} session=0x{:08X} tid={} tsfTid={} pending={}",
				static_cast<unsigned>(hr), static_cast<unsigned>(sessionHr),
				static_cast<unsigned>(GetCurrentThreadId()),
				static_cast<unsigned>(service.TsfThreadId()),
				input && input->HasPendingHostEdits()));'''
new = '''			// 宿主编辑全部在 TSF 线程、且不在任何文档锁会话里落地：
			//   * 渲染线程只入队，绝不自己改 text_（避免和 TSF 回调并发改同一份文档）；
			//   * TSF 正在会话里（locked_）时先不动，会话结束的 RequestLock 尾部会再投递；
			//   * 合成期间不动（见上面的 compositionActive_ 分支）。
			// 落地之后再走 ReportHostEdits 把改动报给输入法——报告只在锁外、TSF 线程上发。
			ui_detail::TextInput* input = textInput_;
			const size_t appliedBefore = input->TextStoreVersion();
			if (input) {
				input->ApplyPendingHostEdits();
			}
			TextService::Instance().Trace(std::format(
				"host-edit applied tid={} tsfTid={} version={}->{} pending={}",
				static_cast<unsigned>(GetCurrentThreadId()),
				static_cast<unsigned>(TextService::Instance().TsfThreadId()),
				static_cast<unsigned long long>(appliedBefore),
				static_cast<unsigned long long>(input ? input->TextStoreVersion() : 0),
				input && input->HasPendingHostEdits()));'''
sub(old, new, 'apply on tsf thread')

# 删掉不再需要的编辑会话类与成员（保持代码干净）
i = txt.find('	// 最小的 ITfEditSession：应用层想改文档时不能自己抢锁')
j = txt.find('	class SimpleTextStore final : public ITextStoreACP')
if i < 0 or j < 0 or j <= i:
    print('MISS session class region', i, j); sys.exit(1)
txt = txt[:i] + txt[j:]
print('ok drop edit session class')

sub('''		// 复用一个编辑会话对象：它只有"执行排队编辑"这一件事，生命周期跟 store 走。
		ComPtr<TextStoreEditSession> hostEditSession_;
''', '', 'drop session member')

save(p, txt, bom, crlf)
print('STEP G DONE')