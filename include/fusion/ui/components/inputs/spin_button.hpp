#ifndef FUSION_UI_COMPONENTS_INPUTS_SPIN_BUTTON_HPP
#define FUSION_UI_COMPONENTS_INPUTS_SPIN_BUTTON_HPP

// R17.3 SpinButton（Up-Down 微调）——detail 实现。
//
// 组成：
//   · 左侧内嵌 detail::TextInput 作为**编辑模型**（文本唯一副本仍在该输入框里，
//     R5），键入/退格/Delete/左右/撤销等编辑动作全部转交给它；
//   · 右侧两枚 20×18 DIP 的上下按钮（间距 0，整体高 36 = Input token 高度）；
//   · 长按连续步进：按下立即步进一次，之后 100ms 一步；按住满 500ms 后按 3×
//     频率（100/3 ms 一步）继续，松开/移出按钮/到边界即停；
//   · 键盘：Up/Down ±step，PageUp/PageDown ±10×step，Home=min、End=max，
//     Enter 提交编辑、Esc 回退；内嵌输入可键入，失焦/Enter 提交、非法回退旧值；
//   · 边界：到 min 时 down 禁用（灰色、不可点），到 max 时 up 禁用；wrap 循环；
//   · 精度：`round(v/step)*step` 后再按 decimals 量化（0.1 三步得到可格式化成
//     "0.3" 的值，不出现 0.30000000000000004 的字符串）。
//
// 动效（R23）：
//   · 按钮 hover 100ms、press 80ms（motionPress 70ms ±20% 内）；
//   · 数值变化文本 120ms（motionFast）透明度过渡：0.6→1.0；
//   · 全部走 AnimateSlot / UIAnimation 后端，禁止每帧手写插值。
//
// 颜色：构造时只拿 tokens 的语义色，绘制期一律经 PrepareSharedBrush /
// DrawSurfaceBorder（内部 ResolveThemeColor）解析，因此运行期切主题不需要重建。

#include "fusion/ui/components/inputs/text_input.hpp"
#include "fusion/ui/core/surface_style.hpp"
#include "fusion/ui/core/align.hpp"   // R62：一等尺寸（Size，与 Align 同宿主）

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace fusion::ui {
	namespace detail {

		// R17.3 公开选项（facade 里 alias 成 ui::SpinButtonOptions）。
		struct SpinButtonOptions {
			double min = -1.0e9;
			double max = 1.0e9;
			double step = 1.0;
			double value = 0.0;
			int decimals = 0;
			bool wrap = false;
			// R62 一等尺寸（docs/FACADE_SIZE.md）
			Size width{};
			Size height{};

			friend bool operator==(const SpinButtonOptions&, const SpinButtonOptions&) = default;
		};

		// 统一格式化：测试用 %.1f 断言与控件显示走同一个函数。
		[[nodiscard]] inline std::wstring FormatSpinValue(const SpinButtonOptions& options, double value) {
			const int decimals = (std::clamp)(options.decimals, 0, 9);
			if (value == 0.0) {
				value = 0.0;   // 归一化 -0
			}
			wchar_t buffer[96]{};
			(void)swprintf_s(buffer, L"%.*f", decimals, value);
			return std::wstring(buffer);
		}

		class SpinButton final : public UIComponent {
		public:
			using Options = SpinButtonOptions;

			SpinButton(Options options,
				std::unique_ptr<TextInput> editor,
				ComPtr<IDWriteFactory> dwriteFactory,
				ComPtr<IDWriteTextFormat> format,
				ComPtr<ID2D1Factory1> d2dFactory,
				const D2D1_COLOR_F& surfaceColor,
				const D2D1_COLOR_F& buttonColor,
				const D2D1_COLOR_F& borderColor,
				const D2D1_COLOR_F& textColor,
				const D2D1_COLOR_F& mutedColor,
				const D2D1_COLOR_F& accentColor,
				const D2D1_COLOR_F& ringColor)
				: options_(Sanitize(options)),
				  editor_(std::move(editor)),
				  dwriteFactory_(std::move(dwriteFactory)),
				  format_(std::move(format)),
				  d2dFactory_(std::move(d2dFactory)),
				  surfaceColor_(surfaceColor),
				  buttonColor_(buttonColor),
				  borderColor_(borderColor),
				  textColor_(textColor),
				  mutedColor_(mutedColor),
				  accentColor_(accentColor),
				  ringColor_(ringColor),
				  value_(options_.value, [this]() { OnExternalValueWrite(); }),
				  value(value_) {
				value_.ValueRef() = Normalize(options_.value);
				RegisterAnimationSlot(L"hoverUp", 0.0f);
				RegisterAnimationSlot(L"hoverDown", 0.0f);
				RegisterAnimationSlot(L"pressUp", 0.0f);
				RegisterAnimationSlot(L"pressDown", 0.0f);
				RegisterAnimationSlot(L"valueFlash", 0.0f);
				SyncEditor(value_.Get(), false);
				MarkContentChanged();
			}

			// ---- 对外状态（facade 转发；R4：Property 是唯一写法）----
			Property<double> value_;

			bool IsDynamic() const override { return WantsFrameTick(); }
			bool IsFocusable() const override { return true; }
			CursorKind Cursor() const override { return CursorKind::Hand; }
			CursorKind CursorAt(D2D1_POINT_2F point) const override {
				const D2D1_POINT_2F local = LocalPoint(point);
				if (PointInRect(UpButtonBounds(), local)) {
					return UpEnabled() ? CursorKind::Hand : CursorKind::Arrow;
				}
				if (PointInRect(DownButtonBounds(), local)) {
					return DownEnabled() ? CursorKind::Hand : CursorKind::Arrow;
				}
				if (PointInRect(InputBounds(), local)) {
					return CursorKind::IBeam;
				}
				return CursorKind::Arrow;
			}

			// 长按期间必须连续要帧（否则 500ms 后加速段会被 60Hz 定时器拖成一步一帧）。
			bool WantsFrameTick() const override {
				return UIComponent::WantsFrameTick() || pressedArrow_ != Arrow::None;
			}

			// ---- 动作（带括号）----
			void stepUp() { StepBy(1); }
			void stepDown() { StepBy(-1); }

			void commitEdit() { CommitEdit(); }

			void ApplyOptions(const Options& options) {
				const double previous = value_.Get();
				options_ = Sanitize(options);
				const double next = Normalize(previous);
				value_.ValueRef() = next;
				if (std::fabs(next - previous) > 1e-12) {
					CommitValueChange(next);
				}
				MarkContentChanged();
			}

			[[nodiscard]] const Options& OptionsValue() const { return options_; }
			[[nodiscard]] double Value() const { return value_.Get(); }
			[[nodiscard]] bool UpEnabled() const { return options_.wrap || value_.Get() < MaxValue() - BoundaryEpsilon(); }
			[[nodiscard]] bool DownEnabled() const { return options_.wrap || value_.Get() > MinValue() + BoundaryEpsilon(); }
			[[nodiscard]] double PrecisionStep() const { return options_.step; }

			// 数值/编辑结果的显示文本（未聚焦时是格式化值；聚焦时是编辑缓冲区原文）。
			[[nodiscard]] std::wstring DisplayText() const {
				if (focused_ && editor_) {
					auto read = editor_->LockRead();
					return std::wstring(read.Text());
				}
				return FormatSpinValue(options_, value_.Get());
			}

			[[nodiscard]] std::wstring EditorTextForTest() const {
				if (!editor_) {
					return {};
				}
				auto read = editor_->LockRead();
				return std::wstring(read.Text());
			}

			// 几何探针（测试/命中用；均为控件本地坐标）。
			[[nodiscard]] D2D1_RECT_F InputBounds() const {
				return D2D1::RectF(bounds_.left, bounds_.top, ButtonLeft(), bounds_.bottom);
			}
			[[nodiscard]] D2D1_RECT_F UpButtonBounds() const {
				return D2D1::RectF(ButtonLeft(), bounds_.top, bounds_.right, bounds_.top + kButtonHeight);
			}
			[[nodiscard]] D2D1_RECT_F DownButtonBounds() const {
				return D2D1::RectF(ButtonLeft(), bounds_.top + kButtonHeight, bounds_.right,
					(std::min)(bounds_.bottom, bounds_.top + kButtonHeight * 2.0f));
			}
			[[nodiscard]] float PressProgressForTest(bool up) const {
				return AnimationSlotValue(up ? L"pressUp" : L"pressDown", 0.0f);
			}
			[[nodiscard]] float HoverProgressForTest(bool up) const {
				return AnimationSlotValue(up ? L"hoverUp" : L"hoverDown", 0.0f);
			}
			[[nodiscard]] float ValueOpacityForTest() const {
				const float flash = (std::clamp)(AnimationSlotValue(L"valueFlash", 0.0f), 0.0f, 1.0f);
				return kValueTextMinOpacity + (1.0f - kValueTextMinOpacity) * (1.0f - flash);
			}
			[[nodiscard]] bool EditingForTest() const { return focused_; }
			void RepeatDebugForTest(int& updates, int& fires) const {
				updates = repeatUpdateCount_;
				fires = repeatFireCount_;
			}
			[[nodiscard]] ::ui::Signal<double>& ValueChangedSignal() { return onValueChanged_; }

			// ---- 输入 ----
			void OnFocus(bool focused) override {
				if (focused_ == focused) {
					return;
				}
				focused_ = focused;
				Animate(focusAnimation_, focused ? 1.0f : 0.0f, 0.09, 0.3, 0.3);
				if (focused) {
					SyncEditor(value_.Get(), true);   // 聚焦即全选：键入直接替换旧值
				}
				else {
					if (editDirty_) {
						CommitEdit();
					}
					SyncEditor(value_.Get(), false);
				}
				MarkContentChanged();
			}

			void OnHover(bool hovered) override {
				UIComponent::OnHover(hovered);
				if (!hovered) {
					SetHover(Arrow::Up, false);
					SetHover(Arrow::Down, false);
				}
			}

			void OnPointerDown(D2D1_POINT_2F point) override {
				const D2D1_POINT_2F local = LocalPoint(point);
				if (!ContainsPoint(point)) {
					return;
				}
				pressed_ = true;
				if (PointInRect(UpButtonBounds(), local)) {
					if (!UpEnabled()) {
						return;
					}
					BeginPress(Arrow::Up);
					return;
				}
				if (PointInRect(DownButtonBounds(), local)) {
					if (!DownEnabled()) {
						return;
					}
					BeginPress(Arrow::Down);
					return;
				}
				if (PointInRect(InputBounds(), local) && editor_) {
					SyncEditorBounds();
					editor_->OnPointerDown(point);
					editorPointerActive_ = true;
					MarkContentChanged();
				}
			}

			void OnPointerMove(D2D1_POINT_2F point) override {
				(void)point;
				// 长按连续步进只由"松开"结束（R17.3）：指针从按钮上滑出去不取消，
				// 这样真实窗口里光标微动不会打断长按。
			}

			void OnPointerUp(D2D1_POINT_2F point) override {
				StopPress();
				pressed_ = false;
				if (editor_ && (editorPointerActive_ || PointInRect(InputBounds(), LocalPoint(point)))) {
					editor_->OnPointerUp(point);
					editorPointerActive_ = false;
				}
				MarkContentChanged();
			}

			void OnPointerHover(D2D1_POINT_2F point) override {
				const D2D1_POINT_2F local = LocalPoint(point);
				SetHover(Arrow::Up, PointInRect(UpButtonBounds(), local));
				SetHover(Arrow::Down, PointInRect(DownButtonBounds(), local));
			}

			void OnKeyDown(WPARAM key, const KeyModifiers& modifiers) override {
				switch (key) {
				case VK_UP:
					CommitIfDirtyThenStep(1);
					return;
				case VK_DOWN:
					CommitIfDirtyThenStep(-1);
					return;
				case VK_PRIOR:
					CommitIfDirtyThenStep(10);
					return;
				case VK_NEXT:
					CommitIfDirtyThenStep(-10);
					return;
				case VK_HOME:
					SetValue(MinValue());
					return;
				case VK_END:
					SetValue(MaxValue());
					return;
				case VK_RETURN:
					CommitEdit();
					return;
				case VK_ESCAPE:
					SyncEditor(value_.Get(), focused_);
					editDirty_ = false;
					MarkContentChanged();
					return;
				case VK_BACK:
				case VK_DELETE:
				case VK_LEFT:
				case VK_RIGHT:
					if (editor_) {
						editor_->OnKeyDown(key, modifiers);
						editDirty_ = true;
						MarkContentChanged();
					}
					return;
				default:
					// Ctrl+A/C/V/X/Z/Y 等编辑快捷键交给内嵌输入。
					if (editor_ && modifiers.ctrl) {
						editor_->OnKeyDown(key, modifiers);
						editDirty_ = true;
						MarkContentChanged();
					}
					return;
				}
			}

			void OnChar(wchar_t ch) override {
				if (!editor_ || ch < L' ') {
					return;
				}
				editor_->OnChar(ch);
				editDirty_ = true;
				MarkContentChanged();
			}

			void Render(ID2D1DeviceContext* context) override {
				if (!context) {
					return;
				}
				UpdateAutoRepeat();
				SyncEditorBounds();

				const float width = bounds_.right - bounds_.left;
				const float height = bounds_.bottom - bounds_.top;
				if (width <= 1.0f || height <= 1.0f) {
					return;
				}

				EnsureClipGeometry(context);
				D2D1_LAYER_PARAMETERS1 layerParameters = D2D1::LayerParameters1(
					D2D1::InfiniteRect(), clip_geometry_.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
					D2D1::IdentityMatrix(), 1.0f, nullptr, D2D1_LAYER_OPTIONS1_NONE);
				context->PushLayer(&layerParameters, nullptr);

				SurfaceStyle style = SurfaceStyle::Uniform(1.0f, borderColor_, kRadius,
					EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
				FillSurface(context, bounds_, style, PrepareSharedBrush(context, SharedBrushSlot::Primary, surfaceColor_));

				// 右侧按钮列：常态 token muted，hover accent，press accent 加深。
				const D2D1_RECT_F up = UpButtonBounds();
				const D2D1_RECT_F down = DownButtonBounds();
				auto* buttonBrush = PrepareSharedBrush(context, SharedBrushSlot::Secondary, buttonColor_);
				context->FillRectangle(up, buttonBrush);
				context->FillRectangle(down, buttonBrush);

				const float upHover = AnimationSlotValue(L"hoverUp", 0.0f);
				const float downHover = AnimationSlotValue(L"hoverDown", 0.0f);
				const float upPress = AnimationSlotValue(L"pressUp", 0.0f);
				const float downPress = AnimationSlotValue(L"pressDown", 0.0f);
				if (UpEnabled() && (upHover > 0.001f || upPress > 0.001f)) {
					context->FillRectangle(up, PrepareSharedBrush(context, SharedBrushSlot::Primary, accentColor_,
						(0.55f * upHover + 0.35f * upPress)));
				}
				if (DownEnabled() && (downHover > 0.001f || downPress > 0.001f)) {
					context->FillRectangle(down, PrepareSharedBrush(context, SharedBrushSlot::Primary, accentColor_,
						(0.55f * downHover + 0.35f * downPress)));
				}

				auto* separatorBrush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary, borderColor_);
				const float buttonsLeft = ButtonLeft();
				context->DrawLine(D2D1::Point2F(buttonsLeft, bounds_.top + 1.0f),
					D2D1::Point2F(buttonsLeft, bounds_.bottom - 1.0f), separatorBrush, 1.0f);
				const float dividerY = (std::min)(bounds_.top + kButtonHeight, bounds_.bottom);
				context->DrawLine(D2D1::Point2F(buttonsLeft, dividerY),
					D2D1::Point2F(bounds_.right - 1.0f, dividerY), separatorBrush, 1.0f);

				const D2D1_COLOR_F arrowColor = enabled_ ? textColor_ : mutedColor_;
				const float arrowAlpha = enabled_ ? 1.0f : 0.35f;
				DrawChevron(context, up, true, UpEnabled(),
					ApplyBrushOpacity((std::max)(upHover, upPress) > 0.01f ? textColor_ : arrowColor, arrowAlpha));
				DrawChevron(context, down, false, DownEnabled(),
					ApplyBrushOpacity((std::max)(downHover, downPress) > 0.01f ? textColor_ : arrowColor, arrowAlpha));

				// 数值文本：120ms 透明度过渡（数值变化后 0.6→1.0）。
				const D2D1_RECT_F textRect = D2D1::RectF(bounds_.left + kTextPaddingLeft, bounds_.top,
					(std::max)(bounds_.left + kTextPaddingLeft, buttonsLeft - kTextPaddingRight),
					bounds_.bottom);
				const std::wstring display = DisplayText();
				TextStyle textStyle = CaptureTextStyle(format_.Get(), textColor_);
				textStyle.horizontalAlign = HorizontalAlign::Left;
				textStyle.verticalAlign = VerticalAlign::Center;
				textStyle.color = ApplyBrushOpacity(textColor_, (enabled_ ? 1.0f : 0.5f) * ValueOpacity());
				DrawStyledText(context, dwriteFactory_.Get(), format_.Get(),
					PrepareSharedBrush(context, SharedBrushSlot::Tertiary, textStyle.color),
					display, textRect, &textStyle);

				if (focused_ && editor_) {
					DrawCaret(context, display, textRect, textStyle);
				}

				// 边框：常态 border；聚焦时 ring 淡入（focus-visible 外观）。
				SurfaceStyle borderStyle = SurfaceStyle::Uniform(1.0f, borderColor_, kRadius,
					EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
				DrawSurfaceBorder(context, bounds_, borderStyle,
					PrepareSharedBrush(context, SharedBrushSlot::Secondary, borderColor_));
				const float focus = FocusProgress();
				if (focus > 0.01f) {
					SurfaceStyle ringStyle = SurfaceStyle::Uniform(1.0f, ringColor_, kRadius,
						EdgeInsets{ 0.0f, 0.0f, 0.0f, 0.0f });
					DrawSurfaceBorder(context, Inflate(bounds_, 1.0f), ringStyle,
						PrepareSharedBrush(context, SharedBrushSlot::Tertiary, ringColor_, focus), true);
				}

				context->PopLayer();
			}

			// facade 需要读 signal 连接；连接本身走 OnValueChanged。
			[[nodiscard]] ::ui::Connection OnValueChanged(std::function<void(double)> callback) {
				return onValueChanged_.Connect(std::move(callback));
			}

		private:
			enum class Arrow {
				None,
				Up,
				Down,
			};

			static constexpr float kButtonWidth = 20.0f;
			static constexpr float kButtonHeight = 18.0f;
			static constexpr float kRadius = 6.0f;
			static constexpr float kTextPaddingLeft = 12.0f;
			static constexpr float kTextPaddingRight = 8.0f;
			static constexpr float kValueTextMinOpacity = 0.6f;
			// 长按曲线：按下即 1 步 → 100ms/步；按住 500ms 后 3×（100/3 ms 一步）。
			static constexpr double kRepeatIntervalMs = 100.0;
			static constexpr double kRepeatAccelFactor = 3.0;
			static constexpr auto kRepeatAccelAfter = std::chrono::milliseconds(500);

			using Clock = std::chrono::steady_clock;

			static Options Sanitize(Options options) {
				if (options.max < options.min) {
					std::swap(options.min, options.max);
				}
				if (!std::isfinite(options.min)) {
					options.min = -1.0e9;
				}
				if (!std::isfinite(options.max)) {
					options.max = 1.0e9;
				}
				if (!std::isfinite(options.step) || options.step <= 0.0) {
					options.step = 1.0;
				}
				if (!std::isfinite(options.value)) {
					options.value = options.min;
				}
				options.decimals = (std::clamp)(options.decimals, 0, 9);
				return options;
			}

			[[nodiscard]] double MinValue() const { return options_.min; }
			[[nodiscard]] double MaxValue() const { return options_.max; }
			[[nodiscard]] double BoundaryEpsilon() const {
				return (std::max)(1.0e-9, options_.step * 1.0e-6);
			}

			[[nodiscard]] double DecimalRound(double value) const {
				const double scale = std::pow(10.0, static_cast<double>(options_.decimals));
				double rounded = std::round(value * scale) / scale;
				if (rounded == 0.0) {
					rounded = 0.0;
				}
				return rounded;
			}

			// 精度：先按 round(v/step)*step 落到步长网格，再按 decimals 量化。
			// 0.1 步长连按三次：0.1 → 0.2 → 0.30000000000000004 → 量化成 0.3。
			[[nodiscard]] double Normalize(double raw) const {
				double value = std::isfinite(raw) ? raw : MinValue();
				value = (std::clamp)(value, MinValue(), MaxValue());
				value = std::round(value / options_.step) * options_.step;
				value = DecimalRound(value);
				value = (std::clamp)(value, MinValue(), MaxValue());
				if (value == 0.0) {
					value = 0.0;
				}
				return value;
			}

			void OnExternalValueWrite() {
				const double next = Normalize(value_.Get());
				value_.ValueRef() = next;
				CommitValueChange(next);
			}

			void SetValue(double raw) {
				const double next = Normalize(raw);
				if (std::fabs(next - value_.Get()) <= 1e-12) {
					return;
				}
				value_.ValueRef() = next;
				CommitValueChange(next);
			}

			void CommitValueChange(double next) {
				MarkContentChanged();
				TriggerValueFlash();
				SyncEditor(next, false);
				onValueChanged_.Emit(next);
			}

			// units：以 step 为单位（±1、±10）。
			void StepBy(int units) {
				if (units == 0 || !enabled_) {
					return;
				}
				double next = value_.Get() + static_cast<double>(units) * options_.step;
				if (options_.wrap) {
					if (next > MaxValue() + 1e-9) {
						next = MinValue();
					}
					else if (next < MinValue() - 1e-9) {
						next = MaxValue();
					}
				}
				SetValue(next);
			}

			void CommitIfDirtyThenStep(int units) {
				if (editDirty_) {
					CommitEdit();
				}
				StepBy(units);
			}

			// ---- 长按连续步进 ----
			void BeginPress(Arrow arrow) {
				pressedArrow_ = arrow;
				pressStart_ = Clock::now();
				nextRepeat_ = pressStart_ + std::chrono::milliseconds(static_cast<long long>(kRepeatIntervalMs));
				AnimateSlotLinear(arrow == Arrow::Up ? L"pressUp" : L"pressDown", 1.0f, 0.08);
				MarkContentChanged();
				StepBy(arrow == Arrow::Up ? 1 : -1);
			}

			void StopPress() {
				if (pressedArrow_ == Arrow::None) {
					return;
				}
				const Arrow arrow = pressedArrow_;
				pressedArrow_ = Arrow::None;
				AnimateSlotLinear(arrow == Arrow::Up ? L"pressUp" : L"pressDown", 0.0f, 0.08);
				MarkContentChanged();
			}

			void UpdateAutoRepeat() {
				if (pressedArrow_ == Arrow::None) {
					return;
				}
				++repeatUpdateCount_;
				const auto now = Clock::now();
				int guard = 0;
				while (now >= nextRepeat_ && guard++ < 8) {
					++repeatFireCount_;
					const Arrow arrow = pressedArrow_;
					if (arrow == Arrow::None) {
						return;
					}
					const bool up = arrow == Arrow::Up;
					const double before = value_.Get();
					StepBy(up ? 1 : -1);
					if (std::fabs(value_.Get() - before) <= 1e-12) {
						// 到边界：停连续步进，按钮回到常态（wrap 时不会走到这里）。
						pressedArrow_ = Arrow::None;
						AnimateSlotLinear(up ? L"pressUp" : L"pressDown", 0.0f, 0.08);
						return;
					}
					const auto elapsed = nextRepeat_ - pressStart_;
					const double intervalMs = elapsed < kRepeatAccelAfter
						? kRepeatIntervalMs
						: kRepeatIntervalMs / kRepeatAccelFactor;
					nextRepeat_ += std::chrono::microseconds(static_cast<long long>(intervalMs * 1000.0));
				}
			}

			void SetHover(Arrow arrow, bool hovered) {
				bool& state = arrow == Arrow::Up ? hoverUp_ : hoverDown_;
				if (arrow == Arrow::None || state == hovered) {
					return;
				}
				state = hovered;
				AnimateSlot(arrow == Arrow::Up ? L"hoverUp" : L"hoverDown", hovered ? 1.0f : 0.0f, 0.10, 0.3, 0.3);
				MarkContentChanged();
			}

			// ---- 文本过渡（R23）----
			// 数值变化的文本过渡：把 slot 重建成初值 1.0（UIAnimation 变量以 1.0 起步），
			// 再 120ms 回落到 0。全程只改透明度，不改布局。
			void JumpSlot(std::wstring_view key, float target) {
				customAnimations_.erase(std::wstring(key));
				RegisterAnimationSlot(std::wstring(key), target);
			}

			void TriggerValueFlash() {
				JumpSlot(L"valueFlash", 1.0f);
				AnimateSlot(L"valueFlash", 0.0f, 0.12, 0.3, 0.3);
			}

			[[nodiscard]] float ValueOpacity() const {
				return ValueOpacityForTest();
			}

			// ---- 编辑 ----
			void SyncEditor(double value, bool selectAll) {
				if (!editor_) {
					return;
				}
				std::wstring text = FormatSpinValue(options_, value);
				editor_->TsfSetState(text, selectAll ? 0 : text.size(), text.size());
				editDirty_ = false;
			}

			void SyncEditorBounds() {
				if (!editor_) {
					return;
				}
				const D2D1_RECT_F input = InputBounds();
				// TextInput 的文本视区从 bounds.top + 20（标签带）开始；把它上移 20，
				// 让它的 TextBounds 与本控件的输入区重合（点击定位按同一套坐标）。
				const D2D1_RECT_F desired = D2D1::RectF(input.left, input.top - 20.0f, input.right, input.bottom);
				const D2D1_RECT_F current = editor_->Bounds();
				if (current.left == desired.left && current.top == desired.top
					&& current.right == desired.right && current.bottom == desired.bottom) {
					return;
				}
				editor_->bounds = desired;
			}

			[[nodiscard]] static bool ParseNumber(std::wstring_view text, double& out) {
				size_t begin = 0;
				size_t end = text.size();
				while (begin < end && std::iswspace(text[begin]) != 0) {
					++begin;
				}
				while (end > begin && std::iswspace(text[end - 1]) != 0) {
					--end;
				}
				if (begin == end) {
					return false;
				}
				std::wstring slice(text.substr(begin, end - begin));
				wchar_t* parseEnd = nullptr;
				errno = 0;
				const double parsed = std::wcstod(slice.c_str(), &parseEnd);
				if (parseEnd == nullptr || parseEnd != slice.c_str() + slice.size()) {
					return false;
				}
				if (errno == ERANGE || !std::isfinite(parsed)) {
					return false;
				}
				out = parsed;
				return true;
			}

			void CommitEdit() {
				if (!editor_) {
					return;
				}
				double parsed = 0.0;
				bool valid = false;
				{
					auto read = editor_->LockRead();
					valid = ParseNumber(read.Text(), parsed);
				}
				if (valid) {
					SetValue(parsed);
				}
				// 合法值同样要回写格式化文本（42 → "42"、0.30000000000000004 → "0.3"）；
				// 非法输入回退旧值。
				SyncEditor(value_.Get(), focused_);
				editDirty_ = false;
				MarkContentChanged();
			}

			// ---- 几何 ----
			[[nodiscard]] float ButtonLeft() const { return bounds_.right - kButtonWidth; }
			static D2D1_RECT_F Inflate(const D2D1_RECT_F& rect, float amount) {
				return D2D1::RectF(rect.left - amount, rect.top - amount, rect.right + amount, rect.bottom + amount);
			}

			void EnsureClipGeometry(ID2D1DeviceContext* context) {
				if (!context) {
					return;
				}
				const bool same = clip_geometry_ != nullptr
					&& clipBounds_.left == bounds_.left && clipBounds_.top == bounds_.top
					&& clipBounds_.right == bounds_.right && clipBounds_.bottom == bounds_.bottom;
				if (same) {
					return;
				}
				clip_geometry_.Reset();
				if (d2dFactory_) {
					const D2D1_ROUNDED_RECT rounded = D2D1::RoundedRect(bounds_, kRadius, kRadius);
					d2dFactory_->CreateRoundedRectangleGeometry(&rounded, &clip_geometry_);
				}
				clipBounds_ = bounds_;
			}

			void DrawChevron(ID2D1DeviceContext* context, const D2D1_RECT_F& rect, bool up, bool enabled, D2D1_COLOR_F color) {
				if (!context) {
					return;
				}
				const float centerX = (rect.left + rect.right) * 0.5f;
				const float centerY = (rect.top + rect.bottom) * 0.5f;
				const float halfWidth = 4.0f;
				const float halfHeight = 2.5f;
				ID2D1SolidColorBrush* brush = PrepareSharedBrush(context, SharedBrushSlot::Tertiary,
					color, enabled ? 1.0f : 0.4f);
				if (up) {
					context->DrawLine(D2D1::Point2F(centerX - halfWidth, centerY + halfHeight),
						D2D1::Point2F(centerX, centerY - halfHeight), brush, 1.4f);
					context->DrawLine(D2D1::Point2F(centerX, centerY - halfHeight),
						D2D1::Point2F(centerX + halfWidth, centerY + halfHeight), brush, 1.4f);
				}
				else {
					context->DrawLine(D2D1::Point2F(centerX - halfWidth, centerY - halfHeight),
						D2D1::Point2F(centerX, centerY + halfHeight), brush, 1.4f);
					context->DrawLine(D2D1::Point2F(centerX, centerY + halfHeight),
						D2D1::Point2F(centerX + halfWidth, centerY - halfHeight), brush, 1.4f);
				}
			}

			void DrawCaret(ID2D1DeviceContext* context, std::wstring_view display,
				const D2D1_RECT_F& textRect, const TextStyle& style) {
				if (!editor_ || !context) {
					return;
				}
				size_t caret = 0;
				{
					auto read = editor_->LockRead();
					caret = (std::min)(read.Caret(), display.size());
				}
				const std::wstring prefix(display.data(), caret);
				const DWRITE_TEXT_METRICS metrics = MeasureTextMetrics(dwriteFactory_.Get(), format_.Get(),
					prefix, &style, DWRITE_WORD_WRAPPING_NO_WRAP);
				const float centerY = (textRect.top + textRect.bottom) * 0.5f;
				float x = textRect.left + metrics.width;
				x = (std::clamp)(x, textRect.left, textRect.right - 1.0f);
				context->DrawLine(D2D1::Point2F(x, centerY - 8.0f), D2D1::Point2F(x, centerY + 8.0f),
					PrepareSharedBrush(context, SharedBrushSlot::Primary, textColor_), 1.0f);
			}

			Options options_;
			std::unique_ptr<TextInput> editor_;
			ComPtr<IDWriteFactory> dwriteFactory_;
			ComPtr<IDWriteTextFormat> format_;
			ComPtr<ID2D1Factory1> d2dFactory_;
			D2D1_COLOR_F surfaceColor_{};
			D2D1_COLOR_F buttonColor_{};
			D2D1_COLOR_F borderColor_{};
			D2D1_COLOR_F textColor_{};
			D2D1_COLOR_F mutedColor_{};
			D2D1_COLOR_F accentColor_{};
			D2D1_COLOR_F ringColor_{};

			Arrow pressedArrow_ = Arrow::None;
			bool hoverUp_ = false;
			bool hoverDown_ = false;
			bool editDirty_ = false;
			bool editorPointerActive_ = false;
			mutable int repeatUpdateCount_ = 0;
			int repeatFireCount_ = 0;
			Clock::time_point pressStart_{};
			Clock::time_point nextRepeat_{};

			ComPtr<ID2D1RoundedRectangleGeometry> clip_geometry_;
			D2D1_RECT_F clipBounds_{};

		public:
			Property<double>& value;
			::ui::Signal<double> onValueChanged_;
		};

	} // namespace detail
} // namespace fusion::ui

#endif  // FUSION_UI_COMPONENTS_INPUTS_SPIN_BUTTON_HPP
