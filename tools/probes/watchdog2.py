p = 'include/platform/ui_window.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

# 1) 把看门狗抽成文件级函数（WM_CLOSE 与 WM_DESTROY 都要能装）
helper = '''
		// ---- 关闭看门狗 ----
		// 关闭链上有一项是 **同步** 调进 TSF（UnadviseSink / Deactivate）。TSF 若正卡在回调里
		// 等我们、或输入桌面不是它预期的那个，这个调用可能永远不返回：窗口停在 WM_CLOSE /
		// WM_DESTROY 里，标题栏就变成"未响应"。这里挂一个 2 秒看门狗，正常路径下拆卸结束前
		// 就被置位退出，一行多余的事都不做；真卡住时直接结束进程——用户看到的是"窗口关掉了"，
		// 而不是一个永不消失的"未响应"。
		inline std::atomic<int> g_shutdownStep{ 0 };
		inline std::atomic<bool> g_shutdownFinished{ false };
		inline std::atomic<bool> g_shutdownWatchdogArmed{ false };

		inline void ArmShutdownWatchdog() {
			if (g_shutdownWatchdogArmed.exchange(true, std::memory_order_acq_rel)) {
				return;
			}
			g_shutdownStep.store(0, std::memory_order_release);
			g_shutdownFinished.store(false, std::memory_order_release);
			std::thread([]() {
				constexpr int kTickMs = 10;
				constexpr int kTicks = 200;      // 2000ms
				for (int i = 0; i < kTicks; ++i) {
					if (g_shutdownFinished.load(std::memory_order_acquire)) {
						return;
					}
					std::this_thread::sleep_for(std::chrono::milliseconds(kTickMs));
				}
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream,
						"shutdown watchdog fired: teardown stuck at step {} (gave up after {}ms)\\n",
						g_shutdownStep.load(std::memory_order_acquire), kTickMs * kTicks);
				}
				::TerminateProcess(::GetCurrentProcess(), 0);
			}).detach();
		}
'''

anchor = '\t\tLRESULT WindowProc'
assert t.count(anchor) >= 1, 'WindowProc anchor missing'
idx = t.find(anchor)
# 插到 WindowProc 定义之前
t = t[:idx] + helper.lstrip('\n') + t[idx:]

# 2) WM_CLOSE 里装看门狗
old_close = """			case WM_CLOSE: {
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform close enter\\n");
				}"""
new_close = """			case WM_CLOSE: {
				ArmShutdownWatchdog();
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform close enter\\n");
				}"""
assert t.count(old_close) == 1, ('close anchor', t.count(old_close))
t = t.replace(old_close, new_close)

# 3) WM_DESTROY 里的旧内联看门狗改成调用函数
old_destroy = """				// ---- 关闭看门狗 ----
				// 拆卸顺序里有一项是 **同步** 调进 TSF（UnadviseSink / Deactivate）。
				// TSF 侧若正卡在回调里等我们、或合成缓冲区状态异常，这个调用可能一直不返回：
				// 窗口停在 WM_DESTROY 里，标题栏就变成"未响应"。
				// 这里挂一个 2 秒看门狗：正常路径下它在拆卸结束前就被置位退出，一行多余的事都不做；
				// 真卡住时直接结束进程——用户看到的是"窗口关掉了"，而不是一个永不消失的"未响应"。
				static std::atomic<int> shutdownStep{ 0 };
				static std::atomic<bool> shutdownFinished{ false };
				shutdownStep.store(0, std::memory_order_release);
				shutdownFinished.store(false, std::memory_order_release);
				std::thread([]() {
					constexpr int kTickMs = 10;
					constexpr int kTicks = 200;      // 2000ms
					for (int i = 0; i < kTicks; ++i) {
						if (shutdownFinished.load(std::memory_order_acquire)) {
							return;
						}
						std::this_thread::sleep_for(std::chrono::milliseconds(kTickMs));
					}
					if (std::ostream* stream = LifecycleProbeStream()) {
						utils::console(*stream,
							"shutdown watchdog fired: teardown stuck at step {} (gave up after {}ms)\\n",
							shutdownStep.load(std::memory_order_acquire), kTickMs * kTicks);
					}
					::TerminateProcess(::GetCurrentProcess(), 0);
				}).detach();
				if (std::ostream* stream = LifecycleProbeStream()) {"""
new_destroy = """				ArmShutdownWatchdog();
				if (std::ostream* stream = LifecycleProbeStream()) {"""
assert t.count(old_destroy) == 1, ('destroy watchdog block', t.count(old_destroy))
t = t.replace(old_destroy, new_destroy)

# 4) 打点与收尾改用全局变量
t = t.replace('shutdownStep.store(1, std::memory_order_release);', 'g_shutdownStep.store(1, std::memory_order_release);')
t = t.replace('shutdownStep.store(2, std::memory_order_release);', 'g_shutdownStep.store(2, std::memory_order_release);')
t = t.replace('shutdownStep.store(3, std::memory_order_release);', 'g_shutdownStep.store(3, std::memory_order_release);')
t = t.replace('shutdownStep.store(4, std::memory_order_release);', 'g_shutdownStep.store(4, std::memory_order_release);')
t = t.replace('shutdownFinished.store(true, std::memory_order_release);',
              'g_shutdownFinished.store(true, std::memory_order_release);')

out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('watchdog refactored to WM_CLOSE')