#include "prelude/legacy_prelude.hpp"
#include <windows.h>
#include <windowsx.h>
#include <stdio.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wrl.h>
import fusion;


// ui_hello：后台线程每秒改「时分秒」的每一位，只有变化的那一位做翻页过渡。
//
// · 标题栏三键下方（客户区右上）一行等宽数字：HH : MM : SS，字体不加粗。
// · 后台线程直接写每一位对应的 TextBlock.text（Property 任意线程可写，R4），
//   并原子发布 packed 时间；帧首比较新时间，**哪一位变了就只让那一位翻页**：
//   新数字从上方 -12DIP 落位、透明度 0.25→1，140ms EaseOut。
// · 确定 / 退出 两个按钮放在同一 Row，各占行宽的 1/2；整行缩到内容宽的 2/3。
namespace {

	// 诊断（env 开关 FUSION_HELLO_TRACE=<路径>）：记录后台写入、帧首提交后的 text、
	// 动画槽状态与系统时间。只用于 60s 录屏取证，不设环境变量时零输出。
	std::ostream* TraceStream() {
		static std::ofstream stream = [] {
			const wchar_t* path = _wgetenv(L"FUSION_HELLO_TRACE");
			if (!path || !*path) {
				return std::ofstream{};
			}
			return std::ofstream(path, std::ios::binary | std::ios::out | std::ios::trunc);
		}();
		return stream.is_open() ? &stream : nullptr;
	}

	template <class... Args>
	void TraceLine(std::format_string<Args...> format, Args&&... args) {
		if (std::ostream* stream = TraceStream()) {
			utils::console(*stream, "{}", std::format(format, std::forward<Args>(args)...));
		}
	}

	[[nodiscard]] double NowMs() {
		return std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now().time_since_epoch()).count();
	}

	[[nodiscard]] std::string WallStamp() {
		const auto now = std::chrono::system_clock::now();
		const auto seconds = std::chrono::floor<std::chrono::seconds>(now);
		const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now - seconds).count();
		const std::chrono::zoned_time zoned{ std::chrono::current_zone(), seconds };
		return std::format("{:%H:%M:%S}.{:03}", zoned, millis);
	}

	[[nodiscard]] std::string Narrow(const std::wstring& text) {
		std::string result;
		result.reserve(text.size());
		for (const wchar_t ch : text) {
			result.push_back(ch < 0x80 ? static_cast<char>(ch) : '?');
		}
		return result;
	}

	struct HelloState {
		ui::TextBlock* digit[6] = {};
		ui::Button* okBtn = nullptr;
		ui::Button* quitBtn = nullptr;
		bool buttonsTraced = false;
		double animUntil[6] = {};
		std::wstring shown = L"000000";
		std::atomic<int> packed{ 0 };
		std::atomic<int> frameSeq{ 0 };
		std::atomic<int> tickSeq{ 0 };
		int lastPacked = -1;
		int lastSegRebuilds = 0;
		int lastCacheRebuilds = 0;
	};

	int PackTime(const std::wstring& digits) {
		int packed = 0;
		for (const wchar_t ch : digits) {
			if (ch >= L'0' && ch <= L'9') {
				packed = packed * 10 + static_cast<int>(ch - L'0');
			}
		}
		return packed;
	}

	// C++20 标准时间：zoned_time + current_zone，不再用 ctime/localtime_s。
	std::wstring CurrentTimeText() {
		const std::chrono::zoned_time zoned{ std::chrono::current_zone(),
			std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()) };
		return std::format(L"{:%H%M%S}", zoned);
	}

} // namespace

int main() {
	auto state = std::make_shared<HelloState>();

	fusion::platform::UiWindowConfig config;
	config.title = L"Hello · 后台时钟";
	config.logicalWidth = 760;
	config.logicalHeight = 560;
	config.resizable = false;
	config.showDiagnostics = false;

	fusion::platform::UiWindowHooks hooks;
	hooks.onFrame = [state](fusion::ui::UiHost& host) {
		const int frame = state->frameSeq.fetch_add(1, std::memory_order_relaxed) + 1;
		state->lastSegRebuilds = host.LastFrameSegmentRebuildCountForTest();
		state->lastCacheRebuilds = host.LastFrameRebuildCountForTest();
		const double now = NowMs();
		// 动画到点强制写终值：动画槽最后一帧若没提交，数字会停在上移/半透明状态。
		for (int i = 0; i < 6; ++i) {
			if (state->animUntil[i] > 0.0 && now >= state->animUntil[i] && state->digit[i] != nullptr) {
				state->animUntil[i] = 0.0;
				state->digit[i]->translateY = 0.0f;
				state->digit[i]->opacity = 1.0f;
			}
		}
		const int packed = state->packed.load(std::memory_order_acquire);
		if (packed == state->lastPacked) {
			return;
		}
		const int previousPacked = state->lastPacked;
		state->lastPacked = packed;
		const std::wstring next = std::format(L"{:06}", packed);
		TraceLine("F {} {} t={:.3f} packed={:06} prev={:06} shown={} segRebuilds={} cacheRebuilds={}\n",
			frame, WallStamp(), now, packed, previousPacked < 0 ? 0 : previousPacked, Narrow(state->shown),
			state->lastSegRebuilds, state->lastCacheRebuilds);
		for (int i = 0; i < 6; ++i) {
			if (state->digit[i] == nullptr) {
				continue;
			}
			if (next[static_cast<size_t>(i)] == state->shown[static_cast<size_t>(i)]) {
				// 未变化的位必须钉在终态：动画槽若被上一次过渡留在半途，
				// 数字会以半透明/上移的“幽灵”形态出现（看起来像回跳）。
				if (static_cast<float>(state->digit[i]->translateY) != 0.0f) {
					state->digit[i]->translateY = 0.0f;
				}
				if (static_cast<float>(state->digit[i]->opacity) != 1.0f) {
					state->digit[i]->opacity = 1.0f;
				}
				continue;
			}
			TraceLine("A {} {} d{} {}->{} ty={:.2f} op={:.2f}\n",
				frame, WallStamp(), i, Narrow(std::wstring(1, state->shown[static_cast<size_t>(i)])),
				Narrow(std::wstring(1, next[static_cast<size_t>(i)])),
				static_cast<float>(state->digit[i]->translateY), static_cast<float>(state->digit[i]->opacity));
			// 文本已由后台线程直接写入（TextBlock.text 走 seqlock，帧首 commit）；
			// 这里只对变化位做翻页过渡。
			// 只有变化的那一位翻页：从上方落位 + 淡入。
			state->digit[i]->animate(state->digit[i]->translateY, {
				{ 0.0f, -12.0f }, { 1.0f, 0.0f },
			}, ui::Timing{ .duration = 0.14, .easing = ui::Easing::EaseOut, .iterations = 1.0 });
			state->digit[i]->animate(state->digit[i]->opacity, {
				{ 0.0f, 0.25f }, { 1.0f, 1.0f },
			}, ui::Timing{ .duration = 0.14, .easing = ui::Easing::EaseOut, .iterations = 1.0 });
			state->animUntil[i] = now + 200.0;
		}
		state->shown = next;
	};
	hooks.onAfterPresent = [state] {
		// 帧已经画完/提交：这里读到的 text 就是本帧真正应该显示的值。
		// 与录屏逐帧 OCR 对照即可区分"文本回跳"与"像素复用旧命令列表"。
		const int frame = state->frameSeq.load(std::memory_order_relaxed);
		std::wstring texts;
		for (int i = 0; i < 6; ++i) {
			if (state->digit[i] == nullptr) {
				texts.push_back(L'?');
				continue;
			}
			const std::wstring current = state->digit[i]->text;
			texts.push_back(current.empty() ? L'?' : current[0]);
		}
		TraceLine("P {} {} t={:.3f} packed={:06} texts={} ty={:.2f}/{:.2f}/{:.2f}/{:.2f}/{:.2f}/{:.2f} op={:.2f}/{:.2f}/{:.2f}/{:.2f}/{:.2f}/{:.2f} seg={} cache={}\n",
			frame, WallStamp(), NowMs(), state->packed.load(std::memory_order_acquire), Narrow(texts),
			static_cast<float>(state->digit[0]->translateY), static_cast<float>(state->digit[1]->translateY),
			static_cast<float>(state->digit[2]->translateY), static_cast<float>(state->digit[3]->translateY),
			static_cast<float>(state->digit[4]->translateY), static_cast<float>(state->digit[5]->translateY),
			static_cast<float>(state->digit[0]->opacity), static_cast<float>(state->digit[1]->opacity),
			static_cast<float>(state->digit[2]->opacity), static_cast<float>(state->digit[3]->opacity),
			static_cast<float>(state->digit[4]->opacity), static_cast<float>(state->digit[5]->opacity),
			state->lastSegRebuilds, state->lastCacheRebuilds);
		if (!state->buttonsTraced && state->frameSeq.load(std::memory_order_relaxed) >= 2
			&& state->okBtn != nullptr && state->quitBtn != nullptr) {
			const D2D1_RECT_F o = state->okBtn->Component()->Bounds();
			const D2D1_RECT_F q = state->quitBtn->Component()->Bounds();
			TraceLine("B ok=({:.1f},{:.1f},{:.1f},{:.1f}) w={:.1f} quit=({:.1f},{:.1f},{:.1f},{:.1f}) w={:.1f}\n",
				o.left, o.top, o.right, o.bottom, o.right - o.left,
				q.left, q.top, q.right, q.bottom, q.right - q.left);
			state->buttonsTraced = true;
		}
	};

	ui::App app(config, hooks);

	auto& page = app.Root(ui::Column{ .gap = 0, .padding = 48 });

	// 顶部：时钟靠右，落在系统三键下方；UI 字体 + tabular figures，等宽数字、不加粗。
	ui::FontSpec clockFont{};
	clockFont.families = { L"Segoe UI" };
	clockFont.size = 20.0f;
	clockFont.weight = DWRITE_FONT_WEIGHT_NORMAL;
	clockFont.features.push_back(DWRITE_FONT_FEATURE{ DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1 });
	auto& topRow = page.Add(ui::Row{ .gap = 8, .padding = 0 });
	topRow.preferredHeight = 28.0f;
	// 固定宽度占位而不是 grow：窗口 760 DIP、页面 padding 48、时钟 86 DIP
	// （6×12 + 2×7）。这样时钟 x 不随内容宽度变化，避免整段亚像素位移。
	topRow.Add<ui::Spacer>({ .width = 760.0f - 2.0f * 48.0f - (12.0f * 6.0f + 7.0f * 2.0f) });
	auto& clockRow = topRow.Add(ui::Row{ .gap = 0, .padding = 0 });
	clockRow.preferredWidth = 12.0f * 6.0f + 7.0f * 2.0f;   // 6 位 + 2 个冒号，固定宽度
	const std::wstring initial = CurrentTimeText();
	state->shown = initial;
	// 每一位放进固定宽度的单元容器：TextBlock 的 ContentWidth 会随文字宽度变化，
	// 直接放 Row 里会让其它位横向抖动（录屏里的“连带”）。外层定宽即彻底隔离。
	for (int i = 0; i < 6; ++i) {
		auto& cell = clockRow.Add(ui::Row{ .gap = 0, .padding = 0 });
		cell.preferredWidth = 12.0f;
		auto& digit = cell.Add<ui::TextBlock>({
			.text = std::wstring(1, initial[static_cast<size_t>(i)]),
			.font = clockFont,
			.wrap = DWRITE_WORD_WRAPPING_NO_WRAP,
		});
		digit.preferredWidth = 12.0f;      // 与单元同宽：文本变化不触发布局
		digit.accentColor = ui::rgb(0x1B2A53);
		state->digit[i] = &digit;
		if (i == 1 || i == 3) {
			auto& colonCell = clockRow.Add(ui::Row{ .gap = 0, .padding = 0 });
			colonCell.preferredWidth = 7.0f;
			auto& colon = colonCell.Add<ui::TextBlock>({
				.text = L":", .font = clockFont, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
			colon.accentColor = ui::rgb(0x1B2A53);
		}
	}

	// 中间内容整块垂直居中：上下各一个 grow spacer；左右靠 page padding=48 等距。
	// 竖直方向三段弹性空间：time 与红区之间 0.73、红区与按钮之间 0.43、
	// 按钮下方 1.0。这样红区大致落在“时间底边”和“按钮顶边”的垂直中点，
	// 且按钮位置不动。
	page.Add<ui::Spacer>({ .grow = 0.45f });
	auto& hint = page.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });
	hint.accentColor = ui::rgb(0x7A2E2E);
	ui::TextInput& name = page.Add<ui::TextInput>({ .placeholder = L"名字…" });
	page.Add<ui::Spacer>({ .grow = 0.60f });
	// 两个按钮各缩到原来的 2/3（215.3 DIP，原 326）；中间 gap 拉大到 48，两侧留白等距。
	constexpr float kPageContentWidth = 760.0f - 2.0f * 48.0f;
	constexpr float kButtonWidth = kPageContentWidth / 3.0f - 6.0f;   // 215.3
	constexpr float kButtonGap = 48.0f;
	constexpr float kButtonRowWidth = 2.0f * kButtonWidth + kButtonGap;
	constexpr float kButtonSide = (kPageContentWidth - kButtonRowWidth) * 0.5f;
	auto& buttonCenter = page.Add(ui::Row{ .gap = 0, .padding = 0 });
	buttonCenter.Add<ui::Spacer>({ .width = kButtonSide });
	auto& buttons = buttonCenter.Add(ui::Row{ .gap = kButtonGap, .padding = 0 });
	buttons.preferredWidth = kButtonRowWidth;
	buttonCenter.Add<ui::Spacer>({ .width = kButtonSide });
	auto& ok = buttons.Add<ui::Button>({ .text = L"确定", .primary = true });
	auto& quit = buttons.Add<ui::Button>({ .text = L"退出" });
	state->okBtn = &ok;
	state->quitBtn = &quit;
	ok.stretch = 1.0f;
	quit.stretch = 1.0f;
	page.Add<ui::Spacer>({ .grow = 1.0f });

	ok.OnClick([&] { app.title = std::format(L"你好，{}", name.text); });
	quit.OnClick([&] { app.Quit(); });

	// C++20：std::jthread，析构自动 join；停止用 stop_token。
	std::binary_semaphore wake{ 0 };
	std::jthread worker([state, &wake](std::stop_token stopToken) {
		while (!stopToken.stop_requested()) {
			const std::wstring digits = CurrentTimeText();
			const int packed = PackTime(digits);
			const int tick = state->tickSeq.fetch_add(1, std::memory_order_relaxed) + 1;
			TraceLine("W {} {} t={:.3f} digits={} packed={:06}\n",
				tick, WallStamp(), NowMs(), Narrow(digits), packed);
			// 后台线程直接写每一位的 TextBlock.text（R4：任意线程可写属性；
			// seqlock 存储、帧首 commit）。文本 setter 自己会请求重绘，不显式调 RequestRedraw。
			// 只写真正变化的位：没变的 TextBlock 一个字节都不动，避免无谓重排/重栅格。
			for (int i = 0; i < 6; ++i) {
				if (state->digit[i] == nullptr) {
					continue;
				}
				const std::wstring one(1, digits[static_cast<size_t>(i)]);
				if (state->digit[i]->text != one) {
					const std::wstring previous = state->digit[i]->text;
					state->digit[i]->text = one;
					TraceLine("S {} {} t={:.3f} d{} {}->{}\n", tick, WallStamp(), NowMs(), i,
						Narrow(previous), Narrow(one));
				}
			}
			state->packed.store(packed, std::memory_order_release);
			TraceLine("E {} {} t={:.3f} packed={:06}\n", tick, WallStamp(), NowMs(), packed);
			// 1s 超时等待；request_stop 后 release() 立即唤醒退出，不必等满 1s。
			(void)wake.try_acquire_for(std::chrono::seconds(1));
		}
	});

	app.Run();
	worker.request_stop();
	wake.release();
	return 0;
}