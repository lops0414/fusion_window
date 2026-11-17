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
// R31/R26 数值探针：AnimationRuntime 按宿主分区。
//
// 说明：平台层目前是**进程级单窗口**（`ui_window.hpp:350 StatePtr()` 静态 WindowState、
// `UiWindowLoop::Instance()` 单例），同进程第二个真实 App 窗口会踩同一份平台状态
// （实测 0xC0000409/断言）。因此本探针改为在**同一进程内验证分区本身**：
//   两个 AnimationRuntime 实例 + 各自 UIAnimationSystem，各自跑 300ms 动画；
//   都出现 >=3 个中间值且单调；B Unbind 只清自己的 tracks（A 的 ActiveCount>0），
//   A 继续推进 >=0.5s。真实双窗口的验收被平台单例挡住，已在报告里单列。
//
// 落 artifacts/selftest/multi_app.txt。不截图、不注入鼠标。



namespace {

	struct RuntimeProbe {
		fusion::ui::UIAnimationSystem system;
		ui::AnimationRuntime runtime;
		float storage = 0.0f;
		ui::Property<float> value = ui::Property<float>(
			[this] { return storage; },
			[this](float v) { storage = v; });
		std::unique_ptr<ui::Animation> animation;
		int midSamples = 0;
		int frames = 0;
		bool monotonic = true;
		float prev = -1.0f;
	};

	void Tick(RuntimeProbe& probe) {
		{
			ui::AnimationRuntime::ScopedCurrentRuntime scope(&probe.runtime);
			probe.runtime.Pump();
		}
		probe.runtime.DispatchFrameEnd();
		++probe.frames;
		const float v = probe.value;
		if (v > 0.02f && v < 0.98f) {
			++probe.midSamples;
			if (probe.prev >= 0.0f && v + 0.001f < probe.prev) {
				probe.monotonic = false;
			}
		}
		if (v > 0.0f) {
			probe.prev = v;
		}
	}

	void Start(RuntimeProbe& probe, float duration, const wchar_t* /*tag*/) {
		ui::AnimationRuntime::ScopedCurrentRuntime scope(&probe.runtime);
		probe.value = 0.0f;
		probe.prev = -1.0f;
		probe.midSamples = 0;
		probe.animation = std::make_unique<ui::Animation>(
			ui::animate_for(nullptr, probe.value, { { 0.0f, 0.0f }, { 1.0f, 1.0f } },
				ui::Timing{ .duration = duration }));
	}

} // namespace

int main() {
	RuntimeProbe probeA;
	RuntimeProbe probeB;
	probeA.system.Initialize();
	probeB.system.Initialize();
	probeA.runtime.Bind(&probeA.system);
	probeB.runtime.Bind(&probeB.system);
	// Bind 只登记待发布代际；SetFrameRequest 才 release 发布 bindToken（见 backend 注释）。
	probeA.runtime.SetFrameRequest(&probeA, [](void*) {});
	probeB.runtime.SetFrameRequest(&probeB, [](void*) {});

	Start(probeA, 3.0, L"animA");
	Start(probeB, 3.0, L"animB");

	// 两边各自推进 ~1.2s（远大于 0.4s），采样中间值。
	for (int i = 0; i < 75; ++i) {
		Tick(probeA);
		Tick(probeB);
		std::this_thread::sleep_for(std::chrono::milliseconds(16));
	}
	const int aMid = probeA.midSamples;
	const int bMid = probeB.midSamples;
	const bool bothMonotonic = probeA.monotonic && probeB.monotonic;

	// B 退场：只清 B 自己的 tracks；A 必须仍然存活并继续推进 >=0.5s。
	const auto closeBStart = std::chrono::steady_clock::now();
	(void)probeB.runtime.Unbind();
	const long long closeBms = static_cast<long long>(
		std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - closeBStart).count());
	const size_t bActiveAfter = probeB.runtime.ActiveCount();
	const size_t aActiveAfter = probeA.runtime.ActiveCount();

	Start(probeA, 1.0, L"animA2");
	const int aMidBefore = probeA.midSamples;
	float lastA = probeA.value;
	int surviveSamples = 0;
	for (int i = 0; i < 40; ++i) {   // 40 * 16ms = 640ms > 0.5s
		Tick(probeA);
		if (probeA.value > 0.02f && probeA.value < 0.98f) {
			++surviveSamples;
		}
		lastA = probeA.value;
		std::this_thread::sleep_for(std::chrono::milliseconds(16));
	}
	const bool surviveA = surviveSamples >= 3 && lastA > 0.05f;
	const auto closeAStart = std::chrono::steady_clock::now();
	(void)probeA.runtime.Unbind();
	const long long closeAms = static_cast<long long>(
		std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - closeAStart).count());

	const bool pass = aMid >= 3 && bMid >= 3 && bothMonotonic
		&& bActiveAfter == 0 && aActiveAfter > 0 && surviveA
		&& closeAms < 2000 && closeBms < 2000;
	const std::string line = std::format(
		"two_runtimes animA_mid={} animB_mid={} surviveA={} surviveSamples={} aActiveAfterB={} bActiveAfterB={} closeA_ms={} closeB_ms={} twoWindows=blocked(platform single-window ui_window.hpp:350) pass={}",
		aMid, bMid, surviveA ? 1 : 0, surviveSamples, aActiveAfter, bActiveAfter,
		closeAms, closeBms, pass ? 1 : 0);
	utils::console("{}\n", line);
	{
		static std::ofstream stream = [] {
			return std::ofstream("artifacts/selftest/multi_app.txt", std::ios::binary | std::ios::trunc);
		}();
		stream << line << std::endl;
	}
	return pass ? 0 : 1;
}