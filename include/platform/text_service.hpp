#pragma once
// TSF（ITextStoreACP）桥。
// 原先这段代码只存在于主程序 main.cpp 里，导致其它宿主（例如控件画廊）完全没有
// IME 支持：弹不出候选窗、TSF 快捷键无效、插入符位置也没人发布。
// 抽到这里之后，任何用 platform/ui_window.hpp 的程序都会自动获得一致的 IME 行为。
//
// 结构约定（2026-11 重构）：
//   * 全部状态与操作收进 `TextService` 单例，**不再有文件作用域全局变量**；
//   * `SimpleTextStore` 是不可复制的 COM 对象（引用计数 + 裸指针成员），
//     拷贝会直接导致重复 Release / 悬垂，因此拷贝构造与拷贝赋值一律 delete；
//   * `fusion::platform` 里的自由函数只是对外门面，一行转发到单例，不含状态。

// 多窗口接入的已知限制（单例收缩 / 两级改造 / 状态串台与接入缺失的区别）：
// 见 docs/TSF_IME.md §9。

#include <windows.h>
#include <msctf.h>
#include <imm.h>
#include <wrl/client.h>
#include <atomic>
#include <deque>
#include <format>
#include <functional>
#include <fstream>
	#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include "ui/core/ui_component.hpp"
#include "ui/components/text_input.hpp"
#include "ui/core/host.hpp"
#include "utils/console.hpp"

namespace fusion::platform::detail {

	using Microsoft::WRL::ComPtr;
	namespace ui_detail = fusion::ui::detail;
	using fusion::ui::kWmAppSyncTextStoreState;

	// 内部诊断日志转发：类在 TextService 之前定义，这里先声明，后置定义。
	void TraceImeLine(std::string_view message);

	// TSF: ITextStoreACP 最小完整实现
	// 让微软拼音等 TSF 输入法能通过 GetTextExt 获取光标物理屏幕坐标，
	// 对应标准 EDIT 控件内部的 ITextStoreACP 实现。
	class SimpleTextStore final : public ITextStoreACP, public ITfContextOwnerCompositionSink {
	public:
		// COM 对象：引用计数 + 指向输入框的裸指针 + sink 所有权。
		// 拷贝一份等于两个对象共享同一套引用计数与同一份 TSF 订阅，
		// 必然导致重复 Release 和悬垂回调，所以拷贝必须禁止。
		SimpleTextStore(const SimpleTextStore&) = delete;
		SimpleTextStore& operator=(const SimpleTextStore&) = delete;

		// 移动只在"建好但还没交给 TSF"的极短窗口里有意义（Init 里构造完立刻 CreateContext）。
		// 一旦本对象已被 TSF 引用（ref_ > 1 或 sink_ 非空），移动就是错的——
		// TSF 手里握着旧地址，移动等于把地址偷走。这里只搬运可搬运的状态，
		// 被移走的一方置为不可用，且要求调用方保证它此后不再通过旧指针访问。
		SimpleTextStore(SimpleTextStore&& other) noexcept
			: hwnd_(std::exchange(other.hwnd_, nullptr)),
			ref_(other.ref_.load(std::memory_order_relaxed)),
			sink_(std::move(other.sink_)),
			sinkMask_(std::exchange(other.sinkMask_, 0)),
			caretProvider_(std::move(other.caretProvider_)),
			locked_(std::exchange(other.locked_, false)),
			pendingLockFlags_(std::exchange(other.pendingLockFlags_, 0)),
			textInput_(std::exchange(other.textInput_, nullptr)) {
			other.ref_.store(0, std::memory_order_relaxed);
			other.syncPosted_.store(true, std::memory_order_relaxed);
		}

		SimpleTextStore& operator=(SimpleTextStore&& other) noexcept {
			if (this != &other) {
				hwnd_ = std::exchange(other.hwnd_, nullptr);
				ref_.store(other.ref_.load(std::memory_order_relaxed), std::memory_order_relaxed);
				sink_ = std::move(other.sink_);
				sinkMask_ = std::exchange(other.sinkMask_, 0);
				caretProvider_ = std::move(other.caretProvider_);
				locked_ = std::exchange(other.locked_, false);
				pendingLockFlags_ = std::exchange(other.pendingLockFlags_, 0);
				textInput_ = std::exchange(other.textInput_, nullptr);
				other.ref_.store(0, std::memory_order_relaxed);
				other.syncPosted_.store(true, std::memory_order_relaxed);
			}
			return *this;
		}

		explicit SimpleTextStore(HWND h) : hwnd_(h) {}

		[[nodiscard]] HWND Window() const { return hwnd_; }
		[[nodiscard]] bool HasBoundInput() const { return textInput_ != nullptr; }
		[[nodiscard]] bool HasSink() const { return sink_ != nullptr; }

		void MarkSyncConsumed() { syncPosted_.store(false, std::memory_order_release); }

		void NotifySelectionChange() {
			TraceImeLine(std::format("OnSelectionChange delivered (locked={})", locked_ ? 1 : 0));
			if (sink_ && (sinkMask_ & TS_AS_SEL_CHANGE)) {
				sink_->OnSelectionChange();
			}
		}

		void NotifyLayoutChange() {
			TraceImeLine(std::format("OnLayoutChange delivered (locked={})", locked_ ? 1 : 0));
			if (sink_ && (sinkMask_ & TS_AS_LAYOUT_CHANGE)) {
				sink_->OnLayoutChange(TS_LC_CHANGE, 0);
			}
		}

		void NotifyTextChange(const fusion::ui::SharedTextStoreChange& change) {
			TraceImeLine(std::format("OnTextChange delivered {}-{}-{} (locked={})",
				change.start, change.oldEnd, change.newEnd, locked_ ? 1 : 0));
			if (sink_ && (sinkMask_ & TS_AS_TEXT_CHANGE)) {
				TS_TEXTCHANGE textChange{};
				textChange.acpStart = change.start;
				textChange.acpOldEnd = change.oldEnd;
				textChange.acpNewEnd = change.newEnd;
				sink_->OnTextChange(0, &textChange);
			}
		}

		void SetCaretProvider(std::function<fusion::ui::ImeCaretRect()> provider) {
			caretProvider_ = std::move(provider);
		}

		void BindTextInput(ui_detail::TextInput* ti);

		// 测试专用：把「模拟一次 TSF 合成」转发给输入框。
		void SimulateComposition() {
			if (textInput_) {
				textInput_->SimulateTsfComposition(L"nihao", L"你好");
			}
		}

		// 测试专用：核对合成状态机（正常上屏 / Esc 取消 / 两个输入框互不影响）。
		void SelftestCompositionState() {
			if (textInput_) {
				textInput_->SelftestTsfCompositionState();
			}
		}

		// IUnknown
		ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
		ULONG STDMETHODCALLTYPE Release() override {
			const ULONG r = --ref_;
			if (!r) {
				delete this;
			}
			return r;
		}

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
			*ppv = nullptr;
			return E_NOINTERFACE;
		}

		// TSF 订阅通知
		HRESULT STDMETHODCALLTYPE AdviseSink(REFIID riid, IUnknown* punk, DWORD dwMask) override {
			if (!IsEqualIID(riid, IID_ITextStoreACPSink)) return E_INVALIDARG;
			ComPtr<ITextStoreACPSink> s;
			if (FAILED(punk->QueryInterface(IID_PPV_ARGS(&s)))) return E_UNEXPECTED;
			sink_ = s;
			sinkMask_ = dwMask;
			return S_OK;
		}

		HRESULT STDMETHODCALLTYPE UnadviseSink(IUnknown*) override {
			sink_.Reset();
			sinkMask_ = 0;
			return S_OK;
		}

		HRESULT STDMETHODCALLTYPE RequestLock(DWORD dwLockFlags, HRESULT* phrSession) override;
		HRESULT STDMETHODCALLTYPE GetStatus(TS_STATUS* p) override {
			if (!p) return E_INVALIDARG;
			p->dwDynamicFlags = 0;
			p->dwStaticFlags = TS_SS_NOHIDDENTEXT;
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE QueryInsert(LONG s, LONG e, ULONG, LONG* rs, LONG* re) override;
		HRESULT STDMETHODCALLTYPE GetSelection(ULONG, ULONG cnt, TS_SELECTION_ACP* pSel, ULONG* pFetched) override;
		HRESULT STDMETHODCALLTYPE SetSelection(ULONG count, const TS_SELECTION_ACP* selection) override;
		HRESULT STDMETHODCALLTYPE GetText(LONG acpStart, LONG acpEnd, WCHAR* plainText, ULONG plainTextCapacity, ULONG* plainTextCopied,
			TS_RUNINFO* runInfo, ULONG runInfoCapacity, ULONG* runInfoCopied, LONG* nextAcp) override;
		HRESULT STDMETHODCALLTYPE SetText(DWORD, LONG start, LONG end, const WCHAR* text, ULONG length, TS_TEXTCHANGE* p) override;
		HRESULT STDMETHODCALLTYPE GetFormattedText(LONG, LONG, IDataObject**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetEmbedded(LONG, REFGUID, REFIID, IUnknown**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE QueryInsertEmbedded(const GUID*, const FORMATETC*, BOOL* p) override {
			if (p) *p = FALSE;
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE InsertEmbedded(DWORD, LONG, LONG, IDataObject*, TS_TEXTCHANGE*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE InsertTextAtSelection(DWORD flags, const WCHAR* text, ULONG length, LONG* ps, LONG* pe, TS_TEXTCHANGE* p) override;
		HRESULT STDMETHODCALLTYPE InsertEmbeddedAtSelection(DWORD, IDataObject*, LONG*, LONG*, TS_TEXTCHANGE*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE RequestSupportedAttrs(DWORD, ULONG, const TS_ATTRID*) override { return S_OK; }
		HRESULT STDMETHODCALLTYPE RequestAttrsAtPosition(LONG, ULONG, const TS_ATTRID*, DWORD) override { return S_OK; }
		HRESULT STDMETHODCALLTYPE RequestAttrsTransitioningAtPosition(LONG, ULONG, const TS_ATTRID*, DWORD) override { return S_OK; }
		HRESULT STDMETHODCALLTYPE FindNextAttrTransition(LONG, LONG, ULONG, const TS_ATTRID*, DWORD,
			LONG* pn, BOOL* pf, LONG* po) override {
			if (pn) *pn = 0;
			if (pf) *pf = FALSE;
			if (po) *po = 0;
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE RetrieveRequestedAttrs(ULONG, TS_ATTRVAL*, ULONG* p) override {
			if (p) *p = 0;
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE GetEndACP(LONG* p) override;
		HRESULT STDMETHODCALLTYPE GetActiveView(TsViewCookie* p) override {
			if (p) *p = 1;
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE GetACPFromPoint(TsViewCookie, const POINT*, DWORD, LONG* p) override;
		HRESULT STDMETHODCALLTYPE GetTextExt(TsViewCookie, LONG, LONG, RECT* prc, BOOL* pfClipped) override;
		HRESULT STDMETHODCALLTYPE GetScreenExt(TsViewCookie, RECT* prc) override;
		HRESULT STDMETHODCALLTYPE GetWnd(TsViewCookie, HWND* p) override;
		HRESULT STDMETHODCALLTYPE OnStartComposition(ITfCompositionView*, BOOL* pfOk) override;
		HRESULT STDMETHODCALLTYPE OnUpdateComposition(ITfCompositionView*, ITfRange*) override;
		HRESULT STDMETHODCALLTYPE OnEndComposition(ITfCompositionView*) override;

		// 把宿主侧（非 TSF）改过的文本/选区/布局补通知给输入法。
		// 每条消息派发完之后调用一次（ui_window.hpp 的 DispatchCommand）。
		// 只能在锁外调用：ITextStoreACPSink 的通知不许出现在别的 ITextStoreACP 方法里。
		void SyncHostEditsToSink();

	private:
		void PostTextStoreSync() const;
		size_t lastSyncedLength_ = 0;
		size_t lastSyncedAnchor_ = 0;
		size_t lastSyncedCaret_ = 0;
		bool syncingHostEdits_ = false;

		HWND hwnd_ = nullptr;
		std::atomic<ULONG> ref_{ 1 };
		ComPtr<ITextStoreACPSink> sink_;
		DWORD sinkMask_ = 0;
		std::function<fusion::ui::ImeCaretRect()> caretProvider_;
		bool locked_ = false;
		DWORD pendingLockFlags_ = 0;
		ui_detail::TextInput* textInput_ = nullptr;
		// TSF 一次编辑会连续触发文本/选区/布局三类通知。若每次都投递同步消息，
		// 同一次编辑会被重复同步多次，而每次同步都会让内容层失效并整层重录。
		// 这里用"已排队"标志合并，等消费端取走消息后再允许下一次投递。
		mutable std::atomic<bool> syncPosted_{ false };
	};

	// =========================================================
	// TSF 服务的所有状态与操作。单例：TSF 本身是**线程级**的
	// （ITfThreadMgr 绑在创建它的线程上），一个进程只有一条 IME 链路。
	// =========================================================
	class TextService final {
	public:
		static TextService& Instance() {
			static TextService service;
			return service;
		}

		TextService(const TextService&) = delete;
		TextService& operator=(const TextService&) = delete;

		bool Init(HWND hwnd);
		void Shutdown();

		[[nodiscard]] bool Ready() const { return threadMgr_ != nullptr; }
		[[nodiscard]] HRESULT InitError() const { return initError_; }
		[[nodiscard]] ITfThreadMgr* ThreadMgr() const { return threadMgr_.Get(); }
		[[nodiscard]] ITfDocumentMgr* DocMgr() const { return docMgr_.Get(); }
		[[nodiscard]] ITfContext* Context() const { return context_.Get(); }
				[[nodiscard]] HWND AssociatedWindow() const { return associatedHwnd_; }
		[[nodiscard]] SimpleTextStore* Store() const { return textStore_.Get(); }
		[[nodiscard]] bool HasSink() const { return textStore_ && textStore_->HasSink(); }
		[[nodiscard]] bool BoundInput() const { return textStore_ && textStore_->HasBoundInput(); }

		void Focus();
		void Blur();
		[[nodiscard]] bool Focused() const;
		[[nodiscard]] bool QueryCaretRect(RECT* out) const;

		void BindTextInput(ui_detail::TextInput* textInput);
		void MarkSyncConsumed();
		void SimulateComposition();
		void AttachHost(fusion::ui::UiHost* host);

		void NotifyLayoutChange();
		void NotifySelectionChange();

		// 把宿主手里的插入符矩形同步给系统：建立系统插入符 + 设置 IMM32 候选窗位置。
		void SyncCaretToSystem(HWND hwnd, const fusion::ui::ImeCaretRect& caret);

		// IME 链路诊断日志。设置环境变量 FUSION_TSF_LOG=<文件路径> 后开启；
		// 不设置时零开销、不碰文件系统。排查"候选框不弹 / 位置不对"时用它取证。
		void Trace(std::string_view message) const;

	private:
		TextService() = default;
		~TextService() = default;

		void LogImeStateOnce(HWND hwnd);

		ComPtr<ITfThreadMgr> threadMgr_;
		TfClientId clientId_ = TF_CLIENTID_NULL;
		ComPtr<ITfDocumentMgr> docMgr_;
		ComPtr<ITfContext> context_;
		TfEditCookie editCookie_ = 0;
		ComPtr<SimpleTextStore> textStore_;
		HWND associatedHwnd_ = nullptr;
		DWORD compositionCookie_ = 0;
		HRESULT initError_ = S_OK;

		// 插入符同步状态（原来散在 SyncImeCaretToSystem 的函数级 static 里）。
		bool stateLogged_ = false;
		int lastCaretX_ = -1;
		int lastCaretY_ = -1;
		int lastCaretHeight_ = -1;
		bool caretCreated_ = false;
		int caretHeight_ = 0;
	};

	// ---------------- SimpleTextStore 实现 ----------------

	inline void TraceImeLine(std::string_view message) {
		TextService::Instance().Trace(message);
	}

	inline void SimpleTextStore::PostTextStoreSync() const {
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

	inline void SimpleTextStore::BindTextInput(ui_detail::TextInput* ti) {
		// 只设置新指针：textInput_ 是裸指针，旧输入框在切页时可能已经销毁，
		// 对它回调等于悬垂访问，会直接破坏堆内存。
		textInput_ = ti;
		if (ti) {
			ti->SetTsfTextStoreActive(true);
		}
		TextService::Instance().Trace(std::format("BindTextInput ti={} prev-null={}", static_cast<const void*>(ti), ti ? 0 : 1));
		// 聚焦瞬间的 IME 上下文状态：open=0 表示输入法在本窗口是关的，
		// 那字母就会直接落进输入框而不进入组合——这正是"打不出中文"的样子。
		if (hwnd_ && ti) {
			if (HIMC himc = ImmGetContext(hwnd_)) {
				DWORD conversion = 0;
				DWORD sentence = 0;
				ImmGetConversionStatus(himc, &conversion, &sentence);
				TextService::Instance().Trace(std::format("聚焦后 IME state open={} conv=0x{:X}",
					ImmGetOpenStatus(himc) ? 1 : 0, static_cast<unsigned>(conversion)));
				ImmReleaseContext(hwnd_, himc);
			}
		}
	}
	// 宿主侧编辑（回车换行 / 退格 / 删除 / 撤销 / 整体赋值）不经过 TSF，输入法收不到
	// 任何通知，它维护的那份文档影子副本就会漂移：微软拼音开合成时发现存储里的文本跟
	// 副本对不上，就把这次合成挂起——候选窗照弹、合成串一个字都不写，下一键再把上一个
	// 合成结束掉重来。表现就是多行框里一回车，头一两键没有合成串。
	// 所以每条消息派发完之后（ui_window.hpp 的 DispatchCommand），在锁外把宿主改过的
	// 文本/选区/布局补通知一次。只补宿主侧改动：TSF 自己的写入在 SetText /
	// InsertTextAtSelection 里已经通知过，这里再补一次等于把输入法的编辑原样回声给它自己，
	// 反而让合成重启。
inline void SimpleTextStore::SyncHostEditsToSink() {
		if (!textInput_ || !sink_ || locked_ || syncingHostEdits_) {
			return;
		}
		fusion::ui::detail::TextInput::TextStoreEdit edit{};
		const bool hasEdit = textInput_->ConsumeTextStoreEdit(edit);
		size_t length = 0;
		size_t anchor = 0;
		size_t caret = 0;
		{
			auto r = textInput_->LockRead();
			length = r.Length();
			anchor = r.Anchor();
			caret = r.Caret();
		}
		const bool textChanged = hasEdit || length != lastSyncedLength_;
		const bool selectionChanged = anchor != lastSyncedAnchor_ || caret != lastSyncedCaret_;
		lastSyncedAnchor_ = anchor;
		lastSyncedCaret_ = caret;
		if (!textChanged && !selectionChanged) {
			return;
		}
		syncingHostEdits_ = true;
		if (textChanged) {
			// 区间一律报整篇：多次宿主编辑合并出来的区间可能和 TSF 手里那份模型对不上
			// （旧区间端点比它记的长度还大），TSF 校验不过会直接 fail-fast。
			// 整篇长度一定合法，输入法按通知重读一遍文本即可。
			TraceImeLine(std::format("host-edit OnTextChange 0-{}-{}", lastSyncedLength_, length));
			NotifyTextChange(fusion::ui::SharedTextStoreChange{ 0,
				static_cast<LONG>(lastSyncedLength_), static_cast<LONG>(length) });
		}
		lastSyncedLength_ = length;
		if (selectionChanged) {
			TraceImeLine(std::format("host-edit OnSelectionChange {}/{}", anchor, caret));
			NotifySelectionChange();
		}
		NotifyLayoutChange();
		syncingHostEdits_ = false;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::RequestLock(DWORD dwLockFlags, HRESULT* phrSession) {
		if (!phrSession) return E_INVALIDARG;
		TextService::Instance().Trace(std::format("RequestLock flags=0x{:X} locked={} sink={}",
			dwLockFlags, locked_ ? 1 : 0, sink_ ? 1 : 0));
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
			const HRESULT sessionHr = sink_->OnLockGranted(lockFlags);
			*phrSession = sessionHr;
			TextService::Instance().Trace(std::format("OnLockGranted hr=0x{:08X}", static_cast<unsigned>(sessionHr)));
			locked_ = false;
			lockFlags = pendingLockFlags_;
		} while (lockFlags != 0);
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::QueryInsert(LONG s, LONG e, ULONG, LONG* rs, LONG* re) {
		const LONG len = textInput_ ? static_cast<LONG>(textInput_->TextLength()) : 0;
		const LONG start = (std::clamp)((std::min)(s, e), 0L, len);
		const LONG end = (std::clamp)((std::max)(s, e), 0L, len);
		if (rs) *rs = start;
		if (re) *re = end;
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetSelection(ULONG, ULONG cnt, TS_SELECTION_ACP* pSel, ULONG* pFetched) {
		TextService::Instance().Trace(std::format("GetSelection cnt={} locked={} bound={}",
			cnt, locked_ ? 1 : 0, textInput_ ? 1 : 0));
		if (!pSel || !pFetched) return E_INVALIDARG;
		if (!locked_) return TS_E_NOLOCK;
		if (cnt == 0) {
			*pFetched = 0;
			return S_OK;
		}
		if (!textInput_) {
			*pFetched = 0;
			return TS_E_NOLOCK;
		}
		auto r = textInput_->LockRead();
		const LONG anchor = static_cast<LONG>(r.Anchor());
		const LONG caret = static_cast<LONG>(r.Caret());
		TextService::Instance().Trace(std::format("GetSelection -> anchor={} caret={} len={}",
			anchor, caret, static_cast<LONG>(r.Length())));
		pSel[0].acpStart = (std::min)(anchor, caret);
		pSel[0].acpEnd = (std::max)(anchor, caret);
		pSel[0].style.ase = caret < anchor ? TS_AE_START : TS_AE_END;
		pSel[0].style.fInterimChar = FALSE;
		*pFetched = 1;
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::SetSelection(ULONG count, const TS_SELECTION_ACP* selection) {
		TextService::Instance().Trace(std::format("SetSelection count={} locked={} acpStart={} acpEnd={}",
			count, locked_ ? 1 : 0, selection ? selection[0].acpStart : -1, selection ? selection[0].acpEnd : -1));
		if (!locked_) return TS_E_NOLOCK;
		if (count == 0 || !selection) return E_INVALIDARG;
		const LONG anchor = selection[0].style.ase == TS_AE_START ? selection[0].acpEnd : selection[0].acpStart;
		const LONG caret = selection[0].style.ase == TS_AE_START ? selection[0].acpStart : selection[0].acpEnd;
		if (textInput_) {
			textInput_->TsfSetSelection(anchor, caret);
		}
		// 这次选区是输入法自己设的，它已经知道；记成"已同步"，否则下一次消息派发
		// 会把它原样回声回去，输入法可能把回声当成"外部改了选区"而重启合成。
		lastSyncedAnchor_ = static_cast<size_t>((std::max)(anchor, 0L));
		lastSyncedCaret_ = static_cast<size_t>((std::max)(caret, 0L));
		PostTextStoreSync();
		NotifySelectionChange();
		NotifyLayoutChange();
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetText(LONG acpStart, LONG acpEnd, WCHAR* plainText, ULONG plainTextCapacity, ULONG* plainTextCopied,
		TS_RUNINFO* runInfo, ULONG runInfoCapacity, ULONG* runInfoCopied, LONG* nextAcp) {
		TextService::Instance().Trace(std::format("GetText start={} end={} locked={} bound={}",
			acpStart, acpEnd, locked_ ? 1 : 0, textInput_ ? 1 : 0));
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

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::SetText(DWORD, LONG start, LONG end, const WCHAR* text, ULONG length, TS_TEXTCHANGE* p) {
		TextService::Instance().Trace(std::format("SetText start={} end={} len={} locked={}",
			start, end, length, locked_ ? 1 : 0));
		if (!locked_) return TS_E_NOLOCK;
		const auto change = textInput_
			? textInput_->TsfReplaceRange(start, end, (text && length) ? std::wstring_view(text, length) : std::wstring_view())
			: fusion::ui::SharedTextStoreChange{ start, end, start + static_cast<LONG>(length) };
		if (p) {
			p->acpStart = change.start;
			p->acpOldEnd = change.oldEnd;
			p->acpNewEnd = change.newEnd;
		}
		// 合成终点的维护已经交给 TextInput::TsfReplaceRange（它知道替换后的 newEnd），
		// 这里再写一遍进程级全局只会让多窗口互相覆盖。
		lastSyncedLength_ = textInput_ ? textInput_->TextLength() : 0;
		PostTextStoreSync();
		NotifyTextChange(change);
		NotifySelectionChange();
		NotifyLayoutChange();
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::InsertTextAtSelection(DWORD flags, const WCHAR* text, ULONG length, LONG* ps, LONG* pe, TS_TEXTCHANGE* p) {
		TextService::Instance().Trace(std::format("InsertTextAtSelection flags=0x{:X} len={} bound={}",
			flags, length, textInput_ ? 1 : 0));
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
		// 合成终点的维护已经交给 TextInput::TsfReplaceRange（它知道替换后的 newEnd），
		// 这里再写一遍进程级全局只会让多窗口互相覆盖。
		lastSyncedLength_ = textInput_ ? textInput_->TextLength() : 0;
		PostTextStoreSync();
		NotifyTextChange(change);
		NotifySelectionChange();
		NotifyLayoutChange();
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetEndACP(LONG* p) {
		if (!p) return E_INVALIDARG;
		*p = textInput_ ? static_cast<LONG>(textInput_->TextLength()) : 0;
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetACPFromPoint(TsViewCookie, const POINT*, DWORD, LONG* p) {
		if (!p) return E_INVALIDARG;
		*p = textInput_ ? static_cast<LONG>(textInput_->TextCaret()) : 0;
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetTextExt(TsViewCookie, LONG, LONG, RECT* prc, BOOL* pfClipped) {
		if (!prc || !pfClipped) return E_INVALIDARG;
		if (!locked_) return TS_E_NOLOCK;
		*pfClipped = FALSE;
		const fusion::ui::ImeCaretRect caret = caretProvider_ ? caretProvider_() : fusion::ui::ImeCaretRect{};
		if (caret.valid) {
			const LONG x = caret.screenX;
			const LONG y = caret.screenY;
			const LONG h = (std::max)(1L, static_cast<LONG>(caret.lineHeight));
			prc->left = x;
			prc->top = y;
			prc->right = x + 2;
			prc->bottom = y + h + fusion::ui::detail::TextInput::CandidateWindowUnderlineSpacingPx();
			TextService::Instance().Trace(std::format("GetTextExt caret-valid rect=({},{}-{},{})",
				prc->left, prc->top, prc->right, prc->bottom));
			return S_OK;
		}
		TextService::Instance().Trace("GetTextExt no-layout");
		SetRectEmpty(prc);
		return TS_E_NOLAYOUT;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetScreenExt(TsViewCookie, RECT* prc) {
		if (!prc) return E_INVALIDARG;
		GetWindowRect(hwnd_, prc);
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetWnd(TsViewCookie, HWND* p) {
		if (!p) return E_INVALIDARG;
		*p = hwnd_;
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::OnStartComposition(ITfCompositionView*, BOOL* pfOk) {
		if (pfOk) *pfOk = TRUE;
		LONG caret = 0;
		if (textInput_) {
			auto r = textInput_->LockRead();
			// 取选区起点而不是光标：合成一开始就会替换整个选区，
			// 这个值要和 TsfReplaceRange 首次写入的 start 同源，下划线才对得上。
			caret = static_cast<LONG>(r.SelectionStart());
		}
		// 通知输入框：合成开始 + 起点。合成期间的 TSF 写入不进撤销栈，
		// 合成状态只存在那个 TextInput 里（进程级全局会让多窗口串台）。
		TextService::Instance().Trace(std::format("OnStartComposition acp={} len={}",
			caret, textInput_ ? static_cast<LONG>(textInput_->TextLength()) : -1L));
		if (textInput_) textInput_->TsfCompositionStarted(static_cast<size_t>(caret));
		PostTextStoreSync();
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::OnUpdateComposition(ITfCompositionView*, ITfRange*) {
		TextService::Instance().Trace(std::format("OnUpdateComposition len={}",
			textInput_ ? static_cast<LONG>(textInput_->TextLength()) : -1L));
		PostTextStoreSync();
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::OnEndComposition(ITfCompositionView*) {
		TextService::Instance().Trace(std::format("OnEndComposition len={}",
			textInput_ ? static_cast<LONG>(textInput_->TextLength()) : -1L));
		// 合成结束：把整段合成合并成一条撤销记录，撤销一次就能去掉上屏内容。
		if (textInput_) textInput_->TsfCompositionEnded();
		PostTextStoreSync();
		return S_OK;
	}

	// ---------------- TextService 实现 ----------------

	inline void TextService::Trace(std::string_view message) const {
		// 流是函数内静态对象：不 new，也不依赖 utils::async_log_file
		// （新版 console.hpp 是 MPMC 队列版本，已经没有那个入口）。
		static std::ofstream stream = [] {
			const wchar_t* path = _wgetenv(L"FUSION_TSF_LOG");
			if (!path || !*path) {
				return std::ofstream{};
			}
			return std::ofstream(path, std::ios::binary | std::ios::out | std::ios::app);
		}();
		if (!stream.is_open()) {
			return;
		}
		// 异步写。这些回调都在输入链路上（GetTextExt / OnKeyDown），
		// 同步 fopen+fwrite+fclose 的开销会直接变成输入延迟。
		utils::console(stream, "{}\n", message);
	}

	inline bool TextService::Init(HWND hwnd) {
		if (threadMgr_) {
			return true;
		}
		// SDK 26100 无 msctf.lib，使用 CoCreateInstance
		HRESULT hr = CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&threadMgr_));
		if (FAILED(hr) || !threadMgr_) {
			initError_ = FAILED(hr) ? hr : E_FAIL;
			return false;
		}
		hr = threadMgr_->Activate(&clientId_);
		if (FAILED(hr)) {
			initError_ = hr;
			return false;
		}
		hr = threadMgr_->CreateDocumentMgr(&docMgr_);
		if (FAILED(hr) || !docMgr_) {
			initError_ = FAILED(hr) ? hr : E_FAIL;
			return false;
		}
		// 传入 ITextStoreACP 作为 punk，让 TSF 通过完整协议查询光标矩形
		textStore_.Attach(new SimpleTextStore(hwnd));
		if (FAILED(docMgr_->CreateContext(clientId_, 0, static_cast<ITextStoreACP*>(textStore_.Get()),
			&context_, &editCookie_)) || !context_) {
			textStore_.Reset();
			return false;
		}
		docMgr_->Push(context_.Get());

		ComPtr<ITfSource> source;
		if (SUCCEEDED(context_->QueryInterface(IID_PPV_ARGS(&source)))) {
			source->AdviseSink(IID_ITfContextOwnerCompositionSink,
				static_cast<ITfContextOwnerCompositionSink*>(textStore_.Get()), &compositionCookie_);
		}

		ITfDocumentMgr* prev = nullptr;
		if (SUCCEEDED(threadMgr_->AssociateFocus(hwnd, docMgr_.Get(), &prev))) {
			associatedHwnd_ = hwnd;
		}
		if (prev) prev->Release();
		return true;
	}

	inline void TextService::Shutdown() {
		if (context_ && compositionCookie_) {
			ComPtr<ITfSource> source;
			if (SUCCEEDED(context_->QueryInterface(IID_PPV_ARGS(&source)))) {
				source->UnadviseSink(compositionCookie_);
			}
			compositionCookie_ = 0;
		}

		if (threadMgr_ && associatedHwnd_) {
			ITfDocumentMgr* prev = nullptr;
			threadMgr_->AssociateFocus(associatedHwnd_, nullptr, &prev);
			if (prev) prev->Release();
			associatedHwnd_ = nullptr;
		}
		textStore_.Reset();
		context_.Reset();
		docMgr_.Reset();
		if (threadMgr_) {
			threadMgr_->Deactivate();
			threadMgr_.Reset();
		}
		clientId_ = TF_CLIENTID_NULL;
		editCookie_ = 0;
	}

	inline void TextService::Focus() {
		if (threadMgr_ && docMgr_) {
			threadMgr_->SetFocus(docMgr_.Get());
			Trace("FocusTextService: SetFocus(docmgr)");
		}
	}

	inline void TextService::Blur() {
		if (threadMgr_) {
			threadMgr_->SetFocus(nullptr);
			Trace("BlurTextService: SetFocus(null)");
		}
	}

	inline bool TextService::Focused() const {
		if (!threadMgr_) {
			return false;
		}
		ITfDocumentMgr* focused = nullptr;
		if (FAILED(threadMgr_->GetFocus(&focused)) || !focused) {
			return false;
		}
		focused->Release();
		return true;
	}

	inline bool TextService::QueryCaretRect(RECT* out) const {
		if (!textStore_ || !out) {
			return false;
		}
		TsViewCookie view = 0;
		BOOL clipped = FALSE;
		if (FAILED(textStore_->GetTextExt(view, 0, 0, out, &clipped))) {
			return false;
		}
		return out->right > out->left && out->bottom > out->top;
	}

	inline void TextService::BindTextInput(ui_detail::TextInput* textInput) {
		if (textStore_) {
			textStore_->BindTextInput(textInput);
		}
	}

	inline void TextService::MarkSyncConsumed() {
		if (textStore_) {
			textStore_->MarkSyncConsumed();
		}
	}

	inline void TextService::SimulateComposition() {
		if (textStore_) {
			textStore_->SimulateComposition();
		}
	}

	inline void TextService::NotifyLayoutChange() {
		if (textStore_) textStore_->NotifyLayoutChange();
	}

	inline void TextService::NotifySelectionChange() {
		if (textStore_) textStore_->NotifySelectionChange();
	}

	inline void TextService::AttachHost(fusion::ui::UiHost* host) {
		if (textStore_ && host) {
			textStore_->SetCaretProvider([host] { return host->ImeCaret(); });
		}
	}

	inline void TextService::LogImeStateOnce(HWND hwnd) {
		if (stateLogged_) {
			return;
		}
		stateLogged_ = true;
		if (HIMC probe = ImmGetContext(hwnd)) {
			DWORD conversion = 0;
			DWORD sentence = 0;
			const BOOL conversionOk = ImmGetConversionStatus(probe, &conversion, &sentence);
			Trace(std::format("IME state hwnd={} open={} convOk={} conv=0x{:X} assoc={}",
				static_cast<const void*>(hwnd), ImmGetOpenStatus(probe) ? 1 : 0,
				conversionOk ? 1 : 0, static_cast<unsigned>(conversion),
				ImmGetContext(hwnd) != nullptr ? 1 : 0));
			ImmReleaseContext(hwnd, probe);
		} else {
			Trace("IME state: ImmGetContext 返回 null，窗口没有 IME 上下文");
		}
	}

	inline void TextService::SyncCaretToSystem(HWND hwnd, const fusion::ui::ImeCaretRect& caret) {
		if (!hwnd) {
			return;
		}
		// 一次性记录本窗口的 IME 上下文状态。输入法"不拦截按键"时，先确认
		// 上下文是否存在、打开状态是真还是假——这决定该修上下文还是修消息。
		LogImeStateOnce(hwnd);
		if (!caret.valid) {
			return;
		}
		// 1:1 对齐 demo：它是事件驱动的，只在插入符真的移动时才同步一次。
		// 每帧调 ImmSetCandidateWindow 会不停重置候选窗，候选框根本显示不出来。
		if (caret.clientX == lastCaretX_ && caret.clientY == lastCaretY_ && caret.lineHeight == lastCaretHeight_) {
			return;
		}
		lastCaretX_ = caret.clientX;
		lastCaretY_ = caret.clientY;
		lastCaretHeight_ = caret.lineHeight;
		const int height = (std::max)(1, static_cast<int>(caret.lineHeight));
		if (!caretCreated_ || caretHeight_ != height) {
			DestroyCaret();
			caretCreated_ = false;
			if (CreateCaret(hwnd, nullptr, 1, height)) {
				ShowCaret(hwnd);
				HideCaret(hwnd);
				caretCreated_ = true;
				caretHeight_ = height;
			}
		}
		if (caretCreated_) {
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

}  // namespace fusion::platform::detail

namespace fusion::platform {

	// 对外门面：只做转发，不含任何状态。
	// 每个窗口在创建后调用一次；销毁前调用 ShutDownTextService()。
	inline void InitTextService(HWND hwnd) { detail::TextService::Instance().Init(hwnd); }
	inline void ShutDownTextService() { detail::TextService::Instance().Shutdown(); }

	// TSF 是否真的建立起来了。宿主和自检都用它判断"IME 这条路通不通"，
	// 而不是等用户打字时才发现候选窗弹不出来。
	inline bool TextServiceReady() { return detail::TextService::Instance().Ready(); }

	// 把宿主手里的插入符矩形同步给系统：建立系统插入符 + 设置 IMM32 候选窗位置。
	//
	// 这一步不是可选优化。IMM32 输入法（含微软拼音的兼容层）判断候选窗该出现在哪，
	// 依据的是窗口的"系统插入符"位置；宿主用 DirectWrite 自绘光标，系统插入符并不存在。
	// 不建它、不 SetCaretPos，候选窗就没有位置可依附——表现就是打不出中文、候选框不弹，
	// 而且整条链路不报任何错。TSF 的 GetTextExt 只负责另一条路径，两者都要有。
	inline void SyncImeCaretToSystem(HWND hwnd, const fusion::ui::ImeCaretRect& caret) {
		detail::TextService::Instance().SyncCaretToSystem(hwnd, caret);
	}

	// 窗口获得键盘焦点时把 TSF 焦点设到本窗口的文档管理器，失去焦点时清掉。
	// 这一步不能省：AssociateFocus 只在窗口已有焦点时才会自动切换，若 TSF 初始化
	// 晚于窗口获得焦点，焦点就永远不落在我们的文档管理器上——输入法不接管，
	// 候选框不弹、TSF 快捷键全部失效，而且整条链路不会报任何错。
	inline void FocusTextService() { detail::TextService::Instance().Focus(); }
	inline void BlurTextService() { detail::TextService::Instance().Blur(); }

	// TSF 存储是否已经接到某个输入框上（见 SimpleTextStore::HasBoundInput 的说明）。
	inline bool TextServiceHasSink() { return detail::TextService::Instance().HasSink(); }
	inline bool TextServiceBoundInput() { return detail::TextService::Instance().BoundInput(); }

	// TSF 焦点是否已落到本进程的文档管理器：输入法能弹候选窗、TSF 快捷键能被处理的
	// 前提条件。自检用它判断"输入框真的接管了输入"，而不是只建了个空壳。
	inline bool TextServiceFocused() { return detail::TextService::Instance().Focused(); }

	// 直接向文本服务查询当前插入符矩形（屏幕坐标）。
	// 候选窗就是拿这个矩形定位的，所以它合法且非退化，就说明"光标位置"这条链是通的。
	inline bool TextServiceQueryCaretRect(RECT* out) { return detail::TextService::Instance().QueryCaretRect(out); }
	inline HRESULT TextServiceInitError() { return detail::TextService::Instance().InitError(); }
	inline void NotifyTextServiceLayoutChanged() { detail::TextService::Instance().NotifyLayoutChange(); }
	inline void NotifyTextServiceSelectionChanged() { detail::TextService::Instance().NotifySelectionChange(); }

	// 把"插入符矩形从哪里取"接到宿主实例上：每窗口一份，多窗口不再互相覆盖。
	inline bool AttachTextServiceHost(fusion::ui::UiHost* host) {
		if (!host || !detail::TextService::Instance().Store()) {
			return false;
		}
		detail::TextService::Instance().AttachHost(host);
		return true;
	}

}  // namespace fusion::platform
