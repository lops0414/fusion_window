p = 'include/platform/ui_window.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

# 1) 看门狗 + 步骤标记（插在 WM_DESTROY 入口）
old = """			case WM_DESTROY:
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform destroy enter\\n");
				}"""
new = """			case WM_DESTROY: {
				// ---- 关闭看门狗 ----
				// 拆卸顺序里有一项是 **同步** 调进 TSF（UnadviseSink / Deactivate）。
				// TSF 侧若正卡在回调里等我们、或合成缓冲区状态异常，这个调用可能一直不返回：
				// 窗口停在 WM_DESTROY 里，标题栏就变成"未响应"。
				// 这里挂一个 2 秒看门狗：正常路径下它在拆卸结束前就被置位退出，一行多余的事都不做；
				// 真卡住时直接结束进程——用户看到的是"窗口关掉了"，而不是一个永不消失的"未响应"。
				static std::atomic<int> shutdownStep{ 0 };
				static std::atomic<bool> shutdownFinished{ false };
				shutdownStep.store(0, std::memory_order_release);
				shutdownFinished.store(false, std::memory_order_release);
				std::thread([&shutdownStep]() {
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
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform destroy enter\\n");
				}"""
assert t.count(old) == 1, ('destroy anchor', t.count(old))
t = t.replace(old, new)

# 2) 各阶段打点
old2 = """				if (state.config.manageTextService) {
					ShutDownTextService();
				}"""
new2 = """				shutdownStep.store(1, std::memory_order_release);
				if (state.config.manageTextService) {
					ShutDownTextService();
				}
				shutdownStep.store(2, std::memory_order_release);"""
assert t.count(old2) == 1, ('shutdown anchor', t.count(old2))
t = t.replace(old2, new2)

old3 = """				UiWindowLoop::Instance().Quit();
				state.wake.Notify();"""
new3 = """				UiWindowLoop::Instance().Quit();
				state.wake.Notify();
				shutdownStep.store(3, std::memory_order_release);"""
assert t.count(old3) == 1, ('quit anchor', t.count(old3))
t = t.replace(old3, new3)

old4 = """				shutdownFinished.store(true, std::memory_order_release);
				return 0;"""
# 第 1 步的替换已插入 watchdog，此时还没有 shutdownFinished.store(true)；直接追加 join 之后
old_join_tail = """				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform destroy after join\\n");
				}
				return 0;"""
new_join_tail = """				shutdownStep.store(4, std::memory_order_release);
				if (std::ostream* stream = LifecycleProbeStream()) {
					utils::console(*stream, "platform destroy after join\\n");
				}
				shutdownFinished.store(true, std::memory_order_release);
				return 0;
			}"""
assert t.count(old_join_tail) == 1, ('join tail anchor', t.count(old_join_tail))
t = t.replace(old_join_tail, new_join_tail)

out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('watchdog patched')