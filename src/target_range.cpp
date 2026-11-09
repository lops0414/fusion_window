// ui_target_range —— 极简打靶场 MVP（v2 10/10-mvp）。
//
// 只用公开 facade / ui::animate：不出现框架内部实现类型。
//   · TargetFacade（TargetComponent 圆形 + 边框）沿 Lissajous 轨迹运动：
//     x/y 布局属性由 ui::animate 的多关键帧驱动，4s 一圈；kForever 在 M2 会被
//     Rejected（animation.hpp：iterations < 0 → RejectSlot），这里用 iterations=1
//     一圈 + OnFinish 重建下一圈（从当前值接续），等效无限循环。
//   · 鼠标点击**当前**位置命中（命中索引每帧按提交后的 bounds 重建，R15）。
//   · 命中：边框闪 #C42B1C 300ms 回主题色；"+1" 文本跟随目标淡入/缩放/淡出；
//     下一圈 duration ×= 0.92（3 次命中 → 4000ms × 0.92³ ≈ 3115ms）；HUD 显示命中数。
//   · FUSION_TARGET_TRACE 输出逐帧数值 trace（坐标/边框色/命中/圈耗时/性能）。

#include "ui/app.hpp"
#include "ui/widgets.hpp"
#include "utils/console.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <fstream>
#include <functional>
#include <memory>
#include <ostream>
#include <string>
#include <utility>

namespace {

	using Microsoft::WRL::ComPtr;

	constexpr float kCycleSeconds = 4.0f;
	constexpr float kSpeedUp = 0.92f;
	constexpr float kMinCycleSeconds = 0.12f;
	constexpr float kRadius = 30.0f;
	constexpr float kCenterX = 352.0f;
	constexpr float kCenterY = 195.0f;
	constexpr float kAmpX = 240.0f;
	constexpr float kAmpY = 105.0f;
	constexpr ULONGLONG kFlashMs = 300;
	constexpr float kPlusLifetimeSeconds = 0.7f;

	ULONGLONG g_startTick = GetTickCount64();
	HWND g_hwnd = nullptr;
	float g_dpiScale = 1.0f;
	D2D1_COLOR_F g_themeAccent = D2D1::ColorF(0.0f, 0.47f, 0.83f, 1.0f);

	// 证据通道：只按环境变量开启；写文件走「函数内静态对象 + 返回地址」+ utils::console
	// 异步队列（R2）。非 cout/cerr 的流由 console 每行 flush，测试脚本可实时读。
	std::ostream* TraceStream() {
		static std::ofstream stream = [] {
			const char* path = std::getenv("FUSION_TARGET_TRACE");
			if (!path) {
				return std::ofstream{};
			}
			return std::ofstream(path, std::ios::binary | std::ios::trunc);
		}();
		return stream.is_open() ? &stream : nullptr;
	}

	template <typename... Args>
	void Trace(utils::log_format format, Args&&... args) {
		if (std::ostream* stream = TraceStream()) {
			utils::console(*stream, format, std::forward<Args>(args)...);
		}
	}

	std::uint32_t ColorHex(const D2D1_COLOR_F& color) {
		const auto channel = [](float value) {
			return static_cast<std::uint32_t>((std::clamp)(value, 0.0f, 1.0f) * 255.0f + 0.5f);
		};
		return (channel(color.r) << 16) | (channel(color.g) << 8) | channel(color.b);
	}

	// ------------------------------------------------------------------
	// 圆形目标：圆 + 3px 边框 + 内环 + 十字准星。
	// 命中几何 = 椭圆，不是 bounds 外接矩形（角上点击不算命中）。
	// ------------------------------------------------------------------
	class TargetComponent final : public fusion::ui::UIComponent {
	public:
		TargetComponent(D2D1_COLOR_F fill, D2D1_COLOR_F border)
			: fill_(fill), border_(border) {
		}

		ui::Property<D2D1_COLOR_F> borderColor = ui::Property<D2D1_COLOR_F>(
			[this] { return border_; },
			[this](const D2D1_COLOR_F& value) {
				border_ = value;
				MarkContentChanged();
			});

		ui::Property<D2D1_COLOR_F> fillColor = ui::Property<D2D1_COLOR_F>(
			[this] { return fill_; },
			[this](const D2D1_COLOR_F& value) {
				fill_ = value;
				MarkContentChanged();
			});

		std::function<void()> onHit;

		bool SupportsCachedRendering() const override {
			return false;   // 一直动：逐帧直绘，避免静态段反复重录。
		}

		bool WantsFrameTick() const override {
			return true;
		}

		void Render(ID2D1DeviceContext* context) override {
			if (context == nullptr) {
				return;
			}
			const float width = bounds_.right - bounds_.left;
			const float height = bounds_.bottom - bounds_.top;
			if (width <= 0.0f || height <= 0.0f) {
				return;
			}
			const D2D1_POINT_2F center = D2D1::Point2F(
				(bounds_.left + bounds_.right) * 0.5f,
				(bounds_.top + bounds_.bottom) * 0.5f);
			const D2D1_ELLIPSE outer = D2D1::Ellipse(center, width * 0.5f, height * 0.5f);

			if (!fillBrush_) {
				if (FAILED(context->CreateSolidColorBrush(fill_, fillBrush_.GetAddressOf()))) {
					return;
				}
			}
			else {
				fillBrush_->SetColor(fill_);
			}
			if (!borderBrush_) {
				if (FAILED(context->CreateSolidColorBrush(border_, borderBrush_.GetAddressOf()))) {
					return;
				}
			}
			else {
				borderBrush_->SetColor(border_);
			}

			context->FillEllipse(outer, fillBrush_.Get());
			context->DrawEllipse(outer, borderBrush_.Get(), 3.0f);
			// 内环 + 十字准星：视觉上像打靶场，不参与命中。
			context->DrawEllipse(D2D1::Ellipse(center, width * 0.27f, height * 0.27f), borderBrush_.Get(), 1.5f);
			context->DrawLine(
				D2D1::Point2F(center.x - width * 0.62f, center.y),
				D2D1::Point2F(center.x + width * 0.62f, center.y),
				borderBrush_.Get(), 1.0f);
			context->DrawLine(
				D2D1::Point2F(center.x, center.y - height * 0.62f),
				D2D1::Point2F(center.x, center.y + height * 0.62f),
				borderBrush_.Get(), 1.0f);
		}

		HRESULT CreateHitGeometry(ID2D1Factory1* factory, ID2D1Geometry** geometry) const override {
			if (factory == nullptr || geometry == nullptr) {
				return E_INVALIDARG;
			}
			const float width = bounds_.right - bounds_.left;
			const float height = bounds_.bottom - bounds_.top;
			const D2D1_ELLIPSE ellipse = D2D1::Ellipse(
				D2D1::Point2F((bounds_.left + bounds_.right) * 0.5f, (bounds_.top + bounds_.bottom) * 0.5f),
				width * 0.5f, height * 0.5f);
			ComPtr<ID2D1EllipseGeometry> created;
			const HRESULT hr = factory->CreateEllipseGeometry(ellipse, created.GetAddressOf());
			if (SUCCEEDED(hr) && created) {
				*geometry = created.Detach();
			}
			return hr;
		}

		fusion::ui::CursorKind CursorAt(D2D1_POINT_2F point) const override {
			return InsideCircle(point) ? fusion::ui::CursorKind::Hand : fusion::ui::CursorKind::Arrow;
		}

		void OnPointerDown(D2D1_POINT_2F point) override {
			Trace("pointer down px={:.1f} py={:.1f} inside={}\n", point.x, point.y, InsideCircle(point) ? 1 : 0);
			UIComponent::OnPointerDown(point);
		}

		void OnPointerUp(D2D1_POINT_2F point) override {
			const bool fire = static_cast<bool>(pressed_) && InsideCircle(point);
			Trace("pointer up px={:.1f} py={:.1f} inside={} fire={}\n",
				point.x, point.y, InsideCircle(point) ? 1 : 0, fire ? 1 : 0);
			UIComponent::OnPointerUp(point);
			if (fire && onHit) {
				onHit();
			}
		}

	private:
		bool InsideCircle(D2D1_POINT_2F point) const {
			const D2D1_POINT_2F local = LocalPoint(point);
			const float width = (std::max)(bounds_.right - bounds_.left, 0.001f);
			const float height = (std::max)(bounds_.bottom - bounds_.top, 0.001f);
			const float dx = (local.x - (bounds_.left + bounds_.right) * 0.5f) / (width * 0.5f);
			const float dy = (local.y - (bounds_.top + bounds_.bottom) * 0.5f) / (height * 0.5f);
			return dx * dx + dy * dy <= 1.0f;
		}

		D2D1_COLOR_F fill_{};
		D2D1_COLOR_F border_{};
		ComPtr<ID2D1SolidColorBrush> fillBrush_;
		ComPtr<ID2D1SolidColorBrush> borderBrush_;
	};

	// 公开 facade：属性全部是 ui::Property；x/y 来自 WidgetFacade（9f/10 新增）。
	class TargetFacade final : public ui::WidgetFacade {
	public:
		struct Options {
			float diameter = 84.0f;
			D2D1_COLOR_F fill{};
			D2D1_COLOR_F border{};
		};

		// 不写框架内部 WidgetContext：用模板把框架给的 context 原样转交。
		template <typename Context>
		TargetFacade(const Context& context, Options options)
			: options_(options),
			  widget_(std::make_unique<TargetComponent>(options.fill, options.border)) {
			component_ = widget_.get();
			widget_->onHit = [this] { onHit_.Emit(); };
			InitPreferredHeight(context, options.diameter);
			preferredWidth = options.diameter;
		}

		std::unique_ptr<fusion::ui::UIComponent> ReleaseComponent() override {
			return std::move(widget_);
		}

		ui::Connection OnHit(std::function<void()> callback) {
			return onHit_.Connect(std::move(callback));
		}

		ui::Property<D2D1_COLOR_F> borderColor = ui::Property<D2D1_COLOR_F>(
			[this] {
				const auto* widget = Raw();
				return widget != nullptr ? static_cast<D2D1_COLOR_F>(widget->borderColor) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f);
			},
			[this](const D2D1_COLOR_F& value) {
				if (auto* widget = Raw()) {
					widget->borderColor = value;
				}
			});

		ui::Property<D2D1_COLOR_F> fillColor = ui::Property<D2D1_COLOR_F>(
			[this] {
				const auto* widget = Raw();
				return widget != nullptr ? static_cast<D2D1_COLOR_F>(widget->fillColor) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f);
			},
			[this](const D2D1_COLOR_F& value) {
				if (auto* widget = Raw()) {
					widget->fillColor = value;
				}
			});

	private:
		TargetComponent* Raw() const {
			return static_cast<TargetComponent*>(component_);
		}

		Options options_;
		std::unique_ptr<TargetComponent> widget_;
		ui::Signal<> onHit_;
	};

	// ------------------------------------------------------------------
	// 游戏状态（全部在渲染/场景线程读写；动画回调也在同一线程帧尾）。
	// ------------------------------------------------------------------
	struct GameState {
		TargetFacade* target = nullptr;
		ui::TextBlock* plusOne = nullptr;
		ui::TextBlock* hud = nullptr;
		fusion::ui::UiHost* host = nullptr;

		bool initialized = false;
		bool flashing = false;
		ULONGLONG flashUntil = 0;
		int hits = 0;
		int hitsThisCycle = 0;
		int cycleIndex = 0;
		float cycleSeconds = kCycleSeconds;
		ULONGLONG cycleStartTick = 0;
		bool plusActive = false;

		ui::Animation xAnimation;
		ui::Animation yAnimation;
		ui::Animation plusFade;
		ui::Animation plusScale;
	};

	GameState g_game;

	void StartCycle(float seconds) {
		if (g_game.target == nullptr) {
			return;
		}
		g_game.cycleSeconds = seconds;
		g_game.cycleStartTick = GetTickCount64();
		g_game.hitsThisCycle = 0;
		++g_game.cycleIndex;
		Trace("cycle begin index={} t={} durMs={:.0f}\n",
			g_game.cycleIndex, g_game.cycleStartTick - g_startTick, seconds * 1000.0f);

		const float left = kCenterX - kRadius;
		const float top = kCenterY - kRadius;
		// 17 个采样点（i/16）覆盖一整圈；x=sin(2πt), y=sin(4πt)（1:2 Lissajous）。
		g_game.xAnimation = g_game.target->animate(g_game.target->x, {
			{ 0.0f, left + kAmpX * 0.0f },
			{ 0.0625f, left + kAmpX * 0.38268343f },
			{ 0.125f, left + kAmpX * 0.70710678f },
			{ 0.1875f, left + kAmpX * 0.92387953f },
			{ 0.25f, left + kAmpX * 1.0f },
			{ 0.3125f, left + kAmpX * 0.92387953f },
			{ 0.375f, left + kAmpX * 0.70710678f },
			{ 0.4375f, left + kAmpX * 0.38268343f },
			{ 0.5f, left + kAmpX * 0.0f },
			{ 0.5625f, left + kAmpX * -0.38268343f },
			{ 0.625f, left + kAmpX * -0.70710678f },
			{ 0.6875f, left + kAmpX * -0.92387953f },
			{ 0.75f, left + kAmpX * -1.0f },
			{ 0.8125f, left + kAmpX * -0.92387953f },
			{ 0.875f, left + kAmpX * -0.70710678f },
			{ 0.9375f, left + kAmpX * -0.38268343f },
			{ 1.0f, left + kAmpX * 0.0f },
		}, ui::Timing{ .duration = static_cast<double>(seconds), .easing = ui::Easing::Linear, .iterations = 1.0 });

		g_game.yAnimation = g_game.target->animate(g_game.target->y, {
			{ 0.0f, top + kAmpY * 0.0f },
			{ 0.0625f, top + kAmpY * 0.70710678f },
			{ 0.125f, top + kAmpY * 1.0f },
			{ 0.1875f, top + kAmpY * 0.70710678f },
			{ 0.25f, top + kAmpY * 0.0f },
			{ 0.3125f, top + kAmpY * -0.70710678f },
			{ 0.375f, top + kAmpY * -1.0f },
			{ 0.4375f, top + kAmpY * -0.70710678f },
			{ 0.5f, top + kAmpY * 0.0f },
			{ 0.5625f, top + kAmpY * 0.70710678f },
			{ 0.625f, top + kAmpY * 1.0f },
			{ 0.6875f, top + kAmpY * 0.70710678f },
			{ 0.75f, top + kAmpY * 0.0f },
			{ 0.8125f, top + kAmpY * -0.70710678f },
			{ 0.875f, top + kAmpY * -1.0f },
			{ 0.9375f, top + kAmpY * -0.70710678f },
			{ 1.0f, top + kAmpY * 0.0f },
		}, ui::Timing{ .duration = static_cast<double>(seconds), .easing = ui::Easing::Linear, .iterations = 1.0 });

		// 主循环挂在 x 的 OnFinish 上；y 同刻结束，不重复重建。
		g_game.xAnimation.OnFinish([](const ui::AnimationFinish& finish) {
			if (finish.reason != ui::FinishReason::Completed) {
				return;
			}
			Trace("cycle end index={} t={} durMs={:.0f} hitsInCycle={}\n",
				g_game.cycleIndex, GetTickCount64() - g_startTick,
				g_game.cycleSeconds * 1000.0f, g_game.hitsThisCycle);
			// 命中 3 次：4000 × 0.92³ ≈ 3115ms（验收要求 ≤3400ms）。
			const float next = (std::max)(kMinCycleSeconds,
				g_game.cycleSeconds * std::pow(kSpeedUp, static_cast<float>(g_game.hitsThisCycle)));
			StartCycle(next);
		});
	}

	void OnTargetHit() {
		if (g_game.target == nullptr) {
			return;
		}
		++g_game.hits;
		++g_game.hitsThisCycle;
		const float cx = static_cast<float>(g_game.target->x) + kRadius;
		const float cy = static_cast<float>(g_game.target->y) + kRadius;
		const ULONGLONG now = GetTickCount64();
		g_game.flashing = true;
		g_game.flashUntil = now + kFlashMs;
		g_game.target->borderColor = ui::rgb(0xC42B1C);
		if (g_game.hud != nullptr) {
			g_game.hud->text = std::format(L"命中 {}", g_game.hits);
		}
		if (g_game.plusOne != nullptr) {
			g_game.plusFade.cancel();
			g_game.plusScale.cancel();
			g_game.plusOne->text = L"+1";
			g_game.plusOne->opacity = 0.0f;
			g_game.plusOne->scale = 0.65f;
			g_game.plusActive = true;
			g_game.plusOne->x = cx + kRadius + 6.0f;
			g_game.plusOne->y = cy - 15.0f;
			const ui::Timing timing{ .duration = static_cast<double>(kPlusLifetimeSeconds), .easing = ui::Easing::Linear, .iterations = 1.0 };
			g_game.plusFade = g_game.plusOne->animate(g_game.plusOne->opacity, {
				{ 0.0f, 0.0f }, { 0.15f, 1.0f }, { 0.55f, 1.0f }, { 1.0f, 0.0f },
			}, timing);
			g_game.plusScale = g_game.plusOne->animate(g_game.plusOne->scale, {
				{ 0.0f, 0.65f }, { 0.20f, 1.20f }, { 0.60f, 1.0f }, { 1.0f, 1.0f },
			}, timing);
			g_game.plusFade.OnFinish([](const ui::AnimationFinish& finish) {
				if (finish.reason == ui::FinishReason::Completed) {
					g_game.plusActive = false;
					g_game.plusOne->x = -1000.0f;   // 淡出后移出命中区，避免挡住目标
					g_game.plusOne->y = -1000.0f;
				}
			});
		}
		Trace("hit id=1 t={} cx={:.1f} cy={:.1f} hits={} border=#C42B1C\n",
			now - g_startTick, cx, cy, g_game.hits);
	}

	void LogFrame() {
		if (g_game.target == nullptr) {
			return;
		}
		const float cx = static_cast<float>(g_game.target->x) + kRadius;
		const float cy = static_cast<float>(g_game.target->y) + kRadius;
		const D2D1_COLOR_F border = g_game.target->borderColor;
		const D2D1_RECT_F bounds = g_game.target->Component()->Bounds();
		Trace("frame t={} x={:.1f} y={:.1f} cx={:.1f} cy={:.1f} r={:.1f} cxp={} cyp={} rp={} bx={:.1f} by={:.1f} bw={:.1f} bh={:.1f} lm={} border=#{:06X} hits={} cycle={} durMs={:.0f} plus={}\n",
			GetTickCount64() - g_startTick,
			static_cast<float>(g_game.target->x), static_cast<float>(g_game.target->y),
			cx, cy, kRadius,
			static_cast<int>(cx * g_dpiScale + 0.5f), static_cast<int>(cy * g_dpiScale + 0.5f),
			static_cast<int>(kRadius * g_dpiScale + 0.5f),
			bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
			g_game.target->Component()->IsLayoutManaged() ? 1 : 0,
			ColorHex(border), g_game.hits, g_game.cycleIndex, g_game.cycleSeconds * 1000.0f,
			g_game.plusActive ? 1 : 0);
	}

	void Frame(fusion::ui::UiHost& host) {
		g_game.host = &host;
		if (!g_game.initialized) {
			g_game.initialized = true;
			StartCycle(kCycleSeconds);
		}
		const ULONGLONG now = GetTickCount64();
		if (g_game.flashing && now >= g_game.flashUntil) {
			g_game.flashing = false;
			g_game.target->borderColor = g_themeAccent;
			Trace("flash revert t={} border=#{:06X}\n", now - g_startTick, ColorHex(g_themeAccent));
		}
		if (g_game.plusActive && g_game.plusOne != nullptr && g_game.target != nullptr) {
			const float cx = static_cast<float>(g_game.target->x) + kRadius;
			const float cy = static_cast<float>(g_game.target->y) + kRadius;
			g_game.plusOne->x = cx + kRadius + 6.0f;
			g_game.plusOne->y = cy - 15.0f;
		}
		LogFrame();
	}

	void LogPerf() {
		if (g_game.host == nullptr) {
			return;
		}
		Trace("perf firstMs={:.2f} peakMs={:.2f} wallPeakMs={:.2f} over={}\n",
			g_game.host->FirstFrameDrawMs(), g_game.host->MaxFrameDrawMs(),
			g_game.host->MaxFrameWallMs(), g_game.host->OverBudgetFrameCount());
	}

} // namespace

int main() {
	fusion::platform::UiWindowConfig config;
	config.title = L"ui_target_range · Lissajous MVP";
	config.logicalWidth = 720;
	config.logicalHeight = 440;
	config.resizable = false;
	config.showDiagnostics = false;

	fusion::platform::UiWindowHooks hooks;
	hooks.onCreated = [](HWND hwnd) {
		g_hwnd = hwnd;
		const UINT dpi = GetDpiForWindow(hwnd);
		g_dpiScale = dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
		Trace("window hwnd=0x{:X} dpi={} scale={:.2f}\n", reinterpret_cast<std::uintptr_t>(hwnd), dpi, g_dpiScale);
	};
	hooks.windowProc = [](HWND, UINT msg, WPARAM, LPARAM lParam, LRESULT&) {
		// 每次真实点击的坐标都留一行：命中事件另有 id=1 行，测试脚本用"有 click 无 hit"
		// 证明点在 200ms 前的位置不中。
		if (msg == WM_LBUTTONUP) {
			Trace("click t={} x={} y={}\n", GetTickCount64() - g_startTick, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
		}
		return false;
	};
	hooks.onFrame = [](fusion::ui::UiHost& host) { Frame(host); };
	hooks.wantsFrame = [] { return true; };
	hooks.onShutdown = [] { LogPerf(); };

	ui::App app(config, std::move(hooks));
	const ui::Theme theme = app.theme;
	g_themeAccent = theme.accentColor;

	auto& root = app.Root(ui::Column{ .gap = 10, .padding = 24 });
	auto& hud = root.Add<ui::TextBlock>({ .text = L"命中 0", .fontSize = 20, .bold = true });
	hud.accentColor = theme.textColor;
	hud.floatingLane = true;

	auto& hint = root.Add<ui::TextBlock>({ .text = L"点击当前圆形目标；命中会加速下一圈", .fontSize = 13 });
	hint.accentColor = theme.mutedTextColor;
	hint.floatingLane = true;

	// 目标与 "+1" 放在独立控件 Layer：Layer 内控件不由卡片布局接管（R9），
	// 因此 x/y 布局属性动画真正驱动 bounds（root 里的控件会被 Arrange 覆盖 x/y）。
	ui::Layer& targetLayer = app.CreateLayer(ui::LayerOptions{ .width = 720.0f, .height = 440.0f, .z = 1 });

	auto& plus = targetLayer.Add<ui::TextBlock>({ .text = L"+1", .fontSize = 22, .bold = true });
	plus.accentColor = ui::rgb(0xC42B1C);
	plus.opacity = 0.0f;
	plus.bounds = D2D1::RectF(-1000.0f, -1000.0f, -920.0f, -972.0f);
	plus.floatingLane = true;   // 不进卡片布局（否则 Arrange 会把 x/y 覆盖掉）

	D2D1_COLOR_F fill = theme.accentColor;
	fill.a = 0.16f;
	auto& target = targetLayer.Add<TargetFacade>({ .diameter = kRadius * 2.0f, .fill = fill, .border = theme.accentColor });
	target.bounds = D2D1::RectF(kCenterX - kRadius, kCenterY - kRadius, kCenterX + kRadius, kCenterY + kRadius);
	target.floatingLane = true;

	g_game.target = &target;
	g_game.plusOne = &plus;
	g_game.hud = &hud;
	g_game.target->OnHit(OnTargetHit);

	const int code = app.Run();
	Trace("exit code={}\n", code);
	return code;
}
