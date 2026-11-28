#ifndef FUSION_UI_COMPONENTS_DATA_TABS_HPP
#define FUSION_UI_COMPONENTS_DATA_TABS_HPP

// Tabs：横向标签页，选中项 accent 文字 + 下划线（Radix Tabs）。

#include "fusion/ui/components/primitives/separator.hpp"
#include "fusion/ui/core/surface_style.hpp"

namespace fusion::ui {
	namespace detail {

		class Tabs final : public UIComponent {
		public:
			// ---- 三件套（R62 / 阶段 4）----
			struct Options {
				// 顺序 = 调用点惯用顺序（.items → .selected）。
				std::vector<std::wstring> items;   // 构造期常量（外壳只读）
				Property<int> selected{ 0 };
				Property<D2D1_COLOR_F> accentColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				Property<D2D1_COLOR_F> outlineColor{ D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) };
				D2D1_COLOR_F textColor{};
				D2D1_COLOR_F mutedTextColor{};
				Size width{};
				Size height{};
			};

			struct Slots {};
			struct Events { ::ui::Signal<int> input; };

			static constexpr bool kAcceptsChildren = true;

			template <class Context>
			Tabs(Options& options, Slots&, Events& events, const Context& context)
				: options_(options),
				  events_(events),
				  items_(options.items),
				  dwriteFactory_(context.dwriteFactory),
				  accentColor_(options.accentColor),
				  outlineColor_(options.outlineColor),
				  selected_(options.selected),
				  selected(options.selected) {
				onChanged_ = [this](int v) {
					options_.selected.StoreSilently(v);
					events_.input.Emit(v);
				};
				WireProperties();
				SyncSurface();
			}

			// 迁移期兼容构造（仍有直接 new 的路径；阶段 4 全改走 Options 后删）。
			Tabs(std::vector<std::wstring> items, ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& mutedTextColor, int initialIndex,
				std::function<void(int)> onChanged)
				: storage_(std::in_place),
				  options_(storage_->options),
				  events_(storage_->events),
				  items_(std::move(items)),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  accentColor_(options_.accentColor),
				  outlineColor_(options_.outlineColor),
				  selected_(options_.selected),
				  onChanged_(std::move(onChanged)),
				  selected(options_.selected) {
				options_.items = items_;
				options_.selected.StoreSilently(initialIndex);
				StoreIfUnset(options_.accentColor, accentColor);
				StoreIfUnset(options_.outlineColor, outlineColor);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor);
				});
				mutedStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), mutedTextColor);
				});
				WireProperties();
				SyncSurface();
			}

		public:
			void InitializeLook(ComPtr<IDWriteTextFormat> format, const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& outlineColor, const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& mutedTextColor) {
				format_ = std::move(format);
				StoreIfUnset(options_.accentColor, accentColor);
				StoreIfUnset(options_.outlineColor, outlineColor);
				textStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), textColor);
				});
				mutedStyle_.MutateSilently([&](TextStyle& style) {
					style = CaptureTextStyle(format_.Get(), mutedTextColor);
				});
				SyncSurface();
			}

		private:
			void SyncSurface() {
				surface_ = SurfaceStyle::Uniform(1.0f, options_.outlineColor.Get(), 0.0f,
					EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
				for (auto& edge : surface_.edges) {
					edge.visible = false;
				}
				surface_.edges[kBorderBottom].visible = true;
			}

			void WireProperties() {
				selected_.AddOnDirty([this]() { MarkDirty(); });
				accentColor_.AddOnDirty([this]() { MarkContentChanged(); });
				outlineColor_.AddOnDirty([this]() { SyncSurface(); MarkContentChanged(); });
			}

			static void StoreIfUnset(Property<D2D1_COLOR_F>& property, const D2D1_COLOR_F& value) {
				if (property.Get().a <= 0.0f) {
					property.StoreSilently(value);
				}
			}

			struct OwnedStorage {
				Options options;
				Slots slots;
				Events events;
			};
			std::optional<OwnedStorage> storage_;   // 仅"旧构造"路径使用
			Options& options_;
			Events& events_;
			std::vector<std::wstring> items_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			Property<D2D1_COLOR_F>& accentColor_;   // = options_.accentColor
			Property<D2D1_COLOR_F>& outlineColor_;  // = options_.outlineColor
			Property<int>& selected_;               // = options_.selected

		public:

			bool IsDynamic() const override { return true; }
			bool IsFocusable() const override { return true; }

			// 选中下划线用浮点槽做平移补间：槽值就是"当前停在哪个 tab 的索引"，
			// 小数部分就是滑动中的插值。不加缓存脏标记，只靠 IsAnimating 要帧，
			// 控件本来就常驻动态层，不会触发静态段重录。
			void OnAttachAnimations() override {
				RegisterAnimationSlot(L"tabIndicator", static_cast<float>(selected_.Get()));
			}

			void Render(ID2D1DeviceContext* context) override {
				const size_t count = items_.size();
				if (count == 0) {
					return;
				}
				const float width = (bounds_.right - bounds_.left) / static_cast<float>(count);
				const float indicator = (std::clamp)(AnimationSlotValue(L"tabIndicator", static_cast<float>(selected_.Get())), 0.0f, static_cast<float>(count - 1));
				// 基线走 SurfaceStyle（仅下边框可见，见构造函数）。悬停 pill 与选中下划线
				// 是内容装饰，按约定保持硬编码。
				DrawSurfaceBorder(context, bounds_, surface_,
					PrepareSharedBrush(context, SharedBrushSlot::Primary, outlineColor_, 1.0f));
				const D2D1_COLOR_F accent = accentColor_.Get();
				const D2D1_COLOR_F muted = mutedStyle_->color;
				for (size_t index = 0; index < count; ++index) {
					const D2D1_RECT_F item = D2D1::RectF(bounds_.left + width * static_cast<float>(index), bounds_.top,
						bounds_.left + width * static_cast<float>(index + 1), bounds_.bottom);
					if (static_cast<int>(index) == hover_) {
						context->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(item.left + 4.0f, item.top + 6.0f, item.right - 4.0f, item.bottom - 6.0f), 6.0f, 6.0f),
							PrepareSharedBrush(context, SharedBrushSlot::Secondary, outlineColor_, 0.25f));
					}
					// 文字颜色跟着下划线位置交叉淡入淡出：
					// 选中的权重 = 1 - 到指示器的距离，滑动途中两个 tab 各占一半。
					const float weight = (std::clamp)(1.0f - std::fabs(static_cast<float>(index) - indicator), 0.0f, 1.0f);
					TextStyle style = mutedStyle_.Get();
					style.color = MakeColor(muted.r + (accent.r - muted.r) * weight, muted.g + (accent.g - muted.g) * weight,
						muted.b + (accent.b - muted.b) * weight, muted.a + (accent.a - muted.a) * weight);
					style.horizontalAlign = HorizontalAlign::Center;
					style.verticalAlign = VerticalAlign::Center;
					DrawStyledText(context, dwriteFactory_.Get(), format_.Get(),
						PrepareSharedBrush(context, SharedBrushSlot::Tertiary, style.color), items_[index], item, &style);
				}
				const float underlineLeft = bounds_.left + width * indicator + 12.0f;
				const float underlineRight = bounds_.left + width * (indicator + 1.0f) - 12.0f;
				if (underlineRight > underlineLeft) {
					context->FillRectangle(D2D1::RectF(underlineLeft, bounds_.bottom - 2.0f, underlineRight, bounds_.bottom),
						PrepareSharedBrush(context, SharedBrushSlot::Secondary, accent));
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				const int next = IndexAt(point);
				if (next != hover_) {
					hover_ = next;
					MarkDirty();
				}
				UIComponent::OnPointerMove(point);
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				const int index = IndexAt(point);
				if (pressed_ && index >= 0) {
					selected_ = index;
					// 下划线/文字颜色滑到新位置；0.16/0.3/0.3 与全库一致。
					AnimateSlot(L"tabIndicator", static_cast<float>(index), 0.16, 0.3, 0.3);
					if (onChanged_) {
						onChanged_(index);
					}
				}
				UIComponent::OnPointerUp(point);
			}

			CursorKind CursorAt(D2D1_POINT_2F) const override { return CursorKind::Hand; }

			Property<int>& selected;

		private:
			int IndexAt(D2D1_POINT_2F point) const {
				if (items_.empty() || !ContainsPoint(point)) {
					return -1;
				}
				const D2D1_POINT_2F local = LocalPoint(point);
				const float width = (bounds_.right - bounds_.left) / static_cast<float>(items_.size());
				const int index = static_cast<int>((local.x - bounds_.left) / width);
				return index >= 0 && index < static_cast<int>(items_.size()) ? index : -1;
			}


			std::function<void(int)> onChanged_;
			TextStyleProperty textStyle_;
			TextStyleProperty mutedStyle_;
			int hover_ = -1;
			// 表面样式：目前只描述底部基线（其余三边不可见）。
			SurfaceStyle surface_ = SurfaceStyle::Uniform(1.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f), 0.0f,
				EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });

		public:
			// 逐边/逐角定制入口：底部基线不再硬编码。
			void SetSurfaceStyle(const SurfaceStyle& style) { surface_ = style; MarkContentChanged(); }
			[[nodiscard]] const SurfaceStyle& GetSurfaceStyle() const { return surface_; }
			// 内容视区 = 外框 - 绘制的边框 - 内边距（默认只有底边 1px）。
			// tab 均分与命中测试仍按 bounds_ 算，不改既有布局契约。
			[[nodiscard]] D2D1_RECT_F ContentViewport() const { return SurfaceViewport(bounds_, surface_); }
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_DATA_TABS_HPP
