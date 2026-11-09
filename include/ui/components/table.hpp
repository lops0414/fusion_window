#pragma once

// Table：只读表格，列头 + 行，交替底色（Radix Table 的视觉）。

#include "ui/components/toggle_button.hpp"
#include "ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class Table final : public UIComponent {
		public:
			Table(std::vector<std::wstring> headers,
				std::vector<std::vector<std::wstring>> rows,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& outlineColor,
				const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& mutedTextColor)
				: headers_(std::move(headers)),
				  rows_(std::move(rows)),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  surfaceColor_(MakeColorProperty(surfaceColor, [this]() { MarkContentChanged(); })),
				  outlineColor_(MakeColorProperty(outlineColor, [this]() { MarkContentChanged(); })),
				  textStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), textColor), [this]() { MarkContentChanged(); })),
				  mutedStyle_(MakeTextStyleProperty(CaptureTextStyle(format_.Get(), mutedTextColor), [this]() { MarkContentChanged(); })) {
				// 表面：旧硬编码是 RoundedRect(bounds_, 6, 6) 填充 + 1px outline 描边。
				// 表格没有表面级内边距（单元格留白是逐列文本沟槽，见 Render）。
				surface_ = SurfaceStyle::Uniform(1.0f, outlineColor, 6.0f, EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
			}

			// 行悬停要做逐帧补间，所以必须常驻动态层。
			// 留在静态段里的话，补间期间 WantsFrameTick() 为真会让
			// SegmentNeedsRebuild() 每帧成立——等于每帧重录整段静态命令列表
			// （就是 docs/PERF_PITFALLS.md 里进度条闪烁那一类坑）。
			// 动态层的代价只是每帧重放一条单控件命令列表，可以忽略。
			bool IsDynamic() const override { return true; }

			// 每行一个 0..1 的悬停权重。槽只在"行号变化"那一次被 Animate：
			// 补间期间不再标脏，靠 IsAnimating() 要帧，Render 直接读插值。
			void OnAttachAnimations() override {
				for (size_t index = 0; index < rows_.size(); ++index) {
					RegisterAnimationSlot(RowHoverKey(index), 0.0f);
				}
			}

			// 探针/诊断按名字取槽值（与 ChipStrip::SelectionKey 同一套约定）。
			static std::wstring RowHoverKey(size_t index) {
				return L"tableRowHover" + std::to_wstring(index);
			}

			void Render(ID2D1DeviceContext* context) override {
				if (headers_.empty()) {
					return;
				}
				const float width = (bounds_.right - bounds_.left) / static_cast<float>(headers_.size());
				// 表面：填充走 SurfaceStyle（旧硬编码 r=6）；边框在末尾统一描。
				SurfaceStyle frame = surface_;
				SyncSurfaceColor(frame, outlineColor_);
				FillSurface(context, bounds_, frame, PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));
				context->FillRectangle(D2D1::RectF(bounds_.left, bounds_.top, bounds_.right, bounds_.top + kRowHeight),
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.28f));
				for (size_t column = 0; column < headers_.size(); ++column) {
					// 单元格左右留白（10 / 6）是逐列文本沟槽，不是表面内边距，保持硬编码。
					const D2D1_RECT_F cell = D2D1::RectF(bounds_.left + width * static_cast<float>(column) + 10.0f, bounds_.top,
						bounds_.left + width * static_cast<float>(column + 1) - 6.0f, bounds_.top + kRowHeight);
					TextStyle style = mutedStyle_.Get();
					style.verticalAlign = VerticalAlign::Center;
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, style.color),
						headers_[column], cell, &style);
				}
				for (size_t row = 0; row < rows_.size(); ++row) {
					const float top = bounds_.top + kRowHeight * static_cast<float>(row + 1);
					if (top + kRowHeight > bounds_.bottom) {
						break;
					}
					// 行底色 alpha：奇偶交错底 0.10 / 0，悬停时补间到 0.18。
					// 偶数行从 0 直接补到 0.18，奇数行从 0.10 补到 0.18——
					// 两条都从"当前底色"出发，悬停进入/退出都不会有跳变。
					const float hover = (std::clamp)(AnimationSlotValue(RowHoverKey(row), 0.0f), 0.0f, 1.0f);
					const float baseAlpha = row % 2 == 1 ? 0.10f : 0.0f;
					const float rowAlpha = baseAlpha + (0.18f - baseAlpha) * hover;
					if (rowAlpha > 0.002f) {
						context->FillRectangle(D2D1::RectF(bounds_.left, top, bounds_.right, top + kRowHeight),
							PrepareSharedBrush(context, SharedBrushSlot::Primary, outlineColor_, rowAlpha));
					}
					for (size_t column = 0; column < rows_[row].size() && column < headers_.size(); ++column) {
						const D2D1_RECT_F cell = D2D1::RectF(bounds_.left + width * static_cast<float>(column) + 10.0f, top,
							bounds_.left + width * static_cast<float>(column + 1) - 6.0f, top + kRowHeight);
						TextStyle style = textStyle_.Get();
						style.verticalAlign = VerticalAlign::Center;
						DrawStyledText(context, dwriteFactory_.Get(), format_.Get(), PrepareSharedBrush(context, SharedBrushSlot::Tertiary, style.color),
							rows_[row][column], cell, &style);
					}
					context->DrawLine(D2D1::Point2F(bounds_.left, top + kRowHeight - 0.5f), D2D1::Point2F(bounds_.right, top + kRowHeight - 0.5f),
						PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.5f), 1.0f);
				}
				// 边框最后画：四边一致走一条圆角描边，与旧 DrawRoundedRectangle 外观一致。
				DrawSurfaceBorder(context, bounds_, frame,
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 1.0f));
			}

			// 鼠标离开表格（或离开窗口）时清掉行悬停。
			// 不调基类：Table 的悬停观感全部由按行补间表达，基类 hoverAnimation_
			// 在这里没有视觉消费者，调了只会白跑一条 0.16s 的动画。
			void OnHover(bool hovered) override {
				if (!hovered) {
					UpdateHoverRow(-1);
				}
			}

			// 行级悬停只能从指针位置来：OnPointerMove 只发给按下捕获的控件，
			// 宿主对鼠标移动的目标调用的是 CursorAt(point)（见 host.hpp 的 WM_MOUSEMOVE）。
			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				const_cast<Table*>(this)->UpdateHoverRow(RowAt(point));
				return CursorKind::Arrow;
			}

		private:
			static constexpr float kRowHeight = 30.0f;

			// 指针落在哪一行；表头、表格外、以及被底部裁掉的行都返回 -1。
			// 裁剪条件必须和 Render 的循环一致，否则会画不到却能点到。
			int RowAt(D2D1_POINT_2F point) const {
				if (!ContainsPoint(point)) {
					return -1;
				}
				const D2D1_POINT_2F local = LocalPoint(point);
				if (local.y < bounds_.top + kRowHeight) {
					return -1;
				}
				const int row = static_cast<int>((local.y - bounds_.top - kRowHeight) / kRowHeight);
				if (row < 0 || static_cast<size_t>(row) >= rows_.size()) {
					return -1;
				}
				if (bounds_.top + kRowHeight * static_cast<float>(row + 2) > bounds_.bottom + 0.01f) {
					return -1;
				}
				return row;
			}

			// 只有行号真的变了才启动补间并标脏；补间过程中不会再进这里。
			void UpdateHoverRow(int row) {
				if (row == hoverRow_) {
					return;
				}
				const int previous = hoverRow_;
				hoverRow_ = row;
				if (previous >= 0) {
					AnimateSlot(RowHoverKey(static_cast<size_t>(previous)), 0.0f, 0.16, 0.3, 0.3);
				}
				if (row >= 0) {
					AnimateSlot(RowHoverKey(static_cast<size_t>(row)), 1.0f, 0.16, 0.3, 0.3);
				}
			}

			std::vector<std::wstring> headers_;
			std::vector<std::vector<std::wstring>> rows_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ColorProperty surfaceColor_;
			ColorProperty outlineColor_;
			TextStyleProperty textStyle_;
			TextStyleProperty mutedStyle_;
			int hoverRow_ = -1;
			// 外表样式（旧硬编码：r=6、1px 边框、无表面内边距）。公开入口见 SetSurfaceStyle。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 6.0f,
				EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });

		public:
			// 逐边/逐角定制入口：外表边框不再硬编码。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
			// 内容视区 = 外框 - 四边边框 - 内边距（表格默认无表面内边距）。
			// 单元格栅格仍按 bounds_ + 每列固定留白算，不改行命中契约。
			[[nodiscard]] D2D1_RECT_F ContentViewport() const { return SurfaceViewport(bounds_, surface_); }
		};

	} // namespace detail
} // namespace fusion::ui
