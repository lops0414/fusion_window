// ui_target_range —— 极简打靶场（v2 10/10-mvp → 10b 多轨迹 + 多目标）。
//
// 只用公开 facade / ui::animate：不出现框架内部实现类型。
//   · 目标总数 8/16/32/64 可选（FUSION_TARGET_COUNT），各自独立命中/边框闪/加速。
//   · 6 套轨迹（FUSION_TARGET_TRAJECTORY 或下拉切换）：
//       Lissajous x/y 多关键帧；Bounce 多段每段不同 easing；Figure-8 translate/rotate；
//       Spiral x/y+scale；PingPong Alternate + 命中 reverse()；Steps StepsCurve()。
//   · x/y 是 WidgetFacade 的公开布局属性（10/10-mvp 新增），Layer 内控件不被 Arrange 覆盖。
//   · FUSION_TARGET_TRACE 输出数值 trace；FUSION_TARGET_TRACE_TARGETS=1 逐目标输出。
//
// 运行：build\Release\ui_target_range.exe；关闭走正常 WM_CLOSE。

#include "ui/api/app.hpp"
#include "ui/api/widgets.hpp"
#include "utils/console.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <fstream>
#include <functional>
#include <memory>
#include <numeric>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

	using Microsoft::WRL::ComPtr;

	constexpr float kPi = 3.14159265358979f;
	constexpr float kBaseCycleSeconds = 4.0f;
	constexpr float kSpeedUp = 0.92f;
	constexpr float kMinCycleSeconds = 0.30f;
	constexpr ULONGLONG kFlashMs = 300;
	constexpr float kPlusLifetimeSeconds = 0.7f;
	constexpr int kMaxTargets = 64;
	constexpr float kWindowWidth = 960.0f;
	constexpr float kWindowHeight = 600.0f;
	constexpr float kFieldLeft = 330.0f;
	constexpr float kFieldTop = 220.0f;
	constexpr float kFieldWidth = 600.0f;
	constexpr float kFieldHeight = 340.0f;
	constexpr int kKeyCount = 17;

	enum class Trajectory {
		Lissajous,
		Bounce,
		Figure8,
		Spiral,
		PingPong,
		Steps,
	};

	const wchar_t* TrajectoryName(Trajectory trajectory) {
		switch (trajectory) {
		case Trajectory::Lissajous: return L"Lissajous";
		case Trajectory::Bounce: return L"Bounce";
		case Trajectory::Figure8: return L"Figure-8";
		case Trajectory::Spiral: return L"Spiral";
		case Trajectory::PingPong: return L"PingPong";
		case Trajectory::Steps: return L"Steps";
		}
		return L"Lissajous";
	}

	const char* TrajectoryTraceName(Trajectory trajectory) {
		switch (trajectory) {
		case Trajectory::Lissajous: return "Lissajous";
		case Trajectory::Bounce: return "Bounce";
		case Trajectory::Figure8: return "Figure8";
		case Trajectory::Spiral: return "Spiral";
		case Trajectory::PingPong: return "PingPong";
		case Trajectory::Steps: return "Steps";
		}
		return "Lissajous";
	}

	Trajectory ParseTrajectory(std::string_view name) {
		if (name == "Bounce") return Trajectory::Bounce;
		if (name == "Figure8" || name == "Figure-8") return Trajectory::Figure8;
		if (name == "Spiral") return Trajectory::Spiral;
		if (name == "PingPong") return Trajectory::PingPong;
		if (name == "Steps") return Trajectory::Steps;
		return Trajectory::Lissajous;
	}

	Trajectory ParseTrajectoryText(std::wstring_view name) {
		if (name == L"Bounce") return Trajectory::Bounce;
		if (name == L"Figure-8") return Trajectory::Figure8;
		if (name == L"Spiral") return Trajectory::Spiral;
		if (name == L"PingPong") return Trajectory::PingPong;
		if (name == L"Steps") return Trajectory::Steps;
		return Trajectory::Lissajous;
	}

	int ParseCountText(std::wstring_view text) {
		if (text == L"16") return 16;
		if (text == L"32") return 32;
		if (text == L"64") return 64;
		return 8;
	}

	ULONGLONG g_startTick = GetTickCount64();
	HWND g_hwnd = nullptr;
	float g_dpiScale = 1.0f;
	D2D1_COLOR_F g_themeAccent = D2D1::ColorF(0.0f, 0.47f, 0.83f, 1.0f);
	D2D1_COLOR_F g_themeSurface = D2D1::ColorF(0.96f, 0.96f, 0.97f, 1.0f);
	D2D1_COLOR_F g_themeText = D2D1::ColorF(0.1f, 0.1f, 0.1f, 1.0f);

	// 证据通道：环境变量开启，写文件走「函数内静态对象 + 返回地址」+ utils::console（R2）。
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
	// 圆形目标：圆 + 边框 + 内环 + 十字准星；可选 2 个低透明度幽灵副本。
	// 命中几何 = 椭圆（角上点击不算命中）。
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

		ui::Property<float> ghostOpacity = ui::Property<float>(
			[this] { return ghostOpacity_; },
			[this](float value) {
				ghostOpacity_ = (std::clamp)(value, 0.0f, 1.0f);
				MarkContentChanged();
			});

		std::function<void()> onHit;

		bool SupportsCachedRendering() const override {
			// 幽灵副本也录进缓存：每 ~10 帧强制重录一次拖尾（见 Frame），
			// 其余帧只做平移重放；命中后的 opacity 过渡期再逐帧重录。
			return true;
		}

		bool WantsFrameTick() const override {
			return false;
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

			// 幽灵拖尾：2 个低透明度副本（opacity 由 ghostOpacity 属性过渡）。
			if (ghostOpacity_ > 0.001f) {
				PushTrail(center);
				for (int index = 0; index < 2; ++index) {
					const D2D1_POINT_2F ghost = trail_[index];
					if (ghost.x > -999.0f) {
						D2D1_COLOR_F ghostFill = fill_;
						ghostFill.a *= ghostOpacity_ * (index == 0 ? 0.80f : 0.45f);
						D2D1_COLOR_F ghostBorder = border_;
						ghostBorder.a *= ghostOpacity_ * (index == 0 ? 0.85f : 0.50f);
						fillBrush_->SetColor(ghostFill);
						borderBrush_->SetColor(ghostBorder);
						context->FillEllipse(D2D1::Ellipse(ghost, width * 0.46f, height * 0.46f), fillBrush_.Get());
						context->DrawEllipse(D2D1::Ellipse(ghost, width * 0.46f, height * 0.46f), borderBrush_.Get(), 2.0f);
					}
				}
				fillBrush_->SetColor(fill_);
				borderBrush_->SetColor(border_);
			}
			else {
				PushTrail(center);
			}

			const D2D1_ELLIPSE outer = D2D1::Ellipse(center, width * 0.5f, height * 0.5f);
			context->FillEllipse(outer, fillBrush_.Get());
			context->DrawEllipse(outer, borderBrush_.Get(), 3.0f);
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
			UIComponent::OnPointerDown(point);
		}

		void OnPointerUp(D2D1_POINT_2F point) override {
			const bool fire = static_cast<bool>(pressed_) && InsideCircle(point);
			UIComponent::OnPointerUp(point);
			if (fire && onHit) {
				onHit();
			}
		}

	private:
		void PushTrail(D2D1_POINT_2F center) {
			trail_[1] = trail_[0];
			trail_[0] = center;
		}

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
		float ghostOpacity_ = 0.0f;
		int trailTick_ = 0;
		D2D1_POINT_2F trail_[2]{ D2D1::Point2F(-1000.0f, -1000.0f), D2D1::Point2F(-1000.0f, -1000.0f) };
		ComPtr<ID2D1SolidColorBrush> fillBrush_;
		ComPtr<ID2D1SolidColorBrush> borderBrush_;
	};

	class TargetFacade final : public ui::WidgetFacade {
	public:
		struct Options {
			float diameter = 48.0f;
			D2D1_COLOR_F fill{};
			D2D1_COLOR_F border{};
		};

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

		ui::Property<float> ghostOpacity = ui::Property<float>(
			[this] {
				const auto* widget = Raw();
				return widget != nullptr ? static_cast<float>(widget->ghostOpacity) : 0.0f;
			},
			[this](float value) {
				if (auto* widget = Raw()) {
					widget->ghostOpacity = value;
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

	template <std::size_t N>
	ui::Animation AnimateArray(ui::Property<float>& property,
		const std::array<ui::KeyframeOf<float>, N>& keys, ui::Timing timing) {
		return std::apply([&property, &timing](auto... key) {
			return ui::animate(property, { key... }, timing);
		}, keys);
	}

	struct Pose {
		float centerX = 0.0f;
		float centerY = 0.0f;
		float scale = 1.0f;
		float rotate = 0.0f;
		float translateX = 0.0f;
		float translateY = 0.0f;
	};

	struct TargetState {
		TargetFacade* facade = nullptr;
		ui::TextBlock* plus = nullptr;
		int index = 0;
		float seed = 0.0f;
		float radius = 20.0f;
		float baseX = 0.0f;
		float baseY = 0.0f;
		float ampX = 40.0f;
		float ampY = 30.0f;
		bool active = false;
		bool flashing = false;
		ULONGLONG flashUntil = 0;
		int hits = 0;
		int hitsThisCycle = 0;
		int cycleIndex = 0;
		double phase = 0.0;
		double duration = kBaseCycleSeconds;
		ULONGLONG cycleStartTick = 0;
		bool plusActive = false;
		bool respawning = false;
		int generation = 1;
		int bounceSegment = 0;
		ui::Animation xAnimation;
		ui::Animation yAnimation;
		ui::Animation visualAnimation;
		ui::Animation driverAnimation;
		ui::Animation plusFade;
		ui::Animation plusScale;
		ui::Animation ghostPulse;
		ui::Animation spawnScale;
		ui::Animation spawnFade;
	};

	std::array<TargetState, kMaxTargets> g_targets{};
	int g_targetCount = 8;
	Trajectory g_trajectory = Trajectory::Lissajous;
	int g_hits = 0;
	int g_combo = 0;
	int g_multiplier = 1;
	bool g_paused = false;
	bool g_reducedMotion = false;
	std::atomic<bool> g_pauseWanted{ false };
	std::atomic<bool> g_reducedWanted{ false };
	std::atomic<bool> g_ghostWanted{ true };
	bool g_ghostsEnabled = true;
	std::atomic<uint64_t> g_clickSeq{ 0 };
	std::atomic<int> g_clickX{ 0 };
	std::atomic<int> g_clickY{ 0 };
	std::atomic<ULONGLONG> g_clickTick{ 0 };
	std::atomic<uint64_t> g_clickHandled{ 0 };
	uint64_t g_missChecked = 0;
	ui::Animation g_hudBounce;
	ui::Button* g_pauseButton = nullptr;
	std::atomic<bool> g_resetWanted{ false };
	ULONGLONG g_lastFrameTick = 0;
	std::chrono::steady_clock::time_point g_lastFrameTime{};
	std::vector<double> g_frameDeltas;
	uint64_t g_frameIndex = 0;
	uint64_t g_overBaseline = 0;
	bool g_overBaselineSet = false;
	bool g_traceTargets = false;
	bool g_traceFrameLines = true;
	bool g_initialized = false;
	bool g_restartPending = false;
	int g_restartCursor = 0;
	int g_startDelayFrames = 0;
	bool g_resumeMode = false;
	bool g_autoPause = false;
	bool g_autoPaused = false;
	bool g_autoPauseDone = false;
	bool g_disableDespawn = false;
	bool g_infiniteLoop = false;
	constexpr int kStartsPerFrame = 4;   // 每个 animate 占一个请求槽（容量 16），分帧启动
	fusion::ui::UiHost* g_host = nullptr;
	ui::TextBlock* g_hud = nullptr;
	ui::TextBlock* g_status = nullptr;
	std::atomic<int> g_pendingTrajectory{ -1 };
	std::atomic<int> g_pendingCount{ 0 };
	std::vector<int> g_cycleRestartQueue;

	Pose SamplePose(const TargetState& target, double phase) {
		Pose pose;
		const double wrapped = phase - std::floor(phase);
		const float angle = static_cast<float>(wrapped) * 2.0f * kPi;
		switch (g_trajectory) {
		case Trajectory::Lissajous: {
			pose.centerX = target.baseX + target.ampX * std::sin(angle + target.seed * 2.0f * kPi);
			pose.centerY = target.baseY + target.ampY * std::sin(2.0f * angle + target.seed * 3.0f * kPi);
			break;
		}
		case Trajectory::Bounce: {
			pose.centerX = target.baseX + target.ampX * std::sin(angle);
			// y 由 4 段链式动画驱动；采样值只用于轨迹连续性/初始化（抛物线 bounce）。
			const float bounce = std::fabs(std::sin(2.0f * angle));
			pose.centerY = target.baseY + target.ampY * (1.0f - bounce);
			break;
		}
		case Trajectory::Figure8: {
			pose.centerX = target.baseX;
			pose.centerY = target.baseY;
			pose.translateX = target.ampX * std::sin(angle);
			pose.translateY = target.ampY * std::sin(2.0f * angle);
			pose.rotate = static_cast<float>(wrapped) * 360.0f;
			break;
		}
		case Trajectory::Spiral: {
			// 半径/缩放都按整周期闭合（phase=0 与 1 同点），避免换圈瞬移。
			const float wave = 0.5f - 0.5f * std::cos(angle);
			const float radius = 0.35f + 0.65f * wave;
			pose.centerX = target.baseX + target.ampX * radius * std::cos(2.0f * angle);
			pose.centerY = target.baseY + target.ampY * radius * std::sin(2.0f * angle);
			pose.scale = 0.6f + 0.5f * wave;
			break;
		}
		case Trajectory::PingPong: {
			const float triangle = wrapped < 0.5 ? static_cast<float>(wrapped) * 2.0f
				: 2.0f - static_cast<float>(wrapped) * 2.0f;
			pose.centerX = target.baseX + target.ampX * (triangle * 2.0f - 1.0f);
			pose.centerY = target.baseY + target.ampY * 0.35f * std::sin(angle);
			break;
		}
		case Trajectory::Steps: {
			const int step = static_cast<int>(wrapped * 8.0f) % 8;
			const float stepAngle = static_cast<float>(step) / 8.0f * 2.0f * kPi;
			pose.centerX = target.baseX + target.ampX * std::cos(stepAngle);
			pose.centerY = target.baseY + target.ampY * std::sin(stepAngle);
			break;
		}
		}
		return pose;
	}

	float TrajectoryMaxSpeed(const TargetState& target, double duration) {
		float maxDistance = 0.0f;
		Pose previous = SamplePose(target, 0.0);
		for (int index = 1; index <= 1024; ++index) {
			const Pose current = SamplePose(target, static_cast<double>(index) / 1024.0);
			const float dx = (current.centerX + current.translateX) - (previous.centerX + previous.translateX);
			const float dy = (current.centerY + current.translateY) - (previous.centerY + previous.translateY);
			maxDistance = (std::max)(maxDistance, std::sqrt(dx * dx + dy * dy));
			previous = current;
		}
		const float easingBoost = g_trajectory == Trajectory::Bounce ? 2.0f : 1.0f;
		return easingBoost * maxDistance * 1024.0f / static_cast<float>((std::max)(
			g_trajectory == Trajectory::PingPong ? duration * 0.5 : duration, 0.001));
	}

	void UpdateHud() {
		if (g_hud != nullptr) {
			g_hud->text = std::format(L"命中 {} · 连击 {} ×{}", g_hits, g_combo, g_multiplier);
		}
		if (g_status != nullptr) {
			g_status->text = std::format(L"轨迹 {} · 目标 {} · {:.1f}s{}{}", TrajectoryName(g_trajectory),
				g_targetCount, g_targets[0].duration,
				g_paused ? L" · 暂停" : L"", g_reducedMotion ? L" · reduced" : L"");
		}
	}

	void StartBounceSegment(int index, int segment, double segmentSeconds);
	void StartDespawn(int index);

	void StartTargetCycle(int index, double fromPhase, double duration, bool fromCurrent = false) {
		TargetState& target = g_targets[static_cast<std::size_t>(index)];
		if (!target.active || target.facade == nullptr || g_paused || g_reducedMotion) {
			return;
		}
		target.xAnimation.cancel();
		target.yAnimation.cancel();
		target.visualAnimation.cancel();
		target.driverAnimation.cancel();
		target.duration = duration;
		target.phase = fromPhase - std::floor(fromPhase);
		target.cycleStartTick = GetTickCount64();
		++target.cycleIndex;
		if (g_trajectory != Trajectory::Bounce) {
			target.hitsThisCycle = 0;
		}

		const double remaining = (std::max)(0.05, duration * (1.0 - target.phase));
		// 10d 取证模式：原生无限循环，避免 64 目标在 4s 边界同时重建 128/192 条 track
		// （会触发槽位轮转与帧尖峰）。正常模式仍 finite + OnFinish 重建以支持加速。
		const double iterations = g_infiniteLoop ? ui::kForever : 1.0;
		ui::Timing timing{ .duration = remaining, .easing = ui::Easing::Linear, .iterations = iterations };
		// 从当前 phase 的采样点起步：第一帧不跳变（R15/连续性）。
		const Pose startPose = SamplePose(target, target.phase);
		const float currentX = static_cast<float>(target.facade->x);
		const float currentY = static_cast<float>(target.facade->y);
		const float currentTranslateX = static_cast<float>(target.facade->translateX);
		const float currentTranslateY = static_cast<float>(target.facade->translateY);
		const float currentScale = static_cast<float>(target.facade->scale);
		const float currentRotate = static_cast<float>(target.facade->rotate);
		if (!fromCurrent) {
			target.facade->x = startPose.centerX - target.radius;
			if (g_trajectory != Trajectory::Bounce) {
			// Bounce 的 y 由段链驱动，保留当前 y 作为下一段起点（不硬设到地面）。
				target.facade->y = startPose.centerY - target.radius;
			}
			target.facade->translateX = startPose.translateX;
			target.facade->translateY = startPose.translateY;
			target.facade->scale = startPose.scale;
			target.facade->rotate = startPose.rotate;
		}
		const float left = target.baseX - target.radius;
		const float top = target.baseY - target.radius;

		if (g_trajectory == Trajectory::Figure8) {
			std::array<ui::KeyframeOf<float>, kKeyCount> tx{}, ty{}, rot{};
			for (int key = 0; key < kKeyCount; ++key) {
				const float offset = static_cast<float>(key) / (kKeyCount - 1);
				const Pose pose = SamplePose(target, target.phase + offset);
				tx[key] = { offset, (fromCurrent && key == 0) ? currentTranslateX : pose.translateX };
				ty[key] = { offset, (fromCurrent && key == 0) ? currentTranslateY : pose.translateY };
				rot[key] = { offset, (fromCurrent && key == 0) ? currentRotate : pose.rotate };
			}
			// x/y 固定在网格中心（纯视觉轨迹，不重排）。
			target.facade->x = left;
			target.facade->y = top;
			target.visualAnimation = AnimateArray(target.facade->translateX, tx, timing);
			target.yAnimation = AnimateArray(target.facade->translateY, ty, timing);
			target.driverAnimation = AnimateArray(target.facade->rotate, rot, timing);
		}
		else if (g_trajectory == Trajectory::Bounce) {
			// Bounce：17 个采样关键帧覆盖 4 次弹跳（1:2 抛物线），单 track 用
			// EaseInOut 近似"落段 EaseIn / 弹段 EaseOut"；避免 4 段链式动画把
			// 256 个动画槽位轮转耗尽（64 目标 × 多段会覆盖仍在跑的 x 轨道）。
			std::array<ui::KeyframeOf<float>, kKeyCount> xs{}, ys{};
			for (int key = 0; key < kKeyCount; ++key) {
				const float offset = static_cast<float>(key) / (kKeyCount - 1);
				const Pose pose = SamplePose(target, target.phase + offset);
				xs[key] = { offset, (fromCurrent && key == 0) ? currentX : (pose.centerX - target.radius) };
				ys[key] = { offset, (fromCurrent && key == 0) ? currentY : (pose.centerY - target.radius) };
			}
			const ui::Timing bounceTiming{ .duration = remaining, .easing = ui::Easing::EaseInOut, .iterations = iterations };
			target.xAnimation = AnimateArray(target.facade->x, xs, bounceTiming);
			target.yAnimation = AnimateArray(target.facade->y, ys, bounceTiming);
			target.driverAnimation = target.xAnimation;
		}
		else if (g_trajectory == Trajectory::PingPong) {
			std::array<ui::KeyframeOf<float>, kKeyCount> xs{}, ys{};
			for (int key = 0; key < kKeyCount; ++key) {
				const float offset = static_cast<float>(key) / (kKeyCount - 1);
				const Pose pose = SamplePose(target, target.phase + offset);
				xs[key] = { offset, (fromCurrent && key == 0) ? currentX : (pose.centerX - target.radius) };
				ys[key] = { offset, (fromCurrent && key == 0) ? currentY : (pose.centerY - target.radius) };
			}
			// Alternate: 去程 + 回程；无限模式直接原生 repeat。
			const ui::Timing ppTiming{ .duration = g_infiniteLoop ? remaining : remaining * 0.5,
				.easing = ui::Easing::Linear, .iterations = g_infiniteLoop ? ui::kForever : 2.0,
				.direction = ui::Direction::Alternate };
			target.xAnimation = AnimateArray(target.facade->x, xs, ppTiming);
			target.yAnimation = AnimateArray(target.facade->y, ys, ppTiming);
			target.driverAnimation = target.xAnimation;
		}
		else {
			std::array<ui::KeyframeOf<float>, kKeyCount> xs{}, ys{}, scales{};
			for (int key = 0; key < kKeyCount; ++key) {
				const float offset = static_cast<float>(key) / (kKeyCount - 1);
				const Pose pose = SamplePose(target, target.phase + offset);
				xs[key] = { offset, (fromCurrent && key == 0) ? currentX : (pose.centerX - target.radius) };
				ys[key] = { offset, (fromCurrent && key == 0) ? currentY : (pose.centerY - target.radius) };
				scales[key] = { offset, (fromCurrent && key == 0) ? currentScale : pose.scale };
			}
			target.xAnimation = AnimateArray(target.facade->x, xs,
				g_trajectory == Trajectory::Steps
					? ui::Timing{ .duration = remaining, .easing = ui::Easing::StepsCurve(8, true), .iterations = iterations }
					: timing);
			target.yAnimation = AnimateArray(target.facade->y, ys,
				g_trajectory == Trajectory::Steps
					? ui::Timing{ .duration = remaining, .easing = ui::Easing::StepsCurve(8, true), .iterations = iterations }
					: timing);
			if (g_trajectory == Trajectory::Spiral) {
				target.visualAnimation = AnimateArray(target.facade->scale, scales, timing);
			}
			target.driverAnimation = target.xAnimation;
		}

		const float maxSpeed = TrajectoryMaxSpeed(target, target.duration);
		Trace("cycle begin id={} index={} traj={} phase={:.3f} durMs={:.0f} maxSpeed={:.1f}\n",
			index, target.cycleIndex, TrajectoryTraceName(g_trajectory), target.phase,
			target.duration * 1000.0, maxSpeed);

		if (!g_infiniteLoop) {
			target.driverAnimation.OnFinish([index](const ui::AnimationFinish& finish) {
			if (finish.reason != ui::FinishReason::Completed) {
				return;
			}
			TargetState& finished = g_targets[static_cast<std::size_t>(index)];
			const float factor = std::pow(kSpeedUp, static_cast<float>((std::max)(finished.hitsThisCycle, 0)));
			finished.duration = (std::max)(static_cast<double>(kMinCycleSeconds), finished.duration * factor);
			Trace("cycle end id={} hitsInCycle={} nextDurMs={:.0f}\n",
				index, finished.hitsThisCycle, finished.duration * 1000.0);
			if (!g_paused && !g_reducedMotion && !g_disableDespawn && finished.hitsThisCycle == 0) {
				StartDespawn(index);
				return;
			}
			// 64 目标同帧重启会打满 16 槽请求队列；投到帧循环里每帧最多 2 个。
			g_cycleRestartQueue.push_back(index);
		});
		}
	}

	void StartDespawn(int index) {
		TargetState& target = g_targets[static_cast<std::size_t>(index)];
		if (!target.active || target.facade == nullptr) {
			return;
		}
		target.respawning = true;
		Trace("despawn id={} generation={} t={} durMs=300\n",
			index, target.generation, GetTickCount64() - g_startTick);
		target.spawnScale = target.facade->animate(target.facade->scale, {
			{ 0.0f, static_cast<float>(target.facade->scale) }, { 1.0f, 0.15f },
		}, ui::Timing{ .duration = 0.30, .easing = ui::Easing::EaseIn, .iterations = 1.0 });
		target.spawnFade = target.facade->animate(target.facade->opacity, {
			{ 0.0f, 1.0f }, { 1.0f, 0.0f },
		}, ui::Timing{ .duration = 0.30, .easing = ui::Easing::EaseIn, .iterations = 1.0 });
		target.spawnScale.OnFinish([index](const ui::AnimationFinish& finish) {
			if (finish.reason != ui::FinishReason::Completed) {
				return;
			}
			TargetState& state = g_targets[static_cast<std::size_t>(index)];
			++state.generation;
			state.respawning = false;
			state.facade->scale = 1.0f;
			state.facade->opacity = 1.0f;
			Trace("respawn id={} generation={} t={}\n",
				index, state.generation, GetTickCount64() - g_startTick);
			StartTargetCycle(index, 0.0, state.duration);
		});
	}

	void StartBounceSegment(int index, int segment, double segmentSeconds) {
		TargetState& target = g_targets[static_cast<std::size_t>(index)];
		if (!target.active || target.facade == nullptr) {
			return;
		}
		target.bounceSegment = segment;
		const float ground = target.baseY + target.ampY;
		const float apex = target.baseY - target.ampY;
		const bool falling = (segment % 2) == 1;
		ui::Timing timing{
			.duration = (std::max)(0.05, segmentSeconds),
			.easing = falling ? ui::Easing::EaseIn : ui::Easing::EaseOut,
			.iterations = 1.0,
		};
		const float startValue = static_cast<float>(target.facade->y);
		const float targetValue = falling ? (ground - target.radius) : (apex - target.radius);
		target.yAnimation = target.facade->animate(target.facade->y,
			{ { 0.0f, startValue }, { 1.0f, targetValue } }, timing);
		target.yAnimation.OnFinish([index, segment, segmentSeconds](const ui::AnimationFinish& finish) {
			if (finish.reason != ui::FinishReason::Completed) {
				return;
			}
			TargetState& state = g_targets[static_cast<std::size_t>(index)];
			if (!state.active) {
				return;
			}
			if (segment + 1 < 4) {
				StartBounceSegment(index, segment + 1, segmentSeconds);
			}
		});
	}

	void LayoutTargets(int count) {
		g_targetCount = (std::clamp)(count, 8, kMaxTargets);
		const float radius = g_targetCount <= 8 ? 24.0f
			: (g_targetCount <= 16 ? 17.0f : (g_targetCount <= 32 ? 13.0f : 10.0f));
		const int columns = static_cast<int>(std::ceil(std::sqrt(static_cast<float>(g_targetCount) * 1.5f)));
		const int rows = (g_targetCount + columns - 1) / columns;
		// 目标少时给更大的轨道（200ms 前位置必须落在当前圆外，R15 才有区分度）；
		// 64 目标只做小轨道，避免互相重叠。
		float ampX = 25.0f;
		float ampY = 20.0f;
		if (g_targetCount <= 8) {
			ampX = 80.0f; ampY = 80.0f;
		}
		else if (g_targetCount <= 16) {
			ampX = 70.0f; ampY = 50.0f;
		}
		else if (g_targetCount <= 32) {
			ampX = 45.0f; ampY = 35.0f;
		}
		for (int index = 0; index < kMaxTargets; ++index) {
			TargetState& state = g_targets[static_cast<std::size_t>(index)];
			state.radius = radius;
			const int column = index % columns;
			const int row = index / columns;
			state.baseX = kFieldLeft + (static_cast<float>(column) + 0.5f) * (kFieldWidth / static_cast<float>(columns));
			state.baseY = kFieldTop + (static_cast<float>(row) + 0.5f) * (kFieldHeight / static_cast<float>(rows));
			state.ampX = ampX;
			state.ampY = ampY;
			if (state.facade != nullptr && state.facade->Component() != nullptr) {
				state.facade->preferredWidth = radius * 2.0f;
				state.facade->Component()->bounds = D2D1::RectF(
					state.baseX - radius, state.baseY - radius,
					state.baseX + radius, state.baseY + radius);
			}
		}
	}

	void UpdateTargetVisibility() {
		for (int index = 0; index < kMaxTargets; ++index) {
			TargetState& target = g_targets[static_cast<std::size_t>(index)];
			const bool active = index < g_targetCount;
			target.active = active;
			if (target.facade != nullptr && target.facade->Component() != nullptr) {
				target.facade->Component()->visible = active;
			}
			if (target.plus != nullptr) {
				target.plus->Component()->visible = false;
				target.plus->x = -1000.0f;
				target.plus->y = -1000.0f;
			}
			target.plusActive = false;
			if (!active) {
				target.xAnimation.cancel();
				target.yAnimation.cancel();
				target.visualAnimation.cancel();
				target.driverAnimation.cancel();
			}
		}
	}

	void RestartAllTargets() {
		UpdateTargetVisibility();
		for (int index = 0; index < g_targetCount; ++index) {
			TargetState& target = g_targets[static_cast<std::size_t>(index)];
			target.xAnimation.cancel();
			target.yAnimation.cancel();
			target.visualAnimation.cancel();
			target.driverAnimation.cancel();
			target.plusFade.cancel();
			target.plusScale.cancel();
			target.duration = kBaseCycleSeconds;
			target.phase = 0.0;
			target.hitsThisCycle = 0;
			const Pose startPose = SamplePose(target, 0.0);
			const float left = startPose.centerX - target.radius;
			const float top = startPose.centerY - target.radius;
			target.facade->x = left;
			target.facade->y = top;
			target.facade->translateX = startPose.translateX;
			target.facade->translateY = startPose.translateY;
			target.facade->scale = startPose.scale;
			target.facade->rotate = startPose.rotate;
		}
		// animate 请求队列只有 16 个槽：64 目标要分帧启动，每帧最多 4 个目标是安全的
		// （最多 3 track/目标）。否则后面的请求直接 Rejected，表现为“只有前几个在动”。
		g_restartPending = true;
		g_restartCursor = 0;
		g_resumeMode = false;
		g_cycleRestartQueue.clear();
		// 先空跑 2 帧把 pose(0) 重新写回去，再开始动画，避免第一圈起步跳变。
		g_startDelayFrames = 2;
		UpdateHud();
	}

	void HandleHit(int index) {
		TargetState& target = g_targets[static_cast<std::size_t>(index)];
		if (!target.active) {
			return;
		}
		++g_hits;
		++target.hits;
		++target.hitsThisCycle;
		++g_combo;
		// 连击 3 起 ×2、10 起 ×3（验收口径：连续命中 5 次 HUD 显示 ×2）。
		g_multiplier = g_combo >= 10 ? 3 : (g_combo >= 3 ? 2 : 1);
		target.flashing = true;
		target.flashUntil = GetTickCount64() + kFlashMs;
		target.facade->borderColor = ui::rgb(0xC42B1C);
		g_clickHandled.store(g_clickSeq.load(std::memory_order_acquire), std::memory_order_release);
		if (g_hud != nullptr) {
			g_hudBounce = g_hud->animate(g_hud->scale, {
				{ 0.0f, 1.0f }, { 0.4f, 1.18f }, { 1.0f, 1.0f },
			}, ui::Timing{ .duration = 0.22, .easing = ui::Easing::EaseOut, .iterations = 1.0 });
		}
		target.ghostPulse = target.facade->animate(target.facade->ghostOpacity, {
			{ 0.0f, 1.0f }, { 1.0f, 0.18f },
		}, ui::Timing{ .duration = 0.5, .easing = ui::Easing::EaseOut, .iterations = 1.0 });
		Trace("ghost pulse id={} t={} opacity 1.00->0.18 durMs=500\n",
			index, GetTickCount64() - g_startTick);
		UpdateHud();

		const float centerX = static_cast<float>(target.facade->x) + target.radius
			+ static_cast<float>(target.facade->translateX);
		const float centerY = static_cast<float>(target.facade->y) + target.radius
			+ static_cast<float>(target.facade->translateY);

		// PingPong：命中时从当前值反向（reverse），不是重新起一段。
		if (g_trajectory == Trajectory::PingPong) {
			target.driverAnimation.reverse();
		}

		if (target.plus != nullptr) {
			target.plusFade.cancel();
			target.plusScale.cancel();
			target.plus->text = L"+1";
			target.plus->opacity = 0.0f;
			target.plus->scale = 0.65f;
			target.plusActive = true;
			target.plus->Component()->visible = true;
			target.plus->x = centerX + target.radius + 4.0f;
			target.plus->y = centerY - 12.0f;
			const ui::Timing timing{ .duration = kPlusLifetimeSeconds, .easing = ui::Easing::Linear, .iterations = 1.0 };
			target.plusFade = target.plus->animate(target.plus->opacity, {
				{ 0.0f, 0.0f }, { 0.15f, 1.0f }, { 0.55f, 1.0f }, { 1.0f, 0.0f },
			}, timing);
			target.plusScale = target.plus->animate(target.plus->scale, {
				{ 0.0f, 0.65f }, { 0.20f, 1.20f }, { 0.60f, 1.0f }, { 1.0f, 1.0f },
			}, timing);
			target.plusFade.OnFinish([index](const ui::AnimationFinish& finish) {
				if (finish.reason != ui::FinishReason::Completed) {
					return;
				}
				TargetState& state = g_targets[static_cast<std::size_t>(index)];
				state.plusActive = false;
				if (state.plus != nullptr) {
					state.plus->Component()->visible = false;
					state.plus->x = -1000.0f;
					state.plus->y = -1000.0f;
				}
			});
		}

		Trace("hit id={} t={} cx={:.1f} cy={:.1f} hits={} targetHits={} combo={} mult={} border=#C42B1C\n",
			index, GetTickCount64() - g_startTick, centerX, centerY, g_hits, target.hits, g_combo, g_multiplier);
	}

	void ApplyTrajectory(Trajectory trajectory) {
		if (g_trajectory == trajectory) {
			return;
		}
		g_trajectory = trajectory;
		for (auto& target : g_targets) {
			target.xAnimation.cancel();
			target.yAnimation.cancel();
			target.visualAnimation.cancel();
			target.driverAnimation.cancel();
		}
		RestartAllTargets();
		Trace("trajectory switch name={}\n", TrajectoryTraceName(g_trajectory));
	}

	void ApplyTargetCount(int count) {
		count = (std::clamp)(count, 8, kMaxTargets);
		if (count == g_targetCount) {
			return;
		}
		LayoutTargets(count);
		RestartAllTargets();
		Trace("target count switch count={}\n", g_targetCount);
	}

	void PauseAllTargets() {
		if (g_paused) {
			return;
		}
		g_paused = true;
		const ULONGLONG now = GetTickCount64();
		for (int index = 0; index < g_targetCount; ++index) {
			TargetState& target = g_targets[static_cast<std::size_t>(index)];
			const double elapsed = static_cast<double>(now - target.cycleStartTick) / 1000.0;
			target.phase = (std::clamp)(target.duration > 0.0 ? elapsed / target.duration : 0.0, 0.0, 0.999);
			target.xAnimation.cancel();
			target.yAnimation.cancel();
			target.visualAnimation.cancel();
			target.driverAnimation.cancel();
			target.ghostPulse.cancel();
			target.spawnScale.cancel();
			target.spawnFade.cancel();
			target.respawning = false;
			target.facade->scale = 1.0f;
			target.facade->opacity = 1.0f;
		}
		UpdateHud();
		Trace("pause t={} active=0\n", now - g_startTick);
		if (g_pauseButton != nullptr) {
			g_pauseButton->text = L"继续";
		}
	}

	void ResumeAllTargets() {
		if (!g_paused) {
			return;
		}
		g_paused = false;
		g_resumeMode = true;
		g_restartPending = true;
		g_restartCursor = 0;
		g_startDelayFrames = 0;
		UpdateHud();
		Trace("resume t={}\n", GetTickCount64() - g_startTick);
		if (g_pauseButton != nullptr) {
			g_pauseButton->text = L"暂停";
		}
	}

	void SetReducedMotion(bool enabled) {
		if (g_reducedMotion == enabled) {
			return;
		}
		g_reducedMotion = enabled;
		if (enabled) {
			for (auto& target : g_targets) {
				target.xAnimation.cancel();
				target.yAnimation.cancel();
				target.visualAnimation.cancel();
				target.driverAnimation.cancel();
				target.ghostPulse.cancel();
				target.spawnScale.cancel();
				target.spawnFade.cancel();
				target.respawning = false;
				if (target.facade != nullptr) {
					target.facade->scale = 1.0f;
					target.facade->opacity = 1.0f;
				}
			}
			for (int index = 0; index < g_targetCount; ++index) {
				TargetState& target = g_targets[static_cast<std::size_t>(index)];
				const Pose pose = SamplePose(target, 0.25 + target.seed * 0.1);
				target.facade->x = pose.centerX - target.radius;
				target.facade->y = pose.centerY - target.radius;
				target.facade->translateX = pose.translateX;
				target.facade->translateY = pose.translateY;
				target.facade->scale = pose.scale;
				target.facade->rotate = pose.rotate;
			}
		}
		else {
			RestartAllTargets();
		}
		UpdateHud();
		Trace("reduced motion={}\n", enabled ? 1 : 0);
	}

	void ApplyMiss(float x, float y) {
		g_combo = 0;
		g_multiplier = 1;
		int nearest = -1;
		float bestDistance = 1e9f;
		for (int index = 0; index < g_targetCount; ++index) {
			TargetState& target = g_targets[static_cast<std::size_t>(index)];
			const float cx = static_cast<float>(target.facade->x) + target.radius
				+ static_cast<float>(target.facade->translateX);
			const float cy = static_cast<float>(target.facade->y) + target.radius
				+ static_cast<float>(target.facade->translateY);
			const float distance = (cx - x) * (cx - x) + (cy - y) * (cy - y);
			if (distance < bestDistance) {
				bestDistance = distance;
				nearest = index;
			}
		}
		if (nearest >= 0 && bestDistance < 200.0f * 200.0f) {
			TargetState& target = g_targets[static_cast<std::size_t>(nearest)];
			// 150ms、±6px、3 次衰减。
			target.facade->animate(target.facade->translateX, {
				{ 0.0f, 0.0f }, { 0.15f, -6.0f }, { 0.35f, 6.0f }, { 0.55f, -4.0f },
				{ 0.75f, 3.0f }, { 0.90f, -2.0f }, { 1.0f, 0.0f },
			}, ui::Timing{ .duration = 0.15, .easing = ui::Easing::Linear, .iterations = 1.0 });
			Trace("miss shake id={} t={}\n", nearest, GetTickCount64() - g_startTick);
		}
		UpdateHud();
		Trace("miss t={} x={:.1f} y={:.1f} combo=0\n", GetTickCount64() - g_startTick, x, y);
	}

	void Frame(fusion::ui::UiHost& host) {
		g_host = &host;
		const ULONGLONG now = GetTickCount64();
		if (!g_initialized) {
			g_initialized = true;
			g_lastFrameTick = now;
			g_lastFrameTime = std::chrono::steady_clock::now();
			RestartAllTargets();
		}
		// 帧间连续性用高精度 steady_clock：GetTickCount64 只有 ~15.6ms 粒度，
		// 会把正常的 16.6ms 帧量化成 15/16/31/32，dropRate 假高。
		const auto frameTime = std::chrono::steady_clock::now();
		if (g_lastFrameTime.time_since_epoch().count() != 0) {
			const double deltaMs = std::chrono::duration<double, std::milli>(frameTime - g_lastFrameTime).count();
			if (deltaMs < 1000.0) {
				g_frameDeltas.push_back(deltaMs);
			}
		}
		g_lastFrameTime = frameTime;
		g_lastFrameTick = now;
		++g_frameIndex;
		if (!g_overBaselineSet && g_frameIndex >= 10) {
			// R1：首帧/预热帧（缓存首录）单列，不计入 over；基线取第 10 帧的累计值。
			g_overBaseline = host.OverBudgetFrameCount();
			g_overBaselineSet = true;
		}

		const int pendingTrajectory = g_pendingTrajectory.exchange(-1);
		if (pendingTrajectory >= 0) {
			ApplyTrajectory(static_cast<Trajectory>(pendingTrajectory));
		}
		const int pendingCount = g_pendingCount.exchange(0);
		if (pendingCount > 0) {
			ApplyTargetCount(pendingCount);
		}
		// 周期结束的重启分帧消费（每帧 2 个目标 → 最多 6 个 animate 请求）。
		for (int started = 0; started < 2 && !g_cycleRestartQueue.empty(); ++started) {
			const int index = g_cycleRestartQueue.front();
			g_cycleRestartQueue.erase(g_cycleRestartQueue.begin());
			TargetState& target = g_targets[static_cast<std::size_t>(index)];
			StartTargetCycle(index, 0.0, target.duration);
		}

		if (g_resetWanted.exchange(false)) {
			g_hits = 0;
			g_combo = 0;
			g_multiplier = 1;
			RestartAllTargets();
		}
		if (g_autoPause) {
			const ULONGLONG elapsed = now - g_startTick;
			if (!g_autoPaused && !g_autoPauseDone && elapsed > 1500) {
				PauseAllTargets();
				g_autoPaused = true;
			}
			else if (g_autoPaused && elapsed > 3200) {
				ResumeAllTargets();
				g_autoPaused = false;
				g_autoPauseDone = true;
			}
		}
		if (g_reducedWanted.load(std::memory_order_acquire) != g_reducedMotion) {
			SetReducedMotion(g_reducedWanted.load(std::memory_order_acquire));
		}
		if (g_ghostWanted.load(std::memory_order_acquire) != g_ghostsEnabled) {
			g_ghostsEnabled = g_ghostWanted.load(std::memory_order_acquire);
			for (auto& target : g_targets) {
				if (target.facade != nullptr) {
					target.facade->ghostOpacity = g_ghostsEnabled ? 0.18f : 0.0f;
				}
			}
			Trace("ghost enabled={}\n", g_ghostsEnabled ? 1 : 0);
		}
		if (g_pauseWanted.exchange(false) && !g_reducedMotion) {
			if (g_paused) {
				ResumeAllTargets();
			}
			else {
				PauseAllTargets();
			}
		}

		// 点空：输入线程收到 WM_LBUTTONUP，70ms 内没有目标命中 → 失误。
		{
			const uint64_t sequence = g_clickSeq.load(std::memory_order_acquire);
			if (sequence > g_missChecked) {
				const ULONGLONG clickTick = g_clickTick.load(std::memory_order_acquire);
				if (now - clickTick > 70) {
					g_missChecked = sequence;
					if (sequence > g_clickHandled.load(std::memory_order_acquire)) {
						const float clickX = static_cast<float>(g_clickX.load()) / (g_dpiScale > 0.0f ? g_dpiScale : 1.0f);
						const float clickY = static_cast<float>(g_clickY.load()) / (g_dpiScale > 0.0f ? g_dpiScale : 1.0f);
						if (clickY > kFieldTop - 20.0f) {
							ApplyMiss(clickX, clickY);
						}
					}
				}
			}
		}

		if (g_restartPending) {
			if (g_startDelayFrames > 0) {
				--g_startDelayFrames;
				for (int index = 0; index < g_targetCount; ++index) {
					TargetState& target = g_targets[static_cast<std::size_t>(index)];
					const Pose startPose = SamplePose(target, 0.0);
					target.facade->x = startPose.centerX - target.radius;
					target.facade->y = startPose.centerY - target.radius;
					target.facade->translateX = startPose.translateX;
					target.facade->translateY = startPose.translateY;
					target.facade->scale = startPose.scale;
					target.facade->rotate = startPose.rotate;
				}
			}
			else {
				int started = 0;
				while (g_restartCursor < g_targetCount && started < kStartsPerFrame) {
					TargetState& target = g_targets[static_cast<std::size_t>(g_restartCursor)];
					StartTargetCycle(g_restartCursor, g_resumeMode ? target.phase : 0.0,
						target.duration, g_resumeMode);
					++g_restartCursor;
					++started;
				}
				if (g_restartCursor >= g_targetCount) {
					g_restartPending = false;
					g_resumeMode = false;
				}
			}
		}

		float maxDelta = 0.0f;
		TargetState& first = g_targets[0];
		const float firstX = static_cast<float>(first.facade->x) + first.radius + static_cast<float>(first.facade->translateX);
		const float firstY = static_cast<float>(first.facade->y) + first.radius + static_cast<float>(first.facade->translateY);
		static float previousX = firstX;
		static float previousY = firstY;
		if (g_initialized) {
			const float dx = firstX - previousX;
			const float dy = firstY - previousY;
			maxDelta = std::sqrt(dx * dx + dy * dy);
		}
		previousX = firstX;
		previousY = firstY;

		for (int index = 0; index < g_targetCount; ++index) {
			TargetState& target = g_targets[static_cast<std::size_t>(index)];
			// 幽灵拖尾位置每 10 帧更新一次：按 id 错峰重录缓存（每帧 ~6 个目标），
			// 其余帧只做平移重放；避免 64 目标同帧重录造成尖峰。
			if (((g_frameIndex + static_cast<uint64_t>(index)) % 10) == 0
				&& target.facade != nullptr && target.facade->Component() != nullptr) {
				target.facade->Component()->MarkContentChanged();
			}
			if (target.flashing && now >= target.flashUntil) {
				target.flashing = false;
				target.facade->borderColor = g_themeAccent;
			}
			if (target.plusActive && target.plus != nullptr) {
				const float centerX = static_cast<float>(target.facade->x) + target.radius
					+ static_cast<float>(target.facade->translateX);
				const float centerY = static_cast<float>(target.facade->y) + target.radius
					+ static_cast<float>(target.facade->translateY);
				target.plus->x = centerX + target.radius + 4.0f;
				target.plus->y = centerY - 12.0f;
			}
		}

		if (g_traceFrameLines) {
			Trace("f t={} dt={} active={} over={} hits={} count={} traj={} d0={:.1f}\n",
				now - g_startTick, g_frameDeltas.empty() ? 0 : static_cast<int>(g_frameDeltas.back()),
				ui::AnimationRuntime::Instance().ActiveCount(), host.OverBudgetFrameCount(),
				g_hits, g_targetCount, TrajectoryTraceName(g_trajectory), maxDelta);
		}
		{
			// R15/命中取证固定看 id=0：当前中心（含视觉 translate）+ 物理像素坐标 + 边框色。
			TargetState& firstTarget = g_targets[0];
			if (firstTarget.active) {
				const float cx = static_cast<float>(firstTarget.facade->x) + firstTarget.radius
					+ static_cast<float>(firstTarget.facade->translateX);
				const float cy = static_cast<float>(firstTarget.facade->y) + firstTarget.radius
					+ static_cast<float>(firstTarget.facade->translateY);
				Trace("frame t={} id=0 cx={:.1f} cy={:.1f} r={:.1f} cxp={} cyp={} rp={} border=#{:06X} hits={} cycle={} durMs={:.0f} active={}\n",
					now - g_startTick, cx, cy, firstTarget.radius,
					static_cast<int>(cx * g_dpiScale + 0.5f), static_cast<int>(cy * g_dpiScale + 0.5f),
					static_cast<int>(firstTarget.radius * g_dpiScale + 0.5f),
					ColorHex(static_cast<D2D1_COLOR_F>(firstTarget.facade->borderColor)),
					g_hits, firstTarget.cycleIndex, firstTarget.duration * 1000.0,
					ui::AnimationRuntime::Instance().ActiveCount());
			}
		}

		if (g_traceTargets) {
			for (int index = 0; index < g_targetCount; ++index) {
				TargetState& target = g_targets[static_cast<std::size_t>(index)];
				const float centerX = static_cast<float>(target.facade->x) + target.radius
					+ static_cast<float>(target.facade->translateX);
				const float centerY = static_cast<float>(target.facade->y) + target.radius
					+ static_cast<float>(target.facade->translateY);
				Trace("p id={} t={} cx={:.1f} cy={:.1f} scale={:.2f}\n",
					index, now - g_startTick, centerX, centerY,
					static_cast<float>(target.facade->scale));
			}
		}
	}

	void LogPerf() {
		if (g_host == nullptr) {
			return;
		}
		std::vector<double> sorted;
		const std::size_t skip = (std::min)(static_cast<std::size_t>(45), g_frameDeltas.size());
		sorted.assign(g_frameDeltas.begin() + static_cast<std::ptrdiff_t>(skip), g_frameDeltas.end());
		std::sort(sorted.begin(), sorted.end());
		const auto percentile = [&sorted](double ratio) {
			if (sorted.empty()) {
				return 0.0;
			}
			const std::size_t index = (std::min)(sorted.size() - 1,
				static_cast<std::size_t>(ratio * static_cast<double>(sorted.size())));
			return sorted[index];
		};
		const double p50 = percentile(0.50);
		int dropped = 0;
		for (double delta : sorted) {
			if (delta > p50 * 1.5) {
				++dropped;
			}
		}
		const double dropRate = sorted.empty() ? 0.0
			: static_cast<double>(dropped) / static_cast<double>(sorted.size());
		const uint64_t overBudget = g_host->OverBudgetFrameCount() >= g_overBaseline
			? g_host->OverBudgetFrameCount() - g_overBaseline : 0;
		Trace("perf frames={} p50={:.3f} p99={:.3f} drop={} dropRate={:.4f} firstMs={:.2f} peakMs={:.2f} wallPeakMs={:.2f} over={} activeTracks={}\n",
			sorted.size(), p50, percentile(0.99), dropped, dropRate,
			g_host->FirstFrameDrawMs(), g_host->MaxFrameDrawMs(), g_host->MaxFrameWallMs(),
			overBudget, ui::AnimationRuntime::Instance().ActiveCount());
	}

} // namespace

int main() {
	fusion::platform::UiWindowConfig config;
	config.title = L"ui_target_range · 6 trajectories";
	config.logicalWidth = static_cast<int>(kWindowWidth);
	config.logicalHeight = static_cast<int>(kWindowHeight);
	config.resizable = false;
	config.showDiagnostics = false;

	if (const char* trajectory = std::getenv("FUSION_TARGET_TRAJECTORY")) {
		g_trajectory = ParseTrajectory(trajectory);
	}
	else {
		g_trajectory = Trajectory::Lissajous;
	}
	if (const char* count = std::getenv("FUSION_TARGET_COUNT")) {
		g_targetCount = (std::clamp)(std::atoi(count), 8, kMaxTargets);
	}
	g_traceTargets = std::getenv("FUSION_TARGET_TRACE_TARGETS") != nullptr;
	g_autoPause = std::getenv("FUSION_TARGET_AUTOPAUSE") != nullptr;
	g_disableDespawn = std::getenv("FUSION_TARGET_NO_DESPAWN") != nullptr;
	g_infiniteLoop = std::getenv("FUSION_TARGET_INFINITE") != nullptr;
	const bool initialReduced = std::getenv("FUSION_REDUCED_MOTION") != nullptr;
	g_reducedWanted.store(initialReduced, std::memory_order_release);
	if (const char* ghostFlag = std::getenv("FUSION_TARGET_GHOSTS")) {
		g_ghostsEnabled = std::string_view(ghostFlag) != "0";
	}
	g_ghostWanted.store(g_ghostsEnabled, std::memory_order_release);
	if (const char* frames = std::getenv("FUSION_TARGET_TRACE_FRAME_LINES")) {
		g_traceFrameLines = std::string_view(frames) != "0";
	}

	fusion::platform::UiWindowHooks hooks;
	hooks.onCreated = [](HWND hwnd) {
		g_hwnd = hwnd;
		const UINT dpi = GetDpiForWindow(hwnd);
		g_dpiScale = dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
		Trace("window hwnd=0x{:X} dpi={} scale={:.2f}\n", reinterpret_cast<std::uintptr_t>(hwnd), dpi, g_dpiScale);
	};
	hooks.windowProc = [](HWND, UINT msg, WPARAM, LPARAM lParam, LRESULT&) {
		if (msg == WM_LBUTTONUP) {
			const int x = GET_X_LPARAM(lParam);
			const int y = GET_Y_LPARAM(lParam);
			g_clickTick.store(GetTickCount64(), std::memory_order_release);
			g_clickX.store(x, std::memory_order_release);
			g_clickY.store(y, std::memory_order_release);
			g_clickSeq.fetch_add(1, std::memory_order_acq_rel);
			Trace("click t={} x={} y={}\n", GetTickCount64() - g_startTick, x, y);
		}
		return false;
	};
	hooks.onFrame = [](fusion::ui::UiHost& host) { Frame(host); };
	hooks.wantsFrame = [] { return true; };
	// 连续动画由 AnimationRuntime 的帧请求驱动；不要无条件 wantsFrame=true——
	// 平台对“自报要帧”的路径按 16ms 粗等待，实测 p99 会翻到 32ms；动画请求路径
	// 走 NextScheduledFrame 的 1ms 等待，p99 稳定在 18ms 内。
	hooks.wantsFrame = [] { return false; };
	hooks.onShutdown = [] { LogPerf(); };

	ui::App app(config, std::move(hooks));
	const ui::Theme theme = app.theme;
	g_themeAccent = theme.accentColor;
	g_themeSurface = theme.surfaceColor;
	g_themeText = theme.textColor;

	auto& root = app.Root(ui::Column{ .gap = 8, .padding = 20 });
	auto& hud = root.Add<ui::TextBlock>({ .text = L"命中 0", .fontSize = 20, .bold = true });
	hud.accentColor = theme.textColor;
	auto& status = root.Add<ui::TextBlock>({ .text = L"轨迹 Lissajous · 目标 8 · 4.0s", .fontSize = 13 });
	status.accentColor = theme.mutedTextColor;

	auto& controls = root.Add(ui::Row{ .gap = 12 });
	std::vector<std::wstring> trajectoryItems;
	trajectoryItems.push_back(TrajectoryName(g_trajectory));
	for (const wchar_t* name : { L"Lissajous", L"Bounce", L"Figure-8", L"Spiral", L"PingPong", L"Steps" }) {
		if (std::wstring(name) != trajectoryItems.front()) {
			trajectoryItems.emplace_back(name);
		}
	}
	auto& trajectoryCombo = controls.Add<ui::ComboBox>({ .items = trajectoryItems });
	trajectoryCombo.preferredWidth = 170.0f;
	trajectoryCombo.OnInput([](std::wstring_view value) {
		g_pendingTrajectory.store(static_cast<int>(ParseTrajectoryText(value)));
	});
	std::vector<std::wstring> countItems{ std::to_wstring(g_targetCount) };
	for (int candidate : { 8, 16, 32, 64 }) {
		if (candidate != g_targetCount) {
			countItems.push_back(std::to_wstring(candidate));
		}
	}
	auto& countCombo = controls.Add<ui::ComboBox>({ .items = countItems });
	countCombo.preferredWidth = 100.0f;
	countCombo.OnInput([](std::wstring_view value) {
		g_pendingCount.store(ParseCountText(value));
	});
	auto& controls2 = root.Add(ui::Row{ .gap = 12 });
	auto& reduced = controls2.Add<ui::Checkbox>({ .text = L"reduced-motion", .checked = initialReduced });
	reduced.preferredWidth = 150.0f;
	reduced.OnChanged([](bool checked) { g_reducedWanted.store(checked, std::memory_order_release); });
	auto& ghosts = controls2.Add<ui::Checkbox>({ .text = L"幽灵拖尾", .checked = g_ghostsEnabled });
	ghosts.preferredWidth = 120.0f;
	ghosts.OnChanged([](bool checked) { g_ghostWanted.store(checked, std::memory_order_release); });
	g_pauseButton = &controls2.Add<ui::Button>({ .text = L"暂停" });
	g_pauseButton->preferredWidth = 84.0f;
	g_pauseButton->OnClick([] { g_pauseWanted.store(true, std::memory_order_release); });
	auto& resetButton = controls2.Add<ui::Button>({ .text = L"重置" });
	resetButton.preferredWidth = 84.0f;
	resetButton.OnClick([] { g_resetWanted.store(true, std::memory_order_release); });

	// 目标与 "+1" 放独立控件 Layer（root 里会被 Arrange 覆盖 x/y）。
	ui::Layer& targetLayer = app.CreateLayer(ui::LayerOptions{ .width = kWindowWidth, .height = kWindowHeight, .z = 1 });
	if (std::getenv("FUSION_TARGET_HIDE_LAYER") != nullptr) {
		targetLayer.visible = false;
	}

	const float radius = g_targetCount <= 8 ? 24.0f
		: (g_targetCount <= 16 ? 17.0f : (g_targetCount <= 32 ? 13.0f : 10.0f));
	const int columns = static_cast<int>(std::ceil(std::sqrt(static_cast<float>(g_targetCount) * 1.5f)));
	const int rows = (g_targetCount + columns - 1) / columns;

	for (int index = 0; index < kMaxTargets; ++index) {
		TargetState& state = g_targets[static_cast<std::size_t>(index)];
		state.index = index;
		state.seed = static_cast<float>(index) * 0.137f;
		state.radius = radius;
		const int column = index % columns;
		const int row = index / columns;
		state.baseX = kFieldLeft + (static_cast<float>(column) + 0.5f) * (kFieldWidth / static_cast<float>(columns));
		state.baseY = kFieldTop + (static_cast<float>(row) + 0.5f) * (kFieldHeight / static_cast<float>(rows));
		state.ampX = (std::max)(18.0f, (kFieldWidth / static_cast<float>(columns)) * 0.34f);
		state.ampY = (std::max)(14.0f, (kFieldHeight / static_cast<float>(rows)) * 0.34f);

		D2D1_COLOR_F fill = theme.accentColor;
		fill.a = 0.16f;
		auto& facade = targetLayer.Add<TargetFacade>({
			.diameter = radius * 2.0f, .fill = fill, .border = theme.accentColor });
		facade.floatingLane = true;
		facade.bounds = D2D1::RectF(state.baseX - radius, state.baseY - radius,
			state.baseX + radius, state.baseY + radius);
		state.facade = &facade;
		facade.ghostOpacity = g_ghostsEnabled ? 0.18f : 0.0f;
		facade.OnHit([index] { HandleHit(index); });

		auto& plus = targetLayer.Add<ui::TextBlock>({ .text = L"+1", .fontSize = 16, .bold = true });
		plus.accentColor = ui::rgb(0xC42B1C);
		plus.opacity = 0.0f;
		plus.bounds = D2D1::RectF(-1000.0f, -1000.0f, -960.0f, -980.0f);
		plus.floatingLane = true;
		state.plus = &plus;
	}

	g_hud = &hud;
	g_status = &status;
	LayoutTargets(g_targetCount);

	const int code = app.Run();
	Trace("exit code={}\n", code);
	return code;
}

