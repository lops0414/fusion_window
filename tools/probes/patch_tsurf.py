import sys

p = 'include/ui/components/text_input.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')


def rep(a, b, n=1):
    global t
    assert t.count(a) == n, ('ANCHOR', a[:80], t.count(a))
    t = t.replace(a, b)


# 1) include
rep('#include "ui/components/progress_bar.hpp"',
    '#include "ui/components/progress_bar.hpp"\n#include "ui/core/surface_style.hpp"')

# 2) public accessors
rep("""		class TextInput final : public UIComponent {
		public:
			class ReadLock {""",
    """		class TextInput final : public UIComponent {
		public:
			// 表面样式：四边边框宽度/颜色、四角圆角、四边内边距全部可定制。
			// 绘制与内容视区都由它推导，控件里不再有硬编码的 RoundedRect/内边距。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }

			class ReadLock {""")

# 3) member + ContentFrame helper（放在 kScrollGutter 之前，同一段成员区）
rep("""			static constexpr float kScrollGutter = 18.0f;""",
    """			// 表面样式。行内边距统一成 6/12：以前多行是四边 12，单行是左右 12、上下 6，
			// 于是同一排里多行框的上下留白比单行多一倍——这就是"留白"的来源之一。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 12.0f,
				EdgeInsets{ 6.0f, 12.0f, 6.0f, 12.0f });

			// 边框颜色跟随 outlineColor_（逐边定制过就不再跟随），绘制与视区共用。
			[[nodiscard]] SurfaceStyle ContentFrame() const {
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				return frame;
			}

			static constexpr float kScrollGutter = 18.0f;""")

# 4) 单行内容矩形走 SurfaceViewport
rep("""			D2D1_RECT_F SingleLineContentRect(const D2D1_RECT_F& box, bool reserveGutter) const {
				D2D1_RECT_F content = D2D1::RectF(
					box.left + 12.0f, box.top + 6.0f, box.right - 12.0f, box.bottom - 6.0f);""",
    """			D2D1_RECT_F SingleLineContentRect(const D2D1_RECT_F& box, bool reserveGutter) const {
				D2D1_RECT_F content = SurfaceViewport(box, ContentFrame());""")

# 5) 多行内容矩形：两处 InflateRect(box, 12)
rep("""					? InflateRect(state.box, 12.0f)""",
    """					? SurfaceViewport(state.box, ContentFrame())""")
rep("""						state.content = InflateRect(state.box, 12.0f);""",
    """						state.content = SurfaceViewport(state.box, ContentFrame());""")

# 6) 多行：不滚动时内容贴底（底部留白归零，多余空间全在上方；槽位高度不变）
rep("""						lastVerticalScrollTrack_ = state.verticalScroll.TrackBounds();
					}
				}""",
    """						lastVerticalScrollTrack_ = state.verticalScroll.TrackBounds();
					}

					// 内容贴底：不滚动时把内容视区压到文本实际高度，于是"内容底边到边框"
					// 恰好是一份 padding.bottom，不会在文字下方堆出空白带。
					// 槽位（TextBounds）不变，所以同一排控件不会因此重新布局。
					if (!hasVerticalScroll_ && state.metrics.height > 0.0f) {
						state.content.top = (std::max)(state.content.top,
							state.content.bottom - state.metrics.height);
					}
				}""")

# 7) chrome：表面 + 边框全部走 SurfaceStyle
rep("""				D2D1_RECT_F box = TextBounds();
				if (focused_) {
					context->FillRoundedRectangle(
						D2D1::RoundedRect(
							D2D1::RectF(box.left - 1.0f, box.top - 1.0f,
								box.right + 1.0f, box.bottom + 1.0f),
							12.0f, 12.0f),
						PrepareSharedBrush(context, SharedBrushSlot::Primary, selectionColor_, 0.12f));
				}
				context->FillRoundedRectangle(
					D2D1::RoundedRect(box, 12.0f, 12.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->DrawRoundedRectangle(
					D2D1::RoundedRect(box, 12.0f, 12.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_,
						0.58f + FocusProgress() * 0.42f),
					focused_ ? 1.8f : 1.0f);""",
    """				const SurfaceStyle frame = ContentFrame();
				D2D1_RECT_F box = TextBounds();
				if (focused_) {
					FillSurface(context,
						D2D1::RectF(box.left - 1.0f, box.top - 1.0f, box.right + 1.0f, box.bottom + 1.0f),
						frame,
						PrepareSharedBrush(context, SharedBrushSlot::Primary, selectionColor_, 0.12f));
				}
				FillSurface(context, box, frame,
					PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				DrawSurfaceBorder(context, box,
					frame.Scaled(focused_ ? 1.8f : 1.0f, 0.58f + FocusProgress() * 0.42f),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));""")

out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('text_input patched ok')