#pragma once
// TSF（ITextStoreACP）桥。
// 原先这段代码只存在于主程序 main.cpp 里，导致其它宿主（例如控件画廊）完全没有
// IME 支持：弹不出候选窗、TSF 快捷键无效、插入符位置也没人发布。
// 抽到这里之后，任何用 platform/ui_window.hpp 的程序都会自动获得一致的 IME 行为。

#include <windows.h>
#include <msctf.h>
#include <imm.h>
#include <wrl/client.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "ui/core/ui_component.hpp"
#include "ui/components/text_input.hpp"
#include "ui/core/host.hpp"

namespace fusion::platform::detail {

using Microsoft::WRL::ComPtr;
namespace ui_detail = fusion::ui::detail;
using fusion::ui::kWmAppSyncTextStoreState;

// 原 main.cpp 里的 IME 跟踪日志。库内不落盘，保留空实现以维持原有调用点。
// IME 链路诊断日志：设置环境变量 FUSION_TSF_LOG=<文件路径> 后开启，
// 不设置时零开销、不碰文件系统。排查"候选框不弹 / 位置不对"时用它取证。
inline void AppendImeTrace(const std::string& message) {
	static const wchar_t* const path = _wgetenv(L"FUSION_TSF_LOG");
	if (!path || !*path) {
		return;
	}
	FILE* file = nullptr;
	// 必须用二进制模式：ccs=UTF-8 是文本模式流，fputs 在 debug CRT 里会直接断言失败
	// （appcrt\stdio\fputs.cpp 的 _tm_unicode_safe 检查），整个进程当场崩掉。
	if (_wfopen_s(&file, path, L"ab") != 0 || !file) {
		return;
	}
	std::fwrite(message.data(), 1, message.size(), file);
	std::fputc('\n', file);
	std::fclose(file);
}

// TSF: ITextStoreACP 最小完整实现
// 让微软拼音等 TSF 输入法能通过 GetTextExt 获取光标物理屏幕坐标
// 对应标准 EDIT 控件内部的 ITextStoreACP 实现
// =========================================================
inline ITfThreadMgr*   g_TfThreadMgr   = nullptr;
inline TfClientId      g_TfClientId    = TF_CLIENTID_NULL;
inline ITfDocumentMgr* g_TfDocMgr      = nullptr;
inline ITfContext*     g_TfCtx         = nullptr;
TfEditCookie    g_TfEditCookie  = 0;
inline HWND            g_TsfAssociatedHwnd = nullptr;
inline DWORD g_TfCompositionCookie = 0;

class SimpleTextStore final : public ITextStoreACP, public ITfContextOwnerCompositionSink {
public:
	HWND  hwnd_;
	ULONG ref_{ 1 };
	ComPtr<ITextStoreACPSink> sink_;
	DWORD sinkMask_ = 0;
	std::function<fusion::ui::ImeCaretRect()> caretProvider_;
	bool  locked_ = false;
	DWORD pendingLockFlags_ = 0;
	ui_detail::TextInput* textInput_ = nullptr;
	// TSF 一次编辑会连续触发文本/选区/布局三类通知。若每次都投递同步消息，
	// 同一次编辑会被重复同步多次，而每次同步都会让内容层失效并整层重录。
	// 这里用"已排队"标志合并，等消费端取走消息后再允许下一次投递。
	mutable std::atomic<bool> syncPosted_{ false };

	void PostTextStoreSync() const {
		if (!hwnd_) {
			return;
		}
		if (syncPosted_.exchange(true, std::memory_order_acq_rel)) {
			return;
		}
		// 投递失败时立刻回滚标志，否则后续同步会被永久吞掉。
		if (!PostMessageW(hwnd_, kWmAppSyncTextStoreState, 0, 0)) {
			syncPosted_.store(false, std::memory_order_release);
		}
	}

public:
	void MarkSyncConsumed() {
		syncPosted_.store(false, std::memory_order_release);
	}

	explicit SimpleTextStore(HWND h) : hwnd_(h) {}

	// 公开供外部通知 TSF 状态变化
	void NotifySelectionChange() {
		if (sink_ && (sinkMask_ & TS_AS_SEL_CHANGE)) {
			sink_->OnSelectionChange();
		}
	}

	void NotifyLayoutChange() {
		if (sink_ && (sinkMask_ & TS_AS_LAYOUT_CHANGE)) {
			sink_->OnLayoutChange(TS_LC_CHANGE, 0);
		}
	}

	void NotifyTextChange(const fusion::ui::SharedTextStoreChange& change) {
		if (sink_ && (sinkMask_ & TS_AS_TEXT_CHANGE)) {
			TS_TEXTCHANGE textChange{};
			textChange.acpStart = change.start;
			textChange.acpOldEnd = change.oldEnd;
			textChange.acpNewEnd = change.newEnd;
			sink_->OnTextChange(0, &textChange);
		}
	}

	void BindTextInput(ui_detail::TextInput* ti) {
		// 只设置新指针：textInput_ 是裸指针，旧输入框在切页时可能已经销毁，
		// 对它回调等于悬垂访问，会直接破坏堆内存。
		textInput_ = ti;
		if (ti) {
			ti->SetTsfTextStoreActive(true);
		}
		detail::AppendImeTrace(std::format("BindTextInput ti={} prev-null={}", static_cast<const void*>(ti), ti ? 0 : 1));
		// 聚焦瞬间的 IME 上下文状态：open=0 表示输入法在本窗口是关的，
		// 那字母就会直接落进输入框而不进入组合——这正是"打不出中文"的样子。
		if (hwnd_ && ti) {
			if (HIMC himc = ImmGetContext(hwnd_)) {
				DWORD conversion = 0;
				DWORD sentence = 0;
				ImmGetConversionStatus(himc, &conversion, &sentence);
				detail::AppendImeTrace(std::format("聚焦后 IME state open={} conv=0x{:X}",
					ImmGetOpenStatus(himc) ? 1 : 0, static_cast<unsigned>(conversion)));
				ImmReleaseContext(hwnd_, himc);
			}
		}
	}

	// TSF 存储是否绑定到了具体输入框。没绑定时 GetText / GetSelection 一律拿不到
	// 内容，输入法无法定位组合串，候选框不会弹——但整个链路不会报错，属于静默失效。
	bool HasBoundInput() const { return textInput_ != nullptr; }

	// TSF 是否已通过 AdviseSink 订阅本存储。为 false 时 RequestLock 一律失败，
	// 输入法连文档锁都拿不到，候选框和快捷键全部失效。
	bool HasSink() const { return sink_ != nullptr; }

	// 测试专用：把「模拟一次 TSF 合成」转发给输入框。
	void SimulateComposition() {
		if (textInput_) {
			textInput_->SimulateTsfComposition(L"nihao", L"你好");
		}
	}

	// IUnknown
	ULONG STDMETHODCALLTYPE AddRef()  override { return ++ref_; }
	ULONG STDMETHODCALLTYPE Release() override { ULONG r = --ref_; if (!r) delete this; return r; }
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
		if (!ppv) return E_INVALIDARG;
		if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITextStoreACP)) {
			*ppv = static_cast<ITextStoreACP*>(this);
			AddRef();
			return S_OK;
		}
		if (IsEqualIID(riid, IID_ITfContextOwnerCompositionSink)) {
			*ppv = static_cast<ITfContextOwnerCompositionSink*>(this);
			AddRef();
			return S_OK;
		}
		*ppv = nullptr; return E_NOINTERFACE;
	}

	// TSF 订阅通知
	HRESULT STDMETHODCALLTYPE AdviseSink(REFIID riid, IUnknown* punk, DWORD dwMask) override {
		if (!IsEqualIID(riid, IID_ITextStoreACPSink)) return E_INVALIDARG;
		ComPtr<ITextStoreACPSink> s;
		if (FAILED(punk->QueryInterface(IID_PPV_ARGS(&s)))) return E_UNEXPECTED;
		sink_ = s; sinkMask_ = dwMask;
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE UnadviseSink(IUnknown*) override {
		sink_.Reset(); sinkMask_ = 0; return S_OK;
	}

	HRESULT STDMETHODCALLTYPE RequestLock(DWORD dwLockFlags, HRESULT* phrSession) override {
		if (!phrSession) return E_INVALIDARG;
		AppendImeTrace(std::format("RequestLock flags=0x{:X} locked={} sink={}", dwLockFlags, locked_ ? 1 : 0, sink_ ? 1 : 0));
		if (!sink_) {
			*phrSession = E_FAIL;
			return S_OK;
		}
		if (locked_) {
			pendingLockFlags_ |= dwLockFlags;
			if ((pendingLockFlags_ & TS_LF_READWRITE) != 0) {
				pendingLockFlags_ &= ~TS_LF_READ;
			}
			*phrSession = TS_S_ASYNC;
			return S_OK;
		}
		DWORD lockFlags = dwLockFlags;
		do {
			locked_ = true;
			pendingLockFlags_ = 0;
			*phrSession = sink_->OnLockGranted(lockFlags);
			locked_ = false;
			lockFlags = pendingLockFlags_;
		} while (lockFlags != 0);
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE GetStatus(TS_STATUS* p) override {
		if (!p) return E_INVALIDARG;
		p->dwDynamicFlags = 0;
		p->dwStaticFlags = TS_SS_NOHIDDENTEXT;
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE QueryInsert(LONG s, LONG e, ULONG, LONG* rs, LONG* re) override {
		const LONG len = textInput_ ? static_cast<LONG>(textInput_->TextLength()) : 0;
		const LONG start = (std::clamp)((std::min)(s, e), 0L, len);
		const LONG end = (std::clamp)((std::max)(s, e), 0L, len);
		if (rs) *rs = start;
		if (re) *re = end;
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE GetSelection(ULONG, ULONG cnt, TS_SELECTION_ACP* pSel, ULONG* pFetched) override {
		detail::AppendImeTrace(std::format("GetSelection cnt={} locked={} bound={}", cnt, locked_ ? 1 : 0, textInput_ ? 1 : 0));
		if (!pSel || !pFetched) return E_INVALIDARG;
		if (!locked_) return TS_E_NOLOCK;
		if (cnt == 0) { *pFetched = 0; return S_OK; }
		if (!textInput_) {
			*pFetched = 0;
			return TS_E_NOLOCK;
		}
		auto r = textInput_->LockRead();
		const LONG anchor = static_cast<LONG>(r.Anchor());
		const LONG caret = static_cast<LONG>(r.Caret());
		pSel[0].acpStart = (std::min)(anchor, caret);
		pSel[0].acpEnd = (std::max)(anchor, caret);
		pSel[0].style.ase = caret < anchor ? TS_AE_START : TS_AE_END;
		pSel[0].style.fInterimChar = FALSE;
		*pFetched = 1;
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE SetSelection(ULONG count, const TS_SELECTION_ACP* selection) override {
		if (!locked_) return TS_E_NOLOCK;
		if (count == 0 || !selection) return E_INVALIDARG;
		const LONG anchor = selection[0].style.ase == TS_AE_START ? selection[0].acpEnd : selection[0].acpStart;
		const LONG caret = selection[0].style.ase == TS_AE_START ? selection[0].acpStart : selection[0].acpEnd;
		if (textInput_) {
			textInput_->TsfSetSelection(anchor, caret);
		}
		PostTextStoreSync();
		NotifySelectionChange();
		NotifyLayoutChange();
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE GetText(LONG acpStart, LONG acpEnd, WCHAR* plainText, ULONG plainTextCapacity, ULONG* plainTextCopied,
		TS_RUNINFO* runInfo, ULONG runInfoCapacity, ULONG* runInfoCopied, LONG* nextAcp) override {
		detail::AppendImeTrace(std::format("GetText start={} end={} locked={} bound={}", acpStart, acpEnd, locked_ ? 1 : 0, textInput_ ? 1 : 0));
		if (!locked_) return TS_E_NOLOCK;
		if (!textInput_) {
			if (plainTextCopied) *plainTextCopied = 0;
			if (runInfoCopied) *runInfoCopied = 0;
			if (nextAcp) *nextAcp = 0;
			return S_OK;
		}
		auto r = textInput_->LockRead();
		const LONG total = static_cast<LONG>(r.Length());
		const LONG start = (std::clamp)(acpStart, 0L, total);
		const LONG end = acpEnd < 0 ? total : (std::clamp)(acpEnd, 0L, total);
		const LONG orderedStart = (std::min)(start, end);
		const LONG orderedEnd = (std::max)(start, end);
		const ULONG available = static_cast<ULONG>(orderedEnd - orderedStart);
		const ULONG copied = plainText && plainTextCapacity > 0 ? (std::min)(available, plainTextCapacity) : 0;
		if (copied > 0) {
			wmemcpy(plainText, r.Text().data() + orderedStart, copied);
		}
		if (plainTextCopied) *plainTextCopied = copied;
		if (runInfoCopied) *runInfoCopied = 0;
		// runInfo 只描述"本次实际复制出去的字符"，nextAcp 也必须只前进 copied；
		// 若这里报 available / 直接跳到 orderedEnd，当可用文本超过 plainTextCapacity
		// 时调用方会误以为整段都拿到了，TSF 在大文本上会因此陷入反复重读的卡死状态。
		if (runInfo && runInfoCapacity > 0 && copied > 0) {
			runInfo[0].type = TS_RT_PLAIN;
			runInfo[0].uCount = copied;
			if (runInfoCopied) *runInfoCopied = 1;
		}
		if (nextAcp) *nextAcp = orderedStart + static_cast<LONG>(copied);
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE SetText(DWORD, LONG start, LONG end, const WCHAR* text, ULONG length, TS_TEXTCHANGE* p) override {
		detail::AppendImeTrace(std::format("SetText start={} end={} len={} locked={}", start, end, length, locked_ ? 1 : 0));
		if (!locked_) return TS_E_NOLOCK;
		const auto change = textInput_
			? textInput_->TsfReplaceRange(start, end, (text && length) ? std::wstring_view(text, length) : std::wstring_view())
			: fusion::ui::SharedTextStoreChange{ start, end, start + static_cast<LONG>(length) };
		if (p) {
			p->acpStart = change.start;
			p->acpOldEnd = change.oldEnd;
			p->acpNewEnd = change.newEnd;
		}
		if (fusion::ui::g_TextStoreCompositionActive.load(std::memory_order_relaxed)) {
			fusion::ui::g_TextStoreCompositionEnd.store(change.newEnd, std::memory_order_relaxed);
		}
		PostTextStoreSync();
		NotifyTextChange(change);
		NotifySelectionChange();
		NotifyLayoutChange();
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE GetFormattedText(LONG, LONG, IDataObject**) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE GetEmbedded(LONG, REFGUID, REFIID, IUnknown**) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE QueryInsertEmbedded(const GUID*, const FORMATETC*, BOOL* p) override {
		if (p) *p = FALSE; return S_OK;
	}
	HRESULT STDMETHODCALLTYPE InsertEmbedded(DWORD, LONG, LONG, IDataObject*, TS_TEXTCHANGE*) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE InsertTextAtSelection(DWORD flags, const WCHAR* text, ULONG length, LONG* ps, LONG* pe, TS_TEXTCHANGE* p) override {
		detail::AppendImeTrace(std::format("InsertTextAtSelection flags=0x{:X} len={} bound={}", flags, length, textInput_ ? 1 : 0));
		if (!locked_) return TS_E_NOLOCK;
		LONG start = 0;
		LONG end = 0;
		if (textInput_) {
			auto r = textInput_->LockRead();
			start = static_cast<LONG>(r.SelectionStart());
			end = static_cast<LONG>(r.SelectionStart() + r.SelectionLength());
		}
		if (ps) *ps = start;
		if (pe) *pe = start + static_cast<LONG>(length);
		if ((flags & TS_IAS_QUERYONLY) != 0) {
			if (p) {
				p->acpStart = start;
				p->acpOldEnd = end;
				p->acpNewEnd = start + static_cast<LONG>(length);
			}
			return S_OK;
		}
		const auto change = textInput_
			? textInput_->TsfReplaceRange(start, end, (text && length) ? std::wstring_view(text, length) : std::wstring_view())
			: fusion::ui::SharedTextStoreChange{ start, end, start + static_cast<LONG>(length) };
		if (ps) *ps = change.start;
		if (pe) *pe = change.newEnd;
		if (p) {
			p->acpStart = change.start;
			p->acpOldEnd = change.oldEnd;
			p->acpNewEnd = change.newEnd;
		}
		if (fusion::ui::g_TextStoreCompositionActive.load(std::memory_order_relaxed)) {
			fusion::ui::g_TextStoreCompositionEnd.store(change.newEnd, std::memory_order_relaxed);
		}
		PostTextStoreSync();
		NotifyTextChange(change);
		NotifySelectionChange();
		NotifyLayoutChange();
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE InsertEmbeddedAtSelection(DWORD, IDataObject*, LONG*, LONG*, TS_TEXTCHANGE*) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE RequestSupportedAttrs(DWORD, ULONG, const TS_ATTRID*) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE RequestAttrsAtPosition(LONG, ULONG, const TS_ATTRID*, DWORD) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE RequestAttrsTransitioningAtPosition(LONG, ULONG, const TS_ATTRID*, DWORD) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE FindNextAttrTransition(LONG, LONG, ULONG, const TS_ATTRID*, DWORD,
		LONG* pn, BOOL* pf, LONG* po) override {
		if (pn) *pn = 0; if (pf) *pf = FALSE; if (po) *po = 0; return S_OK;
	}
	HRESULT STDMETHODCALLTYPE RetrieveRequestedAttrs(ULONG, TS_ATTRVAL*, ULONG* p) override {
		if (p) *p = 0; return S_OK;
	}

	HRESULT STDMETHODCALLTYPE GetEndACP(LONG* p) override {
		if (!p) return E_INVALIDARG;
		*p = textInput_ ? static_cast<LONG>(textInput_->TextLength()) : 0;
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE GetActiveView(TsViewCookie* p) override { if (p) *p = 1; return S_OK; }
	HRESULT STDMETHODCALLTYPE GetACPFromPoint(TsViewCookie, const POINT*, DWORD, LONG* p) override {
		if (!p) return E_INVALIDARG;
		*p = textInput_ ? static_cast<LONG>(textInput_->TextCaret()) : 0;
		return S_OK;
	}

	public:
			void SetCaretProvider(std::function<fusion::ui::ImeCaretRect()> provider) {
				caretProvider_ = std::move(provider);
			}

	HRESULT STDMETHODCALLTYPE GetTextExt(TsViewCookie, LONG, LONG, RECT* prc, BOOL* pfClipped) override {
		if (!prc || !pfClipped) return E_INVALIDARG;
		if (!locked_) return TS_E_NOLOCK;
		*pfClipped = FALSE;
				const fusion::ui::ImeCaretRect caret = caretProvider_
					? caretProvider_()
					: fusion::ui::ImeCaretRect{};
				if (caret.valid) {
					LONG x = caret.screenX;
					LONG y = caret.screenY;
					LONG h = (std::max)(1L, static_cast<LONG>(caret.lineHeight));
			prc->left = x; prc->top = y; prc->right = x + 2; prc->bottom = y + h + fusion::ui::detail::TextInput::CandidateWindowUnderlineSpacingPx();
			AppendImeTrace(std::format("GetTextExt caret-valid rect=({},{}-{},{})", prc->left, prc->top, prc->right, prc->bottom));
			return S_OK;
		}
		AppendImeTrace("GetTextExt no-layout");
		SetRectEmpty(prc);
		return TS_E_NOLAYOUT;
	}
	HRESULT STDMETHODCALLTYPE GetScreenExt(TsViewCookie, RECT* prc) override {
		if (!prc) return E_INVALIDARG; GetWindowRect(hwnd_, prc); return S_OK;
	}
	HRESULT STDMETHODCALLTYPE GetWnd(TsViewCookie, HWND* p) override {
		if (!p) return E_INVALIDARG; *p = hwnd_; return S_OK;
	}

	HRESULT STDMETHODCALLTYPE OnStartComposition(ITfCompositionView*, BOOL* pfOk) override {
		if (pfOk) *pfOk = TRUE;
		LONG caret = 0;
		if (textInput_) {
			auto r = textInput_->LockRead();
			caret = static_cast<LONG>(r.Caret());
		}
		fusion::ui::g_TextStoreCompositionActive.store(true, std::memory_order_relaxed);
		fusion::ui::g_TextStoreCompositionStart.store(caret, std::memory_order_relaxed);
		fusion::ui::g_TextStoreCompositionEnd.store(caret, std::memory_order_relaxed);
		// 通知输入框：合成开始。合成期间的 TSF 写入不进撤销栈。
		if (textInput_) textInput_->TsfCompositionStarted();
		PostTextStoreSync();
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE OnUpdateComposition(ITfCompositionView*, ITfRange*) override {
		PostTextStoreSync();
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE OnEndComposition(ITfCompositionView*) override {
		fusion::ui::g_TextStoreCompositionActive.store(false, std::memory_order_relaxed);
		// 合成结束：把整段合成合并成一条撤销记录，撤销一次就能去掉上屏内容。
		if (textInput_) textInput_->TsfCompositionEnded();
		PostTextStoreSync();
		return S_OK;
	}
};
inline SimpleTextStore* g_TextStore = nullptr;

void NotifyTsfLayoutChange() {
	if (g_TextStore) g_TextStore->NotifyLayoutChange();
}

void NotifyTsfSelectionChange() {
	if (g_TextStore) g_TextStore->NotifySelectionChange();
}

// 初始化失败的 HRESULT，供宿主和自检定位"IME 为什么没起来"。
inline HRESULT g_TfInitError = S_OK;

void InitTsf(HWND hwnd) {
	// SDK 26100 无 msctf.lib，使用 CoCreateInstance
	HRESULT hr = CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER,
		IID_PPV_ARGS(&g_TfThreadMgr));
	if (FAILED(hr) || !g_TfThreadMgr) { g_TfInitError = FAILED(hr) ? hr : E_FAIL; return; }
	hr = g_TfThreadMgr->Activate(&g_TfClientId);
	if (FAILED(hr)) { g_TfInitError = hr; return; }
	hr = g_TfThreadMgr->CreateDocumentMgr(&g_TfDocMgr);
	if (FAILED(hr) || !g_TfDocMgr) { g_TfInitError = FAILED(hr) ? hr : E_FAIL; return; }
	// 传入 ITextStoreACP 作为 punk，让 TSF 通过完整协议查询光标矩形
	g_TextStore = new SimpleTextStore(hwnd);
	if (FAILED(g_TfDocMgr->CreateContext(g_TfClientId, 0,
		static_cast<ITextStoreACP*>(g_TextStore),
		&g_TfCtx, &g_TfEditCookie)) || !g_TfCtx) {
		g_TextStore->Release(); g_TextStore = nullptr;
		return;
	}
	g_TfDocMgr->Push(g_TfCtx);

	ComPtr<ITfSource> source;
	if (SUCCEEDED(g_TfCtx->QueryInterface(IID_PPV_ARGS(&source)))) {
		source->AdviseSink(IID_ITfContextOwnerCompositionSink, static_cast<ITfContextOwnerCompositionSink*>(g_TextStore), &g_TfCompositionCookie);
	}

	ITfDocumentMgr* prev = nullptr;
	if (SUCCEEDED(g_TfThreadMgr->AssociateFocus(hwnd, g_TfDocMgr, &prev)))
		g_TsfAssociatedHwnd = hwnd;
	if (prev) prev->Release();
}

void UninitTsf() {
	if (g_TfCtx && g_TfCompositionCookie) {
		ComPtr<ITfSource> source;
		if (SUCCEEDED(g_TfCtx->QueryInterface(IID_PPV_ARGS(&source)))) {
			source->UnadviseSink(g_TfCompositionCookie);
		}
		g_TfCompositionCookie = 0;
	}

	if (g_TfThreadMgr && g_TsfAssociatedHwnd) {
		ITfDocumentMgr* prev = nullptr;
		g_TfThreadMgr->AssociateFocus(g_TsfAssociatedHwnd, nullptr, &prev);
		if (prev) prev->Release();
		g_TsfAssociatedHwnd = nullptr;
	}
	if (g_TextStore) { g_TextStore->Release(); g_TextStore = nullptr; }
	if (g_TfCtx)    { g_TfCtx->Release();    g_TfCtx = nullptr; }
	if (g_TfDocMgr) { g_TfDocMgr->Release(); g_TfDocMgr = nullptr; }
	if (g_TfThreadMgr) { g_TfThreadMgr->Deactivate(); g_TfThreadMgr->Release(); g_TfThreadMgr = nullptr; }
	g_TfClientId    = TF_CLIENTID_NULL;
	g_TfEditCookie  = 0;
}

}  // namespace fusion::platform::detail

namespace fusion::platform {

// 每个窗口在创建后调用一次；销毁前调用 ShutDownTextService()。
inline void InitTextService(HWND hwnd) { detail::InitTsf(hwnd); }
inline void ShutDownTextService() { detail::UninitTsf(); }

// TSF 是否真的建立起来了。宿主和自检都用它判断"IME 这条路通不通"，
// 而不是等用户打字时才发现候选窗弹不出来。
inline bool TextServiceReady() { return detail::g_TfThreadMgr != nullptr; }

// 窗口获得键盘焦点时把 TSF 焦点设到本窗口的文档管理器，失去焦点时清掉。
// 这一步不能省：AssociateFocus 只在窗口已有焦点时才会自动切换，若 TSF 初始化
// 晚于窗口获得焦点，焦点就永远不落在我们的文档管理器上——输入法不接管，
// 候选框不弹、TSF 快捷键全部失效，而且整条链路不会报任何错。
// 把宿主手里的插入符矩形同步给系统：建立系统插入符 + 设置 IMM32 候选窗位置。
//
// 这一步不是可选优化。IMM32 输入法（含微软拼音的兼容层）判断候选窗该出现在哪，
// 依据的是窗口的"系统插入符"位置；宿主用 DirectWrite 自绘光标，系统插入符并不存在。
// 不建它、不 SetCaretPos，候选窗就没有位置可依附——表现就是打不出中文、候选框不弹，
// 而且整条链路不报任何错。TSF 的 GetTextExt 只负责另一条路径，两者都要有。
inline void SyncImeCaretToSystem(HWND hwnd, const fusion::ui::ImeCaretRect& caret) {
	if (!hwnd) {
		return;
	}
	// 一次性记录本窗口的 IME 上下文状态。输入法"不拦截按键"时，先确认
	// 上下文是否存在、打开状态是真还是假——这决定该修上下文还是修消息。
	{
		static bool stateLogged = false;
		if (!stateLogged) {
			stateLogged = true;
			if (HIMC probe = ImmGetContext(hwnd)) {
				DWORD conversion = 0;
				DWORD sentence = 0;
				const BOOL conversionOk = ImmGetConversionStatus(probe, &conversion, &sentence);
				detail::AppendImeTrace(std::format(
					"IME state hwnd={} open={} convOk={} conv=0x{:X} assoc={}",
					static_cast<const void*>(hwnd), ImmGetOpenStatus(probe) ? 1 : 0,
					conversionOk ? 1 : 0, static_cast<unsigned>(conversion),
					ImmGetContext(hwnd) != nullptr ? 1 : 0));
				ImmReleaseContext(hwnd, probe);
			} else {
				detail::AppendImeTrace("IME state: ImmGetContext 返回 null，窗口没有 IME 上下文");
			}
		}
	}
	if (!caret.valid) {
		return;
	}
	// 1:1 对齐 demo：它是事件驱动的，只在插入符真的移动时才同步一次。
	// 每帧调 ImmSetCandidateWindow 会不停重置候选窗，候选框根本显示不出来。
	static int lastX = -1;
	static int lastY = -1;
	static int lastHeight = -1;
	if (caret.clientX == lastX && caret.clientY == lastY && caret.lineHeight == lastHeight) {
		return;
	}
	lastX = caret.clientX;
	lastY = caret.clientY;
	lastHeight = caret.lineHeight;
	const int height = (std::max)(1, static_cast<int>(caret.lineHeight));
	static bool caretCreated = false;
	static int caretHeight = 0;
	if (!caretCreated || caretHeight != height) {
		DestroyCaret();
		caretCreated = false;
		if (CreateCaret(hwnd, nullptr, 1, height)) {
			ShowCaret(hwnd);
			HideCaret(hwnd);
			caretCreated = true;
			caretHeight = height;
		}
	}
	if (caretCreated) {
		SetCaretPos(caret.clientX, caret.clientY);
	}
	// 与 demo 的 SyncImm32CandidatePosition 一致：把候选窗锚到光标下方。
	// 关键差异只在调用时机——上面已按 caret 去重，只在插入符移动时执行一次，
	// 不再每帧覆盖（每帧覆盖会把候选窗不停重置，候选框根本显示不出来）。
	if (HIMC himc = ImmGetContext(hwnd)) {
		CANDIDATEFORM form{};
		form.dwIndex = 0;
		form.dwStyle = CFS_CANDIDATEPOS;
		form.ptCurrentPos.x = caret.clientX;
		form.ptCurrentPos.y = caret.clientY + height + 4;
		ImmSetCandidateWindow(himc, &form);
		ImmReleaseContext(hwnd, himc);
	}
}

inline void FocusTextService() {
	if (detail::g_TfThreadMgr && detail::g_TfDocMgr) {
		detail::g_TfThreadMgr->SetFocus(detail::g_TfDocMgr);
		detail::AppendImeTrace("FocusTextService: SetFocus(docmgr)");
	}
}

inline void BlurTextService() {
	if (detail::g_TfThreadMgr) {
		detail::g_TfThreadMgr->SetFocus(nullptr);
		detail::AppendImeTrace("BlurTextService: SetFocus(null)");
	}
}

// TSF 存储是否已经接到某个输入框上（见 SimpleTextStore::HasBoundInput 的说明）。
inline bool TextServiceHasSink() {
	return detail::g_TextStore != nullptr && detail::g_TextStore->HasSink();
}

inline bool TextServiceBoundInput() {
	return detail::g_TextStore != nullptr && detail::g_TextStore->HasBoundInput();
}

// TSF 焦点是否已落到本进程的文档管理器：输入法能弹候选窗、TSF 快捷键能被处理的
// 前提条件。自检用它判断"输入框真的接管了输入"，而不是只建了个空壳。
inline bool TextServiceFocused() {
	ITfDocumentMgr* focused = nullptr;
	if (!detail::g_TfThreadMgr) {
		return false;
	}
	if (FAILED(detail::g_TfThreadMgr->GetFocus(&focused)) || !focused) {
		return false;
	}
	focused->Release();
	return true;
}

// 直接向文本服务查询当前插入符矩形（屏幕坐标）。
// 候选窗就是拿这个矩形定位的，所以它合法且非退化，就说明"光标位置"这条链是通的。
inline bool TextServiceQueryCaretRect(RECT* out) {
	if (!detail::g_TextStore || !out) {
		return false;
	}
	TsViewCookie view = 0;
	BOOL clipped = FALSE;
	if (FAILED(detail::g_TextStore->GetTextExt(view, 0, 0, out, &clipped))) {
		return false;
	}
	return out->right > out->left && out->bottom > out->top;
}
inline HRESULT TextServiceInitError() { return detail::g_TfInitError; }
inline void NotifyTextServiceLayoutChanged() { detail::NotifyTsfLayoutChange(); }
inline void NotifyTextServiceSelectionChanged() { detail::NotifyTsfSelectionChange(); }

}  // namespace fusion::platform

namespace fusion::platform {

// 把"插入符矩形从哪里取"接到宿主实例上：每窗口一份，多窗口不再互相覆盖。
inline bool AttachTextServiceHost(fusion::ui::DemoUiHost* host) {
	if (detail::g_TextStore && host) {
		detail::g_TextStore->SetCaretProvider([host] { return host->ImeCaret(); });
		return true;
	}
	return false;
}

}  // namespace fusion::platform
