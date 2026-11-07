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
#include <memory>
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
	// 第 2 步：不可变文档快照。TSF 线程构造，渲染线程只读（shared_ptr 发布）。
	// 本轮先只"发布"，消费端（TextInput 以快照为准）下一轮接入。
	struct DocumentSnapshot {
		std::wstring text;
		size_t anchor = 0;
		size_t caret = 0;
		uint64_t revision = 0;
		bool composing = false;
	};

	// 3b：撤销栈搬进 store（TSF 线程独占）。记录类型沿用 TextInput::EditRecord，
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
			lockQueue_(std::move(other.lockQueue_)),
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
				lockQueue_ = std::move(other.lockQueue_);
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

		// 外部要求"选区 / 布局变了，请告诉输入法"：只置 pending 并投递窗口消息。
		// 真正的 sink 调用在窗口线程（TSF 线程）的消息处理里做——绝不在调用方
		// 的调用栈里直接回调 TSF（那会形成"通知 → TSF 重入 RequestLock → 再通知"的环）。
		void NotifySelectionChange() {
			notifySelectionPending_ = true;
			RequestHostEditSession();
		}

		void NotifyLayoutChange() {
			notifyLayoutPending_ = true;
			RequestHostEditSession();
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

		// 任何线程调用：请 TSF 线程处理一次宿主编辑/状态核对（只投递一条窗口消息，自动合并）。
		void RequestHostEditSession();
		// 窗口线程（TSF 线程）调用：申请文档锁，在会话里执行宿主编辑，锁外再发通知。
		void RunHostEditSession();
		// 窗口线程调用：核对宿主侧改动，在锁外把通知发出去（RunHostEditSession 内部用）。
		void ReportHostEdits();
		// TSF 线程、会话之外：把排队的宿主编辑落地（调用点保证不在锁里）。
		void ApplyPendingHostEditsNow();
		// 排队锁的补授（窗口消息处理，TSF 线程、锁外）。
		void GrantQueuedLock();
		// 文档镜像同步（TSF 线程、callMutex_ 内）。
		void SyncMirrorFromInput();
		// 第 2 步：发布不可变快照（TSF 线程）。
		void PublishSnapshotLocked();
		// 控件析构前调用（由 TextInput 的析构钩子同步触发）：作废裸指针。
		void DetachInput(ui_detail::TextInput* ti);
		[[nodiscard]] std::unique_lock<std::recursive_mutex> SerializeCalls() {
			return std::unique_lock<std::recursive_mutex>(callMutex_);
		}
		void PostGrantQueuedLock();

	private:
		void PostTextStoreSync() const;
		// 通知的三种 pending：由 ReportHostEdits / Notify* 置位，NotifyNow 消费。
		void ReadInputState(size_t& length, size_t& anchor, size_t& caret) const;
		void NotifyNow();
		size_t lastSyncedLength_ = 0;
		size_t lastSyncedAnchor_ = 0;
		size_t lastSyncedCaret_ = 0;
		// 文本版本：宿主改文本不一定改长度（覆盖式替换），只比长度会漏。
		uint64_t lastSyncedVersion_ = 0;
		fusion::ui::SharedTextStoreChange pendingTextChange_{};
		// 通知发出之后才提交到 lastSynced_：先提交后发送的话，发送失败/延后会让
		// "TSF 已知状态"跑到前面，那批改动就再也报不出来（永久丢通知）。
		size_t pendingKnownLength_ = 0;
		uint64_t pendingKnownVersion_ = 0;
		size_t pendingKnownAnchor_ = 0;
		size_t pendingKnownCaret_ = 0;
		bool notifyTextPending_ = false;
		bool notifySelectionPending_ = false;
		bool notifyLayoutPending_ = false;
		// 闸门二：正在通知时又来的通知不递归派发，记下来延后一条消息。
		bool notifying_ = false;
		bool notifyDeferred_ = false;
		// 合成会话：会话期间（含结束/取消回调）不核对宿主改动、不发通知。
		bool compositionActive_ = false;
		bool cancellingComposition_ = false;
		std::atomic<bool> hostEditPosted_{ false };
		std::atomic<bool> grantPosted_{ false };
		// TSF 线程的每一次 store 调用与"解绑 / 控件析构"互斥：
		// 控件在渲染线程析构，而 TSF 线程可能正在 GetText/SetText 里用它，
		// 裸指针没有任何同步的话切页必踩悬垂。递归锁是因为 OnLockGranted
		// 会回调进 store（同线程重入）。
		std::recursive_mutex callMutex_;
		// ===== 镜像第 1 步：文档镜像（只由 TSF 线程写） =====
		// IME 的读路径只读这份镜像，不再去抢渲染线程的 textMutex_；
		// 每次 TSF 写入 / 宿主 op 落地 / 选区变化之后都 SyncMirrorFromInput()。
		std::wstring storeText_;
		size_t storeAnchor_ = 0;
		size_t storeCaret_ = 0;
		uint64_t storeRevision_ = 0;
		TextUndoStack undoStack_;
		// 3c：合成合并记录的唯一实例（TSF 线程独占）；控件通过借用指针读写它。
		ui_detail::TextInput::CompositionUndoState compositionState_;
		// 最近一次发布的不可变快照（TSF 线程写，渲染线程读）。
		std::atomic<std::shared_ptr<const DocumentSnapshot>> published_;
		uint64_t publishedRevision_ = 0;

		HWND hwnd_ = nullptr;
		std::atomic<ULONG> ref_{ 1 };
		ComPtr<ITextStoreACPSink> sink_;
		DWORD sinkMask_ = 0;
		std::function<fusion::ui::ImeCaretRect()> caretProvider_;
		bool locked_ = false;
		// 闸门一：已持锁时到达的异步锁请求排队，绝不在已持锁时递归回调 OnLockGranted。
		std::deque<DWORD> lockQueue_;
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
		[[nodiscard]] DWORD TsfThreadId() const { return tsfThreadId_; }
		[[nodiscard]] HRESULT InitError() const { return initError_; }
		[[nodiscard]] ITfThreadMgr* ThreadMgr() const { return threadMgr_.Get(); }
		[[nodiscard]] ITfDocumentMgr* DocMgr() const { return docMgr_.Get(); }
		[[nodiscard]] ITfContext* Context() const { return context_.Get(); }
		[[nodiscard]] TfClientId ClientId() const { return clientId_; }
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
		// 创建 ITfThreadMgr 的线程。TSF 的一切调用都必须在它上面，
		// 跨线程回调 sink 是未定义行为（实测会把输入法卡死）。
		DWORD tsfThreadId_ = 0;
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
		// 换绑时清掉旧输入框的待执行编辑：那些按键属于旧控件，落到新控件上就是错位。
		if (textInput_ && textInput_ != ti) {
			textInput_->ClearPendingHostEdits();
			textInput_->SetHostEditSink({});
		}
		// 只设置新指针：textInput_ 是裸指针，旧输入框在切页时可能已经销毁，
		// 对它回调等于悬垂访问，会直接破坏堆内存。
		textInput_ = ti;
		// 换绑必须复位合成态：旧框的 tsfComposing 若悬着，会永久挡住新框的通知。
		compositionActive_ = false;
		cancellingComposition_ = false;
		lockQueue_.clear();
		if (ti) {
			ti->SetTsfTextStoreActive(true);
			ti->SetHostEditSink([this] { RequestHostEditSession(); });
			ti->SetDetachSink([this, ti] { DetachInput(ti); });
			// 第 2 步消费端：控件从已发布快照拉数据（渲染线程调用，只读原子 shared_ptr）。
			ti->SetCompositionStateOwner(&compositionState_);
			ti->SetUndoThreadGuard([] {
				const DWORD tsfTid = TextService::Instance().TsfThreadId();
				return tsfTid == 0 || GetCurrentThreadId() == tsfTid;
			});
			// 3b：撤销栈的真实持有者是 store（TSF 线程独占），控件只通过 sink 转发。
			ti->SetUndoSinks(
				[this](ui_detail::TextInput::EditRecord r) { undoStack_.PushUndo(std::move(r)); },
				[this](ui_detail::TextInput::EditRecord r) { undoStack_.PushRedo(std::move(r)); },
				[this](ui_detail::TextInput::EditRecord& out) { return undoStack_.TakeUndo(out); },
				[this](ui_detail::TextInput::EditRecord& out) { return undoStack_.TakeRedo(out); },
				[this] { undoStack_.Clear(); },
				[this] { undoStack_.ClearRedo(); },
				[this] { return undoStack_.UndoDepth(); },
				[this] { return undoStack_.RedoDepth(); });
			ti->SetSnapshotPullSink([this](ui_detail::TextInput::SnapshotView& out) {
				auto snapshot = published_.load(std::memory_order_acquire);
				if (!snapshot) {
					return false;
				}
				out.text = snapshot->text;
				out.anchor = snapshot->anchor;
				out.caret = snapshot->caret;
				out.revision = snapshot->revision;
				out.composing = snapshot->composing;
				return true;
			});
			// 注意：不能把 lastSyncedLength_ 归零。TSF 的文档是**每个 context 一份**，
			// 它记着旧框的长度；归零后报 0..0..newLen 等于告诉它"文档原本是空的"，
			// 它会以为旧内容还在，之后所有 acpOldEnd 都对不上。保留旧长度，
			// 第一次核对自然报成 0..oldLen..newLen。
			lastSyncedVersion_ = 0;
			SyncMirrorFromInput();
			// 新框的候选窗/光标需要一次选择+布局通知。
			notifySelectionPending_ = true;
			pendingKnownAnchor_ = ti->TextSelection().first;
			pendingKnownCaret_ = ti->TextSelection().second;
			notifyLayoutPending_ = true;
			RequestHostEditSession();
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
	// ---------------- 会话、锁队列与通知 ----------------
	//
	// TSF 的编辑链路只有一条：RequestLock 授予文档锁 → OnLockGranted 里做事 → 锁释放。
	// 这里把它做严：改文本、读文本、报通知都必须落在同一次会话里，并且**绝不**在已持锁
	// 时递归回调 OnLockGranted——"通知 → TSF 重入 RequestLock → 再通知"的环就是卡死源头。
	//
	// 通知（OnTextChange / OnSelectionChange / OnLayoutChange）必须同时满足三条：
	//   1) 只在 TSF 线程上发（跨线程回调 ctfmon 会把它拖死，删字符必现）；
	//   2) 只在任何 ITextStoreACP 方法之外发（文档明确禁止在 store 方法内部调 sink）；
	//   3) 通知过程中再来的通知不递归派发，延后到下一次消息循环。
	// 所以通知统一"置 pending + 投递窗口消息"：窗口线程就是 TSF 线程，消息处理点不在
	// 任何 store 调用栈里。

	inline void SimpleTextStore::ReadInputState(size_t& length, size_t& anchor, size_t& caret) const {
		length = 0;
		anchor = 0;
		caret = 0;
		if (!textInput_) {
			return;
		}
		auto r = textInput_->LockRead();
		length = r.Length();
		anchor = r.Anchor();
		caret = r.Caret();
	}

	inline void SimpleTextStore::RequestHostEditSession() {
		if (!hwnd_ || !sink_) {
			return;
		}
		if (hostEditPosted_.exchange(true, std::memory_order_acq_rel)) {
			return;
		}
		if (!PostMessageW(hwnd_, fusion::ui::kWmAppImeReportHostEdit, 0, 0)) {
			hostEditPosted_.store(false, std::memory_order_release);
		}
	}

	// TSF 线程、且当前不在任何文档锁会话里时，把排队的宿主编辑落地。
	// 两个调用点：请求消息的处理（RunHostEditSession）与每次会话结束（RequestLock 尾部）。
	inline void SimpleTextStore::ApplyPendingHostEditsNow() {
		auto call = SerializeCalls();
		if (!textInput_ || locked_ || compositionActive_ || cancellingComposition_) {
			return;
		}
		ui_detail::TextInput* input = textInput_;
		const uint64_t versionBefore = input->TextStoreVersion();
		input->ApplyPendingHostEdits();
		SyncMirrorFromInput();
		TextService::Instance().Trace(std::format(
			"host-edit applied tid={} tsfTid={} version={}->{} pending={}",
			static_cast<unsigned>(GetCurrentThreadId()),
			static_cast<unsigned>(TextService::Instance().TsfThreadId()),
			static_cast<unsigned long long>(versionBefore),
			static_cast<unsigned long long>(input->TextStoreVersion()),
			input->HasPendingHostEdits()));
	}

	inline void SimpleTextStore::RunHostEditSession() {
		auto call = SerializeCalls();
		hostEditPosted_.store(false, std::memory_order_release);
		if (!sink_ || !textInput_) {
			return;
		}
		const bool needApply = textInput_->HasPendingHostEdits();
		if (needApply) {
			// 合成会话（含结束/取消回调）期间不执行宿主编辑：输入法正在写自己那段文本，
			// 此时插进去会把它的合成状态机打乱。OnEndComposition 会再投递一次。
			if (compositionActive_ || cancellingComposition_) {
				// 合成期间不动文档：等 OnEndComposition 再投递一次。
				// 这里必须重投，否则这一批编辑要等到下一次按键才有人处理。
				RequestHostEditSession();
				return;
			}
			if (locked_) {
				// 已经在会话里：不能嵌套改文档。重投一次，等这轮会话结束再处理。
				RequestHostEditSession();
				return;
			}
			// 宿主编辑全部在 TSF 线程、且不在任何文档锁会话里落地：
			//   * 渲染线程只入队，绝不自己改 text_（避免和 TSF 回调并发改同一份文档）；
			//   * TSF 正在会话里（locked_）时先不动，会话结束的 RequestLock 尾部会再处理；
			//   * 合成期间不动（见上面的 compositionActive_ 分支）。
			ApplyPendingHostEditsNow();
		}
		// 锁外、TSF 线程上把改动报给输入法。
		ReportHostEdits();
	}

	inline void SimpleTextStore::ReportHostEdits() {
		auto call = SerializeCalls();
		hostEditPosted_.store(false, std::memory_order_release);
		if (!sink_ || !textInput_) {
			return;
		}
		// 合成会话期间（含结束/取消回调）不核对也不通知：输入法此刻正在写自己那段文本，
		// 任何"文档被别人改了"的通知都会让它重入 SetText / RequestLock。
		if (compositionActive_ || cancellingComposition_) {
			return;
		}
		size_t length = 0;
		size_t anchor = 0;
		size_t caret = 0;
		ReadInputState(length, anchor, caret);
		const uint64_t version = textInput_->TextStoreVersion();
		const bool textChanged = version != lastSyncedVersion_ || length != lastSyncedLength_;
		const bool selectionChanged = anchor != lastSyncedAnchor_ || caret != lastSyncedCaret_;
		if (textChanged) {
			// 优先报**真实增量**（一次编辑一次区间）：整篇上报是 O(N)，而且输入法要整篇回读。
			// 只有"合并了多次编辑"或"区间与 TSF 记的长度对不上"时才退回整篇——
			// 越界区间会让 TSF 直接 fail-fast（§10 的 0x675 就是这么来的）。
			fusion::ui::SharedTextStoreChange exact{};
			const bool single = textInput_->ConsumeHostTextChange(exact);
			const bool valid = single
				&& exact.start >= 0
				&& exact.start <= exact.oldEnd
				&& static_cast<size_t>(exact.oldEnd) <= lastSyncedLength_
				&& static_cast<size_t>(exact.newEnd) <= length;
			if (valid) {
				pendingTextChange_ = exact;
				TraceImeLine(std::format("host-edit exact {}-{}-{}", exact.start, exact.oldEnd, exact.newEnd));
			}
			else {
				pendingTextChange_ = fusion::ui::SharedTextStoreChange{ 0,
					static_cast<LONG>(lastSyncedLength_), static_cast<LONG>(length) };
			}
			notifyTextPending_ = true;
			pendingKnownLength_ = length;
			pendingKnownVersion_ = version;
			TraceImeLine(std::format("host-edit text 0-{}-{}", pendingTextChange_.oldEnd,
				pendingTextChange_.newEnd));
		}
		if (selectionChanged) {
			pendingKnownAnchor_ = anchor;
			pendingKnownCaret_ = caret;
			notifySelectionPending_ = true;
		}
		if (!notifyTextPending_ && !notifySelectionPending_ && !notifyLayoutPending_) {
			return;
		}
		notifyLayoutPending_ = true;
		NotifyNow();
	}

	inline void SimpleTextStore::NotifyNow() {
		if (!sink_) {
			return;
		}
		// R21：这两条是不变量，破坏时已经不可能正确，必须当场停。
		const DWORD tsfTid = TextService::Instance().TsfThreadId();
		if (tsfTid != 0) {
			aver::verify(GetCurrentThreadId() == tsfTid,
				"sink 通知必须在创建 ITfThreadMgr 的线程上发：跨线程回调 ctfmon 会把输入链路拖死");
		}
		aver::verify(!locked_,
			"sink 通知不能在文档锁会话内发：TSF 约定此时返回 TS_E_NOLOCK，较新版本还会直接 fail-fast");
		if (notifying_) {
			// 闸门二：通知过程中又有通知请求 —— 不许在同一调用栈里递归派发。
			notifyDeferred_ = true;
			return;
		}
		notifying_ = true;
		if (notifyTextPending_) {
			notifyTextPending_ = false;
			TS_TEXTCHANGE textChange{};
			textChange.acpStart = pendingTextChange_.start;
			textChange.acpOldEnd = pendingTextChange_.oldEnd;
			textChange.acpNewEnd = pendingTextChange_.newEnd;
			TraceImeLine(std::format("notify OnTextChange {}-{}-{} tid={} tsfTid={}",
				textChange.acpStart, textChange.acpOldEnd, textChange.acpNewEnd,
				static_cast<unsigned>(GetCurrentThreadId()),
				static_cast<unsigned>(TextService::Instance().TsfThreadId())));
			if (sinkMask_ & TS_AS_TEXT_CHANGE) {
				sink_->OnTextChange(0, &textChange);
			}
			// 发送成功之后才提交"TSF 已知长度/版本"。
			lastSyncedLength_ = pendingKnownLength_;
			lastSyncedVersion_ = pendingKnownVersion_;
		}
		if (notifySelectionPending_) {
			notifySelectionPending_ = false;
			TraceImeLine("notify OnSelectionChange");
			if (sinkMask_ & TS_AS_SEL_CHANGE) {
				sink_->OnSelectionChange();
			}
			lastSyncedAnchor_ = pendingKnownAnchor_;
			lastSyncedCaret_ = pendingKnownCaret_;
		}
		if (notifyLayoutPending_) {
			notifyLayoutPending_ = false;
			TraceImeLine("notify OnLayoutChange");
			if (sinkMask_ & TS_AS_LAYOUT_CHANGE) {
				sink_->OnLayoutChange(TS_LC_CHANGE, 0);
			}
		}
		notifying_ = false;
		if (notifyDeferred_) {
			notifyDeferred_ = false;
			RequestHostEditSession();
		}
	}

	// 控件析构时同步作废裸指针：拿到 callMutex_ 说明所有在飞的 store 调用都已返回，
	// 之后再进来的调用看到 textInput_ == nullptr 就直接走"未绑定"分支。
	inline void SimpleTextStore::DetachInput(ui_detail::TextInput* ti) {
		auto call = SerializeCalls();
		if (textInput_ != ti) {
			return;
		}
		if (ti) {
			ti->SetCompositionStateOwner(nullptr);
		}
		textInput_ = nullptr;
		lockQueue_.clear();
		compositionActive_ = false;
		cancellingComposition_ = false;
		TraceImeLine("DetachInput (control destroyed)");
	}

	// 构造并发布不可变快照（调用点已持 callMutex_、且刚同步过镜像）。
	inline void SimpleTextStore::PublishSnapshotLocked() {
		if (storeRevision_ == publishedRevision_ && published_.load(std::memory_order_acquire)) {
			return;
		}
		auto snapshot = std::make_shared<DocumentSnapshot>();
		snapshot->text = storeText_;
		snapshot->anchor = storeAnchor_;
		snapshot->caret = storeCaret_;
		snapshot->revision = storeRevision_;
		snapshot->composing = compositionActive_;
		published_.store(std::move(snapshot), std::memory_order_release);
		publishedRevision_ = storeRevision_;
		TraceImeLine(std::format("snapshot published rev={} len={}", storeRevision_, storeText_.size()));
	}

	inline void SimpleTextStore::SyncMirrorFromInput() {
		if (!textInput_) {
			storeText_.clear();
			storeAnchor_ = 0;
			storeCaret_ = 0;
			storeRevision_ = 0;
			return;
		}
		auto r = textInput_->LockRead();
		storeText_.assign(r.Text().begin(), r.Text().end());
		storeAnchor_ = r.Anchor();
		storeCaret_ = r.Caret();
		storeRevision_ = textInput_->TextStoreVersion();
		PublishSnapshotLocked();
	}

	inline void SimpleTextStore::PostGrantQueuedLock() {
		if (!hwnd_ || !sink_) {
			return;
		}
		if (grantPosted_.exchange(true, std::memory_order_acq_rel)) {
			return;
		}
		if (!PostMessageW(hwnd_, fusion::ui::kWmAppImeGrantQueuedLock, 0, 0)) {
			grantPosted_.store(false, std::memory_order_release);
		}
	}

	inline void SimpleTextStore::GrantQueuedLock() {
		auto call = SerializeCalls();
		grantPosted_.store(false, std::memory_order_release);
		if (!sink_ || locked_) {
			return;
		}
		// 每条消息最多补授 4 个：能排掉积压，又不会长时间不返回消息循环。
		for (int i = 0; i < 4 && !lockQueue_.empty() && !locked_; ++i) {
			const DWORD flags = lockQueue_.front();
			lockQueue_.pop_front();
			locked_ = true;
			const HRESULT hr = sink_->OnLockGranted(flags);
			locked_ = false;
			TraceImeLine(std::format("queued OnLockGranted flags=0x{:X} hr=0x{:08X}",
				flags, static_cast<unsigned>(hr)));
		}
		if (!lockQueue_.empty()) {
			PostGrantQueuedLock();
		}
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::RequestLock(DWORD dwLockFlags, HRESULT* phrSession) {
		if (!phrSession) return E_INVALIDARG;
		TextService::Instance().Trace(std::format("RequestLock flags=0x{:X} locked={} sink={} tid={} tsfTid={}",
			dwLockFlags, locked_ ? 1 : 0, sink_ ? 1 : 0,
			static_cast<unsigned>(GetCurrentThreadId()),
			static_cast<unsigned>(TextService::Instance().TsfThreadId())));
		if (!sink_) {
			*phrSession = E_FAIL;
			return S_OK;
		}
		// TS_LF_READWRITE == 0x6、TS_LF_READ == 0x2：不能用 `flags & TS_LF_READWRITE` 判写位
		// （0x2 & 0x6 也非零），否则纯读会话会被当成写会话。
		const DWORD wanted = ((dwLockFlags & TS_LF_READWRITE) == TS_LF_READWRITE) ? TS_LF_READWRITE : TS_LF_READ;
		if (locked_) {
			// 闸门一/三：已经有会话在跑时，绝不递归回调 OnLockGranted。
			// 同步锁直接拒（调用方必须改走异步），异步锁入队，等当前会话结束再授予。
			if (dwLockFlags & TS_LF_SYNC) {
				TraceImeLine("RequestLock rejected TS_E_SYNCHRONOUS");
				*phrSession = TS_E_SYNCHRONOUS;
				return S_OK;
			}
			lockQueue_.push_back(wanted);
			TraceImeLine(std::format("RequestLock queued depth={}", lockQueue_.size()));
			*phrSession = TS_S_ASYNC;
			return S_OK;
		}
		// 一次调用只授予**本次请求**这一个会话：排队的锁另走消息（GrantQueuedLock），
		// 绝不在同一次调用栈里连授多个会话——那期间消息泵停摆，和死锁同形。
		// 也绝不在会话里改文档：宿主编辑只在消息处理里、锁外落地。
		locked_ = true;
		const HRESULT sessionHr = sink_->OnLockGranted(wanted);
		locked_ = false;
		TraceImeLine(std::format("OnLockGranted hr=0x{:08X}", static_cast<unsigned>(sessionHr)));
		*phrSession = sessionHr;
		if (!lockQueue_.empty()) {
			PostGrantQueuedLock();
		}
		// 只能在锁外改文档：这里只投递，真正的落地在消息处理里（RunHostEditSession）。
		// 曾经在这里直接 ApplyPendingHostEdits：那是在 RequestLock 内部改文档，
		// TSF 正处在授予锁的过程中，文本被偷改会让它的状态机错位（偶发死锁）。
		RequestHostEditSession();
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::QueryInsert(LONG s, LONG e, ULONG, LONG* rs, LONG* re) {
		auto call = SerializeCalls();
		const LONG len = static_cast<LONG>(storeText_.size());
		const LONG start = (std::clamp)((std::min)(s, e), 0L, len);
		const LONG end = (std::clamp)((std::max)(s, e), 0L, len);
		if (rs) *rs = start;
		if (re) *re = end;
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetSelection(ULONG, ULONG cnt, TS_SELECTION_ACP* pSel, ULONG* pFetched) {
		auto call = SerializeCalls();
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
		// 读镜像：不再碰渲染线程的 textMutex_。
		const LONG anchor = static_cast<LONG>(storeAnchor_);
		const LONG caret = static_cast<LONG>(storeCaret_);
		TextService::Instance().Trace(std::format("GetSelection -> anchor={} caret={} len={}",
			anchor, caret, static_cast<LONG>(storeText_.size())));
		pSel[0].acpStart = (std::min)(anchor, caret);
		pSel[0].acpEnd = (std::max)(anchor, caret);
		pSel[0].style.ase = caret < anchor ? TS_AE_START : TS_AE_END;
		pSel[0].style.fInterimChar = FALSE;
		*pFetched = 1;
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::SetSelection(ULONG count, const TS_SELECTION_ACP* selection) {
		auto call = SerializeCalls();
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
		// 越界写进 lastSynced_ 会让下一条通知的 acpOldEnd 超过 TSF 记忆的长度，
		// TSF 校验不过会直接 fail-fast；这里一律钳到"已知长度"。
		const size_t knownLen = lastSyncedLength_;
		lastSyncedAnchor_ = (std::min)(static_cast<size_t>((std::max)(anchor, 0L)), knownLen);
		lastSyncedCaret_ = (std::min)(static_cast<size_t>((std::max)(caret, 0L)), knownLen);
		SyncMirrorFromInput();
		PostTextStoreSync();
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetText(LONG acpStart, LONG acpEnd, WCHAR* plainText, ULONG plainTextCapacity, ULONG* plainTextCopied,
		TS_RUNINFO* runInfo, ULONG runInfoCapacity, ULONG* runInfoCopied, LONG* nextAcp) {
		auto call = SerializeCalls();
		TextService::Instance().Trace(std::format("GetText start={} end={} locked={} bound={}",
			acpStart, acpEnd, locked_ ? 1 : 0, textInput_ ? 1 : 0));
		if (!locked_) return TS_E_NOLOCK;
		if (!textInput_) {
			if (plainTextCopied) *plainTextCopied = 0;
			if (runInfoCopied) *runInfoCopied = 0;
			if (nextAcp) *nextAcp = 0;
			return S_OK;
		}
		// 读镜像：IME 的整篇/分段读不再和渲染线程抢锁。
		const LONG total = static_cast<LONG>(storeText_.size());
		const LONG start = (std::clamp)(acpStart, 0L, total);
		const LONG end = acpEnd < 0 ? total : (std::clamp)(acpEnd, 0L, total);
		const LONG orderedStart = (std::min)(start, end);
		const LONG orderedEnd = (std::max)(start, end);
		const ULONG available = static_cast<ULONG>(orderedEnd - orderedStart);
		const ULONG copied = plainText && plainTextCapacity > 0 ? (std::min)(available, plainTextCapacity) : 0;
		if (copied > 0) {
			wmemcpy(plainText, storeText_.data() + orderedStart, copied);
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
		auto call = SerializeCalls();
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
		// "TSF 已知长度"只按**这次替换**推进，绝不读实时长度：实时长度里可能已经含
		// 一笔还没上报的宿主编辑，读回来等于把它记成"已知"，那笔通知就永久丢了。
		const LONG knownBefore = static_cast<LONG>(lastSyncedLength_);
		lastSyncedLength_ = static_cast<size_t>((std::max)(0L,
			knownBefore - (change.oldEnd - change.start) + (change.newEnd - change.start)));
		SyncMirrorFromInput();
		PostTextStoreSync();
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::InsertTextAtSelection(DWORD flags, const WCHAR* text, ULONG length, LONG* ps, LONG* pe, TS_TEXTCHANGE* p) {
		auto call = SerializeCalls();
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
		// "TSF 已知长度"只按**这次替换**推进，绝不读实时长度：实时长度里可能已经含
		// 一笔还没上报的宿主编辑，读回来等于把它记成"已知"，那笔通知就永久丢了。
		const LONG knownBefore = static_cast<LONG>(lastSyncedLength_);
		lastSyncedLength_ = static_cast<size_t>((std::max)(0L,
			knownBefore - (change.oldEnd - change.start) + (change.newEnd - change.start)));
		SyncMirrorFromInput();
		PostTextStoreSync();
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetEndACP(LONG* p) {
		auto call = SerializeCalls();
		if (!p) return E_INVALIDARG;
		*p = static_cast<LONG>(storeText_.size());
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetACPFromPoint(TsViewCookie, const POINT*, DWORD, LONG* p) {
		auto call = SerializeCalls();
		if (!p) return E_INVALIDARG;
		*p = static_cast<LONG>(storeCaret_);
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::GetTextExt(TsViewCookie, LONG, LONG, RECT* prc, BOOL* pfClipped) {
		auto call = SerializeCalls();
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
		auto call = SerializeCalls();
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
		// 合成会话开始：期间不核对宿主改动、不发外部通知（见 ReportHostEdits）。
		compositionActive_ = true;
		PostTextStoreSync();
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::OnUpdateComposition(ITfCompositionView*, ITfRange*) {
		auto call = SerializeCalls();
		TextService::Instance().Trace(std::format("OnUpdateComposition len={}",
			textInput_ ? static_cast<LONG>(textInput_->TextLength()) : -1L));
		PostTextStoreSync();
		return S_OK;
	}

	inline HRESULT STDMETHODCALLTYPE SimpleTextStore::OnEndComposition(ITfCompositionView*) {
		auto call = SerializeCalls();
		TextService::Instance().Trace(std::format("OnEndComposition len={}",
			textInput_ ? static_cast<LONG>(textInput_->TextLength()) : -1L));
		// 合成结束：把整段合成合并成一条撤销记录，撤销一次就能去掉上屏内容。
		// 结束回调（含 Esc / 退格删空导致的上屏或取消）期间禁止外部改动插进来：
		// 输入法会在这个回调里回调 SetText / RequestLock，重入 SetText 会让它把
		// 上一次合成当成"被提交"而不是"被取消"（Chromium 记过同一条坑）。
		cancellingComposition_ = true;
		if (textInput_) textInput_->TsfCompositionEnded();
		cancellingComposition_ = false;
		compositionActive_ = false;
		PostTextStoreSync();
		// 合成期间攒下的宿主改动在这里补一次核对（延迟到消息里，不在锁内通知）。
		RequestHostEditSession();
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
		tsfThreadId_ = GetCurrentThreadId();
		Trace(std::format("init tid={} hwnd={}", static_cast<unsigned>(tsfThreadId_), static_cast<const void*>(hwnd)));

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
