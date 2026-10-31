// 控件画廊入口：把组件库挂到可复用的窗口层上。
//
//   gallery/main.cpp          入口 + 自检驱动
//   gallery/gallery_scene.hpp 场景（自绘侧栏 + 真实控件内容区，17 页）
//   gallery/winui_gallery_view.hpp 自绘侧栏（WinUI Gallery 风格）
//   gallery/winui_icons.hpp   线条图标（全部用 Direct2D 几何绘制）
//   platform/ui_window.hpp    可复用的窗口层（窗口 / 设备 / 消息 / 帧）
//   ui/native_ui.hpp          组件库
//
// 自检（设 FUSION_GALLERY_SELFTEST=1）会在窗口起来后逐页切换，用
// utils::console 异步打印每页的控件数与结果，最后关窗退出。
// 设 FUSION_GALLERY_LOG 可以把同样的输出镜像到文件。

#include <windows.h>

#include <cstdio>
#include <fstream>
#include <ostream>
#include <string>
#include <utility>

#include "gallery/gallery_scene.hpp"
#include "platform/ui_window.hpp"
#include "utils/console.hpp"

namespace {

	void AttachOrCreateConsole() {
		if (!AttachConsole(ATTACH_PARENT_PROCESS)) {
			AllocConsole();
		}
		FILE* out = nullptr;
		if (freopen_s(&out, "CONOUT$", "w", stdout) != 0) {
			return;
		}
		FILE* err = nullptr;
		(void)freopen_s(&err, "CONOUT$", "w", stderr);
	}

	// 故意做成进程级对象且不析构：异步打印线程可能在 main 返回之后才写出最后一批。
	std::ostream* MirrorLog() {
		wchar_t path[MAX_PATH]{};
		if (GetEnvironmentVariableW(L"FUSION_GALLERY_LOG", path, MAX_PATH) == 0) {
			return nullptr;
		}
		static std::ofstream* stream = new std::ofstream(path, std::ios::binary | std::ios::trunc);
		return stream->is_open() ? stream : nullptr;
	}

	struct LogSink {
		std::ostream* mirror = nullptr;

		template <class... Args>
		void operator()(utils::log_format fmt, Args&&... args) const {
			utils::console(fmt, args...);
			if (mirror != nullptr) {
				utils::console(*mirror, fmt, args...);
			}
		}
	};

	// 只用于日志：非 ASCII 字符统一折成 '?'，避免控制台代码页问题。
	std::string Narrow(const wchar_t* text) {
		std::string out;
		for (const wchar_t* p = text; p && *p; ++p) {
			out.push_back(*p < 128 ? static_cast<char>(*p) : '?');
		}
		return out;
	}

	struct SelftestState {
		bool enabled = false;
		int step = 0;
		int failures = 0;
	};

	SelftestState g_selftest;
	constexpr UINT_PTR kSelftestTimer = 0x51;
	// 导航点击延迟到消息循环处理：切页会增删场景组件，不能在事件派发栈里做。
	constexpr UINT kWmGalleryPage = WM_APP + 0x70;

}

int main() {
	AttachOrCreateConsole();
	utils::set_log_color_cout("");

	const LogSink log{ MirrorLog() };

	wchar_t selftestFlag[8]{};
	g_selftest.enabled = GetEnvironmentVariableW(L"FUSION_GALLERY_SELFTEST", selftestFlag, 8) != 0;

	fusion::platform::UiWindowConfig config;
	// 标题栏交给系统：三键由 DWM 绘制与处理，我们只负责内容区。
	config.title = L"WinUI 3 Gallery Dev · Fusion UI";
	config.logicalWidth = 1148;
	config.logicalHeight = 695;
	config.resizable = true;
	// 一上来就铺满工作区，避免卡片周围出现大片空白。
	config.startMaximized = true;

	fusion::platform::UiWindowHooks hooks;
	hooks.buildHost = [](fusion::ui::GraphicsContext graphics, fusion::ui::HostCallbacks callbacks) -> std::unique_ptr<fusion::ui::DemoUiHost> {
		return std::make_unique<gallery::GalleryHost>(std::move(graphics), std::move(callbacks));
	};
	hooks.onCreated = [&log](HWND hwnd) {
		RECT client{};
		GetClientRect(hwnd, &client);
		log("gallery: window ready selftest={} client={}x{} dpi={}\n",
			g_selftest.enabled, client.right, client.bottom, GetDpiForWindow(hwnd));
		if (auto* gallery = dynamic_cast<gallery::GalleryHost*>(fusion::platform::detail::State().host.get())) {
			gallery->SetPageRequestHandler([hwnd](int index) {
				PostMessageW(hwnd, kWmGalleryPage, static_cast<WPARAM>(index), 0);
			});
		}
		// FUSION_GALLERY_PAGE=n：启动后直接停在第 n 页（截图/调试用）。
		wchar_t pageText[16]{};
		if (GetEnvironmentVariableW(L"FUSION_GALLERY_PAGE", pageText, 16) != 0) {
			if (auto* gallery = dynamic_cast<gallery::GalleryHost*>(fusion::platform::detail::State().host.get())) {
				gallery->ShowPage(_wtoi(pageText));
				log("gallery: requested page={}\n", gallery->CurrentPage());
			}
		}
		if (g_selftest.enabled) {
			SetTimer(hwnd, kSelftestTimer, 200, nullptr);
		}
	};
	hooks.onMessage = [&log](HWND hwnd, UINT msg, WPARAM wParam, LPARAM) -> bool {
		if (msg == kWmGalleryPage) {
			if (auto* gallery = dynamic_cast<gallery::GalleryHost*>(fusion::platform::detail::State().host.get())) {
				gallery->ShowPage(static_cast<int>(wParam));
			}
			return true;
		}
		if (!g_selftest.enabled || msg != WM_TIMER || wParam != kSelftestTimer) {
			return false;
		}
		auto* gallery = dynamic_cast<gallery::GalleryHost*>(fusion::platform::detail::State().host.get());
		if (!gallery) {
			return true;
		}
		const int index = g_selftest.step;
		if (index >= gallery->PageCount()) {
			log("gallery: selftest summary pages={} navItems={} failures={}\n",
				gallery->PageCount(), gallery->NavItemCount(), g_selftest.failures);
			log("gallery: selftest {}\n", g_selftest.failures == 0 ? "PASS" : "FAIL");
			KillTimer(hwnd, kSelftestTimer);
			// 不在消息回调里同步销毁窗口：投递 WM_CLOSE，让消息循环自己收尾。
			PostMessageW(hwnd, WM_CLOSE, 0, 0);
			return true;
		}
		gallery->ShowPage(index);
		const size_t widgets = gallery->PageComponentCount();
		const bool ok = widgets >= 4 && gallery->CurrentPage() == index;
		if (!ok) {
			++g_selftest.failures;
		}
		log("gallery: page={} label={} widgets={} ok={}\n",
			index, Narrow(gallery->CurrentPageName()), widgets, ok);
		++g_selftest.step;
		return true;
	};

	const int code = fusion::platform::RunUiWindow(config, std::move(hooks));
	log("gallery: loop exit code={}\n", code);
	log("gallery: main returning\n");
	return code;
}
