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

# ---------------- text_input.hpp：快照消费 ----------------
patch('include/ui/components/text_input.hpp', [
('''			using DetachSink = std::function<void()>;''',
'''			using DetachSink = std::function<void()>;

			// 第 2 步：平台层把"最新文档快照"拉给控件（TSF 线程发布、渲染线程消费）。
			struct SnapshotView {
				std::wstring text;
				size_t anchor = 0;
				size_t caret = 0;
				uint64_t revision = 0;
				bool composing = false;
			};
			using SnapshotPullSink = std::function<bool(SnapshotView&)>;

			void SetSnapshotPullSink(SnapshotPullSink sink) { snapshotPullSink_ = std::move(sink); }

			// 用快照覆盖显示副本。三条护栏缺一不可：
			//   1) revision 必须更新（单调，防旧快照回滚）；
			//   2) 队列里还有没上报的宿主编辑时不动（否则会把用户刚敲的字冲掉）；
			//   3) 合成期间不动（文本归输入法）。
			void ApplyDocumentSnapshot() {
				if (!snapshotPullSink_) {
					return;
				}
				SnapshotView view{};
				if (!snapshotPullSink_(view)) {
					return;
				}
				std::unique_lock lk(textMutex_);
				if (view.revision <= appliedSnapshotRevision_) {
					return;
				}
				if (!pendingHostEdits_.empty() || view.composing || compositionUndo_.tsfComposing) {
					return;
				}
				appliedSnapshotRevision_ = view.revision;
				if (view.text == text_) {
					selectionAnchor_ = view.anchor;
					caret_ = view.caret;
					return;
				}
				text_.assign(view.text.begin(), view.text.end());
				selectionAnchor_ = view.anchor;
				caret_ = view.caret;
				++textVersion_;
				MarkSelectionMetricsDirty();
				InvalidateTextLayoutState();
				MarkContentChanged();
				ensureCaretVisible_ = true;
			}''', 'snapshot consumer', 1),

('''			DetachSink detachSink_;''',
'''			DetachSink detachSink_;
			SnapshotPullSink snapshotPullSink_;
			uint64_t appliedSnapshotRevision_ = 0;''', 'consumer members', 1),
])

# ---------------- text_service.hpp：注入 pull sink ----------------
patch('include/platform/text_service.hpp', [
('''			ti->SetDetachSink([this, ti] { DetachInput(ti); });''',
'''			ti->SetDetachSink([this, ti] { DetachInput(ti); });
			// 第 2 步消费端：控件从已发布快照拉数据（渲染线程调用，只读原子 shared_ptr）。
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
			});''', 'pull sink', 1),
])

print('SNAPSHOT CONSUMER PATCHED')