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
// A6 横滚探针（--auto）：Row{overflowX=Auto} 三段 scrollOffsetX，打印
// contentW/viewportW/offsetX/barVisible/barWidth/laneDraw，落
// artifacts/selftest/scrollbar_horizontal.txt。不截图、不注入鼠标。



namespace {

	struct ProbeState {
		ui::Container* row = nullptr;
		ui::Button* first = nullptr;
		std::function<void()> quit;
		int frame = 0;
		float contentWidth = 0.0f;
		float viewportWidth = 0.0f;
		float offsets[3]{ 0.0f, 0.0f, 0.0f };
		float childX[3]{ 0.0f, 0.0f, 0.0f };
		bool barVisible = false;
		float barWidth = 0.0f;
		int laneDraws = 0;
		bool laneCreated = false;
		bool done = false;
	};

	void LogLine(const std::string& line) {
		utils::console("{}\n", line);
	}

} // namespace

int main() {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	auto state = std::make_shared<ProbeState>();

	fusion::platform::UiWindowConfig config{};
	config.title = L"Scrollbar Horizontal Probe";
	config.logicalWidth = 760;
	config.logicalHeight = 420;

	fusion::platform::UiWindowHooks hooks{};
	hooks.onFrame = [state](fusion::ui::UiHost&) {
		ui::Container* row = state->row;
		if (row == nullptr || state->done) {
			return;
		}
		++state->frame;
		// R44：--auto 自驱动帧，不依赖物理鼠标/键盘。
		fusion::platform::UiWindowLoop::Instance().RequestRedraw();
		const auto viewportClip = [&] {
			return row->ClipViewportNow().clip;
		};
		const float viewportWidth = (std::max)(1.0f, viewportClip().right - viewportClip().left);
		const float maxScroll = (std::max)(0.0f, row->ContentWidth() - viewportWidth);
		// 三段偏移：0 / 1/2 max / max，每段 8 帧。
		const int segment = state->frame / 8;
		if (const auto bars = row->ScrollBars(); bars[1] != nullptr) {
			bars[1]->SetAlwaysVisible(true);
		}
		if (segment >= 0 && segment <= 2) {
			const float wanted = segment == 0 ? 0.0f : (segment == 1 ? maxScroll * 0.5f : maxScroll);
			row->scrollOffsetX = wanted;
			state->offsets[segment] = row->scrollOffsetX;
			if (state->first != nullptr && state->first->Component() != nullptr) {
				state->childX[segment] = state->first->Component()->Bounds().left;
			}
		}
		if (state->frame >= 32) {
			state->contentWidth = row->ContentWidth();
			state->viewportWidth = viewportWidth;
			const auto bars = row->ScrollBars();
			if (bars[1] != nullptr) {
				bars[1]->SetAlwaysVisible(true);
				state->barVisible = bars[1]->VisibleForTest();
				state->barWidth = bars[1]->EffectiveWidth();
			}
			state->laneCreated = row->ScrollLaneCreated();
			state->laneDraws = row->ScrollLaneDrawsForTest();
			const bool contentOverflow = state->contentWidth > state->viewportWidth + 1.0f;
			const bool clampedMax = state->offsets[2] >= state->offsets[1] - 0.5f
				&& state->offsets[2] <= state->contentWidth - state->viewportWidth + 1.0f;
			const bool pans = (state->childX[0] - state->childX[2]) > 1.0f;
			// R55：条允许在内容层绘制（P0 后 lane 自动接管关闭，坐标系修好再默认启用）。
			const bool pass = contentOverflow && clampedMax && pans
				&& state->barVisible && std::fabs(state->barWidth - 8.0f) <= 0.01f;
			{
				static std::ofstream stream = [] {
					return std::ofstream("artifacts/selftest/scrollbar_horizontal.txt",
						std::ios::binary | std::ios::trunc);
				}();
				stream << std::format(
					"hscroll contentW={:.1f} viewportW={:.1f} offset0={:.1f} offsetMid={:.1f} offsetMax={:.1f} childX0={:.1f} childXMax={:.1f} barVisible={} barWidth={:.1f} laneCreated={} laneDraw={} lane=off(P0-coord) pass={}",
					state->contentWidth, state->viewportWidth,
					state->offsets[0], state->offsets[1], state->offsets[2],
					state->childX[0], state->childX[2],
					state->barVisible ? 1 : 0, state->barWidth,
					state->laneCreated ? 1 : 0, state->laneDraws,
					pass ? 1 : 0) << std::endl;
			}
			LogLine(std::format(
				"mode=auto scrollbar_horizontal contentW={:.1f} viewportW={:.1f} offsetMax={:.1f} barVisible={} barWidth={:.1f} laneDraw={} pass={}",
				state->contentWidth, state->viewportWidth, state->offsets[2],
				state->barVisible ? 1 : 0, state->barWidth, state->laneDraws, pass ? 1 : 0));
			state->done = true;
			state->row = nullptr;
			if (state->quit) {
				state->quit();
			}
		}
	};

	ui::App app(config, hooks);
	state->quit = [&app] { app.close(); };
	auto& form = app.Root(ui::Column{ .gap = 12, .padding = 20 });
	auto& row = form.Add<ui::Row>({ .gap = 8, .padding = 0, .overflowX = ui::Overflow::Auto });
	row.preferredHeight = 120.0f;
	row.stretch = 1.0f;
	state->row = &row;
	for (int index = 0; index < 8; ++index) {
		auto& button = row.Add<ui::Button>({ .text = std::format(L"横向卡片 {}", index + 1) });
		button.preferredWidth = 180.0f;
		button.preferredHeight = 64.0f;
		if (index == 0) {
			state->first = &button;
		}
	}
	return app.Run();
}