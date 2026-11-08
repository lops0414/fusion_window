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

# ---------------------------------------------------------------
# 1) 选区填充色：accent 与白色混合 55%（再由 FocusProgress 调不透明度）
# ---------------------------------------------------------------
sub('''			// 选区填充色：accent 压到 22% 不透明度（见 Render 里的注释）。
			[[nodiscard]] D2D1_COLOR_F SelectionFillColor() const {
				D2D1_COLOR_F c = selectionColor_;
				c.a = 0.22f;
				return c;
			}''',
'''			// 选区填充色：accent 往白色混 55%，再由 FocusProgress 调不透明度（0.18~0.36）。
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
			}''', 'selection mix')

# 画完选区把共享画刷的不透明度还原，避免影响同一帧后续绘制
sub('''					context->FillRectangle(D2D1::RectF(origin.x + metric.left, rTop, origin.x + metric.left + metric.width, rBottom), selectionBrush);
				}
			}''',
'''					context->FillRectangle(D2D1::RectF(origin.x + metric.left, rTop, origin.x + metric.left + metric.width, rBottom), selectionBrush);
				}
				// 共享画刷是按槽位复用的：不还原不透明度会污染同一帧后面的绘制。
				selectionBrush->SetOpacity(1.0f);
			}''', 'restore brush opacity')

# ---------------------------------------------------------------
# 2) RenderSnapshot + SnapshotForDraw（放在 Render 之前）
# ---------------------------------------------------------------
sub('''			void Render(ID2D1DeviceContext* context) override {''',
'''			// 绘制阶段需要的共享状态（text_/caret_/composition 等）在锁内一次性拷出来。
			// 拿到它之后绘制就在锁外进行：IME 的 SetText 只需要等这一小段快照，
			// 不用等一整帧的命令列表录制与 D2D 调用。
			struct RenderSnapshot {
				bool imeActive = false;
				bool hasSelection = false;
				size_t selectionStart = 0;
				size_t selectionLength = 0;
				size_t displayTextSize = 0;
				size_t layoutOffset = 0;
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
				s.layoutCaret = LayoutCaret();
				s.composing = compositionUndo_.tsfComposing;
				s.compositionStart = compositionUndo_.start;
				s.compositionEnd = compositionUndo_.end;
				return s;
			}

			void Render(ID2D1DeviceContext* context) override {''', 'snapshot struct')

save(p, txt, bom, crlf)
print('STEP 2 DONE')