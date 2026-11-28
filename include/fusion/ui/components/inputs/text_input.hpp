#ifndef FUSION_UI_COMPONENTS_INPUTS_TEXT_INPUT_HPP
#define FUSION_UI_COMPONENTS_INPUTS_TEXT_INPUT_HPP

// TextInput：单行/多行输入，含 IME、选区、撤销重做。

#include "fusion/ui/components/primitives/progress_bar.hpp"
#include "fusion/ui/core/surface_style.hpp"


namespace fusion::ui {

	// 一次文本变更的**有界**描述（R23：绝不携带全文）。
	//   · start/removedLength/insertedLength：本次变更的区间（O(1)）；
	//   · inserted：仅当本次插入量 <= kMaxInsertedEcho（默认 64 字符）时填，
	//     超过就留空——粘贴 7000 行时也不会把整篇塞进通知里；
	//   · 需要全文请在回调里 LockRead()（R23：读取只覆盖这次回调，读完即放）。
	struct TextChange {
		static constexpr size_t kMaxInsertedEcho = 64;
		size_t start = 0;
		size_t removedLength = 0;
		size_t insertedLength = 0;
		std::wstring inserted;
		[[nodiscard]] bool HasInsertedText() const { return !inserted.empty(); }
	};

	namespace detail {

		class TextInput final : public UIComponent {
		public:
			// 本类就是文本引擎本身：宿主据此注入 IME 插入符接收方（见 UIComponent::ImeTextInput）。
			TextInput* ImeTextInput() override { return this; }
			// R16.4：整框字体。赋值后走 layout 的 SetFontFamilyName/SetFontSize/
			// SetFontWeight（styleOverride_ 路径），不新建 TextFormat。
			FontProperty& font;
			// 表面样式：四边边框宽度/颜色、四角圆角、四边内边距全部可定制。
			// 绘制与内容视区都由它推导，控件里不再有硬编码的 RoundedRect/内边距。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }

			class ReadLock {
			public:
				ReadLock(std::shared_lock<std::shared_mutex> lk,
					const std::wstring& t, size_t a, size_t c)
					: lk_(std::move(lk)), text_(&t), anchor_(a), caret_(c) {}

				std::wstring_view Text() const noexcept { return *text_; }
				size_t Length()  const noexcept { return text_->size(); }
				size_t Anchor()  const noexcept { return anchor_; }
				size_t Caret()   const noexcept { return caret_; }
				size_t SelectionStart()  const noexcept { return (std::min)(anchor_, caret_); }
				size_t SelectionLength() const noexcept { return (std::max)(anchor_, caret_) - SelectionStart(); }

			private:
				std::shared_lock<std::shared_mutex> lk_;
				const std::wstring* text_;
				size_t anchor_, caret_;
			};

			ReadLock LockRead() const {
				std::shared_lock lk(textMutex_);
				return ReadLock(std::move(lk), text_, selectionAnchor_, caret_);
			}

			size_t TextLength() const {
				std::shared_lock lk(textMutex_);
				return text_.size();
			}

			size_t TextCaret() const {
				std::shared_lock lk(textMutex_);
				return caret_;
			}

						// 宿主编辑（打字 / 回车 / 退格 / Delete / 删选区 / 撤销 / 重做 / 粘贴）的
			// 唯一入口。接了 TSF 时只入队，等平台层在**文档锁会话**里统一执行
			// （ApplyPendingHostEdits）——宿主改文本和输入法改文本落在同一把文档锁上，
			// 不存在"绕过 TSF 直接改内存"的旁路。没接 TSF（纯本地控件）时就地执行。
			struct HostEdit {
				enum class Kind { Insert, Backspace, Delete, DeleteSelection, Undo, Redo };
				Kind kind = Kind::Insert;
				std::wstring text;
			};

			using HostEditSink = std::function<void()>;

			// 析构钩子：平台层在绑定时注入，用来把 store 里的裸指针同步作废。
			// 不用"投递消息再解绑"——那一定晚于析构，TSF 线程会悬垂访问（切页必踩）。
			using DetachSink = std::function<void()>;

			// 3a：撤销栈只允许 TSF 线程改。ui 层不依赖 platform，所以由平台在绑定时注入
			// "当前线程是不是 TSF 线程"的谓词；未注入时跳过（纯本地控件没有 TSF）。
			using ThreadGuard = std::function<bool()>;

			// 3b：撤销栈的真实持有者是 store（TSF 线程独占）。没有 TSF 时（纯本地控件）
			// 回落到本地栈，行为与以前一致。
			struct EditRecord {
				size_t start = 0;
				std::wstring removed;
				std::wstring inserted;
				size_t caretBefore = 0;
			};

			using PushRecordSink = std::function<void(EditRecord)>;
			using TakeRecordSink = std::function<bool(EditRecord&)>;
			using ClearSink = std::function<void()>;
			using DepthSink = std::function<size_t()>;

			void SetUndoSinks(PushRecordSink pushUndo, PushRecordSink pushRedo, TakeRecordSink takeUndo,
				TakeRecordSink takeRedo, ClearSink clearAll, ClearSink clearRedo, DepthSink undoDepth, DepthSink redoDepth) {
				pushUndoSink_ = std::move(pushUndo);
				pushRedoSink_ = std::move(pushRedo);
				takeUndoSink_ = std::move(takeUndo);
				takeRedoSink_ = std::move(takeRedo);
				clearSink_ = std::move(clearAll);
				clearRedoSink_ = std::move(clearRedo);
				undoDepthSink_ = std::move(undoDepth);
				redoDepthSink_ = std::move(redoDepth);
			}

			void PushUndoRecord(EditRecord record) {
				if (pushUndoSink_) {
					pushUndoSink_(std::move(record));
					return;
				}
				undoStack_.push_back(std::move(record));
				if (undoStack_.size() > kUndoLimit) {
					undoStack_.erase(undoStack_.begin());
				}
				redoStack_.clear();
			}
			void PushRedoRecord(EditRecord record) {
				if (pushRedoSink_) {
					pushRedoSink_(std::move(record));
					return;
				}
				redoStack_.push_back(std::move(record));
				if (redoStack_.size() > kUndoLimit) {
					redoStack_.erase(redoStack_.begin());
				}
			}
			[[nodiscard]] bool TakeUndoRecord(EditRecord& out) {
				if (takeUndoSink_) {
					return takeUndoSink_(out);
				}
				if (undoStack_.empty()) {
					return false;
				}
				out = std::move(undoStack_.back());
				undoStack_.pop_back();
				return true;
			}
			[[nodiscard]] bool TakeRedoRecord(EditRecord& out) {
				if (takeRedoSink_) {
					return takeRedoSink_(out);
				}
				if (redoStack_.empty()) {
					return false;
				}
				out = std::move(redoStack_.back());
				redoStack_.pop_back();
				return true;
			}
			void ClearHistory() {
				if (clearSink_) {
					clearSink_();
					return;
				}
				undoStack_.clear();
				redoStack_.clear();
			}
			void ClearRedoHistory() {
				if (clearRedoSink_) {
					clearRedoSink_();
					return;
				}
				redoStack_.clear();
			}
			[[nodiscard]] size_t UndoDepth() const {
				return undoDepthSink_ ? undoDepthSink_() : undoStack_.size();
			}
			[[nodiscard]] size_t RedoDepth() const {
				return redoDepthSink_ ? redoDepthSink_() : redoStack_.size();
			}
			void SetUndoThreadGuard(ThreadGuard guard) { undoThreadGuard_ = std::move(guard); }

			void VerifyUndoThread(const char* where) const {
				if (undoThreadGuard_) {
					aver::verify(undoThreadGuard_(),
						"撤销栈只能在 TSF 线程上改：宿主编辑与 IME 写入都走 TSF 线程的锁外落地，"
						"渲染线程直接改会让撤销记录与文档错位（where 见调用点）");
				}
				(void)where;
			}

			TextInput() = default;
			~TextInput() {
				if (detachSink_) {
					detachSink_();
				}
			}

			TextInput(const TextInput&) = delete;
			TextInput& operator=(const TextInput&) = delete;

			// 平台层绑定输入框时注入：请求一次写锁会话（实现里只投递窗口消息）。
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

			// 编辑作用域（5d，R27）：在 textMutex_ 内做改动，离开作用域时**先解锁**
			// 再派发变更回调。回调里允许 LockRead()/读 text 属性——持锁派发会自锁。
			class EditScope {
			public:
				explicit EditScope(TextInput& owner)
					: owner_(owner), lock_(owner.textMutex_) {
				}
				EditScope(const EditScope&) = delete;
				EditScope& operator=(const EditScope&) = delete;
				~EditScope() {
					if (lock_.owns_lock()) {
						lock_.unlock();
					}
					owner_.DispatchPendingChange();
				}

			private:
				TextInput& owner_;
				std::unique_lock<std::shared_mutex> lock_;
			};

			[[nodiscard]] bool ConsumeHostTextChange(fusion::ui::SharedTextStoreChange& out) {
				EditScope lk(*this);
				const bool single = pendingHostChangeCount_ == 1;
				pendingHostChangeCount_ = 0;
				if (!single) {
					return false;
				}
				out = pendingHostChange_;
				return true;
			}

			[[nodiscard]] bool HasPendingHostEdits() const {
				std::shared_lock lk(textMutex_);
				return !pendingHostEdits_.empty();
			}

			void ClearPendingHostEdits() {
				EditScope lk(*this);
				pendingHostEdits_.clear();
			}

			// 文本状态版本：每次真正改动都会 +1（含等长替换），平台层靠它发现
			// "宿主改过文本"——只比长度会漏掉覆盖式修改。
			[[nodiscard]] uint64_t TextStoreVersion() const {
				std::shared_lock lk(textMutex_);
				return textVersion_;
			}

			// 自检用：从外部触发一次宿主编辑请求（内部自己加锁）。
			void RequestHostEditForTest(HostEdit op) {
				EditScope lk(*this);
				RequestHostEditLocked(std::move(op));
			}

			// 在文档锁会话里执行所有排队的宿主编辑（调用点不持 textMutex_）。
			void ApplyPendingHostEdits() {
				EditScope lk(*this);
				while (!pendingHostEdits_.empty()) {
					HostEdit op = std::move(pendingHostEdits_.front());
					pendingHostEdits_.pop_front();
					++hostEditsApplied_;
					ApplyHostEditLocked(op);
				}
			}

			bool IsMultiline() const { return multiline_; }

			// 8b：内容高度变化的通知（facade 用它请求重排）。只在编辑线程调用一次
			// 原子置位，不读文本。
			void SetLayoutChangedSink(std::function<void()> sink) {
				layoutChangedSink_ = std::move(sink);
			}

			// ---- 8b：多行内容驱动高度（SizeHint）----
			// 按完整内容在给定外框宽度下排版取高度；分片上限沿用 MultilineLayoutLimit()，
			// 只复制这一小段用于测量（R23：有界分片，不是全篇拷贝，且不持有副本）。
			[[nodiscard]] float ContentPreferredHeight(float width) const {
				if (!multiline_ || width <= 0.0f) {
					return 0.0f;
				}
				std::wstring slice;
				size_t version = 0;
				{
					std::shared_lock lk(textMutex_);
					version = textVersion_;
					const size_t limit = MultilineLayoutLimit();
					const size_t count = (std::min)(text_.size(), limit);
					slice.assign(text_.data(), count);
				}
				if (slice.empty()) {
					return 0.0f;
				}
				// 外框 - 2*(边框 1 + 左右 padding 12) - 预留纵向滚动条槽。
				const float contentWidth = (std::max)(24.0f, width - 26.0f - kScrollGutter);
				if (contentHintVersion_ == version && detail::NearlyEqual(contentHintWidth_, contentWidth, 0.5f)) {
					return contentHintHeight_;
				}
				auto layout = CreateStyledTextLayout(dwriteFactory_.Get(), format_.Get(), slice,
					contentWidth, 1000000.0f, styleOverride_ ? &textStyle_.Get() : nullptr, styledRanges_);
				if (!layout) {
					return 0.0f;
				}
				layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
				DWRITE_TEXT_METRICS metrics{};
				layout->GetMetrics(&metrics);
				contentHintVersion_ = version;
				contentHintWidth_ = contentWidth;
				contentHintHeight_ = metrics.height + 14.0f;  // 上下各 1 边框 + 6 padding
				return contentHintHeight_;
			}

			// 8b：内容实际尺寸。多行的宽度由外框决定（0 = 不提供内容宽），高度按行数。
			[[nodiscard]] D2D1_SIZE_F ContentSize(float availableWidth) const override {
				const float height = ContentPreferredHeight(availableWidth);
				if (height <= 0.0f) {
					return D2D1::SizeF(0.0f, 0.0f);
				}
				return D2D1::SizeF(0.0f, height);
			}

			// 光标这一帧会不会被画出来（见 CaretVisibleInLayout）。
			// 自检用它断言"滚出可视区就不画"，避免再出现"假光标贴在视口顶部"。
			// 自检用：多行纵向滚动条此刻是否显示、可滚距离（像素）。
			// 「逐行输入把内容顶出视口」必须出现滚动条——老实现按字符数估算，
			// 十几行短文本字符数很少就被判成"放得下"，既没滚动条、滚轮也直接失效。
			bool VerticalScrollVisibleForTest() const {
				std::shared_lock lk(textMutex_);
				return hasVerticalScroll_;
			}
			float VerticalScrollMaxOffsetForTest() const {
				std::shared_lock lk(textMutex_);
				return ComputeVisualState().maxScrollY;
			}
			bool CaretVisibleInViewport() const {
				std::shared_lock lk(textMutex_);
				if (!focused_ || !multiline_) {
					return focused_;
				}
				const auto visual = ComputeVisualState();
				return CaretVisibleInLayout(visual.layout, caret_, multilineLayoutOffset_, visual.renderText.size(),
					visual.content.top, visual.content.bottom, scrollY_);
			}

			// 自检用：整段替换文本（光标落到末尾、下一帧把视图滚到光标处）。
			void SetTextForTest(std::wstring_view value) {
				EditScope textLk(*this);
				ReplaceRange(0, text_.size(), value);
				ensureCaretVisible_ = true;
			}

			std::pair<size_t, size_t> TextSelection() const {
				std::shared_lock lk(textMutex_);
				return { selectionAnchor_, caret_ };
			}
			// 光标这一帧到底该不该画。
			//
			// 滚动视区不再搬动光标（对齐 VS Code：无选区时滚轮/滚动条只挪视图），
			// 于是光标可能停在可视带之外。这时必须不画：DrawCaret 用
			// LayoutCaret() = caret_ - 分片起点，越界时光标会被夹到分片起点，
			// 画出来就是一根贴在视口顶部的假光标——看起来像"光标没跟着滚"，
			// 实际是指到了别的文字中间。
			//
			// 判据分两层：
			//   1. 光标必须落在当前排版分片内（否则 caretLocal 被夹成 0）；
			//   2. 光标行框必须和内容矩形有交叠（半行都露不出来就不画）。
			bool CaretVisibleInLayout(IDWriteTextLayout* layout, size_t caret, size_t windowStart, size_t windowChars,
				float contentTop, float contentBottom, float scrollY) const {
				if (!layout) {
					return false;
				}
				if (caret < windowStart || caret - windowStart > windowChars) {
					return false;
				}
				FLOAT caretX = 0.0f;
				FLOAT caretY = 0.0f;
				DWRITE_HIT_TEST_METRICS metrics{};
				if (FAILED(layout->HitTestTextPosition(static_cast<UINT32>(caret - windowStart), FALSE, &caretX, &caretY, &metrics))) {
					return false;
				}
				const float top = contentTop - scrollY + metrics.top;
				const float bottom = top + (std::max)(metrics.height, 18.0f);
				return bottom > contentTop + 0.5f && top < contentBottom - 0.5f;
			}
			// 测试用：仅在设置了 FUSION_UI_TEST_DUMP 时，按 120ms 节流把滚动几何写入文件。
			void MaybeDumpScrollState() const {
				// 函数内静态对象持有流：不 new、不依赖已移除的 utils::async_log_file。
				static std::ofstream stream = [] {
					const wchar_t* path = _wgetenv(L"FUSION_UI_TEST_DUMP");
					if (!path || !*path) {
						return std::ofstream{};
					}
					return std::ofstream(path, std::ios::binary | std::ios::out | std::ios::app);
				}();
				if (!stream.is_open()) {
					return;
				}
				if (!stream) {
					return;
				}
				if (std::chrono::steady_clock::now() - lastDumpAt_ < std::chrono::milliseconds(120)) {
					return;
				}
				lastDumpAt_ = std::chrono::steady_clock::now();
				DumpMultilineScrollState();
			}
			// 自动化测试探针：把多行滚动的几何与状态写成一行，供 selftest 读回。
			// 只有在设置了 FUSION_UI_TEST_DUMP 环境变量时才会被调用，生产路径无开销。
			// 写盘走 utils::console 的异步队列——探针跑在渲染线程上，同步写文件会掉帧。
			void DumpMultilineScrollState() const {
				// 函数内静态对象持有流：不 new、不依赖已移除的 utils::async_log_file。
				static std::ofstream stream = [] {
					const wchar_t* path = _wgetenv(L"FUSION_UI_TEST_DUMP");
					if (!path || !*path) {
						return std::ofstream{};
					}
					return std::ofstream(path, std::ios::binary | std::ios::out | std::ios::app);
				}();
				if (!stream.is_open()) {
					return;
				}
				if (!stream) {
					return;
				}
				std::shared_lock lk(textMutex_);
				const auto visual = ComputeVisualState();
				const auto track = visual.verticalScroll.TrackBounds();
				const auto thumb = visual.verticalScroll.ThumbBounds();
				const size_t caretLocal = caret_ > multilineLayoutOffset_ ? caret_ - multilineLayoutOffset_ : 0;
				float caretY = -1.0f;
				float caretLineHeight = 0.0f;
				if (visual.layout) {
					const UINT32 index = static_cast<UINT32>(
						(std::min)(caretLocal, static_cast<size_t>(visual.renderText.size())));
					FLOAT caretX = 0.0f;
					DWRITE_HIT_TEST_METRICS metrics{};
					visual.layout->HitTestTextPosition(index, FALSE, &caretX, &caretY, &metrics);
					caretY = metrics.top;
					caretLineHeight = metrics.height;
				}
				std::ostringstream line;
				line << "text=" << text_.size()
					<< " caret=" << caret_
					<< " anchor=" << scrollAnchor_
					<< " win=" << multilineLayoutOffset_
					<< " scrollY=" << scrollY_
					<< " box=" << visual.box.left << "," << visual.box.top << "," << visual.box.right << "," << visual.box.bottom
					<< " content=" << visual.content.left << "," << visual.content.top << "," << visual.content.right << "," << visual.content.bottom
					<< " track=" << track.left << "," << track.top << "," << track.right << "," << track.bottom
					<< " thumb=" << thumb.left << "," << thumb.top << "," << thumb.right << "," << thumb.bottom
					<< " layoutH=" << visual.metrics.height
					<< " lines=" << visual.metrics.lineCount
					<< " winChars=" << visual.renderText.size()
					<< " viewH=" << (visual.content.bottom - visual.content.top)
					<< " caretLocal=" << caretLocal
					<< " caretY=" << caretY
					<< " lineH=" << caretLineHeight
					<< " undo=" << UndoDepth() << " redo=" << RedoDepth() << " ime=" << (imeActive_ ? 1 : 0) << " compose=" << (compState().tsfComposing ? 1 : 0) << " focused=" << (focused_ ? 1 : 0) << " caretOpacity=" << caretOpacityAnimation_.Value() << " drag=" << static_cast<int>(scrollDragMode_) << " selAnchor=" << selectionAnchor_ << " showV=" << visual.showVerticalScroll
					<< " pendEdit=" << pendingHostEdits_.size() << " applied=" << hostEditsApplied_
					// caretVis：光标这一帧到底会不会被画出来（大文本滚动后丢失就是靠它判死的）。
					<< " caretVis=" << ((!multiline_ || CaretVisibleInLayout(visual.layout, caret_,
						multilineLayoutOffset_, visual.renderText.size(), visual.content.top,
						visual.content.bottom, scrollY_)) ? 1 : 0)
					<< " enq=" << hostEditsEnqueued_ << " keydown=" << keyDownCount_
					<< " maxScrollY=" << visual.maxScrollY << "\n";
				utils::console(stream, "{}", line.str());
			}

			// TSF 合成开始 / 结束：合成期间的写入不压栈，结束时合并成一条。
			void TsfCompositionStarted(size_t start) {
				EditScope lk(*this);
				compState().tsfComposing = true;
				compState().active = false;
				compState().removed.clear();
				// 合成还没写入任何字符时 start == end，DrawImeUnderline 自然不画。
				// 这个起点必须与 TsfReplaceRange 首次写入时记下的 start 同源（都来自选区起点），
				// 否则下划线范围和真正被替换的范围会错位。
				compState().start = (std::min)(start, text_.size());
				compState().end = compState().start;
			}

			void TsfCompositionEnded() {
				EditScope lk(*this);
				compState().tsfComposing = false;
				// 防御性归零：Esc 取消时 text_ 可能一个字符都没变，终点若留着旧值，
				// 下一次合成开始前那段旧范围会被误当成"正在合成"。
				compState().end = compState().start;
				if (!compState().active) {
					return;
				}
				const size_t start = (std::min)(compState().start, text_.size());
				const size_t removedLen = compState().removed.size();
				size_t insertedLen = 0;
				if (text_.size() + removedLen >= compState().lengthBefore) {
					insertedLen = text_.size() - compState().lengthBefore + removedLen;
				}
				insertedLen = (std::min)(insertedLen, text_.size() - start);
				EditRecord record;
				record.start = start;
				record.removed = compState().removed;
				record.inserted = text_.substr(start, insertedLen);
				record.caretBefore = (std::min)(compState().caretBefore, text_.size());
				compState().active = false;
				compState().removed.clear();
				// 合成被取消时 removed 与 inserted 相同，压进去只会让第一次撤销空转。
				if (record.removed == record.inserted) {
					return;
				}
				PushUndoRecord(std::move(record));
			}

			// 测试专用：按 TSF 的真实写入顺序跑一遍合成（逐段拼音 → 上屏），
			// 让没有输入法可用的机器也能覆盖“合成合并成一条撤销记录”这条路径。
			// 只有设置了 FUSION_UI_TEST_DUMP 时才会由 WM_APP+0x51 调到这里。
			void SimulateTsfComposition(std::wstring_view pinyin, std::wstring_view committed) {
				size_t start = 0;
				{
					EditScope lk(*this);
					start = (std::min)(caret_, text_.size());
				}
				TsfCompositionStarted(start);
				const LONG begin = static_cast<LONG>(start);
				LONG currentLen = 0;
				for (size_t i = 1; i <= pinyin.size(); ++i) {
					TsfReplaceRange(begin, begin + currentLen, pinyin.substr(0, i));
					currentLen = static_cast<LONG>(i);
				}
				TsfReplaceRange(begin, begin + currentLen, committed);
				TsfCompositionEnded();
			}

			// 测试专用：合成状态的只读快照。合成状态已经不再有全局副本，
			// 断言必须从实例内部取，才验证得了"两个输入框互不影响"。
			struct TsfCompSnapshot {
				bool composing = false;
				size_t start = 0;
				size_t end = 0;
			};

			TsfCompSnapshot CompositionSnapshotForTest() const {
				std::shared_lock lk(textMutex_);
				return TsfCompSnapshot{ compState().tsfComposing, compState().start, compState().end };
			}

			size_t UndoDepthForTest() const {
				std::shared_lock lk(textMutex_);
				return UndoDepth();
			}

			// 自检用：caret 闪烁翻转了多少次（闪烁是否真的在跑，只能靠它观测）。
			unsigned CaretBlinkToggleCountForTest() const {
				return caretBlinkToggleCount_.load(std::memory_order_relaxed);
			}

			// 测试专用：核对合成状态机的三个场景（正常上屏 / Esc 取消 / 两框隔离）。
			// 没有输入法的机器上，这是唯一能覆盖"下划线区间随合成更新"的入口；
			// 断言走 aver::verify，状态错了立刻停，不留"日志里翻不到"的余地。
			void SelftestTsfCompositionState() {
				const size_t caret0 = TextCaret();
				const size_t textBefore = TextLength();
				const size_t undoBefore = UndoDepthForTest();

				// 场景 1：正常上屏。终点必须跟着每次改写推进，否则下划线只盖住第一段拼音。
				TsfCompositionStarted(caret0);
				auto state = CompositionSnapshotForTest();
				aver::verify(state.composing && state.start == caret0 && state.end == caret0,
					"合成开始时应处于合成态，且起点=终点=光标（还没写字符，先不画下划线）");
				TsfReplaceRange(static_cast<LONG>(caret0), static_cast<LONG>(caret0), L"nihao");
				state = CompositionSnapshotForTest();
				aver::verify(state.end == caret0 + 5,
					"写入一段拼音后，合成终点必须等于写入后的 newEnd，否则下划线画不全");
				TsfReplaceRange(static_cast<LONG>(caret0), static_cast<LONG>(caret0) + 5, L"你好");
				state = CompositionSnapshotForTest();
				aver::verify(state.end == caret0 + 2,
					"上屏把拼音替换成两个字后，合成终点必须收缩到新的 newEnd，否则下划线比文字长");
				aver::verify(state.start == caret0,
					"合成期间起点必须固定为第一次写入的位置，不能跟着每次改写漂移");
				TsfCompositionEnded();
				state = CompositionSnapshotForTest();
				aver::verify(!state.composing, "合成结束后必须退出合成态，否则下划线永远不消失");
				aver::verify(TextLength() == textBefore + 2,
					"上屏两个字后文本只应增加 2（合成是替换不是叠加）");
				aver::verify(UndoDepthForTest() == undoBefore + 1,
					"整段合成（多段拼音 + 上屏）在撤销栈里只能占一条记录");
				Undo();
				aver::verify(TextLength() == textBefore,
					"撤销一次就该回到合成前的文本，说明合并记录的起点和长度都对");

				// 场景 2：Esc 取消。TSF 把刚写进去的拼音又删回原文，
				// removed 与 inserted 相同，压栈只会让第一次撤销空转。
				const size_t undoAfterTyping = UndoDepthForTest();
				TsfCompositionStarted(caret0);
				TsfReplaceRange(static_cast<LONG>(caret0), static_cast<LONG>(caret0), L"nihao");
				TsfReplaceRange(static_cast<LONG>(caret0), static_cast<LONG>(caret0) + 5, L"");
				TsfCompositionEnded();
				aver::verify(TextLength() == textBefore, "取消合成后文本必须回到合成前");
				aver::verify(UndoDepthForTest() == undoAfterTyping,
					"取消合成时 removed 与 inserted 相同，撤销栈深度不许变（否则第一次撤销空转）");

				// 场景 3：两个输入框各自合成互不影响。以前状态在进程级原子里，
				// 后开始合成的那一个会把前一个的下划线范围覆盖掉——多窗口串台就是这么来的。
				TextInput other{ L"", L"", L"", dwriteFactory_, format_,
					surfaceColor_, outlineColor_, textColor_, mutedColor_, selectionColor_,
					false, std::function<void(const TextChange&)>{ nullptr } };
				other.TsfCompositionStarted(0);
				other.TsfReplaceRange(0, 0, L"ni");
				const auto otherState = other.CompositionSnapshotForTest();
				state = CompositionSnapshotForTest();
				aver::verify(!state.composing && state.start == state.end,
					"另一个输入框正在合成时，本框的合成状态必须保持干净（合成状态不能是进程级的）");
				aver::verify(otherState.composing && otherState.end == 2,
					"另一个输入框自己的合成终点要正常推进，不受本框状态影响");
				other.TsfCompositionEnded();

				// 场景 4：宿主编辑必须"入队 → 文档锁会话里执行"，不能就地改内存。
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
				Undo();
				aver::verify(TextLength() == textBefore,
					"自检收尾：文本必须回到自检前的长度");
			}

			SharedTextStoreChange TsfReplaceRange(LONG start, LONG end, std::wstring_view repl) {
				EditScope lk(*this);
				const LONG len = static_cast<LONG>(text_.size());
				const LONG s = (std::min)((std::max)(start, 0L), len);
				const LONG e = (std::min)((std::max)(end, s), len);
				if (compState().tsfComposing) {
					// 合成期间 TSF 每敲一个拼音都会改写这段文本。这里只记下合成前的原文，
					// 不压撤销栈；合成结束时由 TsfCompositionEnded 合并成一条记录。
					if (!compState().active) {
						compState().active = true;
						compState().start = static_cast<size_t>(s);
						compState().lengthBefore = text_.size();
						compState().caretBefore = caret_;
						compState().removed = text_.substr(static_cast<size_t>(s), static_cast<size_t>(e - s));
					}
				}
				else {
					RecordEdit(static_cast<size_t>(s), std::wstring_view(text_).substr(static_cast<size_t>(s), static_cast<size_t>(e - s)), repl, caret_);
				}
				text_.replace(static_cast<size_t>(s), static_cast<size_t>(e - s),
					repl.data(), repl.size());
				const size_t insertedLength = repl.size();
				const size_t removedLength = static_cast<size_t>(e - s);
				lastEditAt_ = std::chrono::steady_clock::now();
				const LONG newCaret = s + static_cast<LONG>(repl.size());
				selectionAnchor_ = static_cast<size_t>(newCaret);
				caret_ = static_cast<size_t>(newCaret);
				if (compState().tsfComposing) {
					compState().end = static_cast<size_t>(newCaret);
				}
				desiredCaretX_.reset();
				// 走 TSF 写入时同样要让内容层失效，否则粘贴/输入法上屏后画面还是旧文本，
				// 而滚动量程已经按新文本算，看起来就是"滚动条不动、内容不跟手"。
				++textVersion_;
				MarkSelectionMetricsDirty();
				MarkContentChanged();
				ensureCaretVisible_ = true;
				// TSF/IME 驱动的写入也要通知订阅者（有界区间；不回显超长粘贴）。
				NotifyChanged(static_cast<size_t>(s), removedLength, insertedLength, repl);
				return SharedTextStoreChange{ s, e, newCaret };
			}

			void TsfSetSelection(LONG anchor, LONG caret) {
				EditScope lk(*this);
				const LONG len = static_cast<LONG>(text_.size());
				selectionAnchor_ = static_cast<size_t>((std::clamp)(anchor, 0L, len));
				caret_ = static_cast<size_t>((std::clamp)(caret, 0L, len));
				// TSF 驱动的光标移动（Ctrl+Home / Ctrl+End / 方向键 / 选区）同样要
				// 把视图滚到光标处并刷新缓存，否则视觉上停在旧位置。
				desiredCaretX_.reset();
				ensureCaretVisible_ = true;
				MarkSelectionMetricsDirty();
				MarkContentChanged();
				ResetCaretBlink();
			}

			void TsfSetState(std::wstring_view text, size_t anchor, size_t caret) {
				EditScope lk(*this);
				const size_t previousLength = text_.size();
				text_.assign(text.begin(), text.end());
				ClearHistory();
				compState() = CompositionUndoState{};
				// 文本被外部整体替换后，滚动锚点必须回到开头，否则视图会停在旧位置。
				scrollAnchor_ = 0;
				scrollY_ = 0.0f;
				const size_t len = text_.size();
				selectionAnchor_ = (std::min)(anchor, len);
				caret_ = (std::min)(caret, len);
				desiredCaretX_.reset();
				ensureCaretVisible_ = true;
				++textVersion_;
				MarkSelectionMetricsDirty();
				MarkContentChanged();
				ResetCaretBlink();
				// 显式整篇替换：只报区间，不回显全文（R23；全文由订阅者 LockRead）。
				NotifyChanged(0, previousLength, text_.size(), {});
			}

			// ---- 三件套（R62 / 阶段 4）----
			//  只有 text 与 font 是**运行期**可写的（facade 暴露它们）；label/placeholder/
			//  颜色/multiline 仍是构造期常量，facade 也不暴露写入口。
			struct Options {
				// 顺序 = 调用点惯用顺序（.label → .placeholder → .text → .multiline）：
				// 指定初始化必须按声明顺序写，否则 MSVC 报 C5337 且**按声明顺序执行**。
				std::wstring label;
				std::wstring placeholder;
				Property<std::wstring> text{};
				Property<FontSpec> font{};
				D2D1_COLOR_F surfaceColor{};
				D2D1_COLOR_F outlineColor{};
				D2D1_COLOR_F textColor{};
				D2D1_COLOR_F mutedColor{};
				D2D1_COLOR_F selectionColor{};
				bool multiline = false;
				Size width{};
				Size height{};
			};

			struct Slots {};
			struct Events { ::ui::Signal<::fusion::ui::TextChange> textChanged; };

			static constexpr bool kAcceptsChildren = true;

			template <class Context>
			TextInput(Options& options, Slots&, Events& events, const Context& context)
				: options_(options),
				  events_(events),
				  label_(options.label),
				  placeholder_(options.placeholder),
				  text_(options.text.Get()),
				  dwriteFactory_(context.dwriteFactory),
				  surfaceColor_(options.surfaceColor),
				  outlineColor_(options.outlineColor),
				  textColor_(options.textColor),
				  mutedColor_(options.mutedColor),
				  selectionColor_(options.selectionColor),
				  multiline_(options.multiline),
				  // format 由 InitializeLook 注入，这里先放空样式（颜色/字体随后填）。
				  textStyle_(MakeTextStyleProperty(TextStyle{ .color = options.textColor }, [this]() { styleOverride_ = true; InvalidateTextLayoutState(); MarkContentChanged(); })),
				  labelStyle_(MakeTextStyleProperty(TextStyle{ .color = options.mutedColor }, [this]() { labelStyleOverride_ = true; MarkContentChanged(); })),
				  font(font_),
				  font_(MakeFontProperty(options.font.Get(), [this]() {
					options_.font.StoreSilently(font_.Get());
					textStyle_.Mutate([spec = font_.Get()](TextStyle& style) {
						style.font = spec;
						style.SyncFontToLegacyMirror();
					});
					styleOverride_ = true;
					InvalidateTextLayoutState();
					MarkContentChanged();
				  })) {
				caret_ = text_.size();
				selectionAnchor_ = caret_;
				onChanged_ = [this](const TextChange& change) {
					events_.textChanged.Emit(change);
					PublishText();
				};
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			TextInput(std::wstring label, std::wstring placeholder, std::wstring initialText,
				ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor, const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor, const D2D1_COLOR_F& mutedColor,
				const D2D1_COLOR_F& selectionColor, bool multiline,
				std::function<void(const TextChange&)> onChanged)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(storage_->events),
				  label_(std::move(label)),
				  placeholder_(std::move(placeholder)),
				  text_(std::move(initialText)),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(surfaceColor),
				  outlineColor_(outlineColor),
				  textColor_(textColor),
				  mutedColor_(mutedColor),
				  selectionColor_(selectionColor),
				  multiline_(multiline),
				  onChanged_(std::move(onChanged)),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor_), [this]() { styleOverride_ = true; InvalidateTextLayoutState(); MarkContentChanged(); })),
				  labelStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), mutedColor_), [this]() { labelStyleOverride_ = true; MarkContentChanged(); })),
				  font(font_),
				  font_(MakeFontProperty(CaptureFontSpec(format_.Get()), [this]() {
					textStyle_.Mutate([spec = font_.Get()](TextStyle& style) {
						style.font = spec;
						style.SyncFontToLegacyMirror();
					});
					styleOverride_ = true;
					InvalidateTextLayoutState();
					MarkContentChanged();
				})) {
				options_.text.StoreSilently(text_);
				options_.font.StoreSilently(font_.Get());
				caret_ = text_.size();
				selectionAnchor_ = caret_;
				WireProperties();
			}

		public:
			// 框架引导：format 与主题色由 facade 注入（颜色是构造期常量）。
			void InitializeLook(ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& mutedColor, const D2D1_COLOR_F& selectionColor) {
				format_ = std::move(format);
				surfaceColor_ = surfaceColor;
				outlineColor_ = outlineColor;
				textColor_ = textColor;
				mutedColor_ = mutedColor;
				selectionColor_ = selectionColor;
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor_);
				});
				labelStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), mutedColor_);
				});
			}

			// 整段替换（外部写 `input.text = ...` 走这里）：光标落末尾、下一帧滚到光标。
			void SetText(std::wstring_view value) {
				if (value == currentText_) {
					return;
				}
				EditScope textLk(*this);
				ReplaceRange(0, text_.size(), value);
				ensureCaretVisible_ = true;
				PublishText();
			}

		private:
			// 把**权威副本**（text_，受 textMutex_ 保护）同步到 Options 的镜像属性。
			void PublishText() {
				std::shared_lock lk(textMutex_);
				currentText_ = text_;
				options_.text.StoreSilently(std::wstring(text_));
			}

			void WireProperties() {
				options_.text.AddOnDirty([this]() {
					SetText(options_.text.Get());
				});
				options_.font.AddOnDirty([this]() {
					const FontSpec spec = options_.font.Get();
					font_.StoreSilently(spec);
					textStyle_.Mutate([spec](TextStyle& style) {
						style.font = spec;
						style.SyncFontToLegacyMirror();
					});
					styleOverride_ = true;
					InvalidateTextLayoutState();
					MarkContentChanged();
				});
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Events& events_;
			std::wstring currentText_;              // 外部文本快照（避免重复整段替换）

		public:

			// 兼容旧回调（5e 删除 demo/gallery 的旧调度后删掉这个重载）：
			// 旧调用点只关心"文本变了"这个事件；这里给的是**有界**的本次插入回显
			// （≤64 字符），不是全文——R23 不允许为了兼容再复制整篇。
			TextInput(std::wstring label,
				std::wstring placeholder,
				std::wstring initialText,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& mutedColor,
				const D2D1_COLOR_F& selectionColor,
				bool multiline,
				std::function<void(std::wstring_view)> onChanged)
				: TextInput(std::move(label), std::move(placeholder), std::move(initialText),
					std::move(dwriteFactory), std::move(format),
					surfaceColor, outlineColor, textColor, mutedColor, selectionColor, multiline,
					[legacy = std::move(onChanged)](const TextChange& change) {
						if (legacy) {
							legacy(std::wstring_view(change.inserted));
						}
					}) {
			}

			// 只在真的需要每帧更新时才算动态：有焦点（caret 闪烁依赖连续帧）、
			// 或者有动画/滚动条淡入淡出/拖拽自动滚动在跑。
			// 其它时候走静态段，内容变化由 MarkContentChanged 触发重录——
			// 以前这里恒 true，导致每个输入框（哪怕没聚焦）都每帧重绘。
			bool IsDynamic() const override { return focused_ || WantsFrameTick(); }
			bool SupportsCachedRendering() const override { return false; }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::IBeam; }
			bool IsAnimating() const override {
				return UIComponent::IsAnimating() || caretOpacityAnimation_.IsAnimating() || horizontalScrollVisibilityAnimation_.IsAnimating() || verticalScrollVisibilityAnimation_.IsAnimating()
					;
			}

			bool WantsFrameTick() const override {
				std::shared_lock textLk(textMutex_);
				const auto now = std::chrono::steady_clock::now();
				const bool caretNeedsTick = focused_
					&& (caretOpacityAnimation_.IsAnimating() || now >= nextCaretBlinkToggle_);
				return caretNeedsTick
					|| IsAnimating()
					|| HorizontalScrollRevealActive()
					|| VerticalScrollRevealActive()
					|| dragAutoScrollDir_ != 0;
			}

			// caret 闪烁不属于"正在跑的补间"（两次翻转之间要停 530ms），
			// 所以它登记的不是"现在要帧"，而是"下一次翻转的时刻"：
			// 宿主睡到那一刻再叫我们，既不空转也不会漏翻。
			// 登记点只有两处：ResetCaretBlink（聚焦/打字重置）与翻转之后。
			void PublishCaretDeadline() {
				if (!frameScheduler_) {
					return;
				}
				if (focused_) {
					frameScheduler_->ScheduleFrameAt(this, nextCaretBlinkToggle_);
				}
				else {
					frameScheduler_->CancelFrameAt(this);
				}
			}

			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				const D2D1_RECT_F box = TextBounds();
				if (!PointInRect(box, point)) {
					return CursorKind::Arrow;
				}
				if (hasVerticalScroll_ && PointInRect(lastVerticalScrollTrack_, point)) {
					return CursorKind::Arrow;
				}
				if (hasHorizontalScroll_ && PointInRect(lastHorizontalScrollTrack_, point)) {
					return CursorKind::Arrow;
				}
				return CursorKind::IBeam;
			}

			void SyncFromSharedTextStore() {
				EditScope textLk(*this);
				// 合成状态已不再从这里同步：起点/终点由 TsfCompositionStarted、TsfReplaceRange、
				// TsfCompositionEnded 直接写在 compState() 上（进程级全局会多窗口串台）。
				// 这个方法现在只负责清掉 IMM32 的临时状态并让布局/内容缓存失效。
				imeActive_ = false;
				imeComposition_.clear();
				compositionReplaceLength_ = 0;
				imeCursorPos_ = 0;
				desiredCaretX_.reset();
				ensureCaretVisible_ = true;
				// 这里**不动 textVersion_**：这个方法不改文本，动版本号会让
				// "版本变了"变成幻影改动，下次核对就补一条根本没发生的 OnTextChange，
				// 输入法会当成"外部改了文本"而重启合成（TSF_IME.md §10 的回声机制）。
				MarkSelectionMetricsDirty();
				InvalidateTextLayoutState();
				MarkContentChanged();
				ResetCaretBlink();
			}

			// 宿主注入插入符接收方：注入后不再写进程级全局，避免多窗口互相覆盖。
			void SetImeCaretSink(ImeCaretSink sink) {
				imeCaretSink_ = std::move(sink);
				// 注入方拿到 sink 就应该立刻看到当前位置，否则要等下一次输入事件。
				if (focused_ && imeCaretSink_) {
					CalculateAndPublishImeCaretImmediate(ComputeVisualState());
				}
			}

			// TSF 文本存储接管/释放本输入框时由平台层设置。
			// 接管期间必须关掉"把字母让给 IMM32"的旧逻辑：TSF 输入法通过
			// ITextStoreACP 提交文字，IMM32 的转换调用在 TSF 下根本不会执行，
			// 继续 defer 只会把字母丢掉——表现就是打了字母什么都不出现。
			void SetTsfTextStoreActive(bool active) { tsfTextStoreActive_ = active; }

			void BindImeWindow(HWND hwnd) {
				EditScope textLk(*this);
				if (!hwnd || imeWindow_ == hwnd) return;
				imeWindow_ = hwnd;
				if (focused_) {
					CalculateAndPublishImeCaretImmediate(ComputeVisualState());
				}
			}

			void ApplyStyledRanges(std::vector<StyledTextRange> ranges) {
				styledRanges_ = std::move(ranges);
				InvalidateTextLayoutState();
				MarkContentChanged();
			}

			void OnAttachAnimations() override {
				if (animator_) {
					animator_->Attach(caretOpacityAnimation_, 1.0f);
					animator_->Attach(horizontalScrollVisibilityAnimation_, 0.0f);
					animator_->Attach(verticalScrollVisibilityAnimation_, 0.0f);
				}
			}

			// 绘制阶段需要的共享状态（text_/caret_/composition 等）在锁内一次性拷出来。
			// 拿到它之后绘制就在锁外进行：IME 的 SetText 只需要等这一小段快照，
			// 不用等一整帧的命令列表录制与 D2D 调用。
			struct RenderSnapshot {
				bool imeActive = false;
				bool hasSelection = false;
				size_t selectionStart = 0;
				size_t selectionLength = 0;
				size_t displayTextSize = 0;
				size_t layoutOffset = 0;
				size_t absoluteCaret = 0;
				size_t layoutCaret = 0;
				bool composing = false;
				size_t compositionStart = 0;
				size_t compositionEnd = 0;
			};

			RenderSnapshot SnapshotForDraw() {
				RenderSnapshot s{};
				s.imeActive = imeActive_;
				s.hasSelection = HasSelection();
				s.selectionStart = SelectionStart();
				s.selectionLength = SelectionLength();
				s.displayTextSize = DisplayText().size();
				s.layoutOffset = LayoutOffset();
				s.absoluteCaret = caret_;
				s.layoutCaret = LayoutCaret();
				s.composing = compState().tsfComposing;
				s.compositionStart = compState().start;
				s.compositionEnd = compState().end;
				return s;
			}

			void Render(ID2D1DeviceContext* context) override {
				// 拖拽自动滚动要在拿到共享锁之前推进状态（它需要写锁）。
				AdvanceDragAutoScroll();

				// ========== 短锁：快照 + 本帧要推进的状态 ==========
				// 命令列表录制与所有 D2D 调用都搬到锁外：IME 的 SetText/GetText 只需要
				// 等这一小段快照，不用等一整帧（以前整帧持锁，输入法写入要等 1~3ms）。
				// 用 optional 就地构造：直接 `VisualState visual; visual = ComputeVisualState();`
				// 会多一次移动/拷贝（VisualState 里有字符串与 metrics 向量），实测 Release 多 0.3ms。
				std::optional<VisualState> visualStorage;
				RenderSnapshot snap{};
				float horizontalScrollOpacity = 0.0f;
				float verticalScrollOpacity = 0.0f;
				float scrollX = 0.0f;
				float scrollY = 0.0f;
				bool focused = false;
				float caretOpacity = 0.0f;
				uint64_t frameTextVersion = 0;
				size_t frameWindowStart = 0;
				size_t frameMultilineWindowStart = 0;
				size_t frameLayoutLimit = 0;
				{
					std::shared_lock textLk(textMutex_);
					UpdateCaretBlink();
					visualStorage.emplace(ComputeVisualState());
					VisualState& visual = *visualStorage;

					horizontalScrollOpacity = visual.horizontalOpacity;
					verticalScrollOpacity = visual.verticalOpacity;
					if (!multiline_ && HorizontalOverflowHintActive() && horizontalScrollOpacity < 0.01f) {
						horizontalScrollOpacity = 1.0f;
					}
					if (multiline_ && VerticalOverflowHintActive() && verticalScrollOpacity < 0.01f) {
						verticalScrollOpacity = 1.0f;
					}

					UpdateScrollbarVisibilityAnimations(visual);
					SyncScrollOffsets(visual.layout, visual.content);
					if (multiline_) { MaybeDumpScrollState(); }

					if (focused_ && imeWindow_) {
						CalculateAndPublishImeCaretImmediate(visual);
					}

					if (!multiline_) {
						const float visibleWidth = (std::max)(1.0f, visual.content.right - visual.content.left);
						const float drawMaxScrollX = (std::max)(0.0f,
							MeasureSingleLineContentWidth(visual.renderText) - visibleWidth + 4.0f);
						const float clampedScrollX = (std::clamp)(scrollX_, 0.0f, drawMaxScrollX);
						if (!NearlyEqual(clampedScrollX, scrollX_, 0.001f)) {
							scrollX_ = clampedScrollX;
						}
					}

					snap = SnapshotForDraw();
					scrollX = scrollX_;
					scrollY = scrollY_;
					focused = focused_;
					caretOpacity = caretOpacityAnimation_.Value();
					frameTextVersion = textVersion_;
					frameWindowStart = singleLineLayoutOffset_;
					frameMultilineWindowStart = multilineLayoutOffset_;
					frameLayoutLimit = multiline_ ? MultilineLayoutLimit() : SingleLineLayoutLimit();
				}

				VisualState& visual = *visualStorage;
				// origin：内容坐标 (0,0) 映射到视口的锚点
				float originY = visual.content.top - scrollY;
				if (!multiline_) {
					const float visibleHeight = (std::max)(1.0f, visual.content.bottom - visual.content.top);
					const float textHeight = (std::max)(visual.metrics.height, detail::kLineHeight);
					originY = visual.content.top
						+ (std::max)(0.0f, std::floor((visibleHeight - textHeight) * 0.5f))
						- scrollY;
				}
				const D2D1_POINT_2F origin = D2D1::Point2F(visual.content.left - scrollX, originY);

				// ========== 内容层失效判定：【R13】只判三条 ==========
				const bool layoutChanged = (staticLayerTextVersion_ != frameTextVersion);
				const bool windowStartChanged = (staticLayerWindowStart_ != frameWindowStart)
					|| (staticLayerMultilineWindowStart_ != frameMultilineWindowStart);
				const bool limitChanged = (staticLayerLayoutLimit_ != frameLayoutLimit);
				const bool staticDirty = !staticLayerCache_
					|| layoutChanged || windowStartChanged || limitChanged;

				if (staticDirty) {
					ComPtr<ID2D1Image> prevTarget;
					context->GetTarget(&prevTarget);
					staticLayerCache_.Reset();
					context->CreateCommandList(&staticLayerCache_);
					if (staticLayerCache_) {
						context->SetTarget(staticLayerCache_.Get());
						RenderContentLayer(context, visual);   // 内容坐标系录制
						context->SetTarget(prevTarget.Get());
						staticLayerCache_->Close();
					}
					staticLayerTextVersion_ = frameTextVersion;
					staticLayerWindowStart_ = frameWindowStart;
					staticLayerMultilineWindowStart_ = frameMultilineWindowStart;
					staticLayerLayoutLimit_ = frameLayoutLimit;
				}

				// ========== 每帧：Chrome（标签 + 框 + 边框）==========
				DrawChrome(context, visual);

				// ========== 每帧：内容区 ==========
				context->PushAxisAlignedClip(visual.content, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

				// 1. 选区（在 glyph 下层）
				// 填充用 accent 的淡色版：直接拿 accent 原色铺底太深，正文压在上面几乎看不清。
				DrawSelection(context, visual.layout, origin, visual.content, snap,
					PrepareSharedBrush(context, SharedBrushSlot::Primary, SelectionFillColor()));

				// 2. 内容层回放（用滚动变换映射到视口）
				if (staticLayerCache_) {
					D2D1_MATRIX_3X2_F previous{};
					context->GetTransform(&previous);
					context->SetTransform(D2D1::Matrix3x2F::Translation(origin.x, origin.y));
					context->DrawImage(staticLayerCache_.Get());
					// 还原宿主的变换，不要写死 Identity（会泄漏到兄弟控件）。
					context->SetTransform(previous);
				}

				// 3. IME 下划线 / Placeholder（在 glyph 上层）
				if (visual.renderText.empty()) {
					DrawPlaceholder(context, visual);
				}
				else {
					DrawImeUnderline(context, visual.layout, origin, visual.content, snap,
						PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_));
				}

				// ========== 每帧：光标（必须在内容裁切内绘制）==========
				// DrawCaret 用的是分片内坐标加滚动原点，一旦光标所在行被滚出可视区，
				// 它的 y 就会落到内容矩形之外。放在 PopAxisAlignedClip 之后画，
				// 光标会被原样画到输入框外面，也就是肉眼看到的「光标出界」。
				if (focused && caretOpacity > 0.15f
					&& CaretVisibleInLayout(visual.layout, snap.absoluteCaret, frameMultilineWindowStart,
						visual.renderText.size(), visual.content.top, visual.content.bottom, scrollY)) {
					DrawCaret(context, visual.layout, origin,
						styleOverride_ ? textStyle_->color : textColor_,
						caretOpacity, snap.layoutCaret);
				}

				context->PopAxisAlignedClip();

				// ========== 每帧：滚动条 ==========
				DrawScrollbars(context, visual, horizontalScrollOpacity, verticalScrollOpacity);
				// 命中测试要用与屏幕一致的窗口/滚动，而不是重新算一次视觉状态。
				// 必须每帧更新：以前这段被写在光标绘制分支里，光标一闪烁熄灭
				// 命中缓存就停止刷新，点选会用到上一帧甚至上一个分片的几何。
				handleVisual_ = visual;
				handleScrollX_ = scrollX;
				handleScrollY_ = scrollY;
				handleOffset_ = snap.layoutOffset;
				handleVersion_ = frameTextVersion;
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				EditScope textLk(*this);
				auto visual = ComputeVisualState();
				if (visual.showHorizontalScroll && visual.horizontalScroll.HitTrack(point)) {
					UIComponent::OnPointerDown(point);
					scrollDragMode_ = ScrollDragMode::Horizontal;
					AssignAndDirty(horizontalScrollHovered_, true);
					TouchHorizontalScrollReveal();
					ensureCaretVisible_ = false;
					dragOrigin_ = point;
					originScrollX_ = scrollX_;
					if (!visual.horizontalScroll.HitThumb(point)) {
						const float nextScrollX = (std::clamp)(ScrollbarOffsetForPointer(visual.horizontalScroll, point.x), 0.0f, visual.maxScrollX);
						if (!NearlyEqual(nextScrollX, scrollX_, 0.001f)) {
							scrollX_ = nextScrollX;
							MarkCacheDirty();
						}
						originScrollX_ = scrollX_;
					}
					ResetCaretBlink();
					return;
				}
				// 轨道本身只有几个逻辑像素宽，很难抓；把右内侧整条护栏都算作滚动条命中区。
				const bool inVerticalGutter = multiline_ && visual.showVerticalScroll
					&& point.x >= visual.box.right - (kScrollGutter + 10.0f) && point.x <= visual.box.right
					&& point.y >= visual.box.top && point.y <= visual.box.bottom;
				if (visual.showVerticalScroll && (visual.verticalScroll.HitTrack(point) || inVerticalGutter)) {
					UIComponent::OnPointerDown(point);
					scrollDragMode_ = ScrollDragMode::Vertical;
					AssignAndDirty(verticalScrollHovered_, true);
					TouchVerticalScrollReveal();
					ensureCaretVisible_ = false;
					dragOrigin_ = point;
					originScrollY_ = scrollY_;
					if (!visual.verticalScroll.HitThumb(point)) {
						const float viewportPx = (std::max)(1.0f, visual.box.bottom - visual.box.top);
						const float nextOffset = (std::clamp)(
							ScrollbarOffsetForPointer(visual.verticalScroll, point.y),
							0.0f, visual.verticalScroll.MaxOffset());
						const size_t nextAnchor = AnchorForScrollOffset(nextOffset, viewportPx);
						if (nextAnchor != scrollAnchor_) {
							scrollAnchor_ = nextAnchor;
							MarkCacheDirty();
						}
						originScrollY_ = scrollY_;
					}
					ResetCaretBlink();
					return;
				}

				UIComponent::OnPointerDown(point);
				draggingSelection_ = true;
				const size_t index = HitTestText(point);
				caret_ = index;
				selectionAnchor_ = index;
				MarkSelectionMetricsDirty();
				desiredCaretX_.reset();
				ensureCaretVisible_ = false;
				PublishSharedTextStoreSelectionOnly();
				if (imeActive_ && imeWindow_) {
					CalculateAndPublishImeCaretImmediate(ComputeVisualState());
				}
				ResetCaretBlink();
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				EditScope textLk(*this);
				if (scrollDragMode_ != ScrollDragMode::None && pressed_) {
					auto visual = ComputeVisualState();
					if (scrollDragMode_ == ScrollDragMode::Horizontal && visual.showHorizontalScroll) {
						TouchHorizontalScrollReveal();
						const auto track = visual.horizontalScroll.TrackBounds();
						const auto thumb = visual.horizontalScroll.ThumbBounds();
						const float travel = (std::max)(1.0f, (track.right - track.left) - (thumb.right - thumb.left));
						const float nextScrollX = (std::clamp)(originScrollX_ + ((point.x - dragOrigin_.x) / travel) * visual.maxScrollX, 0.0f, visual.maxScrollX);
						if (!NearlyEqual(nextScrollX, scrollX_, 0.001f)) {
							scrollX_ = nextScrollX;
							MarkCacheDirty();
						}
						ensureCaretVisible_ = false;
						return;
					}
					// 拖拽一旦开始就跟着指针走：不依赖 showVerticalScroll，
					// 否则锚点移到文档边缘时该标志抖动会让拖动"中途卡住"。
					if (scrollDragMode_ == ScrollDragMode::Vertical && visual.renderVerticalScroll) {
						TouchVerticalScrollReveal();
						const float viewportPx = (std::max)(1.0f, visual.box.bottom - visual.box.top);
						const float nextOffset = (std::clamp)(
							ScrollbarOffsetForPointer(visual.verticalScroll, point.y),
							0.0f, visual.verticalScroll.MaxOffset());
						const size_t nextAnchor = AnchorForScrollOffset(nextOffset, viewportPx);
						if (nextAnchor != scrollAnchor_) {
							scrollAnchor_ = nextAnchor;
							MarkCacheDirty();
						}
						ensureCaretVisible_ = false;
						return;
					}
				}
				if (draggingSelection_) {
					dragAutoScrollPoint_ = point;
					int dir = 0;
					// 只有多行输入框才有「拖到框外继续滚」这回事：单行输入框纵向拖出去
					// 仍然走命中测试，行为与以前一致。
					if (multiline_) {
						const auto dragVisual = ComputeVisualState();
						if (point.y < dragVisual.content.top) {
							dir = -1;
						}
						else if (point.y > dragVisual.content.bottom) {
							dir = 1;
						}
					}
					dragAutoScrollDir_ = dir;
					if (dir != 0) {
						// 指针已经拖到框外：先把活动端顶到边缘，之后每帧继续滚。
						ExtendSelectionToEdge(static_cast<float>(dir), point.x);
						lastAutoScrollAt_ = std::chrono::steady_clock::now();
						return;
					}
					const size_t newCaret = HitTestText(point);
					if (newCaret != caret_) {
						caret_ = newCaret;
						MarkSelectionMetricsDirty();
						PublishSharedTextStoreSelectionOnly();
						desiredCaretX_.reset();
						ensureCaretVisible_ = true;
						if (imeActive_ && imeWindow_) {
							CalculateAndPublishImeCaretImmediate(ComputeVisualState());
						}
						ResetCaretBlink();
					}
				}
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				EditScope textLk(*this);
				if (scrollDragMode_ != ScrollDragMode::None) {
					scrollDragMode_ = ScrollDragMode::None;
					UIComponent::OnPointerUp(point);
					return;
				}
				UIComponent::OnPointerUp(point);
				draggingSelection_ = false;
				dragAutoScrollDir_ = 0;
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered && scrollDragMode_ == ScrollDragMode::None) {
					AssignAndDirty(horizontalScrollHovered_, false);
					AssignAndDirty(verticalScrollHovered_, false);
				}
			}

			// 按可视行数滚动多行视图，返回实际滚动的行数（被文档边界夹住时小于请求值）。
			// 用与滚动条拖动同一套「字符 <-> 偏移」模型，所以拖拽自动滚动和拖滚动条
			// 走到的是同一个锚点区间，不会一个能滚到底、一个提前停住。
			float ScrollByLines(float lines) {
				if (!multiline_ || text_.empty() || NearlyEqual(lines, 0.0f, 0.001f)) {
					return 0.0f;
				}
				auto visual = ComputeVisualState();
				const float viewportPx = (std::max)(1.0f, visual.box.bottom - visual.box.top);
				const float lineHeight = (std::max)(1.0f, EstimateLineHeight());
				const size_t total = text_.size();
				// 与滚动条拖动/量程同一套量纲：像素 <-> 字符用实测密度换算。
				const float charsPerPx = (measuredPxPerChar_ > 0.0001f)
					? (1.0f / measuredPxPerChar_)
					: (VisibleCharsFor(viewportPx) / viewportPx);
				const float visibleChars = (std::max)(1.0f, viewportPx * charsPerPx);
				// 锚点最多到「总字数 - 一屏字数」，再往后视图不动。
				const size_t visibleCount = static_cast<size_t>(visibleChars);
				const size_t maxAnchor = (total > visibleCount) ? (total - visibleCount) : 0;
				const float charsPerLine = (std::max)(1.0f, lineHeight * charsPerPx);
				const float current = static_cast<float>(scrollAnchor_);
				const float target = (std::clamp)(current + charsPerLine * lines, 0.0f,
					static_cast<float>(maxAnchor));
				const size_t nextAnchor = static_cast<size_t>(std::lround(target));
				if (nextAnchor == scrollAnchor_) {
					return 0.0f;
				}
				const size_t previous = scrollAnchor_;
				scrollAnchor_ = nextAnchor;
				lastScrollAt_ = std::chrono::steady_clock::now();
				ensureCaretVisible_ = false;
				MarkCacheDirty();
				return (static_cast<float>(nextAnchor) - static_cast<float>(previous)) / charsPerLine;
			}

			// 把选区的活动端放到视口的上/下边缘。配合滚动就得到「持续扩大选区」：
			// 锚点不动，活动端每滚一行换一行，选区只增不减。
			void ExtendSelectionToEdge(float direction, float pointerX) {
				auto visual = ComputeVisualState();
				if (!visual.layout) {
					return;
				}
				const float y = (direction < 0.0f)
					? visual.content.top + 1.0f
					: visual.content.bottom - 1.0f;
				const float minX = visual.content.left + 1.0f;
				const float maxX = (std::max)(minX, visual.content.right - 1.0f);
				const D2D1_POINT_2F hit{ (std::clamp)(pointerX, minX, maxX), y };
				const size_t index = HitTestText(hit);
				if (index == caret_) {
					return;
				}
				caret_ = index;
				desiredCaretX_.reset();
				MarkSelectionMetricsDirty();
				PublishSharedTextStoreSelectionOnly();
				ResetCaretBlink();
			}

			// 拖拽到框外后视图要自己继续滚：指针停着不动也得滚，所以只能由帧循环驱动。
			void AdvanceDragAutoScroll() {
				if (dragAutoScrollDir_ == 0) {
					return;
				}
				EditScope textLk(*this);
				if (!pressed_ || !draggingSelection_) {
					dragAutoScrollDir_ = 0;
					return;
				}
				const auto now = std::chrono::steady_clock::now();
				if (now - lastAutoScrollAt_ < std::chrono::milliseconds(28)) {
					return;
				}
				lastAutoScrollAt_ = now;
				const float moved = ScrollByLines(dragAutoScrollDir_ > 0 ? 1.0f : -1.0f);
				ExtendSelectionToEdge(static_cast<float>(dragAutoScrollDir_), dragAutoScrollPoint_.x);
				if (moved == 0.0f) {
					// 已经滚到文档尽头：停止请求帧，选区停在边缘。
					dragAutoScrollDir_ = 0;
				}
			}

			bool OnMouseWheel(int delta, D2D1_POINT_2F point) override {
				EditScope textLk(*this);
				if (!multiline_ && (singleLineLayoutOffset_ > 0 || text_.size() > SingleLineLayoutLimit())) {
					const float visibleW = (std::max)(1.0f, bounds_.right - bounds_.left - 24.0f);
					const size_t charsPerScreen = (std::max)(size_t(1),
						static_cast<size_t>(visibleW / 8.0f));
					if (delta > 0) {
						const size_t step = (std::min)(charsPerScreen, caret_);
						if (step > 0) MoveCaret(caret_ - step, false);
					}
					else {
						const size_t room = text_.size() - caret_;
						const size_t step = (std::min)(charsPerScreen, room);
						if (step > 0) MoveCaret(caret_ + step, false);
					}
					return true;
				}
				auto visual = ComputeVisualState();
				if (!PointInRect(visual.box, point)) {
					return false;
				}
				if (multiline_) {
					if (!visual.showVerticalScroll) {
						return false;
					}
					const bool hadSelection = (caret_ != selectionAnchor_);
					const size_t caretSnapshot = caret_;
					const size_t anchorSnapshot = selectionAnchor_;
					const size_t before = scrollAnchor_;
					const size_t total = text_.size();
					if (visual.layout && total > 0) {
						const size_t windowStart = multilineLayoutOffset_;
						const size_t anchorLocal = (scrollAnchor_ > windowStart) ? (scrollAnchor_ - windowStart) : 0;
						FLOAT anchorX = 0.0f;
						FLOAT anchorY = 0.0f;
						DWRITE_HIT_TEST_METRICS anchorMetrics{};
						if (SUCCEEDED(visual.layout->HitTestTextPosition(
							static_cast<UINT32>(anchorLocal), FALSE, &anchorX, &anchorY, &anchorMetrics))) {
							const float stepY = EstimateLineHeight() * 3.0f * (delta > 0 ? -1.0f : 1.0f);
							const float viewportH = (std::max)(1.0f, visual.content.bottom - visual.content.top);
							// 视图能滚到的最大锚点高度。超过它视图就跟不动了，
							// 再推锚点只会把光标一点点挤出可视区，这就是「光标出界」。
							const float maxAnchorY = (std::max)(0.0f, visual.metrics.height + EstimateLineHeight() - viewportH);
							const float targetY = (std::clamp)(anchorY + stepY, 0.0f, maxAnchorY);
							BOOL trailing = FALSE;
							BOOL inside = FALSE;
							DWRITE_HIT_TEST_METRICS metrics{};
							if (SUCCEEDED(visual.layout->HitTestPoint(0.0f, targetY, &trailing, &inside, &metrics))) {
								const size_t target = windowStart + metrics.textPosition;
								scrollAnchor_ = (std::min)(target, total - 1);
							}
						}
					}
					lastScrollAt_ = std::chrono::steady_clock::now();
					ensureCaretVisible_ = false;
					if (scrollAnchor_ != before) {
						MarkCacheDirty();
					}
					if (hadSelection) {
						// 有选区时对齐 VS Code：选区延长，活动端（caret）跟着滚到视口边缘。
						// 锚点不动、活动端每滚一格换一行，选区只增不减，反向滚就缩回去。
						caret_ = caretSnapshot;
						selectionAnchor_ = anchorSnapshot;
						ExtendSelectionToEdge((delta > 0) ? -1.0f : 1.0f, point.x);
					}
					// 没有选区时什么都不做：滚轮只挪视图，光标留在自己的文字偏移上。
					// 这正是 VS Code 的行为——光标可以被滚出可视区（那时不画，
					// 见 CaretVisibleInLayout），下一次打字时再把它滚回来
					// （InsertText -> ensureCaretVisible_ -> SyncScrollOffsets）。
					//
					// 以前这里会把光标按锚点位移"平移"同样的字符数，本意是避免
					// "光标被留在可视区外、打字时视图猛跳"，但那个位移用的是
					// 「字符/像素」估算，每滚一格都会偏一点，实测滚两格光标就被顶到
					// 视口上边缘并钉在那里——用户看到的就是"滚视区时 caret 跟着动"。
					TouchVerticalScrollReveal();
					// 输入框内可滚动时始终消费滚轮，即使已到边界。
					// 否则事件会冒泡给外层滚动容器，把输入框整块滚出视口，
					// 表现为光标与内容错位。
					return true;
				}
				if (!visual.showHorizontalScroll) {
					return false;
				}
				const float previous = scrollX_;
				scrollX_ = (std::clamp)(scrollX_ + (delta > 0 ? -32.0f : 32.0f), 0.0f, visual.maxScrollX);
				ensureCaretVisible_ = false;
				const bool changed = !NearlyEqual(previous, scrollX_, 0.05f);
				if (changed) {
					MarkCacheDirty();
				}
				TouchHorizontalScrollReveal();
				return true;
			}

			void OnKeyDown(WPARAM key, const KeyModifiers& modifiers) override {
				EditScope textLk(*this);
				++keyDownCount_;
				if (modifiers.ctrl) {
					switch (key) {
					case 'A':
					case 'a':
						selectionAnchor_ = 0;
						caret_ = text_.size();
						MarkSelectionMetricsDirty();
						PublishSharedTextStoreSelectionOnly();
						desiredCaretX_.reset();
						ensureCaretVisible_ = true;
						MarkCacheDirty();
						ResetCaretBlink();
						return;
					case 'C':
					case 'c':
						if (HasSelection()) {
							WriteClipboardText(std::wstring_view(text_.data() + SelectionStart(), SelectionLength()));
						}
						return;
					case 'X':
					case 'x':
						if (HasSelection()) {
							WriteClipboardText(std::wstring_view(text_.data() + SelectionStart(), SelectionLength()));
							RequestHostEditLocked(HostEdit{ HostEdit::Kind::DeleteSelection, {} });
						}
						return;
					case 'V':
					case 'v':
						RequestHostEditLocked(HostEdit{ HostEdit::Kind::Insert, GetClipboardText() });
						return;
					case 'Z':
					case 'z':
						// Ctrl+Shift+Z 与 Ctrl+Y 都做重做。
						if (modifiers.shift) {
							RequestHostEditLocked(HostEdit{ HostEdit::Kind::Redo, {} });
						}
						else {
							RequestHostEditLocked(HostEdit{ HostEdit::Kind::Undo, {} });
						}
						return;
					case 'Y':
					case 'y':
						RequestHostEditLocked(HostEdit{ HostEdit::Kind::Redo, {} });
						return;
					default:
						break;
					}
				}
				switch (key) {
				case VK_BACK:
					RequestHostEditLocked(HostEdit{ HostEdit::Kind::Backspace, {} });
					break;
				case VK_DELETE:
					RequestHostEditLocked(HostEdit{ HostEdit::Kind::Delete, {} });
					break;
				case VK_LEFT:
					MoveCaret(caret_ > 0 ? caret_ - 1 : 0, modifiers.shift);
					break;
				case VK_RIGHT:
					MoveCaret((std::min)(caret_ + 1, text_.size()), modifiers.shift);
					break;
				case VK_HOME:
					// 无论文本多长，Home / End 都直接把视图带到内容开头 / 结尾
					MoveCaret(0, modifiers.shift);
					break;
				case VK_END:
					MoveCaret(text_.size(), modifiers.shift);
					break;
				case VK_UP:
					if (multiline_) {
						MoveCaret(MoveVertical(-1), modifiers.shift, true);
					}
					break;
				case VK_DOWN:
					if (multiline_) {
						MoveCaret(MoveVertical(1), modifiers.shift, true);
					}
					break;
				case VK_PRIOR:
					if (multiline_) {
						MoveCaretByPage(-1, modifiers.shift);
					}
					break;
				case VK_NEXT:
					if (multiline_) {
						MoveCaretByPage(1, modifiers.shift);
					}
					break;
				default:
					break;
				}
				ensureCaretVisible_ = true;
				ResetCaretBlink();
			}

			void OnChar(wchar_t ch) override {
				// ShouldDeferCharToIme 会查询 IMM32 状态，必须在 textMutex_ 之外执行
				if (ShouldDeferCharToIme(ch)) {
					return;
				}
				EditScope textLk(*this);
				if (ch == L'\r') {
					if (multiline_) {
						RequestHostEditLocked(HostEdit{ HostEdit::Kind::Insert, L"\n" });
					}
					return;
				}
				if (ch == L'\b' || ch == 0x7F) {
					return;
				}
				if (!multiline_ && (ch == L'\n' || ch == L'\t')) {
					return;
				}
				if (std::iswprint(ch) || (multiline_ && ch == L'\n')) {
					RequestHostEditLocked(HostEdit{ HostEdit::Kind::Insert, std::wstring(1, ch) });
				}
			}

			struct VisualState;

			// IME 光标发布必须复用调用方已算好的 VisualState。
			// 早先这里自己再调一次 ComputeVisualState：该函数会顺带改写
			// multilineLayoutOffset_ / scrollY_ / windowTopPx 等中间量，
			// 于是同一帧里「绘制用的 visual」和「缓存判定用的 offset」来自
			// 两次不同计算，逻辑上互相错位，表现为滚动后画面停在旧窗口。
			void CalculateAndPublishImeCaretImmediate(const VisualState& visual) {
				// 只用宿主显式绑定的窗口（BindImeWindow / OnFocus 时由 host 传入）。
				// 早先这里还有 GetActiveWindow() 兜底，那是库内部直接读进程级全局状态：
				// 多窗口、后台线程、没有前台窗口时都会把 IME 上下文绑到错的 HWND 上。
				// 没绑定就当「当前没有 IME 宿主」，直接跳过，不做任何全局兜底。
				const HWND hwnd = imeWindow_;
				if (!hwnd) {
					return;
				}
				if (!visual.layout) return;

				FLOAT caretX = 0.0f;
				FLOAT caretY = 0.0f;
				DWRITE_HIT_TEST_METRICS caretMetrics{};
				if (multiline_
					&& !CaretVisibleInLayout(visual.layout, caret_, multilineLayoutOffset_, visual.renderText.size(),
						visual.content.top, visual.content.bottom, scrollY_)) {
					// 光标滚出可视带：不能拿被夹到分片起点的坐标去定位候选窗，
					// 那会把 IME 候选框顶到输入框上边缘。直接发布"没有光标"。
					if (imeCaretSink_) { imeCaretSink_(ImeCaretRect{}); }
					return;
				}
				if (FAILED(visual.layout->HitTestTextPosition(static_cast<UINT32>(LayoutCaret()), FALSE, &caretX, &caretY, &caretMetrics))) {
					caretMetrics.height = multiline_ ? 18.0f : detail::kLineHeight;
					caretX = 1.0f;
					caretY = 2.0f;
				}

				float originY = visual.content.top - scrollY_;
				if (!multiline_) {
					const float visibleHeight = (std::max)(1.0f, visual.content.bottom - visual.content.top);
					const float textHeight = (std::max)(visual.metrics.height, detail::kLineHeight);
					originY = visual.content.top + (std::max)(0.0f, std::floor((visibleHeight - textHeight) * 0.5f)) - scrollY_;
				}
				const float originX = visual.content.left - scrollX_;

				const float dpiScale = (std::max)(0.5f, static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f);
				const LONG clientX = static_cast<LONG>(std::lround((originX + caretX) * dpiScale));
				const LONG clientY = static_cast<LONG>(std::lround((originY + caretY) * dpiScale));
				const LONG lineHeight = static_cast<LONG>(std::lround((std::max)(caretMetrics.height, detail::kLineHeight) * dpiScale));

				POINT screenCaretPt{ clientX, clientY };
				ClientToScreen(hwnd, &screenCaretPt);

				if (imeCaretSink_) {
					imeCaretSink_(ImeCaretRect{ screenCaretPt.x, screenCaretPt.y, clientX, clientY,
						static_cast<int32_t>(lineHeight), true });
				}
			}

			void OnFocus(bool focused) override {
				EditScope textLk(*this);
				UIComponent::OnFocus(focused);
				if (!focused) {
					draggingSelection_ = false;
					scrollDragMode_ = ScrollDragMode::None;
					if (imeCaretSink_) { imeCaretSink_(ImeCaretRect{}); }
					AnimateLinear(caretOpacityAnimation_, 0.0f, 0.08);
					caretTargetVisible_ = false;
					if (frameScheduler_) {
						frameScheduler_->CancelFrameAt(this);   // 失焦后不再有到点事件
					}
					return;
				}
				PublishSharedTextStoreText();
				CalculateAndPublishImeCaretImmediate(ComputeVisualState());
				ensureCaretVisible_ = true;
				ResetCaretBlink();
			}

			void OnImeStart(HWND hwnd) override {
				EditScope textLk(*this);
				imeActive_ = true;
				imeWindow_ = hwnd;
				compositionAnchor_ = SelectionStart();
				compositionReplaceLength_ = HasSelection() ? SelectionLength() : 0;
				imeComposition_.clear();
				imeCursorPos_ = 0;
				PublishSharedTextStoreText();
				CalculateAndPublishImeCaretImmediate(ComputeVisualState());
				ResetCaretBlink();
			}

			void OnImeComposition(HWND hwnd, LPARAM lParam) override {
				// ---- 锁外：IMM32 读 ----
				std::wstring result;
				std::wstring composition;
				LONG cursorPos = 0;
				{
					HIMC ctx = ImmGetContext(hwnd);
					if (!ctx) return;
					if ((lParam & GCS_RESULTSTR) != 0) {
						const LONG bytes = ImmGetCompositionStringW(ctx, GCS_RESULTSTR, nullptr, 0);
						if (bytes > 0) {
							result.resize(static_cast<size_t>(bytes / sizeof(wchar_t)));
							ImmGetCompositionStringW(ctx, GCS_RESULTSTR, result.data(), bytes);
						}
					}
					if ((lParam & GCS_COMPSTR) != 0) {
						const LONG bytes = ImmGetCompositionStringW(ctx, GCS_COMPSTR, nullptr, 0);
						if (bytes > 0) {
							composition.resize(static_cast<size_t>(bytes / sizeof(wchar_t)));
							ImmGetCompositionStringW(ctx, GCS_COMPSTR, composition.data(), bytes);
						}
					}
					if ((lParam & GCS_CURSORPOS) != 0) {
						const LONG r = ImmGetCompositionStringW(ctx, GCS_CURSORPOS, nullptr, 0);
						if (r >= 0) cursorPos = static_cast<LONG>(r & 0xFFFF);
					}
					ImmReleaseContext(hwnd, ctx);
				}

				// ---- 锁内：纯内存 ----
				EditScope textLk(*this);
				if (!imeActive_) {
					imeActive_ = true;
					imeWindow_ = hwnd;
					compositionAnchor_ = SelectionStart();
					compositionReplaceLength_ = HasSelection() ? SelectionLength() : 0;
					imeComposition_.clear();
					imeCursorPos_ = 0;
					PublishSharedTextStoreText();
				}
				imeWindow_ = hwnd;
				if (!result.empty()) {
					ReplaceRange(compositionAnchor_, compositionReplaceLength_, result);
					imeComposition_.clear();
					imeActive_ = false;
					compositionReplaceLength_ = 0;
					PublishSharedTextStoreText();
				}
				else {
					imeComposition_ = std::move(composition);
					imeCursorPos_ = cursorPos;
					InvalidateTextLayoutState();
					MarkContentChanged();
					ensureCaretVisible_ = true;
					ResetCaretBlink();
				}
				CalculateAndPublishImeCaretImmediate(ComputeVisualState());
			}

			void OnImeEnd(HWND hwnd) override {
				EditScope textLk(*this);
				imeActive_ = false;
				imeComposition_.clear();
				compositionReplaceLength_ = 0;
				imeWindow_ = nullptr;
				PublishSharedTextStoreText();
				InvalidateTextLayoutState();
				MarkContentChanged();
				ResetCaretBlink();
			}

			void RefreshImeWindowPosition(HWND hwnd) override {
				EditScope textLk(*this);
				if (!focused_ || !hwnd) return;
				imeWindow_ = hwnd;
				CalculateAndPublishImeCaretImmediate(ComputeVisualState());
			}

			static constexpr LONG CandidateWindowUnderlineSpacingPx() noexcept {
				return 8L;
			}

			class ClippedTextRenderer final : public IDWriteTextRenderer {
				ULONG refCount_ = 1;
				ID2D1DeviceContext* context_ = nullptr;
				ID2D1Brush* brush_ = nullptr;
				float clipTop_ = 0.0f;
				float clipBottom_ = 0.0f;
			public:
				ClippedTextRenderer(ID2D1DeviceContext* ctx, ID2D1Brush* brush, float top, float bottom)
					: context_(ctx), brush_(brush), clipTop_(top), clipBottom_(bottom) {
				}

				IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
					if (!ppv) return E_INVALIDARG;
					if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWritePixelSnapping) || riid == __uuidof(IDWriteTextRenderer)) {
						*ppv = static_cast<IDWriteTextRenderer*>(this);
						AddRef();
						return S_OK;
					}
					*ppv = nullptr;
					return E_NOINTERFACE;
				}
				IFACEMETHODIMP_(ULONG) AddRef() override { return ++refCount_; }
				IFACEMETHODIMP_(ULONG) Release() override {
					ULONG r = --refCount_;
					if (!r) delete this;
					return r;
				}
				IFACEMETHODIMP IsPixelSnappingDisabled(void*, BOOL* disabled) override {
					*disabled = FALSE;
					return S_OK;
				}
				IFACEMETHODIMP GetCurrentTransform(void*, DWRITE_MATRIX* transform) override {
					D2D1_MATRIX_3X2_F m;
					context_->GetTransform(&m);
					transform->m11 = m._11; transform->m12 = m._12;
					transform->m21 = m._21; transform->m22 = m._22;
					transform->dx = m._31; transform->dy = m._32;
					return S_OK;
				}
				IFACEMETHODIMP GetPixelsPerDip(void*, FLOAT* pixelsPerDip) override {
					float dpiX, dpiY;
					context_->GetDpi(&dpiX, &dpiY);
					*pixelsPerDip = dpiX / 96.0f;
					return S_OK;
				}

				IFACEMETHODIMP DrawGlyphRun(
					void*,
					FLOAT baselineOriginX,
					FLOAT baselineOriginY,
					DWRITE_MEASURING_MODE measuringMode,
					const DWRITE_GLYPH_RUN* glyphRun,
					const DWRITE_GLYPH_RUN_DESCRIPTION*,
					IUnknown* clientDrawingEffect) override {

					if (baselineOriginY + 15.0f < clipTop_ || baselineOriginY - 30.0f > clipBottom_) {
						return S_OK;
					}

					ID2D1Brush* drawBrush = clientDrawingEffect ? static_cast<ID2D1Brush*>(clientDrawingEffect) : brush_;
					context_->DrawGlyphRun(D2D1::Point2F(baselineOriginX, baselineOriginY), glyphRun, drawBrush, measuringMode);
					return S_OK;
				}

				IFACEMETHODIMP DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) override { return S_OK; }
				IFACEMETHODIMP DrawStrikethrough(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) override { return S_OK; }
				IFACEMETHODIMP DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL, IUnknown*) override { return S_OK; }
			};

		private:
			bool ShouldDeferCharToIme(wchar_t ch) const {
				if (tsfTextStoreActive_) {
					return false;
				}
				if (!imeWindow_ || ch == L'\r' || ch == L'\n' || ch == L'\b' || ch == 0x7F) {
					return false;
				}
				if (!((ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z'))) {
					return false;
				}
				HIMC context = ImmGetContext(imeWindow_);
				if (!context) {
					return false;
				}
				DWORD conversion = 0;
				DWORD sentence = 0;
				const BOOL imeOpen = ImmGetOpenStatus(context);
				const BOOL hasConversion = ImmGetConversionStatus(context, &conversion, &sentence);
				ImmReleaseContext(imeWindow_, context);
				return imeOpen && hasConversion && ((conversion & IME_CMODE_NATIVE) != 0);
			}

			// 表面样式。行内边距统一成 6/12：以前多行是四边 12，单行是左右 12、上下 6，
			// 于是同一排里多行框的上下留白比单行多一倍——这就是"留白"的来源之一。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 12.0f,
				EdgeInsets{ 6.0f, 12.0f, 6.0f, 12.0f });

			// 边框颜色跟随 outlineColor_（逐边定制过就不再跟随），绘制与视区共用。
			[[nodiscard]] SurfaceStyle ContentFrame() const {
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				return frame;
			}

			static constexpr float kScrollGutter = 18.0f;
			static constexpr float kSingleLineScrollGutter = 12.0f;

			enum class ScrollDragMode {
				None,
				Horizontal,
				Vertical,
			};

			struct VisualState {
				std::wstring_view renderText;
				D2D1_RECT_F box{ D2D1::RectF() };
				D2D1_RECT_F content{ D2D1::RectF() };
				IDWriteTextLayout* layout = nullptr;
				DWRITE_TEXT_METRICS metrics{};
				float maxScrollX = 0.0f;
				float maxScrollY = 0.0f;
				bool showHorizontalScroll = false;
				bool showVerticalScroll = false;
				bool renderHorizontalScroll = false;
				bool renderVerticalScroll = false;
				float horizontalOpacity = 0.0f;
				float verticalOpacity = 0.0f;
				ScrollbarState horizontalScroll{ ScrollOrientation::Horizontal };
				ScrollbarState verticalScroll{ ScrollOrientation::Vertical };
			};

			bool HasSelection() const { return caret_ != selectionAnchor_; }
			size_t SelectionStart() const { return (std::min)(caret_, selectionAnchor_); }
			size_t SelectionLength() const { return (std::max)(caret_, selectionAnchor_) - SelectionStart(); }
			D2D1_RECT_F TextBounds() const { return D2D1::RectF(bounds_.left, bounds_.top + 20.0f, bounds_.right, bounds_.bottom); }

			// 单行输入框的内容矩形。横向滚动条占的是文字下面那条带子，
			// 但这条带子**不能把文字行高吃掉**：搜索框这类矮输入框（内容区只有
			// 二十来像素）一旦整段扣掉 kSingleLineScrollGutter，文字就会被
			// 裁掉下半截、滚动条正好压在字上——用户看到的就是"内容被遮盖"。
			// 所以这里先保证给文字留够一行，剩下的空间才给滚动条。
			D2D1_RECT_F SingleLineContentRect(const D2D1_RECT_F& box, bool reserveGutter) const {
				D2D1_RECT_F content = SurfaceViewport(box, ContentFrame());
				if (!reserveGutter) {
					return content;
				}
				const float available = (std::max)(0.0f, content.bottom - content.top);
				const float lineHeight = (std::max)(detail::kLineHeight, EstimateLineHeight());
				content.bottom -= (std::clamp)(available - lineHeight, 0.0f, kSingleLineScrollGutter);
				return content;
			}

			float MeasureMultilineContentHeight(IDWriteTextLayout* layout, const DWRITE_TEXT_METRICS& metrics) const {
				if (!layout) return 0.0f;
				return metrics.height;
			}

			VisualState ComputeVisualState() const {
				VisualState state;
				state.renderText = DisplayText();
				{
					const size_t limit = multiline_ ? MultilineLayoutLimit() : SingleLineLayoutLimit();
					if (limit > 0 && state.renderText.size() > limit) {
						const size_t total = state.renderText.size();
						const size_t caret = DisplayCaret();
						size_t start = 0;
						if (multiline_) {
							// 多行排版窗口由「滚动锚点」驱动：锚点是视口顶部对应的全文偏移。
							// 窗口只负责给 DWrite 一个可排版的分片，视口位置由 scrollAnchor_ 决定，
							// 这样滚动条映射的是全文而不是分片，量程不会随分片大小跳动。
							// 锚点落在分片中间区时不重新切分片，否则打字每按一键都要重建排版。
							const size_t lead = limit / 4;
							if (scrollAnchor_ >= total) scrollAnchor_ = total > 0 ? total - 1 : 0;
							start = multilineLayoutOffset_;
							if (start + limit > total) start = total - limit;
							if (start >= total) start = 0;
							if (scrollAnchor_ < start + lead || scrollAnchor_ + lead > start + limit) {
								start = (scrollAnchor_ > lead) ? (scrollAnchor_ - lead) : 0;
								if (start + limit > total) start = total - limit;
							}
							// 锚点必须留在分片内，避免滚动位置和可见分片脱节。
							if (scrollAnchor_ < start) start = (scrollAnchor_ > lead) ? (scrollAnchor_ - lead) : 0;
							if (scrollAnchor_ + 1 > start + limit) start = (scrollAnchor_ + 1 > limit) ? (scrollAnchor_ + 1 - limit) : 0;
						}
						else {
							start = (caret > limit / 2) ? (caret - limit / 2) : 0;
							if (start + limit > total) start = total - limit;
						}
						singleLineLayoutOffset_ = multiline_ ? 0 : start;
						multilineLayoutOffset_ = multiline_ ? start : 0;
						state.renderText = state.renderText.substr(start, limit);
					}
					else {
						singleLineLayoutOffset_ = 0;
						multilineLayoutOffset_ = 0;
					}
				}
				state.box = TextBounds();
				state.horizontalOpacity = multiline_ ? 0.0f : horizontalScrollVisibilityAnimation_.Value();
				state.verticalOpacity = multiline_ ? verticalScrollVisibilityAnimation_.Value() : 0.0f;

				state.content = multiline_
					? SurfaceViewport(state.box, ContentFrame())
					: SingleLineContentRect(state.box, hasHorizontalScroll_);

				if (hasVerticalScroll_) {
					state.content.right -= kScrollGutter;
				}

				state.layout = CreateLayout(state.renderText, state.content);
				state.metrics = state.layout ? cachedTextLayoutMetrics_ : DWRITE_TEXT_METRICS{};

				if (multiline_) {
					const float viewH = state.content.bottom - state.content.top;
					// 滚动条存不存在、量程多大，按**实测像素高度**判断，不按字符数。
					//
					// 老实现是 text_.size() > VisibleCharsFor(viewH)，而 VisibleCharsFor
					// 假设「每行固定 EstimateCharsPerLine() 个字符」。逐行敲 Enter 时
					// 字符数只有几十、行数已经十几行（实测 layoutH 280 > viewH 88），
					// 估算却认为"一屏放得下 200 字"，于是滚动条不出现，而
					// OnMouseWheel 开头就是 if (!showVerticalScroll) return false——
					// 滚轮也被一起拒掉。粘贴大段文本时字符数远超估算值，所以能出现。
					//
					// 现在用当前分片**实测**的「像素/字符」密度外推全文高度：
					// 分片覆盖全文时它就是精确高度；被切片时是同一密度下的线性外推，
					// 仍随锚点连续变化，不会在文档某处把滚动条判没（老注释的担心）。
					float contentHeight = state.metrics.height;
					float density = 0.0f;
					bool needsScroll = false;
					for (int pass = 0; pass < 2; ++pass) {
						const float sliceChars = static_cast<float>((std::max)(size_t(1), state.renderText.size()));
						density = (state.metrics.height > 0.0f) ? (state.metrics.height / sliceChars) : 0.0f;
						contentHeight = (density > 0.0f)
							? (density * static_cast<float>(text_.size()))
							: state.metrics.height;
						needsScroll = contentHeight > viewH + 0.5f;
						if (needsScroll == hasVerticalScroll_) {
							break;
						}
						// 滚动条出现/消失会改变内容宽度（让出 gutter），行数随之变化，
						// 所以要按新宽度重排一次再定高度（与单行分支同一套路）。
						hasVerticalScroll_ = needsScroll;
						state.content = SurfaceViewport(state.box, ContentFrame());
						if (hasVerticalScroll_) state.content.right -= kScrollGutter;
						state.layout = CreateLayout(state.renderText, state.content);
						state.metrics = state.layout ? cachedTextLayoutMetrics_ : DWRITE_TEXT_METRICS{};
					}
					measuredPxPerChar_ = density;
					state.maxScrollY = needsScroll ? (std::max)(0.0f, contentHeight - viewH) : 0.0f;

					state.showVerticalScroll = hasVerticalScroll_;
					UpdateVerticalOverflowCue(state.showVerticalScroll, state.maxScrollY);
					state.renderVerticalScroll = state.showVerticalScroll || VerticalOverflowHintActive() || state.verticalOpacity > 0.01f;
					if (state.renderVerticalScroll) {
						state.verticalScroll = MakeVerticalScrollState(state.box, state.maxScrollY,
							static_cast<float>(scrollAnchor_) * measuredPxPerChar_);
						lastVerticalScrollTrack_ = state.verticalScroll.TrackBounds();
					}

				}
				else {
					float contentWidth = MeasureSingleLineContentWidth(state.renderText);
					state.maxScrollX = (std::max)(0.0f, contentWidth - (state.content.right - state.content.left) + 8.0f);
					const bool needsScroll = state.maxScrollX > 0.5f;

					if (needsScroll != hasHorizontalScroll_) {
						hasHorizontalScroll_ = needsScroll;
						state.content = SingleLineContentRect(state.box, hasHorizontalScroll_);
						state.layout = CreateLayout(state.renderText, state.content);
						state.metrics = state.layout ? cachedTextLayoutMetrics_ : DWRITE_TEXT_METRICS{};
						state.maxScrollX = (std::max)(0.0f, MeasureSingleLineContentWidth(state.renderText) - (state.content.right - state.content.left) + 8.0f);
					}

					state.showHorizontalScroll = hasHorizontalScroll_;
					UpdateHorizontalOverflowCue(state.showHorizontalScroll, state.maxScrollX);
					state.renderHorizontalScroll = state.showHorizontalScroll || HorizontalOverflowHintActive() || state.horizontalOpacity > 0.01f;
					if (state.renderHorizontalScroll) {
						state.horizontalScroll = MakeHorizontalScrollState(state.box, (std::max)(1.0f, state.maxScrollX), state.content.right - state.content.left);
						lastHorizontalScrollTrack_ = state.horizontalScroll.TrackBounds();
					}
				}

				return state;
			}

			// 内容坐标系：原点 (0,0) 对应 renderText 的第一个 glyph 的 layout 起点
			// 由外层 Render 用 SetTransform(Translation(origin)) 映射到视口
			// 【R12】只画 glyph。不画 Chrome / 选区 / 下划线 / 滚动条 / 光标。
			void RenderContentLayer(ID2D1DeviceContext* context, const VisualState& visual) {
				if (!context || !visual.layout || visual.renderText.empty()) {
					return;
				}
				if (multiline_) {
					auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
						styleOverride_ ? textStyle_->color : textColor_);
					const float contentHeight = (std::max)(visual.metrics.height, detail::kLineHeight);
					ClippedTextRenderer renderer(context, brush, 0.0f, contentHeight);
					visual.layout->Draw(nullptr, &renderer, 0.0f, 0.0f);
				}
				else {
					// 单行也必须走 layout->Draw，不能另起一次 DrawTextW。
					// caret 与选区都是拿 visual.layout 做 HitTestTextPosition 定位的，
					// 如果 glyph 由另一套 DrawTextW 排版，两者的行高/基线就不是同一个，
					// 表现正是"光标和选区没垂直对齐文字"。
					const float contentHeight = (std::max)(visual.metrics.height, detail::kLineHeight);
					ClippedTextRenderer renderer(context,
						PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
							styleOverride_ ? textStyle_->color : textColor_),
						0.0f, contentHeight);
					visual.layout->Draw(nullptr, &renderer, 0.0f, 0.0f);
				}
			}

			// 视口层：每帧画。标签 + 框 + 边框。
			void DrawChrome(ID2D1DeviceContext* context, const VisualState&) {
				const D2D1_RECT_F labelRect = D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + 18.0f);
				auto* labelLayout = labelLayoutCache_.GetOrCreate(
					dwriteFactory_.Get(), format_.Get(), label_,
					labelRect.right - labelRect.left, labelRect.bottom - labelRect.top,
					labelStyleOverride_ ? &labelStyle_.Get() : nullptr);
				if (labelLayout) {
					context->DrawTextLayout(D2D1::Point2F(labelRect.left, labelRect.top),
						labelLayout,
						PrepareSharedBrush(context, SharedBrushSlot::Secondary,
							labelStyleOverride_ ? labelStyle_->color : mutedColor_),
						D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}

				// ---- 框 + 边框 ----
				const SurfaceStyle frame = ContentFrame();
				D2D1_RECT_F box = TextBounds();
				if (focused_) {
					FillSurface(context,
						D2D1::RectF(box.left - 1.0f, box.top - 1.0f, box.right + 1.0f, box.bottom + 1.0f),
						frame,
						PrepareSharedBrush(context, SharedBrushSlot::Primary, selectionColor_, 0.12f));
				}
				FillSurface(context, box, frame,
					PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				// centerStroke=true：与解耦前 `DrawRoundedRectangle(box, 12, 12, brush, focused?1.8:1.0)`
				// 完全一致（描边居中、半径不缩），否则边框会被整体塞进白底里显粗。
				DrawSurfaceBorder(context, box,
					frame.Scaled(focused_ ? 1.8f : 1.0f, 0.58f + FocusProgress() * 0.42f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f),
					true);
			}

			// 视口层：每帧画。placeholder 只在无文本时出现。
			void DrawPlaceholder(ID2D1DeviceContext* context, const VisualState& visual) {
				D2D1_RECT_F placeholderRect = visual.content;
				if (!multiline_) {
					// 必须和 origin 的垂直定位公式逐字一致（见 originY 的计算）。
					// 这里原来用 kLineHeight + 2 算高度，而 origin 用
					// max(metrics.height, kLineHeight)，两者的居中偏移不同：
					// 字体行高一旦偏离 kLineHeight，placeholder 就会和 caret 错开。
					// demo 的 fieldFormat 行高恰好接近 kLineHeight，所以看不出来。
					const float textHeight = (std::max)(visual.metrics.height, detail::kLineHeight);
					const float top = visual.content.top
						+ (std::max)(0.0f, std::floor(((visual.content.bottom - visual.content.top) - textHeight) * 0.5f));
					placeholderRect = D2D1::RectF(visual.content.left, top,
						visual.content.right, top + textHeight);
				}
				// 走和正文相同的 layout 路径，而不是 DrawTextW。
				// DrawTextW 直接用调用者传入的 format：一旦它带
				// PARAGRAPH_ALIGNMENT_CENTER，提示文字就会比正文低半行；
				// 走 layout 则和正文一样在 CreateLayout 里被统一成 NEAR。
				auto* layout = contentLayoutCache_.GetOrCreate(
					dwriteFactory_.Get(), format_.Get(), placeholder_,
					placeholderRect.right - placeholderRect.left,
					placeholderRect.bottom - placeholderRect.top,
					nullptr, {}, DWRITE_WORD_WRAPPING_NO_WRAP);
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, mutedColor_);
				if (!layout || !brush) {
					return;
				}
				layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
				context->DrawTextLayout(D2D1::Point2F(placeholderRect.left, placeholderRect.top),
					layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}

			// 覆盖层：每帧画。滚动条几何由 VisualState 提供，透明度由视图动画驱动。
			void DrawScrollbars(ID2D1DeviceContext* context,
				const VisualState& visual,
				float hOpacity,
				float vOpacity) {
				// R43：颜色 thumb=primary、track=background（与统一 ScrollBar 同映射）。
				const auto& active = ::fusion::ui::detail::ActiveThemeTokens();
				const D2D1_COLOR_F thumb = ::fusion::ui::detail::ThemeRoleColor(active, ::fusion::ui::detail::ThemeColorRole::Primary);
				const D2D1_COLOR_F track = ::fusion::ui::detail::ThemeRoleColor(active, ::fusion::ui::detail::ThemeColorRole::Background);
				if (visual.renderHorizontalScroll) {
					const auto& hs = visual.horizontalScroll;
					// R39：画法与统一 ScrollBar 共用同一套 Radix 条（宽 8/inset 10/primary-background）。
					RenderStandardScrollbar(context, hs, thumb, track, hOpacity);
				}
				if (multiline_) {
					const bool forceVerticalCue = VerticalOverflowHintActive();
					if (visual.renderVerticalScroll || forceVerticalCue) {
						auto vScroll = visual.verticalScroll;
						float effectiveVerticalOpacity = vOpacity;
						if (forceVerticalCue && effectiveVerticalOpacity < 0.01f) {
							effectiveVerticalOpacity = 1.0f;
						}
						RenderStandardScrollbar(context, vScroll, thumb, track, effectiveVerticalOpacity);
					}
				}
			}

			void UpdateScrollbarVisibilityAnimations(const VisualState& visual) {
				const bool horizontalVisible = visual.renderHorizontalScroll && (horizontalScrollHovered_ || scrollDragMode_ == ScrollDragMode::Horizontal || HorizontalScrollRevealActive() || hovered_);
				const bool verticalVisible = visual.renderVerticalScroll && (verticalScrollHovered_ || scrollDragMode_ == ScrollDragMode::Vertical || VerticalScrollRevealActive() || hovered_);
				if (!multiline_) {
					if (horizontalVisible != horizontalScrollVisibleTarget_) {
						horizontalScrollVisibleTarget_ = horizontalVisible;
						AnimateLinear(horizontalScrollVisibilityAnimation_, horizontalVisible ? 1.0f : 0.0f, 0.16);
					}
				}
				if (multiline_) {
					if (verticalVisible != verticalScrollVisibleTarget_) {
						verticalScrollVisibleTarget_ = verticalVisible;
						AnimateLinear(verticalScrollVisibilityAnimation_, verticalVisible ? 1.0f : 0.0f, 0.16);
					}
				}
			}

			bool HorizontalOverflowHintActive() const { return horizontalHintMaxScroll_ > 0.5f && HorizontalScrollRevealActive(); }
			bool VerticalOverflowHintActive() const { return verticalHintMaxScroll_ > 0.5f && VerticalScrollRevealActive(); }

			void UpdateHorizontalOverflowCue(bool overflowing, float maxScroll) const {
				if (overflowing) lastHorizontalMaxScroll_ = maxScroll;
				if (overflowing != previousHorizontalOverflow_) {
					horizontalHintMaxScroll_ = overflowing ? maxScroll : lastHorizontalMaxScroll_;
					TouchHorizontalScrollReveal();
					previousHorizontalOverflow_ = overflowing;
				}
				else if (overflowing) {
					horizontalHintMaxScroll_ = maxScroll;
				}
			}

			void UpdateVerticalOverflowCue(bool overflowing, float maxScroll) const {
				if (overflowing) lastVerticalMaxScroll_ = maxScroll;
				if (overflowing != previousVerticalOverflow_) {
					verticalHintMaxScroll_ = overflowing ? maxScroll : lastVerticalMaxScroll_;
					TouchVerticalScrollReveal();
					previousVerticalOverflow_ = overflowing;
				}
				else if (overflowing) {
					verticalHintMaxScroll_ = maxScroll;
				}
			}

			bool HorizontalScrollRevealActive() const { return horizontalScrollRevealUntil_ > std::chrono::steady_clock::now(); }
			bool VerticalScrollRevealActive() const { return verticalScrollRevealUntil_ > std::chrono::steady_clock::now(); }

			void TouchHorizontalScrollReveal() const {
				horizontalScrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(650);
			}

			void TouchVerticalScrollReveal() const {
				verticalScrollRevealUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(650);
			}

			size_t SingleLineLayoutLimit() const {
				const float visibleW = (std::max)(1.0f, bounds_.right - bounds_.left);
				const size_t visibleChars = static_cast<size_t>(visibleW / 4.0f) + 1;
				const size_t window = visibleChars * 3;
				return (std::clamp)(window, size_t(512), size_t(8192));
			}

			// 多行的大文本窗口：可见行数 × 每行估算字符数 × 3，夹在 [16K, 64K]。
			// 超过此长度时只把光标附近的一段交给 DWrite 布局，避免在数百万字符上
			// 反复做全文排版（单次全文 CreateTextLayout 在 Debug 下可达数秒）。
			size_t MultilineLayoutLimit() const {
				const float visibleH = (std::max)(1.0f, bounds_.bottom - bounds_.top);
				const size_t visibleLines = static_cast<size_t>(visibleH / detail::kLineHeight) + 1;
				const size_t visibleChars = (std::max)(visibleLines, size_t(8)) * 80;
				// 分片只承担「给 DWrite 一段可排版文本」，能滚多远由滚动锚点决定，
				// 所以分片不必再为滚动范围放宽。越小，重排和重录内容层越便宜。
				return (std::clamp)(visibleChars * 2, size_t(1024), size_t(2048));
			}

			size_t SingleLineBlinkDisableThreshold() const {
				return size_t(1024);
			}

			// 返回引用：调用者必须已持 textMutex_
			const std::wstring& DisplayText() const { return text_; }
			size_t DisplayCaret() const { return caret_; }

			size_t LayoutOffset() const { return multiline_ ? multilineLayoutOffset_ : singleLineLayoutOffset_; }

			size_t LayoutCaret() const {
				const size_t c = DisplayCaret();
				const size_t offset = LayoutOffset();
				if (offset == 0) return c;
				return (c >= offset) ? (c - offset) : 0;
			}

			IDWriteTextLayout* CreateLayout(std::wstring_view renderText, const D2D1_RECT_F& content) const {
				if (!multiline_ && renderText.size() > SingleLineLayoutLimit()) {
					renderText = renderText.substr(0, SingleLineLayoutLimit());
				}
				const float width = multiline_ ? (content.right - content.left) : (std::max)(content.right - content.left, MeasureSingleLineContentWidth(renderText) + 24.0f);
				const float height = multiline_ ? 1000000.0f : (content.bottom - content.top);
				const auto wrapping = multiline_ ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP;
				const bool hasOverride = styleOverride_;
				auto rectEqual = [](const D2D1_RECT_F& lhs, const D2D1_RECT_F& rhs) {
					return detail::NearlyEqual(lhs.left, rhs.left, 0.01f)
						&& detail::NearlyEqual(lhs.top, rhs.top, 0.01f)
						&& detail::NearlyEqual(lhs.right, rhs.right, 0.01f)
						&& detail::NearlyEqual(lhs.bottom, rhs.bottom, 0.01f);
					};
				const bool layoutMatches = cachedTextLayoutValid_
					&& cachedLayoutTextVersion_ == textVersion_
					&& cachedLayoutText_.size() == renderText.size()
					&& std::equal(cachedLayoutText_.begin(), cachedLayoutText_.end(), renderText.begin())
					&& rectEqual(cachedLayoutContentRect_, content)
					&& detail::NearlyEqual(cachedLayoutWidth_, width, 0.01f)
					&& detail::NearlyEqual(cachedLayoutHeight_, height, 0.01f)
					&& cachedLayoutWrapping_ == wrapping
					&& cachedLayoutHasStyleOverride_ == hasOverride
					&& (!hasOverride || detail::TextStyleEqual(cachedLayoutStyle_, textStyle_))
					&& detail::StyledRangesEqual(cachedLayoutRanges_, styledRanges_);
				if (!layoutMatches) {
					cachedTextLayout_ = contentLayoutCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), renderText, width, height, hasOverride ? &textStyle_.Get() : nullptr, styledRanges_, wrapping);
					cachedLayoutTextVersion_ = textVersion_;
					cachedLayoutText_.assign(renderText.begin(), renderText.end());
					cachedLayoutContentRect_ = content;
					cachedLayoutWidth_ = width;
					cachedLayoutHeight_ = height;
					cachedLayoutWrapping_ = wrapping;
					cachedLayoutHasStyleOverride_ = hasOverride;
					cachedLayoutStyle_ = textStyle_;
					cachedLayoutRanges_ = styledRanges_;
					cachedTextLayoutMetrics_ = {};
					// 多行的排版窗口高度是 1000000（见上面的 height），而文本格式通常带
					// DWRITE_PARAGRAPH_ALIGNMENT_CENTER。段落对齐的参照物正是这个排版窗口，
					// 于是整段文字被垂直居中到 50 万像素处，落在视口裁切区之外，
					// 表现就是框画出来了、框里一个字也没有（光标和选区一起消失）。
					// 单行也必须顶部对齐。caret 和选区用 HitTestTextPosition 的
					// metric.top 定位，那是行顶、不受段落对齐影响；一旦格式带
					// PARAGRAPH_ALIGNMENT_CENTER，glyph 被往下推而 caret 留在行顶，
					// 视觉上就是"光标和选区没对齐文字"。
					// 单行的垂直居中由 originY 自己负责（见其计算），不能靠段落对齐。
					if (cachedTextLayout_) {
						cachedTextLayout_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
					}
					if (cachedTextLayout_) {
						cachedTextLayout_->GetMetrics(&cachedTextLayoutMetrics_);
					}
					cachedTextLayoutValid_ = true;
				}
				return cachedTextLayout_;
			}

			float MeasureSingleLineContentWidth(std::wstring_view renderText) const {
				const size_t kMaxMeasure = SingleLineLayoutLimit();
				if (renderText.size() > kMaxMeasure) {
					renderText = renderText.substr(0, kMaxMeasure);
				}
				if (multiline_) return 0.0f;
				const bool hasOverride = styleOverride_;
				const bool cacheHit = cachedSingleLineWidthValid_
					&& cachedSingleLineText_ == renderText
					&& cachedSingleLineHasStyleOverride_ == hasOverride
					&& (!hasOverride || detail::TextStyleEqual(cachedSingleLineStyle_, textStyle_));
				if (!cacheHit) {
					const auto metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(), renderText, hasOverride ? &textStyle_.Get() : nullptr, DWRITE_WORD_WRAPPING_NO_WRAP);
					cachedSingleLineText_.assign(renderText.begin(), renderText.end());
					cachedSingleLineHasStyleOverride_ = hasOverride;
					cachedSingleLineStyle_ = textStyle_;
					cachedSingleLineWidth_ = (std::max)(1.0f, metrics.widthIncludingTrailingWhitespace + 2.0f);
					cachedSingleLineWidthValid_ = true;
				}
				return cachedSingleLineWidth_;
			}

			void InvalidateTextLayoutState() {
				cachedTextLayoutValid_ = false;
				cachedSingleLineWidthValid_ = false;
				MarkSelectionMetricsDirty();
			}

			void MarkSelectionMetricsDirty() const {
				selectionMetricsDirty_ = true;
			}

			void ShiftStyledRanges(size_t start, ptrdiff_t delta, size_t removedLength = 0) {
				if (styledRanges_.empty()) return;
				std::vector<StyledTextRange> updated;
				updated.reserve(styledRanges_.size());
				for (auto range : styledRanges_) {
					const size_t rangeEnd = range.start + range.length;
					if (removedLength > 0 && rangeEnd <= start) {
						updated.push_back(range);
						continue;
					}
					if (removedLength > 0 && range.start >= start + removedLength) {
						range.start = static_cast<size_t>(static_cast<ptrdiff_t>(range.start) + delta);
						updated.push_back(range);
						continue;
					}
					if (removedLength > 0) {
						const size_t newStart = range.start < start ? range.start : start;
						const size_t preservedPrefix = range.start < start ? start - range.start : 0;
						const size_t preservedSuffix = rangeEnd > start + removedLength ? rangeEnd - (start + removedLength) : 0;
						range.start = newStart;
						range.length = preservedPrefix + preservedSuffix;
						if (range.length > 0) updated.push_back(range);
						continue;
					}
					if (range.start >= start) {
						range.start = static_cast<size_t>(static_cast<ptrdiff_t>(range.start) + delta);
					}
					else if (rangeEnd > start) {
						range.length = static_cast<size_t>(static_cast<ptrdiff_t>(range.length) + delta);
					}
					updated.push_back(range);
				}
				styledRanges_ = std::move(updated);
			}

			// 选区填充色：accent 往白色混 55%，再由 FocusProgress 调不透明度（0.18~0.36）。
			// 直接用 accent 原色铺底太深，正文压在上面几乎看不清（用户反馈
			// "选区颜色太深不利于查看"）；混白之后浅色/深色主题下都是"看得见、不抢字"。
			[[nodiscard]] D2D1_COLOR_F SelectionFillColor() const {
				D2D1_COLOR_F c = selectionColor_;
				constexpr float kWhiteMix = 0.55f;
				c.r = c.r + (1.0f - c.r) * kWhiteMix;
				c.g = c.g + (1.0f - c.g) * kWhiteMix;
				c.b = c.b + (1.0f - c.b) * kWhiteMix;
				c.a = 1.0f;
				return c;
			}

			void DrawSelection(ID2D1DeviceContext* context, IDWriteTextLayout* layout, D2D1_POINT_2F origin, const D2D1_RECT_F& viewportClip, const RenderSnapshot& snap, ID2D1SolidColorBrush* selectionBrush) {
				if (!layout || snap.imeActive || !snap.hasSelection) return;
				const size_t offset = snap.layoutOffset;
				const size_t textLength = snap.displayTextSize;
				const size_t windowStart = offset;
				const size_t windowSize = offset > 0
					? (multiline_ ? MultilineLayoutLimit() : SingleLineLayoutLimit())
					: textLength;
				const size_t windowEnd = windowStart + (std::min)(windowSize, textLength - (std::min)(windowStart, textLength));
				size_t absStart = (std::min)(snap.selectionStart, textLength);
				size_t absEnd = absStart + (std::min)(snap.selectionLength, textLength - absStart);
				if (absEnd <= windowStart || absStart >= windowEnd) {
					cachedSelectionMetrics_.clear();
					selectionMetricsDirty_ = true;
					return;
				}
				absStart = (std::max)(absStart, windowStart);
				absEnd = (std::min)(absEnd, windowEnd);
				const size_t start = absStart - windowStart;
				const size_t length = absEnd - absStart;
				if (length == 0) {
					cachedSelectionMetrics_.clear();
					selectionMetricsDirty_ = true;
					return;
				}
				if (selectionMetricsDirty_
					|| cachedSelectionLayout_ != layout
					|| start != cachedSelectionStart_
					|| length != cachedSelectionLength_) {
					cachedSelectionMetrics_.clear();
					UINT32 actualCount = 0;
					HRESULT hr = layout->HitTestTextRange(static_cast<UINT32>(start), static_cast<UINT32>(length), 0.0f, 0.0f, nullptr, 0, &actualCount);
					if (FAILED(hr) && hr != E_NOT_SUFFICIENT_BUFFER && hr != HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)) return;
					if (actualCount > 0) {
						cachedSelectionMetrics_.resize(actualCount);
						hr = layout->HitTestTextRange(static_cast<UINT32>(start), static_cast<UINT32>(length), 0.0f, 0.0f, cachedSelectionMetrics_.data(), actualCount, &actualCount);
						if (FAILED(hr)) {
							cachedSelectionMetrics_.clear();
							return;
						}
						cachedSelectionMetrics_.resize(actualCount);
					}
					cachedSelectionLayout_ = layout;
					cachedSelectionStart_ = start;
					cachedSelectionLength_ = length;
					selectionMetricsDirty_ = false;
				}

				selectionBrush->SetOpacity(0.18f + FocusProgress() * 0.18f);
				const float clipTop = viewportClip.top;
				const float clipBottom = viewportClip.bottom;
				for (const auto& metric : cachedSelectionMetrics_) {
					// 同 DrawCaret：单行选区也压到 originY 的行框上，与文字同高。
					const float rTop = multiline_ ? (origin.y + metric.top) : origin.y;
					const float rBottom = rTop + (multiline_ ? metric.height : detail::kLineHeight);
					if (rBottom < clipTop || rTop > clipBottom) continue;
					context->FillRectangle(D2D1::RectF(origin.x + metric.left, rTop, origin.x + metric.left + metric.width, rBottom), selectionBrush);
				}
				// 共享画刷是按槽位复用的：不还原不透明度会污染同一帧后面的绘制。
				selectionBrush->SetOpacity(1.0f);
			}

			void DrawImeUnderline(ID2D1DeviceContext* context, IDWriteTextLayout* layout, D2D1_POINT_2F origin, const D2D1_RECT_F& viewportClip, const RenderSnapshot& snap, ID2D1SolidColorBrush* outlineBrush) {
				// 合成范围只认 CompositionUndoState（快照）：以前读进程级全局原子，
				// 另一个窗口的合成会把这段下划线的起止带走（多窗口串台）。
				if (!layout || !snap.composing || snap.compositionEnd <= snap.compositionStart) return;
				const size_t compStart = snap.compositionStart;
				const size_t compEnd = snap.compositionEnd;
				const size_t offset = snap.layoutOffset;
				const size_t textLength = snap.displayTextSize;
				const size_t windowSize = offset > 0
					? (multiline_ ? MultilineLayoutLimit() : SingleLineLayoutLimit())
					: textLength;
				const size_t windowEnd = (std::min)(offset + (std::min)(windowSize, textLength), textLength);
				size_t absStart = (std::max)((std::min)(compStart, textLength), offset);
				size_t absEnd = (std::min)(compEnd, windowEnd);
				if (absEnd <= absStart) return;
				const UINT32 start = static_cast<UINT32>(absStart - offset);
				const UINT32 length = static_cast<UINT32>(absEnd - absStart);
				if (length == 0) return;

				UINT32 actualCount = 0;
				HRESULT hr = layout->HitTestTextRange(start, length, 0.0f, 0.0f, nullptr, 0, &actualCount);
				if (FAILED(hr) && hr != E_NOT_SUFFICIENT_BUFFER && hr != HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)) return;
				if (actualCount == 0) return;

				std::vector<DWRITE_HIT_TEST_METRICS> metrics(actualCount);
				hr = layout->HitTestTextRange(start, length, 0.0f, 0.0f, metrics.data(), actualCount, &actualCount);
				if (FAILED(hr)) return;
				metrics.resize(actualCount);
				for (const auto& metric : metrics) {
					const float lineY = origin.y + metric.top + metric.height + 1.0f;
					if (lineY < viewportClip.top || lineY > viewportClip.bottom) continue;
					context->DrawLine(D2D1::Point2F(origin.x + metric.left, lineY), D2D1::Point2F(origin.x + metric.left + metric.width, lineY), outlineBrush, 1.0f);
				}
			}

			void DrawCaret(ID2D1DeviceContext* context, IDWriteTextLayout* layout, D2D1_POINT_2F origin, const D2D1_COLOR_F& caretColor, float opacity, size_t layoutCaret) {
				FLOAT x = origin.x;
				FLOAT y = origin.y;
				DWRITE_HIT_TEST_METRICS metrics{};
				if (!layout || FAILED(layout->HitTestTextPosition(static_cast<UINT32>(layoutCaret), FALSE, &x, &y, &metrics))) {
					metrics.height = multiline_ ? 18.0f : detail::kLineHeight;
					x = origin.x + 1.0f;
					y = origin.y + 2.0f;
				}
				else {
					x += origin.x;
					y += origin.y;
				}
				auto* caretBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, caretColor, opacity);
				if (caretBrush) {
					// 单行必须用 originY 那套行框（kLineHeight），而不是 HitTest 报的行高。
					// 后者是字体行高（微软雅黑约 21），比文字和 placeholder 的行框大，
					// 光标会上下各戳出一截，看上去就是"光标没和文字垂直对齐"。
					const float caretTop = multiline_ ? y : origin.y;
					const float caretHeight = multiline_ ? (std::max)(metrics.height, 18.0f) : detail::kLineHeight;
					context->FillRectangle(D2D1::RectF(x, caretTop, x + 1.0f, caretTop + caretHeight), caretBrush);
				}
			}

			void SyncScrollOffsets(IDWriteTextLayout* layout, const D2D1_RECT_F& content) {
				if (!multiline_ && singleLineLayoutOffset_ > 0) {
					FLOAT cx = 0.0f, cy = 0.0f;
					DWRITE_HIT_TEST_METRICS cm{};
					if (layout && SUCCEEDED(layout->HitTestTextPosition(
						static_cast<UINT32>(LayoutCaret()), FALSE, &cx, &cy, &cm))) {
						const float visibleW = (std::max)(1.0f, content.right - content.left);
						DWRITE_TEXT_METRICS tm{};
						layout->GetMetrics(&tm);
						const float windowW = (std::max)(visibleW,
							tm.widthIncludingTrailingWhitespace + 8.0f);
						if (cx < scrollX_ + 4.0f) {
							scrollX_ = (std::max)(0.0f, cx - 4.0f);
						}
						else if (cx + 2.0f > scrollX_ + visibleW - 4.0f) {
							scrollX_ = (std::min)(
								(std::max)(0.0f, windowW - visibleW),
								cx + 2.0f - visibleW + 4.0f);
						}
					}
					ensureCaretVisible_ = false;
					return;
				}
				if (!layout) return;
				const float previousScrollX = scrollX_;
				const float previousScrollY = scrollY_;
				DWRITE_TEXT_METRICS textMetrics{};
				layout->GetMetrics(&textMetrics);
				const float visibleWidth = (std::max)(1.0f, content.right - content.left);
				const float visibleHeight = (std::max)(1.0f, content.bottom - content.top);
				if (multiline_) {
					// 视口偏移由滚动锚点在分片里的 y 决定；滚动条映射的是全文偏移，
					// 所以分片大小变化不会改变滚动条量程。
					const size_t windowStart = multilineLayoutOffset_;
					const size_t anchorLocal = (scrollAnchor_ > windowStart) ? (scrollAnchor_ - windowStart) : 0;
					FLOAT anchorX = 0.0f;
					FLOAT anchorY = 0.0f;
					DWRITE_HIT_TEST_METRICS anchorMetrics{};
					if (SUCCEEDED(layout->HitTestTextPosition(
						static_cast<UINT32>(anchorLocal), FALSE, &anchorX, &anchorY, &anchorMetrics))) {
						scrollY_ = anchorY;
					}
					// 末尾留一行空白：否则滚到文档末尾时最后一行刚好压在裁切边上，
					// 表现为「最后一行被切掉一半、光标压在框外」。
					// 能滚到的最远处就是"最后一行贴住视区下沿"：不再额外预留一整行。
					// 多留的那一行会让文档末尾出现整行空白，也是"整体上滚过头"的来源之一。
					const float maxScrollY = (std::max)(0.0f, textMetrics.height - visibleHeight);
					scrollY_ = (std::clamp)(scrollY_, 0.0f, maxScrollY);
					if (ensureCaretVisible_) {
						// 光标不在视口内时只挪锚点，下一帧按新锚点重新切分片。
						FLOAT caretX = 0.0f;
						FLOAT caretY = 0.0f;
						DWRITE_HIT_TEST_METRICS caretMetrics{};
						if (SUCCEEDED(layout->HitTestTextPosition(static_cast<UINT32>(LayoutCaret()), FALSE, &caretX, &caretY, &caretMetrics))) {
							if (caretY < scrollY_ + 1.0f) {
								scrollAnchor_ = (caret_ > 0) ? (caret_ - 1) : 0;
								MarkCacheDirty();
							}
							else if (caretY + caretMetrics.height > scrollY_ + visibleHeight - 1.0f) {
								scrollAnchor_ = caret_;
								MarkCacheDirty();
							}
						}
						ensureCaretVisible_ = false;
					}
					if (!NearlyEqual(previousScrollY, scrollY_, 0.001f)) {
						MarkCacheDirty();
					}
					return;
				}
				const float contentWidth = MeasureSingleLineContentWidth(DisplayText());
				const float maxScrollX = (std::max)(0.0f, contentWidth - visibleWidth + 8.0f);
				scrollX_ = (std::clamp)(scrollX_, 0.0f, maxScrollX);
				if (!ensureCaretVisible_) return;

				FLOAT caretX = 0.0f;
				FLOAT caretY = 0.0f;
				DWRITE_HIT_TEST_METRICS caretMetrics{};
				if (SUCCEEDED(layout->HitTestTextPosition(static_cast<UINT32>(LayoutCaret()), FALSE, &caretX, &caretY, &caretMetrics))) {
					if (caretX < scrollX_ + 4.0f) {
						scrollX_ = (std::max)(0.0f, caretX - 4.0f);
					}
					else if (caretX + 2.0f > scrollX_ + visibleWidth - 4.0f) {
						scrollX_ = (std::min)(maxScrollX, caretX + 2.0f - visibleWidth + 4.0f);
					}
				}
				scrollX_ = (std::clamp)(scrollX_, 0.0f, maxScrollX);
				if (!NearlyEqual(previousScrollX, scrollX_, 0.001f)) {
					MarkCacheDirty();
				}
				ensureCaretVisible_ = false;
			}

			ScrollbarState MakeHorizontalScrollState(const D2D1_RECT_F& box, float maxScrollX, float) const {
				ScrollbarState state{ ScrollOrientation::Horizontal };
				state.viewport = box;
				state.contentExtent = (box.right - box.left) + (std::max)(0.0f, maxScrollX);
				state.offset = scrollX_;
				state.inset = 10.0f;
				state.edgePadding = 2.0f;
				state.hovered = horizontalScrollHovered_ || scrollDragMode_ == ScrollDragMode::Horizontal;
				state.dragging = scrollDragMode_ == ScrollDragMode::Horizontal;
				return state;
			}

			// 多行滚动条用「等效像素」作量程：以视口能容纳的字符数为基准换算，
			// 这样排版分片在打字(1.5k)与空闲(16k)之间切换时，滚动条比例保持不变。
			float EstimateCharsPerLine() const {
				const float fontSize = (std::max)(8.0f, format_ ? format_->GetFontSize() : 16.0f);
				const float innerWidth = (std::max)(1.0f, bounds_.right - bounds_.left - 24.0f);
				return (std::max)(4.0f, innerWidth / fontSize);
			}

			float EstimateLineHeight() const {
				const float fontSize = (std::max)(8.0f, format_ ? format_->GetFontSize() : 16.0f);
				return (std::max)(10.0f, fontSize * 1.45f);
			}

			float VisibleCharsFor(float viewportPx) const {
				const float lines = (std::max)(1.0f, viewportPx / EstimateLineHeight());
				return (std::max)(1.0f, lines * EstimateCharsPerLine());
			}

			// 滚动条偏移（等效像素）换回全文锚点：滚动条拖到哪，视口顶部就挪到哪。
			size_t AnchorForScrollOffset(float offsetPx, float viewportPx) const {
				const size_t total = text_.size();
				if (total == 0) return 0;
				// 与 MakeVerticalScrollState 同一量纲：锚点偏移 = 锚点之前文字的像素高度。
				if (measuredPxPerChar_ > 0.0001f) {
					const float anchor = offsetPx / measuredPxPerChar_;
					const float clamped = (std::clamp)(anchor, 0.0f, static_cast<float>(total - 1));
					return static_cast<size_t>(clamped);
				}
				// 还没排过版（首帧/不可见）：退回旧的字符估算，避免除零。
				const float visibleChars = VisibleCharsFor(viewportPx);
				const float anchor = offsetPx * visibleChars / (std::max)(1.0f, viewportPx);
				const float clamped = (std::clamp)(anchor, 0.0f, static_cast<float>(total - 1));
				return static_cast<size_t>(clamped);
			}

			// 多行与单行统一用「像素」量纲：contentExtent = 视口高 + 可滚距离。
			// 多行的 maxScrollY 现在也是真实像素（全文高度 - 视口高度），offsetPx 是
			// 锚点之前的文字高度，两者同源，滑块长度/位置才和滚轮、拖拽对得上。
			ScrollbarState MakeVerticalScrollState(const D2D1_RECT_F& box, float maxScrollY, float offsetPx) const {
				ScrollbarState state{ ScrollOrientation::Vertical };
				state.viewport = box;
				state.contentExtent = (box.bottom - box.top) + (std::max)(0.0f, maxScrollY);
				state.offset = offsetPx;
				state.inset = 10.0f;
				state.edgePadding = 2.0f;
				state.hovered = verticalScrollHovered_ || scrollDragMode_ == ScrollDragMode::Vertical;
				state.dragging = scrollDragMode_ == ScrollDragMode::Vertical;
				return state;
			}

			void UpdateCaretBlink() {
				if (!focused_) return;
				const auto now = std::chrono::steady_clock::now();
				if (now >= nextCaretBlinkToggle_) {
					caretBlinkToggleCount_.fetch_add(1, std::memory_order_relaxed);
					caretTargetVisible_ = !caretTargetVisible_;
					AnimateLinear(caretOpacityAnimation_, caretTargetVisible_ ? 1.0f : 0.0f, 0.12);
					nextCaretBlinkToggle_ = now + std::chrono::milliseconds(530);
					PublishCaretDeadline();   // 下一次翻转的时刻登记给宿主
				}
			}

			void ResetCaretBlink() {
				caretTargetVisible_ = true;
				AnimateLinear(caretOpacityAnimation_, 1.0f, 0.06);
				nextCaretBlinkToggle_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(700);
				PublishCaretDeadline();   // 唤醒点前移/后移都要同步给宿主
			}

			size_t HitTestText(D2D1_POINT_2F point) const {
				// 用上一帧真正绘制出来的窗口与滚动位置做命中，而不是重新算一次视觉状态：
				// 重算会顺带滑动排版窗口，命中结果就和屏幕对不上，表现为"点同一处视图乱跳"。
				const bool useHandle = handleVisual_.layout != nullptr && handleVersion_ == textVersion_;
				VisualState fresh{};
				IDWriteTextLayout* layout = nullptr;
				D2D1_RECT_F content{};
				DWRITE_TEXT_METRICS metricsForHeight{};
				float scrollX = scrollX_;
				float scrollY = scrollY_;
				size_t offset = LayoutOffset();
				if (useHandle) {
					layout = handleVisual_.layout;
					content = handleVisual_.content;
					metricsForHeight = handleVisual_.metrics;
					scrollX = handleScrollX_;
					scrollY = handleScrollY_;
					offset = handleOffset_;
				}
				else {
					fresh = ComputeVisualState();
					layout = fresh.layout;
					content = fresh.content;
					metricsForHeight = fresh.metrics;
				}
				if (!layout) return text_.size();
				BOOL trailing = FALSE;
				BOOL inside = FALSE;
				DWRITE_HIT_TEST_METRICS metrics{};
				float originY = content.top - scrollY;
				if (!multiline_) {
					const float visibleHeight = (std::max)(1.0f, content.bottom - content.top);
					const float textHeight = (std::max)(metricsForHeight.height, detail::kLineHeight);
					originY = content.top + (std::max)(0.0f, std::floor((visibleHeight - textHeight) * 0.5f)) - scrollY;
				}
				const float localX = point.x - content.left + scrollX;
				const float localY = point.y - originY;
				if (FAILED(layout->HitTestPoint(localX, localY, &trailing, &inside, &metrics))) {
					return text_.size();
				}
				size_t index = metrics.textPosition + (trailing ? metrics.length : 0);
				index += offset;
				return (std::min)(index, text_.size());
			}

			bool DeleteSelection() {
				if (!HasSelection()) return false;
				const size_t start = SelectionStart();
				const size_t selectionLength = SelectionLength();
				ShiftStyledRanges(start, -static_cast<ptrdiff_t>(selectionLength), selectionLength);
				RecordEdit(start, std::wstring_view(text_).substr(start, selectionLength), {}, caret_);
				const size_t removedEndForNotify = start + selectionLength;
				text_.erase(start, selectionLength);
				RecordHostTextChange(start, removedEndForNotify, start);
				lastEditAt_ = std::chrono::steady_clock::now();
				caret_ = start;
				selectionAnchor_ = start;
				++textVersion_;
				MarkSelectionMetricsDirty();
				ensureCaretVisible_ = true;
				NotifyChanged(start, selectionLength, 0);
				return true;
			}

			// 差分撤销：只记 (起点, 被删内容, 插入内容)，不存全文快照。
			// 117 万字符的文档里，全文快照每按一个键就是 2MB 以上。
		public:
			void RecordEdit(size_t start, std::wstring_view removed, std::wstring_view inserted, size_t caretBefore) {
				// 把原内容替换成同样的内容（合成结束时 TSF 常这样补一枪）不是可撤销的编辑，
				// 否则第一次 Ctrl+Z 会空转一次。
				if (removed == inserted) {
					return;
				}
				EditRecord record;
				record.start = start;
				record.removed.assign(removed.begin(), removed.end());
				record.inserted.assign(inserted.begin(), inserted.end());
				record.caretBefore = caretBefore;
				// 新编辑一旦产生，原来的重做分支就不再成立。
				PushUndoRecord(std::move(record));
			}

			// 合成中的内容不在撤销路径上：Win32 输入框撤销的只有已经上屏的文本。
			// 只有真的存在合成串时才挡撤销：imeActive_ 若因 OnImeEnd 未到而悬着，
			// 按旧写法会把撤销永久禁掉。
			bool IsComposing() const { return compState().tsfComposing || (imeActive_ && !imeComposition_.empty()); }

			void Undo() {
				VerifyUndoThread("Undo");
				if (IsComposing() || undoStack_.empty()) {
					return;
				}
				EditRecord record;
				if (!TakeUndoRecord(record)) {
					return;
				}
				text_.replace(record.start, record.inserted.size(), record.removed);
				RecordHostTextChange(record.start, record.start + record.inserted.size(),
					record.start + record.removed.size());
				// 有界变更记录：只在插入量 <=64 时带一份回显；不改动 record 本身。
				const size_t changeStart = record.start;
				const size_t changeRemoved = record.inserted.size();
				const size_t changeInserted = record.removed.size();
				std::wstring changeEcho;
				if (changeInserted <= TextChange::kMaxInsertedEcho) {
					changeEcho = record.removed;
				}
				lastEditAt_ = std::chrono::steady_clock::now();
				caret_ = (std::min)(record.caretBefore, text_.size());
				selectionAnchor_ = caret_;
				PushRedoRecord(std::move(record));
				++textVersion_;
				desiredCaretX_.reset();
				MarkSelectionMetricsDirty();
				ensureCaretVisible_ = true;
				MarkContentChanged();
				PublishSharedTextStoreText();
				ResetCaretBlink();
				NotifyChanged(changeStart, changeRemoved, changeInserted, changeEcho);
			}

			void Redo() {
				VerifyUndoThread("Redo");
				if (IsComposing() || redoStack_.empty()) {
					return;
				}
				EditRecord record;
				if (!TakeRedoRecord(record)) {
					return;
				}
				text_.replace(record.start, record.removed.size(), record.inserted);
				RecordHostTextChange(record.start, record.start + record.removed.size(),
					record.start + record.inserted.size());
				const size_t changeStart = record.start;
				const size_t changeRemoved = record.removed.size();
				const size_t changeInserted = record.inserted.size();
				std::wstring changeEcho;
				if (changeInserted <= TextChange::kMaxInsertedEcho) {
					changeEcho = record.inserted;
				}
				lastEditAt_ = std::chrono::steady_clock::now();
				caret_ = (std::min)(record.start + record.inserted.size(), text_.size());
				selectionAnchor_ = caret_;
				undoStack_.push_back(std::move(record));
				if (undoStack_.size() > kUndoLimit) {
					undoStack_.erase(undoStack_.begin());
				}
				++textVersion_;
				desiredCaretX_.reset();
				MarkSelectionMetricsDirty();
				ensureCaretVisible_ = true;
				MarkContentChanged();
				PublishSharedTextStoreText();
				ResetCaretBlink();
				NotifyChanged(changeStart, changeRemoved, changeInserted, changeEcho);
			}

			void ReplaceRange(size_t start, size_t length, std::wstring_view replacement) {
				const size_t undoStart = start;
				const size_t undoCaret = caret_;
				const size_t actualRemoved = (start <= text_.size())
					? (std::min)(length, text_.size() - start)
					: 0;
				const std::wstring undoRemoved =
					(actualRemoved > 0) ? text_.substr(start, actualRemoved) : std::wstring{};
				if (length > 0) {
					ShiftStyledRanges(start, -static_cast<ptrdiff_t>(length), length);
				}
				if (!replacement.empty()) {
					ShiftStyledRanges(start, static_cast<ptrdiff_t>(replacement.size()));
				}
				text_.replace(start, length, replacement.data(), replacement.size());
				RecordHostTextChange(start, start + length, start + replacement.size());
				RecordEdit(undoStart, undoRemoved, replacement, undoCaret);
				lastEditAt_ = std::chrono::steady_clock::now();
				caret_ = start + replacement.size();
				selectionAnchor_ = caret_;
				++textVersion_;
				MarkSelectionMetricsDirty();
				ensureCaretVisible_ = true;
				PublishSharedTextStoreText();
				ResetCaretBlink();
				NotifyChanged(start, actualRemoved, replacement.size(), replacement);
			}

			void InsertText(std::wstring_view value) {
				if (value.empty()) return;
				const size_t start = HasSelection() ? SelectionStart() : caret_;
				const size_t length = HasSelection() ? SelectionLength() : 0;
				ReplaceRange(start, length, value);
				imeActive_ = false;
				imeComposition_.clear();
				compositionReplaceLength_ = 0;
				desiredCaretX_.reset();
			}

			void MoveCaret(size_t index, bool extendSelection, bool preserveDesiredColumn = false) {
				const size_t previousCaret = caret_;
				const size_t previousAnchor = selectionAnchor_;
				caret_ = (std::min)(index, text_.size());
				if (!extendSelection) {
					selectionAnchor_ = caret_;
				}
				if (previousCaret != caret_ || previousAnchor != selectionAnchor_) {
					MarkSelectionMetricsDirty();
					PublishSharedTextStoreSelectionOnly();
				}
				if (!preserveDesiredColumn) {
					desiredCaretX_.reset();
				}
				ensureCaretVisible_ = true;
				if (imeActive_ && imeWindow_) {
					CalculateAndPublishImeCaretImmediate(ComputeVisualState());
				}
				ResetCaretBlink();
			}

			// PageUp/PageDown：按可视行数整页移动光标，并保持目标列。
			void MoveCaretByPage(int direction, bool extendSelection) {
				const size_t startCaret = caret_;
				auto visual = ComputeVisualState();
				const float viewportH = (std::max)(1.0f, visual.content.bottom - visual.content.top);
				float lineHeight = EstimateLineHeight();
				if (visual.layout) {
					FLOAT probeX = 0.0f;
					FLOAT probeY = 0.0f;
					DWRITE_HIT_TEST_METRICS probe{};
					if (SUCCEEDED(visual.layout->HitTestTextPosition(
						static_cast<UINT32>(LayoutCaret()), FALSE, &probeX, &probeY, &probe))) {
						if (probe.height > 1.0f) {
							lineHeight = probe.height;
						}
						// 首次翻页以光标当前列作为目标列，避免跳到行首。
						if (!desiredCaretX_.has_value()) {
							desiredCaretX_ = probeX;
						}
					}
				}
				const int visibleLines = (std::max)(2, static_cast<int>(viewportH / (std::max)(1.0f, lineHeight)));
				size_t target = caret_;
				for (int step = 0; step < visibleLines - 1; ++step) {
					caret_ = target;
					const size_t next = MoveVertical(direction);
					if (next == target) {
						break;
					}
					target = next;
				}
				caret_ = startCaret;
				const auto savedDesiredX = desiredCaretX_;
				MoveCaret(target, extendSelection, true);
				desiredCaretX_ = savedDesiredX;
			}

			size_t MoveVerticalByLineBreak(int direction) const {
				const size_t currentLineStart = text_.rfind(L'\n', caret_ == 0 ? 0 : caret_ - 1);
				const size_t lineStart = currentLineStart == std::wstring::npos ? 0 : currentLineStart + 1;
				const size_t lineEnd = text_.find(L'\n', caret_);
				const size_t column = caret_ - lineStart;
				if (direction < 0) {
					if (lineStart == 0) return 0;
					const size_t prevEnd = lineStart - 1;
					const size_t prevBreak = text_.rfind(L'\n', prevEnd == 0 ? 0 : prevEnd - 1);
					const size_t prevStart = prevBreak == std::wstring::npos ? 0 : prevBreak + 1;
					return prevStart + (std::min)(column, prevEnd - prevStart);
				}
				if (lineEnd == std::wstring::npos) return text_.size();
				const size_t nextStart = lineEnd + 1;
				const size_t nextEnd = text_.find(L'\n', nextStart);
				const size_t boundedNextEnd = nextEnd == std::wstring::npos ? text_.size() : nextEnd;
				return nextStart + (std::min)(column, boundedNextEnd - nextStart);
			}

			size_t MoveVertical(int direction) const {
				auto visual = ComputeVisualState();
				if (!visual.layout) return MoveVerticalByLineBreak(direction);
				FLOAT caretX = 0.0f;
				FLOAT caretY = 0.0f;
				DWRITE_HIT_TEST_METRICS caretMetrics{};
				if (FAILED(visual.layout->HitTestTextPosition(static_cast<UINT32>(LayoutCaret()), FALSE, &caretX, &caretY, &caretMetrics))) {
					return MoveVerticalByLineBreak(direction);
				}
				const float lineHeight = (std::max)(caretMetrics.height, detail::kLineHeight);
				const float targetX = desiredCaretX_.has_value() ? *desiredCaretX_ : caretX;
				desiredCaretX_ = targetX;
				const float targetY = direction < 0
					? (std::max)(0.0f, caretY - lineHeight * 0.5f)
					: caretY + lineHeight * 1.5f;
				BOOL trailing = FALSE;
				BOOL inside = FALSE;
				DWRITE_HIT_TEST_METRICS targetMetrics{};
				if (FAILED(visual.layout->HitTestPoint(targetX, targetY, &trailing, &inside, &targetMetrics))) {
					return direction < 0 ? 0 : text_.size();
				}
				const size_t index = targetMetrics.textPosition + (trailing ? targetMetrics.length : 0) + LayoutOffset();
				return (std::min)(index, text_.size());
			}

			// R23：这里**不许**碰整篇文本。只记录本次变更的有界区间（含 ≤64 字符的
			// 插入回显），全文由订阅者自己 LockRead()。
			void NotifyChanged(size_t start, size_t removedLength, size_t insertedLength, std::wstring_view inserted = {}) {
				MarkSelectionMetricsDirty();
				InvalidateTextLayoutState();
				PublishSharedTextStoreText();
				MarkContentChanged();
				// 8b：多行内容高度会变。这里只投递一次"请求重排"（宿主侧是原子置位 +
				// 唤醒），不读文本、不持锁，也不在属性路径上加锁（R27）。
				if (layoutChangedSink_) {
					layoutChangedSink_();
				}
				if (onChanged_) {
					TextChange change;
					change.start = start;
					change.removedLength = removedLength;
					change.insertedLength = insertedLength;
					if (!inserted.empty() && inserted.size() <= TextChange::kMaxInsertedEcho) {
						change.inserted.assign(inserted.begin(), inserted.end());
					}
					pendingChange_ = std::move(change);
					pendingChangeReady_.store(true, std::memory_order_release);
				}
			}

			// R27：用户回调不允许在 textMutex_ 内执行（回调里 LockRead 会自锁）。
			// EditScope 离开作用域时先解锁再调这里：短暂重新取锁把**小**变更记录换出来，
			// 释放后才真正调用 onChanged_。
			void DispatchPendingChange() {
				if (!pendingChangeReady_.load(std::memory_order_acquire)) {
					return;
				}
				TextChange change;
				{
					std::unique_lock<std::shared_mutex> lock(textMutex_);
					if (!pendingChangeReady_.load(std::memory_order_relaxed)) {
						return;
					}
					pendingChangeReady_.store(false, std::memory_order_release);
					change = std::move(pendingChange_);
					pendingChange_ = TextChange{};
				}
				if (onChanged_) {
					onChanged_(change);
				}
			}

			// 文本/选区变化要能到达 TSF：这两个过去是空桩，于是方向键、点击、拖选
			// 产生的新选区永远传不出去（只剩 DispatchCommand 每消息扫一遍那条粗路）。
			// 现在改成"置脏 + 请平台层核对"，仍然只投递一条消息（合并）。
			void PublishSharedTextStoreText() const { MarkTsfStateDirty(); }
			void PublishSharedTextStoreSelectionOnly() const { MarkTsfStateDirty(); }

			void MarkTsfStateDirty() const {
				if (!tsfTextStoreActive_ || !hostEditSink_) {
					return;
				}
				// sink 只投递一条窗口消息，不回调进控件，持锁调用安全。
				HostEditSink sink = hostEditSink_;
				sink();
			}

			std::wstring label_;
			std::wstring placeholder_;
			mutable std::shared_mutex textMutex_;
			std::wstring text_;
			// 变更回调的锁外派发：只在有订阅者时写一条**有界**变更记录（不含全文）；
			// 派发由 EditScope 在解锁后触发（R23/R27）。
			TextChange pendingChange_;
			std::atomic<bool> pendingChangeReady_{ false };
			uint64_t textVersion_ = 1;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F outlineColor_{};
			D2D1_COLOR_F textColor_{};
			D2D1_COLOR_F mutedColor_{};
			D2D1_COLOR_F selectionColor_{};
			bool multiline_ = false;
			// 8b：内容高度缓存（textVersion + 内容宽度命中才复用，避免每帧建 layout）。
			mutable uint64_t contentHintVersion_ = 0;
			mutable float contentHintWidth_ = -1.0f;
			mutable float contentHintHeight_ = 0.0f;
			mutable size_t singleLineLayoutOffset_ = 0;
			mutable size_t multilineLayoutOffset_ = 0;
			// 最近一次编辑/滚动时间：打字期间把多行排版窗口收窄，滚动时立刻放宽。
			mutable std::chrono::steady_clock::time_point lastEditAt_{};
			mutable std::chrono::steady_clock::time_point lastScrollAt_{};
			// 拖拽自动滚动：指针拖到框外后每隔约 28ms 滚一行，选区活动端始终贴边缘。
			int dragAutoScrollDir_ = 0;
			D2D1_POINT_2F dragAutoScrollPoint_{};
			std::chrono::steady_clock::time_point lastAutoScrollAt_{};
			static constexpr size_t kUndoLimit = 200;
			std::vector<EditRecord> undoStack_;
			std::vector<EditRecord> redoStack_;
			// TSF 合成期间的撤销合并：合成中每次拼音改写都不压栈，
			// 合成结束时把整段合成压成一条记录，撤销一次即可去掉上屏内容。
		public:
			struct CompositionUndoState {
				bool tsfComposing = false;
				bool active = false;
				size_t start = 0;
				// 合成串终点，只给 DrawImeUnderline 画下划线用。TSF 每次都整段重写，
				// 所以规则就是"最后一次写入的 newEnd"。
				size_t end = 0;
				size_t lengthBefore = 0;
				size_t caretBefore = 0;
				std::wstring removed;
			};
			std::deque<HostEdit> pendingHostEdits_;
			uint64_t hostEditsApplied_ = 0;
			uint64_t hostEditsEnqueued_ = 0;
			uint64_t hostEditsDropped_ = 0;
			uint64_t keyDownCount_ = 0;
			HostEditSink hostEditSink_;
			DetachSink detachSink_;
			std::function<void()> layoutChangedSink_;
			ThreadGuard undoThreadGuard_;
			// 3c：合成合并记录的唯一实例由 store 持有（TSF 线程），控件只是借用；
			// 没有 TSF 的纯本地控件回落到本地实例。
			CompositionUndoState* compStateOwner_ = nullptr;
			CompositionUndoState localComposition_;
			CompositionUndoState& compState() { return compStateOwner_ ? *compStateOwner_ : localComposition_; }
			const CompositionUndoState& compState() const { return compStateOwner_ ? *compStateOwner_ : localComposition_; }
			void SetCompositionStateOwner(CompositionUndoState* owner) { compStateOwner_ = owner; }
			PushRecordSink pushUndoSink_;
			PushRecordSink pushRedoSink_;
			TakeRecordSink takeUndoSink_;
			TakeRecordSink takeRedoSink_;
			ClearSink clearSink_;
			ClearSink clearRedoSink_;
			DepthSink undoDepthSink_;
			DepthSink redoDepthSink_;
			fusion::ui::SharedTextStoreChange pendingHostChange_{};
			int pendingHostChangeCount_ = 0;

			// 调用点持有 textMutex_。接了 TSF 就入队并请求一次写锁会话，
			// 否则就地执行（纯本地控件不需要 TSF 参与）。
			void RequestHostEditLocked(HostEdit op) {
				// 合成期间这段文本归输入法：宿主编辑一律丢弃并计数。
				// 闸门必须放在控件锁里（compState().tsfComposing 也在同一把锁下写），
				// 放在 TSF 线程判断会读到滞后一帧的旧值，且挡不住"键已转发"的竞态。
				if (compState().tsfComposing) {
					++hostEditsDropped_;
					return;
				}
				if (!tsfTextStoreActive_ || !hostEditSink_) {
					ApplyHostEditLocked(op);
					return;
				}
				pendingHostEdits_.push_back(std::move(op));
				++hostEditsEnqueued_;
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
				RecordHostTextChange(caret_ - 1, caret_, caret_ - 1);
				lastEditAt_ = std::chrono::steady_clock::now();
				--caret_;
				selectionAnchor_ = caret_;
				++textVersion_;
				MarkSelectionMetricsDirty();
				desiredCaretX_.reset();
				NotifyChanged(caret_, 1, 0);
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
				RecordHostTextChange(caret_, caret_ + 1, caret_);
				lastEditAt_ = std::chrono::steady_clock::now();
				++textVersion_;
				desiredCaretX_.reset();
				NotifyChanged(caret_, 1, 0);
			}

						// 内容层缓存：只在内容本身变化时重建
			// 失效条件：textVersion_ / singleLineLayoutOffset_ / multilineLayoutOffset_ / SingleLineLayoutLimit()
			// 注意：滚动 / 选区 / 视口尺寸 / 滚动条透明度 变化均不触发重建
			mutable ComPtr<ID2D1CommandList> staticLayerCache_;
			mutable uint64_t staticLayerTextVersion_ = 0;
			mutable size_t   staticLayerWindowStart_ = (std::numeric_limits<size_t>::max)();
			mutable size_t   staticLayerMultilineWindowStart_ = (std::numeric_limits<size_t>::max)();
			mutable size_t   staticLayerLayoutLimit_ = 0;

			float scrollX_ = 0.0f;
			float scrollY_ = 0.0f;
			size_t caret_ = 0;
			size_t selectionAnchor_ = 0;
			bool draggingSelection_ = false;
			// 点击命中的那一帧不改窗口起点，避免"点一下视图就被甩走"。
			// 多行：视口顶部对应的全文偏移。滚动条、滚轮、光标跟随都通过它定位。
			mutable size_t scrollAnchor_ = 0;
			mutable std::chrono::steady_clock::time_point lastDumpAt_{};
			// 上一帧实际绘制的窗口与滚动位置，供点击命中复用，保证"点到哪就是哪"。
			mutable VisualState handleVisual_{};
			mutable float handleScrollX_ = 0.0f;
			mutable float handleScrollY_ = 0.0f;
			mutable size_t handleOffset_ = 0;
			mutable uint64_t handleVersion_ = 0;
			ScrollDragMode scrollDragMode_ = ScrollDragMode::None;
			D2D1_POINT_2F dragOrigin_{ 0.0f, 0.0f };
			float originScrollX_ = 0.0f;
			float originScrollY_ = 0.0f;
			mutable bool horizontalScrollHovered_ = false;
			mutable bool verticalScrollHovered_ = false;
			mutable std::chrono::steady_clock::time_point horizontalScrollRevealUntil_{};
			mutable std::chrono::steady_clock::time_point verticalScrollRevealUntil_{};
			bool horizontalScrollVisibleTarget_ = false;
			bool verticalScrollVisibleTarget_ = false;
			mutable bool previousHorizontalOverflow_ = false;
			mutable bool previousVerticalOverflow_ = false;
			mutable float lastHorizontalMaxScroll_ = 0.0f;
			mutable float lastVerticalMaxScroll_ = 0.0f;
			mutable float horizontalHintMaxScroll_ = 0.0f;
			mutable float verticalHintMaxScroll_ = 0.0f;
			mutable bool hasVerticalScroll_ = false;
			mutable bool hasHorizontalScroll_ = false;
			// 当前分片实测的「像素/字符」密度（ComputeVisualState 每帧写入）：
			// 多行滚动条的显隐、量程、拖拽/逐行滚动换算都靠它，不再假设每行固定字数。
			mutable float measuredPxPerChar_ = 0.0f;
			mutable D2D1_RECT_F lastVerticalScrollTrack_{ D2D1::RectF() };
			mutable D2D1_RECT_F lastHorizontalScrollTrack_{ D2D1::RectF() };
			bool ensureCaretVisible_ = true;
			bool imeActive_ = false;
			bool caretTargetVisible_ = true;
			// 自检用：caret 翻转次数。无锁读的是「观测值」，不参与任何逻辑分支。
			std::atomic<unsigned> caretBlinkToggleCount_{ 0 };
			UIAnimation caretOpacityAnimation_{};
			UIAnimation horizontalScrollVisibilityAnimation_{};
			UIAnimation verticalScrollVisibilityAnimation_{};
			std::chrono::steady_clock::time_point nextCaretBlinkToggle_ = std::chrono::steady_clock::now();
			std::wstring imeComposition_;
			LONG imeCursorPos_ = 0;
			HWND imeWindow_ = nullptr;
			// 宿主注入的插入符接收方。有它就不再写进程级全局（多窗口才不互相覆盖）。
			ImeCaretSink imeCaretSink_;
			bool tsfTextStoreActive_ = false;
			size_t compositionAnchor_ = 0;
			size_t compositionReplaceLength_ = 0;
			mutable std::optional<float> desiredCaretX_;
			std::function<void(const TextChange&)> onChanged_;
			TextStyleProperty textStyle_;
			TextStyleProperty labelStyle_;
			FontProperty font_;
			bool styleOverride_ = false;
			bool labelStyleOverride_ = false;
			std::vector<StyledTextRange> styledRanges_;
			mutable bool cachedTextLayoutValid_ = false;
			mutable IDWriteTextLayout* cachedTextLayout_ = nullptr;
			mutable DWRITE_TEXT_METRICS cachedTextLayoutMetrics_{};
			mutable uint64_t cachedLayoutTextVersion_ = 0;
			mutable std::wstring cachedLayoutText_;
			mutable D2D1_RECT_F cachedLayoutContentRect_{ D2D1::RectF() };
			mutable float cachedLayoutWidth_ = 0.0f;
			mutable float cachedLayoutHeight_ = 0.0f;
			mutable DWRITE_WORD_WRAPPING cachedLayoutWrapping_ = DWRITE_WORD_WRAPPING_NO_WRAP;
			mutable bool cachedLayoutHasStyleOverride_ = false;
			mutable TextStyle cachedLayoutStyle_{};
			mutable std::vector<StyledTextRange> cachedLayoutRanges_;
			mutable bool cachedSingleLineWidthValid_ = false;
			mutable std::wstring cachedSingleLineText_;
			mutable bool cachedSingleLineHasStyleOverride_ = false;
			mutable bool selectionMetricsDirty_ = true;
			mutable std::vector<DWRITE_HIT_TEST_METRICS> cachedSelectionMetrics_;
			mutable IDWriteTextLayout* cachedSelectionLayout_ = nullptr;
			mutable size_t cachedSelectionStart_ = 0;
			mutable size_t cachedSelectionLength_ = 0;
			mutable TextStyle cachedSingleLineStyle_{};
			mutable float cachedSingleLineWidth_ = 0.0f;
			mutable TextLayoutCache labelLayoutCache_;
			mutable TextLayoutCache contentLayoutCache_;

			LONG cachedImeX_ = -1, cachedImeY_ = -1, cachedImeH_ = -1;
		};


	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_INPUTS_TEXT_INPUT_HPP
