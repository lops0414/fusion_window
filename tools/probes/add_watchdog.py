p = 'include/platform/ui_window.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

old = """			case WM_DESTROY:
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform destroy enter\\n");
				}"""
new = """			case WM_DESTROY:
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform destroy enter\\n");
				}
				// ---- 关闭看门狗 ----
				// 拆卸顺序里有一项是 **同步** 调进 TSF（UnadviseSink / Deactivate）。
				// TSF 侧一旦正处在回调里等我们、或合成缓冲区状态异常，这个调用就可能
				// 一直不返回：窗口停在 WM_DESTROY 里，标题栏就变成"未响应"。
				// 这里挂一个 2 秒的看门狗：正常路径下它在拆卸结束前就被置位退出，
				// 一条指令都不多做；真卡住时直接结束进程，用户看到的是"窗口关掉了"，
				// 而不是一个永不消失的"未响应"。
				static std::atomic<bool> shutdownFinished{ false };
				shutdownFinished.store(false, std::memory_order_release);
				std::thread([&state]() {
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
							state.shutdownStep.load(std::memory_order_acquire), kTickMs * kTicks);
					}
					::TerminateProcess(::GetCurrentProcess(), 0);
				}).detach();"""
assert t.count(old) == 1, ('destroy anchor', t.count(old))
t = t.replace(old, new)

old2 = """				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform destroy after join\\n");
				}
				return 0;"""
new2 = """				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform destroy after join\\n");
				}
				shutdownFinished.store(true, std::memory_order_release);
				return 0;"""
assert t.count(old2) == 1, ('after join anchor', t.count(old2))
t = t.replace(old2, new2)

out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('watchdog patched')