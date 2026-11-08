p = 'include/platform/ui_window.hpp'
raw = open(p, 'rb').read()
bom = raw.startswith(b'\xef\xbb\xbf')
t = (raw[3:] if bom else raw).decode('utf-8')
crlf = '\r\n' in t
if crlf:
    t = t.replace('\r\n', '\n')

helper = """
\t\t// ---- 关闭看门狗 ----
\t\t// 关闭链上有一项是 **同步** 调进 TSF（UnadviseSink / Deactivate）。TSF 若正卡在回调里
\t\t// 等我们、或当前输入桌面不是它预期的那个，这个调用可能永远不返回：窗口停在
\t\t// WM_CLOSE / WM_DESTROY 里，标题栏就变成"未响应"。
\t\t// 这里挂一个 2 秒看门狗：正常路径下拆卸结束前就置位退出，一行多余的事都不做；
\t\t// 真卡住时直接结束进程——用户看到的是"窗口关掉了"，而不是永不消失的"未响应"。
\t\tinline std::atomic<int> g_shutdownStep{ 0 };
\t\tinline std::atomic<bool> g_shutdownFinished{ false };
\t\tinline std::atomic<bool> g_shutdownWatchdogArmed{ false };

\t\tinline void ArmShutdownWatchdog() {
\t\t\tif (g_shutdownWatchdogArmed.exchange(true, std::memory_order_acq_rel)) {
\t\t\t\treturn;
\t\t\t}
\t\t\tg_shutdownFinished.store(false, std::memory_order_release);
\t\t\tg_shutdownStep.store(0, std::memory_order_release);
\t\t\tstd::thread([]() {
\t\t\t\tconstexpr int kTickMs = 10;
\t\t\t\tconstexpr int kTicks = 200;      // 2000ms
\t\t\t\tfor (int i = 0; i < kTicks; ++i) {
\t\t\t\t\tif (g_shutdownFinished.load(std::memory_order_acquire)) {
\t\t\t\t\t\treturn;
\t\t\t\t\t}
\t\t\t\t\tstd::this_thread::sleep_for(std::chrono::milliseconds(kTickMs));
\t\t\t\t}
\t\t\t\tif (std::ostream* stream = LifecycleProbeStream()) {
\t\t\t\t\tutils::console(*stream,
\t\t\t\t\t\t"shutdown watchdog fired: teardown stuck at step {} (gave up after {}ms)\\n",
\t\t\t\t\t\tg_shutdownStep.load(std::memory_order_acquire), kTickMs * kTicks);
\t\t\t\t}
\t\t\t\t::TerminateProcess(::GetCurrentProcess(), 0);
\t\t\t}).detach();
\t\t}

"""

anchor = '\t\tLRESULT WindowProc'
idx = t.find(anchor)
assert idx > 0, 'WindowProc not found'
t = t[:idx] + helper + t[idx:]

old_close = 'case WM_CLOSE: {\n'
assert t.count(old_close) == 1, ('close', t.count(old_close))
t = t.replace(old_close, old_close + '\t\t\t\tArmShutdownWatchdog();\n')

old_destroy = 'case WM_DESTROY:\n'
assert t.count(old_destroy) == 1, ('destroy', t.count(old_destroy))
t = t.replace(old_destroy, old_destroy + '\t\t\t\tArmShutdownWatchdog();\n')

old1 = '\t\t\t\tif (state.config.manageTextService) {\n\t\t\t\t\tShutDownTextService();\n\t\t\t\t}'
assert t.count(old1) == 1, ('shutdown call', t.count(old1))
t = t.replace(old1, '\t\t\t\tg_shutdownStep.store(1, std::memory_order_release);\n' + old1
              + '\n\t\t\t\tg_shutdownStep.store(2, std::memory_order_release);')

old2 = '\t\t\t\tUiWindowLoop::Instance().Quit();\n\t\t\t\tstate.wake.Notify();'
assert t.count(old2) == 1, ('quit', t.count(old2))
t = t.replace(old2, old2 + '\n\t\t\t\tg_shutdownStep.store(3, std::memory_order_release);')

old3 = ('\t\t\t\tif (std::ostream* stream = LifecycleProbeStream()) {\n'
        '\t\t\t\t\tutils::console(*stream, "platform destroy after join\\n");\n'
        '\t\t\t\t}\n\t\t\t\treturn 0;')
assert t.count(old3) == 1, ('after join', t.count(old3))
t = t.replace(old3,
              '\t\t\t\tg_shutdownStep.store(4, std::memory_order_release);\n'
              '\t\t\t\tg_shutdownFinished.store(true, std::memory_order_release);\n' + old3)

out = t.replace('\n', '\r\n') if crlf else t
open(p, 'wb').write((b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8'))
print('watchdog (WM_CLOSE armed) applied on pristine file')