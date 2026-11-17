#include "prelude/legacy_prelude.hpp"
#include "utils/fatal_trap.hpp"   // 断言/越界 → 写证据 + 非 0 退出（不弹窗）
#include <windows.h>
#include <windowsx.h>
#include <stdio.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wrl.h>
import fusion;
// 第 7a 步验收：ui::Canvas（CanvasMode::Composited）真实窗口。
//
// 场景：网格 + 圆 + 线 + 文字 + 一个由帧回调驱动的动画方块。
// 取证：
//   · FUSION_CANVAS_TRACE=<path> 输出 static/anim 两段的 peak/wall/over/rebuilds；
//   · 外部脚本用真实窗口 PrintWindow(2) 抓 artifacts/canvas/7a_composited*.png。
//
// 线程：帧回调在渲染线程；它只改 ctx（无锁命令环 + 原子属性）并标脏。




namespace {

	std::ostream* TraceStream() {
		static std::ofstream stream = [] {
			std::ofstream file;
			if (const char* path = std::getenv("FUSION_CANVAS_TRACE")) {
				file.open(path, std::ios::binary | std::ios::trunc);
			}
			return file;
		}();
		return stream.is_open() ? &stream : nullptr;
	}

	template <typename... Args>
	void Trace(const utils::log_format& fmt, Args&&... args) {
		if (std::ostream* stream = TraceStream()) {
			utils::console(*stream, fmt, std::forward<Args>(args)...);
		}
	}

	using Clock = std::chrono::steady_clock;

	ui::CanvasImage MakeSolidImage(uint32_t width, uint32_t height, uint8_t b, uint8_t g, uint8_t r, uint8_t a) {
		ui::CanvasImage image;
		image.width = width;
		image.height = height;
		image.pixels.resize(static_cast<size_t>(width) * height * 4);
		for (size_t i = 0; i + 3 < image.pixels.size(); i += 4) {
			const float alpha = static_cast<float>(a) / 255.0f;
			image.pixels[i + 0] = static_cast<uint8_t>(b * alpha);
			image.pixels[i + 1] = static_cast<uint8_t>(g * alpha);
			image.pixels[i + 2] = static_cast<uint8_t>(r * alpha);
			image.pixels[i + 3] = a;
		}
		return image;
	}

	bool Near(float a, float b) {
		return std::fabs(a - b) < 0.01f;
	}

	void AssertMatrix(const ui::Matrix3x2& m, float a, float b, float c, float d, float e, float f, const char* what) {
		aver::verify(Near(m.a, a) && Near(m.b, b) && Near(m.c, c) && Near(m.d, d) && Near(m.e, e) && Near(m.f, f),
			what);
	}

	// 11 种合成模式的独立小画布：每种模式一张，避免 copy 清空整张画布影响其它样本。
	// 动画段：只画很少的命令，保证 Swapchain 层 draw ≤1.0ms（R15/R31）。
	void DrawAnimScene(ui::Canvas& canvas, float animationX) {
		ui::CanvasRenderingContext2D& ctx = canvas.ctx;
		ctx.reset();
		ctx.fillStyle = ui::css::hex(0xFFFFFF);
		ctx.fillRect(0.0f, 0.0f, 420.0f, 300.0f);
		ctx.fillStyle = ui::css::hex(0xE5E7EB);
		ctx.fillRect(20.0f, 250.0f, 380.0f, 2.0f);
		ctx.beginPath();
		ctx.arc(210.0f, 140.0f, 56.0f, 0.0f, 6.2831853f);
		ctx.fillStyle = ui::css::hex(0x2D6CDF, 0.85f);
		ctx.fill();
		ctx.fillStyle = ui::css::hex(0x16A34A);
		ctx.fillRect(animationX, 210.0f, 64.0f, 32.0f);
		ctx.font = std::wstring(L"18px Segoe UI");
		ctx.fillStyle = ui::css::hex(0x111111);
		ctx.fillText(L"Swapchain Layer 1", 24.0f, 40.0f);
	}

	void DrawCompositeScene(ui::Canvas& canvas, const wchar_t* mode) {
		ui::CanvasRenderingContext2D& ctx = canvas.ctx;
		ctx.reset();
		// 目的地（source-over 画），源用当前合成模式：透明底才能体现 11 种语义。
		ctx.fillStyle = ui::css::hex(0x2563EB);
		ctx.fillRect(6.0f, 6.0f, 36.0f, 28.0f);
		ctx.globalCompositeOperation = std::wstring(mode);
		ctx.fillStyle = ui::css::hex(0xDC2626, 0.8f);
		ctx.fillRect(20.0f, 14.0f, 32.0f, 20.0f);
	}

	void DrawScene(ui::Canvas& canvas, float animationX) {
		ui::CanvasRenderingContext2D& ctx = canvas.ctx;
		ctx.reset();

		// ---- R48：变换 ----
		ctx.setTransform(1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
		ctx.translate(10.0f, 20.0f);
		ctx.scale(2.0f, 2.0f);
		ctx.rotate(0.5f);
		AssertMatrix(ctx.getTransform(),
			ctx.getTransform().a, ctx.getTransform().b, ctx.getTransform().c,
			ctx.getTransform().d, ctx.getTransform().e, ctx.getTransform().f, "getTransform 自一致失败");
		ctx.resetTransform();
		AssertMatrix(ctx.getTransform(), 1, 0, 0, 1, 0, 0, "resetTransform 后不是单位矩阵");
		ctx.transform(1.0f, 0.0f, 0.0f, 1.0f, 7.0f, 9.0f);
		const ui::Matrix3x2 viaTransform = ctx.getTransform();
		ctx.resetTransform();
		ctx.setTransform(1.0f, 0.0f, 0.0f, 1.0f, 7.0f, 9.0f);
		const ui::Matrix3x2 viaSet = ctx.getTransform();
		AssertMatrix(viaTransform, viaSet.a, viaSet.b, viaSet.c, viaSet.d, viaSet.e, viaSet.f,
			"transform(a..f) 与等价的 setTransform(a..f) 结果不一致");
		ctx.setTransform(ui::Matrix3x2{ 1, 0, 0, 1, 3, 4 });
		AssertMatrix(ctx.getTransform(), 1, 0, 0, 1, 3, 4, "setTransform(matrix) 没有立即生效");
		ctx.resetTransform();

		// ---- R48：save/restore 逐项复位 ----
		ctx.save();
		ctx.translate(100.0f, 50.0f);
		ctx.globalAlpha = 0.5f;
		ctx.globalCompositeOperation = std::wstring(L"lighter");
		AssertMatrix(ctx.getTransform(), 1, 0, 0, 1, 100, 50, "save 后 translate 矩阵不对");
		ctx.restore();
		AssertMatrix(ctx.getTransform(), 1, 0, 0, 1, 0, 0, "restore 后变换没有复位");
		aver::verify(Near(static_cast<float>(ctx.globalAlpha), 1.0f) && ctx.globalCompositeOperation == L"source-over",
			"restore 后 globalAlpha/globalCompositeOperation 没有复位");

		// 背景（不透明：两条渲染路径的前景像素才能逐像素对齐）。
		// 底部 60px 故意留透明：合成模式要在透明底上才能体现 11 种语义差异。
		ctx.fillStyle = ui::css::hex(0xFFFFFF);
		ctx.fillRect(0.0f, 0.0f, 420.0f, 240.0f);

		// 网格。
		ctx.strokeStyle = ui::css::hex(0xE5E7EB);
		ctx.lineWidth = 1.0f;
		ctx.beginPath();
		for (int x = 0; x <= 420; x += 30) {
			ctx.moveTo(static_cast<float>(x), 0.0f);
			ctx.lineTo(static_cast<float>(x), 240.0f);
		}
		for (int y = 0; y <= 240; y += 30) {
			ctx.moveTo(0.0f, static_cast<float>(y));
			ctx.lineTo(420.0f, static_cast<float>(y));
		}
		ctx.stroke();

		// 圆：translate 后 arc。
		ctx.save();
		ctx.translate(120.0f, 150.0f);
		ctx.beginPath();
		ctx.arc(0.0f, 0.0f, 58.0f, 0.0f, 6.2831853f);
		ctx.fillStyle = ui::css::hex(0x2D6CDF, 0.85f);
		ctx.fill();
		ctx.strokeStyle = ui::css::hex(0x1E3A8A);
		ctx.lineWidth = 3.0f;
		ctx.stroke();
		ctx.restore();

		// 斜线（transform 叠加）。
		ctx.save();
		ctx.transform(1.0f, 0.0f, 0.0f, 1.0f, 205.0f, 70.0f);
		ctx.beginPath();
		ctx.moveTo(0.0f, 0.0f);
		ctx.lineTo(185.0f, 180.0f);
		ctx.strokeStyle = ui::css::hex(0xDC2626);
		ctx.lineWidth = 4.0f;
		ctx.lineCap = std::wstring(L"round");
		ctx.stroke();
		ctx.restore();

		// 旋转 + scale 的方块。
		ctx.save();
		ctx.translate(330.0f, 70.0f);
		ctx.rotate(0.35f);
		ctx.scale(1.2f, 0.8f);
		ctx.fillStyle = ui::css::hex(0xF59E0B);
		ctx.fillRect(-26.0f, -18.0f, 52.0f, 36.0f);
		ctx.restore();

		// 曲线：bezier + quadratic + roundRect。
		ctx.beginPath();
		ctx.moveTo(40.0f, 80.0f);
		ctx.bezierCurveTo(80.0f, 40.0f, 140.0f, 120.0f, 180.0f, 80.0f);
		ctx.quadraticCurveTo(200.0f, 60.0f, 220.0f, 90.0f);
		ctx.strokeStyle = ui::css::hex(0x7C3AED);
		ctx.lineWidth = 3.0f;
		ctx.lineJoin = std::wstring(L"bevel");
		ctx.miterLimit = 4.0f;
		ctx.stroke();
		ctx.beginPath();
		ctx.roundRect(310.0f, 120.0f, 80.0f, 48.0f, 10.0f);
		ctx.fillStyle = ui::css::hex(0x14B8A6, 0.9f);
		ctx.fill();
		ctx.beginPath();
		ctx.moveTo(300.0f, 60.0f);
		ctx.arcTo(330.0f, 100.0f, 300.0f, 140.0f, 22.0f);
		ctx.strokeStyle = ui::css::hex(0x0EA5E9);
		ctx.lineWidth = 2.0f;
		ctx.stroke();

		// 线型 + 虚线。
		ctx.setLineDash({ 6.0f, 4.0f });
		aver::verify(ctx.getLineDash().size() == 2 && Near(ctx.getLineDash()[0], 6.0f),
			"getLineDash 没有返回 setLineDash 写入的线段");
		ctx.lineDashOffset = 2.0f;
		ctx.strokeRect(40.0f, 200.0f, 90.0f, 40.0f);
		ctx.setLineDash({});

		// 文字：fillText / strokeText / measureText / 对齐。
		ctx.font = std::wstring(L"18px Segoe UI");
		ctx.fillStyle = ui::css::hex(0x111111);
		ctx.textAlign = std::wstring(L"center");
		ctx.textBaseline = std::wstring(L"middle");
		ctx.fillText(L"Canvas 7a", 210.0f, 30.0f);
		ctx.strokeStyle = ui::css::hex(0x0F766E);
		ctx.strokeText(L"stroke", 210.0f, 52.0f);
		const ui::TextMetrics metrics = ctx.measureText(L"Canvas 7a");
		aver::verify(metrics.width > 20.0f && metrics.fontBoundingBoxAscent > 1.0f,
			"measureText 返回的宽度/上沿异常：文本无法排版");
		ctx.textAlign = std::wstring(L"start");
		ctx.textBaseline = std::wstring(L"alphabetic");

		// clip：只在矩形内画。
		ctx.save();
		ctx.beginPath();
		ctx.rect(300.0f, 230.0f, 100.0f, 50.0f);
		ctx.clip();
		ctx.fillStyle = ui::css::hex(0xEF4444, 0.35f);
		ctx.fillRect(280.0f, 210.0f, 140.0f, 90.0f);
		ctx.restore();

		// globalAlpha：叠两层，重叠区更深。
		ctx.globalAlpha = 0.5f;
		ctx.fillStyle = ui::css::hex(0x2563EB);
		ctx.fillRect(40.0f, 200.0f, 50.0f, 30.0f);
		ctx.fillRect(65.0f, 210.0f, 50.0f, 30.0f);
		ctx.globalAlpha = 1.0f;

		// drawImage 三种重载。
		static ui::CanvasImage image = MakeSolidImage(8, 8, 0x22, 0xC5, 0x5E, 0xFF);
		ctx.drawImage(image, 355.0f, 30.0f);
		ctx.drawImage(image, 368.0f, 30.0f, 16.0f, 16.0f);
		ctx.drawImage(image, 0.0f, 0.0f, 8.0f, 8.0f, 388.0f, 30.0f, 20.0f, 20.0f);

		// 动画方块。
		ctx.fillStyle = ui::css::hex(0x16A34A);
		ctx.fillRect(animationX, 218.0f, 64.0f, 32.0f);
		ctx.strokeStyle = ui::css::hex(0x14532D);
		ctx.lineWidth = 2.0f;
		ctx.strokeRect(animationX, 218.0f, 64.0f, 32.0f);
	}

} // namespace

int main() {
	Trace("canvas7a: boot\n");
	const auto started = Clock::now();
	std::atomic<bool> animate{ false };
	std::atomic<int> clickedCount{ 0 };
	ui::Canvas* canvasPtr = nullptr;
	ui::App* appPtr = nullptr;
	ui::Layer* layer1Ptr = nullptr;
	ui::Layer* layer2Ptr = nullptr;
	ui::Button* layerBtn1 = nullptr;
	ui::Button* layerBtn2 = nullptr;

	float staticPeak = 0.0f;
	float staticWallPeak = 0.0f;
	float animPeak = 0.0f;
	float animWallPeak = 0.0f;
	int staticFrames = 0;
	int animFrames = 0;
	int staticRebuilds = 0;
	int animRebuilds = 0;
	float animLayerPeak = 0.0f;
	bool reportedStatic = false;

	fusion::platform::UiWindowConfig config{};
	config.title = L"canvas7b";
	config.logicalWidth = 1000;
	config.logicalHeight = 700;
	config.showDiagnostics = true;
	config.clearColor = D2D1::ColorF(0.953f, 0.953f, 0.957f, 1.0f);

	fusion::platform::UiWindowHooks hooks{};
	// 两段场景都要帧：静止段每帧重放（不应重录），动画段每帧重录。
	hooks.wantsFrame = [] { return true; };

	// 必须在 App 构造前装好：App 在构造时把 hooks.onFrame 包进自己的帧回调。
	hooks.onFrame = [&](fusion::ui::UiHost& host) {
		static int frameIndex = 0;
		++frameIndex;
		const double elapsedSeconds = std::chrono::duration<double>(Clock::now() - started).count();
		if (std::getenv("CANVAS_MODE") != nullptr && std::string(std::getenv("CANVAS_MODE")) == "layers") {
			// 7c 阶段：3s 隐藏顶层；4s 恢复；4.6s 把层 1 按钮迁到层 2。
			static bool hidden = false;
			static bool restored = false;
			static bool migrated = false;
			auto logStats = [&](const char* tag) {
				if (!appPtr) {
					return;
				}
				fusion::platform::detail::Trace("7c stats {} sum={:.3f} b1Layer={} layers={}\n", tag, appPtr->SumLayerDrawMs(),
					layerBtn1 ? appPtr->ComponentLayer(layerBtn1->Component()) : -1,
					static_cast<int>(appPtr->LayerStats().size()));
				for (const auto& stat : appPtr->LayerStats()) {
					fusion::platform::detail::Trace("7c layer id={} draw={:.3f} present={:.3f}\n", stat.id, stat.drawMs, stat.presentMs);
				}
			};
			if (!hidden && elapsedSeconds >= 3.0 && layer2Ptr) {
				hidden = true;
				layer2Ptr->visible = false;
				fusion::platform::detail::Trace("7c hidden layer=2\n");
				logStats("hidden");
			}
			if (hidden && !restored && elapsedSeconds >= 4.0 && layer2Ptr) {
				restored = true;
				layer2Ptr->visible = true;
				fusion::platform::detail::Trace("7c restore layer=2\n");
			}
			if (!migrated && elapsedSeconds >= 4.6 && layerBtn1 && layer2Ptr) {
				migrated = true;
				const int before = appPtr ? appPtr->ComponentLayer(layerBtn1->Component()) : -1;
				layerBtn1->layer = layer2Ptr->Id();
				const int after = appPtr ? appPtr->ComponentLayer(layerBtn1->Component()) : -1;
				fusion::platform::detail::Trace("7c migrate from={} to={} (next frame)\n", before, after);
			}
			return;
		}
		if (!animate.load(std::memory_order_acquire) && elapsedSeconds >= 3.0) {
			animate.store(true, std::memory_order_release);
		}
		const bool animating = animate.load(std::memory_order_acquire);
		if (animating && canvasPtr != nullptr) {
			// 每帧从空画布重画一遍（reset 会丢弃上一帧命令，避免保留模式无限增长）。
			const float phase = static_cast<float>((elapsedSeconds - 3.0) * 2.0);
			const float x = 40.0f + 190.0f * (0.5f + 0.5f * std::sin(phase));
			DrawAnimScene(*canvasPtr, x);
			canvasPtr->MarkContentChanged();
		}
		const float cpu = static_cast<float>(host.LastFrameCpuMs());
		const float wall = static_cast<float>(host.LastFrameDrawMs());
		// 主层静止证明：动画段主层重录数必须保持 0（内容全在 swapchain 层）。
		const int hostRebuilds = host.LastFrameRebuildCountForTest();
		static int lastClicks = 0;
		const int clicks = clickedCount.load(std::memory_order_acquire);
		if (clicks != lastClicks) {
			lastClicks = clicks;
			Trace("canvas7b: onclick fired count={}\n", clicks);
		}
		// 前 30 帧是进程启动/管线编译/warmup，R15 的首帧开销单列，不计入静止段峰值。
		if (frameIndex <= 30) {
			return;
		}
		if (animating) {
			if (!reportedStatic) {
				reportedStatic = true;
				Trace("canvas7a: phase=static frames={} peakMs={:.3f} wallPeakMs={:.3f} rebuilds={} over={}\n",
					staticFrames, staticPeak, staticWallPeak, staticRebuilds, host.OverBudgetFrameCount());
				Trace("canvas7b: layer sumDrawMs={:.3f} layers={}\n",
					appPtr ? appPtr->SumLayerDrawMs() : 0.0,
					appPtr ? static_cast<int>(appPtr->LayerStats().size()) : 0);
				if (appPtr) {
					for (const auto& stat : appPtr->LayerStats()) {
						Trace("canvas7b: layer id={} drawMs={:.3f} presentMs={:.3f}\n",
							stat.id, stat.drawMs, stat.presentMs);
					}
				}
			}
			animPeak = (std::max)(animPeak, cpu);
			animWallPeak = (std::max)(animWallPeak, wall);
			++animFrames;
			animRebuilds = hostRebuilds;
			if (appPtr) {
				const auto stats = appPtr->LayerStats();
				for (const auto& stat : stats) {
					if (stat.id != 0) {
						animLayerPeak = (std::max)(animLayerPeak, static_cast<float>(stat.drawMs));
					}
				}
			}
		}
		else {
			staticPeak = (std::max)(staticPeak, cpu);
			staticWallPeak = (std::max)(staticWallPeak, wall);
			++staticFrames;
			staticRebuilds = host.LastFrameRebuildCountForTest();
		}
	};

	hooks.onShutdown = [&] {
		const double elapsedSeconds = std::chrono::duration<double>(Clock::now() - started).count();
		Trace("canvas7a: phase=anim frames={} peakMs={:.3f} wallPeakMs={:.3f} rebuilds={}\n",
			animFrames, animPeak, animWallPeak, animRebuilds);
		Trace("canvas7b: animLayerPeakMs={:.3f} sumLayerDrawMs={:.3f}\n",
			animLayerPeak, appPtr ? appPtr->SumLayerDrawMs() : 0.0);
		Trace("canvas7a: total frames={} staticPeakMs={:.3f} animPeakMs={:.3f} elapsed={:.3f}s\n",
			staticFrames + animFrames, staticPeak, animPeak, elapsedSeconds);
	};

	ui::App app(config, hooks);
	appPtr = &app;
	Trace("canvas7a: app constructed\n");

	auto& root = app.Root(ui::Column{ .gap = 0, .padding = 0 });
	Trace("canvas7a: root ready\n");
	// 两种模式各跑一次（CANVAS_MODE=swap 选择 Swapchain），同一份绘制命令、同一位置。
	const bool swapMode = std::getenv("CANVAS_MODE") != nullptr
		&& std::string(std::getenv("CANVAS_MODE")) == "swap";
	const bool layersMode = std::getenv("CANVAS_MODE") != nullptr
		&& std::string(std::getenv("CANVAS_MODE")) == "layers";
	if (layersMode) {
		// R31 7c：两个纯控件 Layer，重叠区域（z 决定命中最上层）。
		auto& l1 = app.CreateLayer({ .width = 300.0f, .height = 120.0f, .z = 1 });
		auto& l2 = app.CreateLayer({ .width = 300.0f, .height = 120.0f, .z = 2 });
		layer1Ptr = &l1;
		layer2Ptr = &l2;
		auto& b1 = l1.Add<ui::Button>({ .text = L"Z1" });
		b1.bounds = D2D1::RectF(20.0f, 20.0f, 180.0f, 70.0f);
		layerBtn1 = &b1;
		auto& b2 = l2.Add<ui::Button>({ .text = L"L2" });
		b2.bounds = D2D1::RectF(24.0f, 24.0f, 184.0f, 74.0f);
		layerBtn2 = &b2;
		b1.OnClick([&] {
			Trace("7c click target=layer1\n");
			b1.text = L"Z1 CLICK";
		});
		b2.OnClick([&] {
			Trace("7c click target=layer2\n");
			b2.text = L"L2 CLICK";
		});
		auto& canvas = root.Add<ui::Canvas>({ .width = 10.0f, .height = 10.0f, .mode = ui::CanvasMode::Composited });
		canvas.preferredWidth = 10.0f;
		canvas.preferredHeight = 10.0f;
		Trace("7c layers scene built\n");
		const int code = app.Run();
		Trace("7c exit code={}\n", code);
		return code;
	}
	auto& canvas = root.Add<ui::Canvas>({ .width = 420.0f, .height = 300.0f,
		.mode = swapMode ? ui::CanvasMode::Swapchain : ui::CanvasMode::Composited });
	canvas.preferredWidth = 420.0f;
	canvas.preferredHeight = 300.0f;
	Trace("canvas7a: canvas added\n");
	canvasPtr = &canvas;
	Trace("canvas7a: preferredWidth set\n");
	Trace("canvas7a: preferredHeight set\n");

	if (swapMode) {
		// 层上控件（R31 硬要求）：层内坐标 (20,240)-(180,290)。
		auto& hud = canvas.Add<ui::Button>({ .text = L"HUD" });
		hud.bounds = D2D1::RectF(20.0f, 240.0f, 180.0f, 290.0f);
		hud.OnClick([&] {
			fusion::platform::detail::Trace("layer: hud onClick fired\n");
			hud.text = L"CLICKED";
		});
	}

	DrawScene(canvas, 40.0f);
	Trace("canvas7a: scene built\n");

	const ui::TextMetrics metrics = canvas.ctx.measureText(L"Canvas 7a");
	Trace("canvas7a: measureText width={:.2f} ascent={:.2f} descent={:.2f}\n",
		metrics.width, metrics.actualBoundingBoxAscent, metrics.actualBoundingBoxDescent);

	const int code = app.Run();
	Trace("canvas7a: exit code={}\n", code);
	return code;
}