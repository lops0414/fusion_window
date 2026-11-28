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


// ui_hello：后台线程每秒更新「时分秒」，只有变化的那一位做翻页过渡。
//
// · 一行等宽数字：HH : MM : SS，字体不加粗。
// · 后台线程只写 TextBlock.text；text 的 ChangedInvolve 回调写 translateY/opacity 起点/终值，
//   补间交给 main 里一次挂好的 transition；onFrame 只放诊断。
// · 确定 / 退出两个按钮居中，左留白 = 中间 gap = 右留白。
// · 全页共用一条 664 DIP 宽的对齐基线列：按钮行三等分这条列，标签、输入框、时钟
//   都内缩到按钮行的左/右边缘上。
// · 弹性：基线列水平居中（两侧 grow 留白平分多余宽度）；纵向四段 grow 留白按
//   0.5 : 0.5 : 2.0 : 1.0 分配 —— 按钮位置与"等权"时完全一致，时钟和表单整体
//   上移，窗口最大化时四段同比放大。
// · 次要按钮「退出」用主题 token `secondary` 当底色；R18 默认 #F4F4F5 落在白底上
//   几乎看不出来，本页把它调深一档到 #E9E9EC（只改本窗口的 theme，不动全局表）。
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
		std::function<void()> stopWorker;
		bool buttonsTraced = false;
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
		// 只做诊断：帧计数、段/缓存重建数、换秒日志。不写控件/属性，不做渲染。
		const int frame = state->frameSeq.fetch_add(1, std::memory_order_relaxed) + 1;
		state->lastSegRebuilds = host.LastFrameSegmentRebuildCountForTest();
		state->lastCacheRebuilds = host.LastFrameRebuildCountForTest();
		const double now = NowMs();
		const int packed = state->packed.load(std::memory_order_acquire);
		if (packed == state->lastPacked) {
			return;
		}
		const int previousPacked = state->lastPacked;
		state->lastPacked = packed;
		state->shown = std::format(L"{:06}", packed);
		TraceLine("F {} {} t={:.3f} packed={:06} prev={:06} shown={} segRebuilds={} cacheRebuilds={}\n",
			frame, WallStamp(), now, packed, previousPacked < 0 ? 0 : previousPacked, Narrow(state->shown),
			state->lastSegRebuilds, state->lastCacheRebuilds);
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
	hooks.onShutdown = [state] {
		TraceLine("D shutdown enter\n");
		if (state->stopWorker) {
			state->stopWorker();
		}
	};

	ui::App app(config, hooks);

	// 次要按钮（「退出」）的底色来自主题 token `secondary`，R18 默认值是 #F4F4F5
	// —— 96% 白，落在 #FFFFFF 页面上几乎看不出来，视觉上就像"没有底色"。
	// 这里只把 secondary 调深一档到 #E9E9EC，按钮就有了清晰的淡灰底；
	// 其余 token（边框/前景/主色）沿用 R18 表，不改动。
	ui::Theme appTheme = ui::Theme::Light();
	appTheme.tokens.secondary = ui::rgb(0xE9E9EC);
	app.theme = appTheme;

	// ==== 一条基线列 + 弹性容器（改这里就够了）====
	//
	// 所有控件都排在一条 664 DIP 宽的基线列里（664 = 名义窗口 760 - 2×48）。
	// 按钮行把这 664 三等分：左留白 = 按钮之间 gap = 右留白 = 77.8，两个按钮
	// 各 215.3，于是按钮行左/右边缘就是本页的对齐基线；标签、输入框、时钟
	// 一律内缩到这条基线上。
	//
	// 弹性：页面里只有一个撑满高度的 centerRow = [grow 留白][基线列 664][grow 留白]，
	// 窗口变宽（最大化）时两侧留白平分多出来的宽度 → 整列始终居中；纵向见下面
	// 四段等权留白，内容按等间距铺满高度，不会像定长布局那样挤在左上角。
	constexpr float kPagePadding = 48.0f;
	constexpr float kContentWidth = 664.0f;
	constexpr float kButtonWidth = kContentWidth / 3.0f - 6.0f;                 // 215.3
	constexpr float kGutter = (kContentWidth - 2.0f * kButtonWidth) / 3.0f;     // 77.8
	constexpr float kButtonRowWidth = 2.0f * kButtonWidth + kGutter;            // 508.4
	constexpr float kClockWidth = 12.0f * 6.0f + 7.0f * 2.0f;                   // 86

	auto& page = app.Root(ui::Column{ .gap = 0, .padding = kPagePadding });

	// 居中 + 撑满高度：centerRow 吃掉整页高度，基线列在里面做纵向弹性。
	auto& centerRow = page.Add<ui::Row>({ .gap = 0, .padding = 0 });
	centerRow.stretch = 1.0f;
	centerRow.Add<ui::Spacer>({ .grow = 1.0f });
	auto& content = centerRow.Add<ui::Column>({ .gap = 0, .padding = 0 });
	content.preferredWidth = kContentWidth;   // 定宽 → 两侧 spacer 平分剩余宽度
	centerRow.Add<ui::Spacer>({ .grow = 1.0f });

	// 纵向留白权重：上 0.5 : 时钟→表单 0.5 : 表单→按钮 2.0 : 下 1.0。
	// Σ=4，与"四段等权"里按钮占位完全一致（按钮 y 在任何窗口尺寸下都不变），
	// 但时钟和表单整体上移，视觉重心落在按钮上方，不再显得下坠。
	content.Add<ui::Spacer>({ .grow = 0.5f });

	// 顶部：时钟右边缘贴基线右边缘（= 「退出」按钮右边缘）；UI 字体 +
	// tabular figures，等宽数字、不加粗。
	ui::FontSpec clockFont{};
	clockFont.families = { L"Segoe UI" };
	clockFont.size = 20.0f;
	clockFont.weight = DWRITE_FONT_WEIGHT_NORMAL;
	clockFont.features.push_back(DWRITE_FONT_FEATURE{ DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1 });
	auto& topRow = content.Add<ui::Row>({ .gap = 0, .padding = 0 });
	topRow.preferredHeight = 28.0f;
	// 固定宽度占位而不是 grow：时钟 x 不随内容宽度变化，避免整段亚像素位移。
	// 与表单行同一套内缩：先让出基线左留白，再把时钟顶到基线右边缘
	// （= 「退出」按钮右边缘），不是顶到页面右边距。
	topRow.Add<ui::Spacer>({ .width = kGutter });
	topRow.Add<ui::Spacer>({ .width = kButtonRowWidth - kClockWidth });
	auto& clockRow = topRow.Add<ui::Row>({ .gap = 0, .padding = 0 });
	clockRow.preferredWidth = kClockWidth;   // 6 位 + 2 个冒号，固定宽度
	const std::wstring initial = CurrentTimeText();
	state->shown = initial;
	// 每一位放进固定宽度的单元容器：TextBlock 的 ContentWidth 会随文字宽度变化，
	// 直接放 Row 里会让其它位横向抖动（录屏里的“连带”）。外层定宽即彻底隔离。
	for (int i = 0; i < 6; ++i) {
		auto& cell = clockRow.Add<ui::Row>({ .gap = 0, .padding = 0 });
		cell.preferredWidth = 12.0f;
		auto& digit = cell.Add<ui::TextBlock>({
			.text = std::wstring(1, initial[static_cast<size_t>(i)]),
			.font = clockFont,
			.wrap = DWRITE_WORD_WRAPPING_NO_WRAP,
		});
		digit.preferredWidth = 12.0f;      // 与单元同宽：文本变化不触发布局
		digit.accentColor = ui::rgb(27, 42, 83);
		state->digit[i] = &digit;
		if (i == 1 || i == 3) {
			auto& colonCell = clockRow.Add<ui::Row>({ .gap = 0, .padding = 0 });
			colonCell.preferredWidth = 7.0f;
			auto& colon = colonCell.Add<ui::TextBlock>({
				.text = L":", .font = clockFont, .wrap = DWRITE_WORD_WRAPPING_NO_WRAP });
			colon.accentColor = ui::rgb(27, 42, 83);
		}
	}

	// 时钟底边到表单的留白（与上留白等权）。
	content.Add<ui::Spacer>({ .grow = 0.5f });

	// 动画在 main 里一次挂好：text 变化只写视觉起点/终值，transition 负责补间。
	for (auto* digit : state->digit) {
		if (digit == nullptr) {
			continue;
		}
		digit->transition(ui::TransitionSpec{
			.opacity = ui::TransitionTiming{ .duration = 0.14, .easing = ui::Easing::EaseOut },
			.translateY = ui::TransitionTiming{ .duration = 0.14, .easing = ui::Easing::EaseOut },
		});
		// 配置后第一次外部写是初值直落：prime 到终态。
		digit->translateY = 0.0f;
		digit->opacity = 1.0f;
		// text 变化只写视觉起点/终值，补间交给 transition（在 worker 线程触发也可）。
		digit->text.ChangedInvolve([digit](const std::wstring&) {
			digit->Component()->SetVisualTranslate(0.0f, -12.0f);
			digit->Component()->SetVisualOpacity(0.25f);
			digit->translateY = -12.0f;
			digit->opacity = 0.25f;
			digit->translateY = 0.0f;
			digit->opacity = 1.0f;
		});
	}

	// 表单块：左右各一个 kGutter 把内容压进按钮行的区间，中间列定宽 508.4
	// —— 与按钮行同宽，边框逐像素重合。gap 用 0：标签 + 输入框的总高不变。
	auto& formRow = content.Add<ui::Row>({ .gap = 0, .padding = 0 });
	formRow.Add<ui::Spacer>({ .width = kGutter });
	auto& form = formRow.Add<ui::Column>({ .gap = 0, .padding = 0 });
	// 显式定宽：容器在 Row 里默认会"吃掉剩余宽度"，那样右边缘就会比按钮多出几像素。
	form.preferredWidth = kButtonRowWidth;
	auto& hint = form.Add<ui::TextBlock>({ .text = L"请输入名字：", .fontSize = 14 });
	hint.accentColor = ui::rgb(122, 46, 46);
	ui::TextInput& name = form.Add<ui::TextInput>({ .placeholder = L"名字…" });
	formRow.Add<ui::Spacer>({ .width = kGutter });

	// 输入框与按钮之间的留白：权重 2.0，正好吸收掉上移让出来的空间。
	content.Add<ui::Spacer>({ .grow = 2.0f });

	// 按钮行：左留白 kGutter + 两个 215.3 + gap kGutter。
	auto& buttonCenter = content.Add<ui::Row>({ .gap = 0, .padding = 0 });
	buttonCenter.Add<ui::Spacer>({ .width = kGutter });
	auto& buttons = buttonCenter.Add<ui::Row>({ .gap = kGutter, .padding = 0 });
	buttons.preferredWidth = kButtonRowWidth;
	buttonCenter.Add<ui::Spacer>({ .width = kGutter });
	// 按钮变体显式写出来，不再靠 primary 布尔。可选：
	//   Primary / Secondary / Outline / Ghost / Link / Destructive
	// 当前：「确定」深色主按钮；「退出」浅灰底次按钮。想换成"白底描边"的取消
	// 按钮就写 Outline，想只要文字（hover 才出底色）就写 Ghost / Link。
	auto& ok = buttons.Add<ui::Button>({ .text = L"确定", .variant = ui::ButtonVariant::Primary });
	auto& quit = buttons.Add<ui::Button>({ .text = L"退出", .variant = ui::ButtonVariant::Secondary });
	state->okBtn = &ok;
	state->quitBtn = &quit;
	ok.stretch = 1.0f;
	quit.stretch = 1.0f;
	content.Add<ui::Spacer>({ .grow = 1.0f });   // 底部留白

	ok.OnClick([&] { app.title = std::format(L"你好，{}", name.text); });
	quit.OnClick([&] { app.Quit(); });

	// C++20：std::jthread，析构自动 join；停止用 stop_token。
	std::binary_semaphore wake{ 0 };
	std::jthread worker([state, &wake, next = std::chrono::steady_clock::now()](std::stop_token stopToken) mutable {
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
			next += std::chrono::seconds(1);
			if (wake.try_acquire_until(next)) {
				// 收到停止信号：下一轮 while 条件会退出。
			}
		}
	});
	state->stopWorker = [&worker, &wake] {
		worker.request_stop();
		wake.release();
		if (worker.joinable()) {
			worker.join();
		}
	};

	app.Run();
	state->stopWorker();
	return 0;
}