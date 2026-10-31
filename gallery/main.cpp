// 控件画廊（WinUI Gallery 风格）：把 fusion::ui 的全部控件摆出来。
//
// 目前是阶段一的骨架：验证新目标能构建、能拉起控制台、能用 utils::console
// 异步打印。控件页与 Win32 外壳在后续阶段接入。
//
// 输出走两条通道：
//   - 控制台（AttachConsole/AllocConsole），给人看；
//   - 设置了 FUSION_GALLERY_LOG 时再镜像一份到文件，给自测抓取。

#include <windows.h>

#include <cstdio>
#include <fstream>
#include <ostream>

#include "utils/console.hpp"

namespace {

	// 无控制台时自己拉一个，保证画廊的输出能看到。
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

	// 镜像文件的流。故意做成进程级对象且不析构：
	// 异步打印线程可能在 main 返回之后才写出最后一批，局部对象先析构就会写到悬垂指针上。
	std::ostream* MirrorLog() {
		wchar_t path[MAX_PATH]{};
		if (GetEnvironmentVariableW(L"FUSION_GALLERY_LOG", path, MAX_PATH) == 0) {
			return nullptr;
		}
		static std::ofstream* stream = new std::ofstream(path, std::ios::binary | std::ios::trunc);
		return stream->is_open() ? stream : nullptr;
	}

	// 把 utils::console 的每次调用同时写到控制台和镜像文件。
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

}

int main() {
	AttachOrCreateConsole();
	utils::set_log_color_cout("");

	const LogSink log{ MirrorLog() };
	log("gallery: bootstrap ok\n");
	log("gallery: controls=16 pages=16 stage={}\n", 1);
	return 0;
}
