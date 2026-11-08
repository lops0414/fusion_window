#pragma once

// TextBlock：分段文本、对齐、换行。

#include "ui/components/text_layout_cache.hpp"

namespace fusion::ui {
	namespace detail {

		class TextBlock final : public UIComponent {
		public:
			TextBlock(std::wstring text, ComPtr<IDWriteFactory> dwriteFactory, ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& color, bool dynamicText = false)
				: text_(std::move(text), [this]() { MarkContentChanged(); }),
				dwriteFactory_(std::move(dwriteFactory)),
				format_(std::move(format)),
				textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), color), [this]() { MarkContentChanged(); })),
				styledRanges_(MakeStyledRangesProperty({}, [this]() { MarkContentChanged(); })),
				dynamicText_(dynamicText),
				text(text_),
				textStyle(textStyle_),
				styledRanges(styledRanges_) {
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
					context->DrawTextLayout(D2D1::Point2F(bounds_.left, bounds_.top), layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
				}
			}

			// ---- 8b：内容驱动高度（SizeHint）----
			// 按当前宽度排版后取 DWRITE_TEXT_METRICS.height（显式 \n 与换行都会体现在
			// 行数里）。宽度未知时按 4096 排版——NO_WRAP 下高度与宽度无关。
			[[nodiscard]] float MeasureContentHeight(float width) const {
				if (!format_) {
					return 0.0f;
				}
				const std::wstring& content = text_.Get();
				if (content.empty()) {
					return 0.0f;
				}
				auto* layout = measureCache_.GetOrCreate(dwriteFactory_.Get(), format_.Get(), content,
					width > 0.0f ? width : 4096.0f, 4096.0f, &textStyle_.Get(), styledRanges_.Get(),
					DWRITE_WORD_WRAPPING_NO_WRAP);
				if (!layout) {
					return 0.0f;
				}
				DWRITE_TEXT_METRICS metrics{};
				layout->GetMetrics(&metrics);
				return metrics.height;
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

			Property<std::wstring>& text;
			TextStyleProperty& textStyle;
			StyledRangesProperty& styledRanges;

		private:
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
			TextStyleProperty textStyle_;
			StyledRangesProperty styledRanges_;
			bool dynamicText_ = false;
			mutable TextLayoutCache layoutCache_;
			mutable TextLayoutCache measureCache_;
			std::function<void(const std::wstring& link, std::size_t charOffset)> linkClicked_;
			D2D1_POINT_2F linkPressPoint_{};
			bool linkPressed_ = false;
		};


	} // namespace detail
} // namespace fusion::ui