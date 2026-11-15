#ifndef FUSION_UI_COMPONENTS_TEXT_TEXT_BLOCK_HPP
#define FUSION_UI_COMPONENTS_TEXT_TEXT_BLOCK_HPP

// TextBlock：分段文本、对齐、换行。

#include "fusion/ui/components/data/text_layout_cache.hpp"
#include "fusion/ui/detail/font_registry.hpp"

namespace fusion::ui {
	namespace detail {

		class TextBlock final : public UIComponent {
		public:
			TextBlock(std::wstring text, ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& color, bool dynamicText = false, FontRegistry* fonts = nullptr)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				dwriteFactory_(std::move(dwriteFactory)),
				format_(std::move(format)),
				fonts_(fonts),
				textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), color), [this]() { MarkContentChanged(); })),
				styledRanges_(MakeStyledRangesProperty({}, [this]() { MarkContentChanged(); })),
				font_(MakeFontProperty(CaptureFontSpec(format_.Get()), [this]() { ApplyResolvedFont(font_.Get()); })),
				dynamicText_(dynamicText),
				text(text_),
				textStyle(textStyle_),
				styledRanges(styledRanges_),
				font(font_) {
			}

			bool IsDynamic() const override {
				return dynamicText_;
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!visible_ || !format_) {
					return;
				}
				auto* layout = layoutCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), text_.Get(), bounds_.right - bounds_.left, bounds_.bottom - bounds_.top, &textStyle_.Get(), styledRanges_.Get());
				auto* brush = PrepareSharedBrush(context, SharedBrushSlot::Primary, textStyle_->color);
				if (layout) {
					// 8c：run 级颜色。D2D 的默认文字渲染器在 range 上带
					// ID2D1Brush 类型的 drawing effect 时用该 brush 上色；画完立刻
					// 清掉，避免缓存 layout 里留下已释放的 brush 指针。
					const auto& ranges = styledRanges_.Get();
					std::vector<ComPtr<ID2D1SolidColorBrush>> runBrushes;
					runBrushes.resize(ranges.size());
					for (std::size_t index = 0; index < ranges.size(); ++index) {
						const auto& range = ranges[index];
						if (range.length == 0 || range.start >= text_.Get().size()) {
							continue;
						}
						ComPtr<ID2D1SolidColorBrush> runBrush;
						// R19：run 级颜色同样按当前主题角色解析（构造期 token 颜色 → 当前 tokens）。
						D2D1_COLOR_F runColor = ::ui::detail::ResolveThemeColor(range.style.color);
						if (SUCCEEDED(context->CreateSolidColorBrush(runColor, &runBrush)) && runBrush) {
							const UINT32 start = static_cast<UINT32>(range.start);
							const UINT32 length = static_cast<UINT32>((std::min)(range.length, text_.Get().size() - range.start));
							if (SUCCEEDED(layout->SetDrawingEffect(runBrush.Get(), DWRITE_TEXT_RANGE{ start, length }))) {
								runBrushes[index] = runBrush;
							}
						}
					}
					context->DrawTextLayout(D2D1::Point2F(bounds_.left, bounds_.top), layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
					for (std::size_t index = 0; index < ranges.size(); ++index) {
						if (runBrushes[index]) {
							const UINT32 start = static_cast<UINT32>(ranges[index].start);
							const UINT32 length = static_cast<UINT32>((std::min)(ranges[index].length, text_.Get().size() - ranges[index].start));
							layout->SetDrawingEffect(nullptr, DWRITE_TEXT_RANGE{ start, length });
						}
					}
				}
			}

			// ---- 8b：内容驱动高度（SizeHint）----
			// 按当前宽度排版后取 DWRITE_TEXT_METRICS.height（显式 \n 与换行都会体现在
			// 行数里）。宽度未知时按 4096 排版——NO_WRAP 下高度与宽度无关。
			// 换行方式从 format 读取（WRAP 时窄宽度会让长文本换行、高度增长）。
			[[nodiscard]] float MeasureContentHeight(float width) const {
				return ContentSize(width).height;
			}

			// 8b：内容实际尺寸（宽/高），口径与 Render 的排版一致。
			[[nodiscard]] D2D1_SIZE_F ContentSize(float width) const override {
				if (!format_) {
					return D2D1::SizeF(0.0f, 0.0f);
				}
				const std::wstring& content = text_.Get();
				if (content.empty()) {
					return D2D1::SizeF(0.0f, 0.0f);
				}
				DWRITE_WORD_WRAPPING wrapping = format_->GetWordWrapping();
				const float layoutWidth = width > 0.0f ? width : 4096.0f;
				auto* layout = measureCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), content,
					layoutWidth, 4096.0f, &textStyle_.Get(), styledRanges_.Get(), wrapping);
				if (!layout) {
					return D2D1::SizeF(0.0f, 0.0f);
				}
				DWRITE_TEXT_METRICS metrics{};
				layout->GetMetrics(&metrics);
				return D2D1::SizeF(metrics.width, metrics.height);
			}

			// ---- 8c：富文本 run 命中 ----
			// 只做 HitTestPoint + 区间查表，不复制正文（R23）。
			[[nodiscard]] ::ui::TextHitResult HitTestText(D2D1_POINT_2F point) const {
				::ui::TextHitResult result;
				auto* layout = HitLayout();
				if (!layout) {
					return result;
				}
				BOOL trailing = FALSE;
				BOOL inside = FALSE;
				DWRITE_HIT_TEST_METRICS metrics{};
				if (FAILED(layout->HitTestPoint(point.x - bounds_.left, point.y - bounds_.top, &trailing, &inside, &metrics))) {
					return result;
				}
				if (!inside) {
					return result;
				}
				const std::size_t offset = metrics.textPosition + (trailing ? metrics.length : 0);
				result.charOffset = (std::min)(offset, text_.Get().size());
				const auto& ranges = styledRanges_.Get();
				for (std::size_t index = 0; index < ranges.size(); ++index) {
					const auto& range = ranges[index];
					if (offset >= range.start && offset < range.start + range.length) {
						result.runIndex = static_cast<int>(index);
						break;
					}
				}
				return result;
			}

			// 一个字符区间在**客户端坐标**里的外接矩形（多行时取并集）。
			[[nodiscard]] D2D1_RECT_F RunRect(std::size_t start, std::size_t length) const {
				auto* layout = HitLayout();
				if (!layout || length == 0) {
					return D2D1::RectF();
				}
				const std::size_t textSize = text_.Get().size();
				if (start >= textSize) {
					return D2D1::RectF();
				}
				length = (std::min)(length, textSize - start);
				UINT32 count = 0;
				const HRESULT countHr = layout->HitTestTextRange(static_cast<UINT32>(start), static_cast<UINT32>(length), 0.0f, 0.0f, nullptr, 0, &count);
				// 查询数量时 DWrite 返回 E_NOT_SUFFICIENT_BUFFER 是**正常**的
				// （缓冲为 0）；只把它当错误会得到空矩形（链接命中标记就画不出来）。
				if ((FAILED(countHr) && countHr != E_NOT_SUFFICIENT_BUFFER) || count == 0) {
					return D2D1::RectF();
				}
				std::vector<DWRITE_HIT_TEST_METRICS> metrics(count);
				UINT32 actual = 0;
				if (FAILED(layout->HitTestTextRange(static_cast<UINT32>(start), static_cast<UINT32>(length), 0.0f, 0.0f, metrics.data(), count, &actual)) || actual == 0) {
					return D2D1::RectF();
				}
				D2D1_RECT_F result = D2D1::RectF(
					bounds_.left + metrics[0].left,
					bounds_.top + metrics[0].top,
					bounds_.left + metrics[0].left + metrics[0].width,
					bounds_.top + metrics[0].top + metrics[0].height);
				for (UINT32 index = 1; index < actual; ++index) {
					result.left = (std::min)(result.left, bounds_.left + metrics[index].left);
					result.top = (std::min)(result.top, bounds_.top + metrics[index].top);
					result.right = (std::max)(result.right, bounds_.left + metrics[index].left + metrics[index].width);
					result.bottom = (std::max)(result.bottom, bounds_.top + metrics[index].top + metrics[index].height);
				}
				return result;
			}

			void SetLinkClickedSink(std::function<void(const std::wstring& link, std::size_t charOffset)> sink) {
				linkClicked_ = std::move(sink);
			}

			[[nodiscard]] CursorKind CursorAt(D2D1_POINT_2F point) const override {
				const auto hit = HitTestText(point);
				const auto& ranges = styledRanges_.Get();
				if (hit.runIndex >= 0 && static_cast<std::size_t>(hit.runIndex) < ranges.size()
					&& !ranges[static_cast<std::size_t>(hit.runIndex)].link.empty()) {
					return CursorKind::Hand;
				}
				return CursorKind::Arrow;
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				UIComponent::OnPointerDown(point);
				linkPressPoint_ = point;
				linkPressed_ = HasLinkAt(point);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				UIComponent::OnPointerUp(point);
				const bool wasPressed = linkPressed_;
				linkPressed_ = false;
				if (!wasPressed) {
					return;
				}
				// 允许 3 DIP 的手抖；超过就不算点击。
				const float dx = point.x - linkPressPoint_.x;
				const float dy = point.y - linkPressPoint_.y;
				if (std::sqrt(dx * dx + dy * dy) > 3.0f) {
					return;
				}
				const auto hit = HitTestText(point);
				const auto& ranges = styledRanges_.Get();
				if (hit.runIndex >= 0 && static_cast<std::size_t>(hit.runIndex) < ranges.size()) {
					const auto& range = ranges[static_cast<std::size_t>(hit.runIndex)];
					if (!range.link.empty() && linkClicked_) {
						linkClicked_(range.link, hit.charOffset);
					}
				}
			}

			// R16.4：run 级字体。每个 run 自带 FontSpec/颜色/链接；整段文本按 run 拼接，
		// 布局时用 SetFontFamilyName/SetFontSize/SetFontWeight 按区间设置（见
		// text_layout_cache.hpp 的 ApplyTextStyleToLayout）。
		void SetRuns(std::vector<TextRun> runs) {
			std::wstring joined;
			std::vector<StyledTextRange> ranges;
			ranges.reserve(runs.size());
			for (const auto& run : runs) {
				if (run.text.empty()) {
					continue;
				}
				TextStyle style;
				style.font = run.font;
				// 每个 run 也按完整 spec 解析一次（缓存命中）；layout 只认真实存在的 family。
				if (fonts_) {
					if (FontHandle handle = fonts_->Resolve(run.font); handle) {
						style.font.families = { FormatFamilyName(handle.Get()) };
					}
				}
				style.color = run.color;
				style.SyncFontToLegacyMirror();
				StyledTextRange range;
				range.start = joined.size();
				range.length = run.text.size();
				range.style = style;
				range.link = run.link ? (run.linkTarget.empty() ? run.text : run.linkTarget) : std::wstring{};
				joined += run.text;
				ranges.push_back(std::move(range));
			}
			runs_ = std::move(runs);
			text_ = std::move(joined);
			styledRanges_ = std::move(ranges);
		}

		[[nodiscard]] const std::vector<TextRun>& Runs() const {
			return runs_;
		}

		Property<std::wstring>& text;
		TextStyleProperty& textStyle;
		StyledRangesProperty& styledRanges;
		FontProperty& font;

		private:
			// R16：font 属性变了 → 用 Registry 重新解析 format（缓存命中不新建），
			// 再把**实际解析出的 family**写进 TextStyle。回退链由 format 上的
			// IDWriteFontFallback 负责；layout 上设置不存在的 family 会退化成方框。
			void ApplyResolvedFont(const FontSpec& spec) {
				if (fonts_ && format_) {
					FontFormatOptions options;
					options.textAlignment = format_->GetTextAlignment();
					options.paragraphAlignment = format_->GetParagraphAlignment();
					options.wrapping = format_->GetWordWrapping();
					DWRITE_LINE_SPACING_METHOD method = DWRITE_LINE_SPACING_METHOD_DEFAULT;
					FLOAT spacing = 0.0f;
					FLOAT baseline = 0.0f;
					if (SUCCEEDED(format_->GetLineSpacing(&method, &spacing, &baseline))
						&& method == DWRITE_LINE_SPACING_METHOD_UNIFORM) {
						options.lineSpacing = spacing;
					}
					if (FontHandle handle = fonts_->ResolveFormat(spec, options); handle) {
						IDWriteTextFormat* raw = handle.Get();
						raw->AddRef();
						format_.Attach(raw);   // Attach 先 Release 旧 format
					}
				}
				const std::wstring resolved = FormatFamilyName(format_.Get());
				textStyle_.Mutate([&spec, &resolved](TextStyle& style) {
					style.font = spec;
					if (!resolved.empty()) {
						style.font.families = { resolved };
					}
					style.SyncFontToLegacyMirror();
				});
			}

			[[nodiscard]] IDWriteTextLayout* HitLayout() const {
				if (!format_ || text_.Get().empty()) {
					return nullptr;
				}
				return layoutCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), text_.Get(),
					bounds_.right - bounds_.left, bounds_.bottom - bounds_.top, &textStyle_.Get(), styledRanges_.Get());
			}

			[[nodiscard]] bool HasLinkAt(D2D1_POINT_2F point) const {
				const auto hit = HitTestText(point);
				const auto& ranges = styledRanges_.Get();
				return hit.runIndex >= 0 && static_cast<std::size_t>(hit.runIndex) < ranges.size()
					&& !ranges[static_cast<std::size_t>(hit.runIndex)].link.empty();
			}

			Property<std::wstring> text_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			FontRegistry* fonts_ = nullptr;
			TextStyleProperty textStyle_;
			StyledRangesProperty styledRanges_;
			FontProperty font_;
			std::vector<TextRun> runs_;
			bool dynamicText_ = false;
			mutable TextLayoutCache layoutCache_;
			mutable TextLayoutCache measureCache_;
			std::function<void(const std::wstring& link, std::size_t charOffset)> linkClicked_;
			D2D1_POINT_2F linkPressPoint_{};
			bool linkPressed_ = false;
		};


	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_TEXT_TEXT_BLOCK_HPP
