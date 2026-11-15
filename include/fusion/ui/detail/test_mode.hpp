#ifndef FUSION_UI_DETAIL_TEST_MODE_HPP
#define FUSION_UI_DETAIL_TEST_MODE_HPP

// R37：测试程序的模式开关（默认交互，自动断言必须显式开启）。
//
//   ui_split_view_test.exe                    -> 交互（窗口停留，可手动拖/键盘/切主题）
//   ui_split_view_test.exe --auto             -> 自动断言，跑完退出
//   ui_split_view_test.exe --auto --hold      -> 自动断言，跑完停在窗口
//   FUSION_TEST_AUTO=1 ui_split_view_test.exe -> 等价 --auto
//
// `--interactive` 可显式覆盖环境变量（用于机器上误设 FUSION_TEST_AUTO 时）。
// 纯 ASCII 参数；Windows GUI 子系统也走 mainCRTStartup，不依赖控制台。

#include <array>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace fusion::ui::detail {

	struct TestModeOptions {
		bool autoMode = false;         // 跑断言
		bool hold = false;             // 自动模式跑完不退出
		bool interactive = false;      // 用户显式要求交互（覆盖环境变量）
	};

	inline bool HasArg(int argc, char** argv, std::string_view wanted) {
		for (int index = 1; index < argc; ++index) {
			if (argv[index] != nullptr && std::string_view(argv[index]) == wanted) {
				return true;
			}
		}
		return false;
	}

	inline bool EnvIsSet(const char* name) {
		const char* value = std::getenv(name);
		if (value == nullptr || value[0] == '\0') {
			return false;
		}
		return std::strcmp(value, "0") != 0 && _stricmp(value, "false") != 0
			&& _stricmp(value, "no") != 0;
	}

	[[nodiscard]] inline TestModeOptions ParseTestMode(int argc, char** argv) {
		TestModeOptions options;
		options.interactive = HasArg(argc, argv, "--interactive");
		const bool autoArg = HasArg(argc, argv, "--auto");
		const bool autoEnv = EnvIsSet("FUSION_TEST_AUTO");
		// 显式 --interactive 优先于环境变量；--auto 永远最高。
		options.autoMode = autoArg || (autoEnv && !options.interactive);
		options.hold = HasArg(argc, argv, "--hold");
		// 默认即跑完退出；接受显式 --exit-after-tests（与 docs/TEST_MODE.md 一致）。
		(void)HasArg(argc, argv, "--exit-after-tests");
		return options;
	}

	// 全局快捷键边沿检测（只在窗口前台时由 OnFrame 轮询）。
	// GetAsyncKeyState 的高位是当前按下状态；我们只保存上一帧状态，避免系统低位
	// "自上次查询后按过" 的语义在帧循环里重复触发。
	class KeyEdgeWatcher {
	public:
		[[nodiscard]] bool Pressed(int virtualKey) {
			if (virtualKey < 0 || virtualKey > 0xFF) {
				return false;
			}
			const SHORT state = GetAsyncKeyState(virtualKey);
			const bool down = (state & 0x8000) != 0;
			const bool was = down_[static_cast<std::size_t>(virtualKey)];
			down_[static_cast<std::size_t>(virtualKey)] = down;
			return down && !was;
		}

		void Reset() {
			down_.fill(false);
		}

	private:
		std::array<bool, 256> down_{};
	};

} // namespace fusion::ui::detail

#endif  // FUSION_UI_DETAIL_TEST_MODE_HPP
