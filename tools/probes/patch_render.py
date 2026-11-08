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

p = 'include/ui/components/text_input.hpp'
txt, bom, crlf = load(p)

def sub(old, new, name, expect=1):
    global txt
    n = txt.count(old)
    if n != expect:
        print('MISS', name, n); sys.exit(1)
    txt = txt.replace(old, new)
    print('ok', name)

# ------------------------------------------------------------------
# A) Render 整体改成"短锁快照 + 锁外绘制"
# ------------------------------------------------------------------
start = txt.find('			void Render(ID2D1DeviceContext* context) override {')
end = txt.find('			void OnPointerDown(D2D1_POINT_2F point) override {')
if start < 0 or end < 0 or end <= start:
    print('MISS render region', start, end); sys.exit(1)

render = '''			void Render(ID2D1DeviceContext* context) override {
				// 拖拽自动滚动要在拿到共享锁之前推进状态（它需要写锁）。
				AdvanceDragAutoScroll();

				// ========== 短锁：快照 + 本帧要推进的状态 ==========
				// 命令列表录制与所有 D2D 调用都搬到锁外：IME 的 SetText/GetText 只需要
				// 等这一小段快照，不用等一整帧（以前整帧持锁，输入法写入要等 1~3ms）。
				VisualState visual;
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
					visual = ComputeVisualState();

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
					context->SetTransform(D2D1::Matrix3x2F::Translation(origin.x, origin.y));
					context->DrawImage(staticLayerCache_.Get());
					context->SetTransform(D2D1::Matrix3x2F::Identity());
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
					&& CaretVisibleInLayout(visual.layout, snap.layoutCaret, frameMultilineWindowStart,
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

'''
txt = txt[:start] + render + txt[end:]
print('ok render region')

# ------------------------------------------------------------------
# B) CaretVisibleInLayout 改成显式收 caret（绘制阶段不再读成员）
# ------------------------------------------------------------------
sub('''			bool CaretVisibleInLayout(IDWriteTextLayout* layout, size_t windowStart, size_t windowChars,
				float contentTop, float contentBottom, float scrollY) const {
				if (!layout) {
					return false;
				}
				if (caret_ < windowStart || caret_ - windowStart > windowChars) {''',
'''			bool CaretVisibleInLayout(IDWriteTextLayout* layout, size_t caret, size_t windowStart, size_t windowChars,
				float contentTop, float contentBottom, float scrollY) const {
				if (!layout) {
					return false;
				}
				if (caret < windowStart || caret - windowStart > windowChars) {''', 'caret visible head')

sub('''				if (FAILED(layout->HitTestTextPosition(static_cast<UINT32>(caret_ - windowStart), FALSE, &caretX, &caretY, &metrics))) {''',
'''				if (FAILED(layout->HitTestTextPosition(static_cast<UINT32>(caret - windowStart), FALSE, &caretX, &caretY, &metrics))) {''',
 'caret visible hit')

# 另一个调用点（CaretVisibleInViewport）
sub('''				return CaretVisibleInLayout(visual.layout, multilineLayoutOffset_, visual.renderText.size(),
					visual.content.top, visual.content.bottom, scrollY_);''',
'''				return CaretVisibleInLayout(visual.layout, caret_, multilineLayoutOffset_, visual.renderText.size(),
					visual.content.top, visual.content.bottom, scrollY_);''', 'caret visible call')

# ------------------------------------------------------------------
# C) DrawSelection / DrawImeUnderline / DrawCaret 用快照
# ------------------------------------------------------------------
sub('''				const size_t offset = LayoutOffset();
				const size_t textLength = DisplayText().size();
				const size_t windowStart = offset;''',
'''				const size_t offset = snap.layoutOffset;
				const size_t textLength = snap.displayTextSize;
				const size_t windowStart = offset;''', 'selection locals')

sub('''				size_t absStart = (std::min)(SelectionStart(), textLength);
				size_t absEnd = absStart + (std::min)(SelectionLength(), textLength - absStart);''',
'''				size_t absStart = (std::min)(snap.selectionStart, textLength);
				size_t absEnd = absStart + (std::min)(snap.selectionLength, textLength - absStart);''', 'selection range')

sub('''			void DrawImeUnderline(ID2D1DeviceContext* context, IDWriteTextLayout* layout, D2D1_POINT_2F origin, const D2D1_RECT_F& viewportClip, ID2D1SolidColorBrush* outlineBrush) {
				// 合成范围只认 CompositionUndoState。以前这里读的是进程级全局原子，
				// 另一个窗口的合成会把这段下划线的起止带走（多窗口串台）。
				if (!layout || !compositionUndo_.tsfComposing || compositionUndo_.end <= compositionUndo_.start) return;
				const size_t compStart = compositionUndo_.start;
				const size_t compEnd = compositionUndo_.end;
				const size_t offset = LayoutOffset();
				const size_t windowSize = offset > 0
					? (multiline_ ? MultilineLayoutLimit() : SingleLineLayoutLimit())
					: text_.size();
				const size_t windowEnd = (std::min)(offset + (std::min)(windowSize, text_.size()), text_.size());
				size_t absStart = (std::max)((std::min)(compStart, text_.size()), offset);
				size_t absEnd = (std::min)(compEnd, windowEnd);''',
'''			void DrawImeUnderline(ID2D1DeviceContext* context, IDWriteTextLayout* layout, D2D1_POINT_2F origin, const D2D1_RECT_F& viewportClip, const RenderSnapshot& snap, ID2D1SolidColorBrush* outlineBrush) {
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
				size_t absEnd = (std::min)(compEnd, windowEnd);''', 'ime underline snapshot')

sub('''			void DrawCaret(ID2D1DeviceContext* context, IDWriteTextLayout* layout, D2D1_POINT_2F origin, const D2D1_COLOR_F& caretColor, float opacity) {
				FLOAT x = origin.x;
				FLOAT y = origin.y;
				DWRITE_HIT_TEST_METRICS metrics{};
				if (!layout || FAILED(layout->HitTestTextPosition(static_cast<UINT32>(LayoutCaret()), FALSE, &x, &y, &metrics))) {''',
'''			void DrawCaret(ID2D1DeviceContext* context, IDWriteTextLayout* layout, D2D1_POINT_2F origin, const D2D1_COLOR_F& caretColor, float opacity, size_t layoutCaret) {
				FLOAT x = origin.x;
				FLOAT y = origin.y;
				DWRITE_HIT_TEST_METRICS metrics{};
				if (!layout || FAILED(layout->HitTestTextPosition(static_cast<UINT32>(layoutCaret), FALSE, &x, &y, &metrics))) {''',
 'draw caret param')

save(p, txt, bom, crlf)
print('STEP 3 DONE')