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

# 1) ITfEditSession 包装：TSF 授予文档锁后回调 DoEditSession
sub('''	class SimpleTextStore final : public ITextStoreACP, public ITfContextOwnerCompositionSink {''',
'''	// 最小的 ITfEditSession：应用层想改文档时不能自己抢锁，只能通过
	// ITfContext::RequestEditSession 申请编辑会话；TSF 授予文档锁后会回调
	// DoEditSession，宿主编辑就在这一刻、这把锁里执行。
	// COM 对象必须靠引用计数分配，这里用 ComPtr + Attach 接管所有权。
	class TextStoreEditSession final : public ITfEditSession {
	public:
		explicit TextStoreEditSession(std::function<void()> apply) : apply_(std::move(apply)) {}

		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
			if (!ppv) return E_INVALIDARG;
			if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfEditSession)) {
				*ppv = static_cast<ITfEditSession*>(this);
				AddRef();
				return S_OK;
			}
			*ppv = nullptr;
			return E_NOINTERFACE;
		}
		ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
		ULONG STDMETHODCALLTYPE Release() override {
			const ULONG r = --ref_;
			if (!r) {
				delete this;
			}
			return r;
		}
		HRESULT STDMETHODCALLTYPE DoEditSession(TfEditCookie) override {
			// 此刻文档锁在 TSF 手里，且调用点在 TSF 线程上：宿主编辑在这里落地。
			if (apply_) {
				apply_();
			}
			return S_OK;
		}

	private:
		std::atomic<ULONG> ref_{ 1 };
		std::function<void()> apply_;
	};

	class SimpleTextStore final : public ITextStoreACP, public ITfContextOwnerCompositionSink {''', 'edit session class')

# 2) 成员：复用的编辑会话对象
sub('''		ui_detail::TextInput* textInput_ = nullptr;''',
'''		ui_detail::TextInput* textInput_ = nullptr;
		// 复用一个编辑会话对象：它只有"执行排队编辑"这一件事，生命周期跟 store 走。
		ComPtr<TextStoreEditSession> hostEditSession_;''', 'session member')

# 3) RunHostEditSession：走 RequestEditSession
sub('''			// 宿主编辑也走 TSF 的编辑链路：申请写锁 → 会话里落地（见 RequestLock）。
			ui_detail::TextInput* input = textInput_;
			HRESULT sessionHr = S_OK;
			const HRESULT hr = service.Context()->RequestLock(TS_LF_READWRITE | TS_LF_ASYNC, &sessionHr);
			service.Trace(std::format("host-edit session hr=0x{:08X} session=0x{:08X} tid={} tsfTid={} pending={}",
				static_cast<unsigned>(hr), static_cast<unsigned>(sessionHr),
				static_cast<unsigned>(GetCurrentThreadId()),
				static_cast<unsigned>(service.TsfThreadId()),
				input && input->HasPendingHostEdits()));''',
'''			// 宿主编辑也走 TSF 的编辑链路：申请编辑会话（异步、不阻塞），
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
				input && input->HasPendingHostEdits()));''', 'request edit session')

# 4) TextService::ClientId()
sub('''		[[nodiscard]] ITfContext* Context() const { return context_.Get(); }''',
'''		[[nodiscard]] ITfContext* Context() const { return context_.Get(); }
		[[nodiscard]] TfClientId ClientId() const { return clientId_; }''', 'ClientId accessor')

save(p, txt, bom, crlf)
print('STEP F DONE')