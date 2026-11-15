import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\src\scrollbar_controls_test.cpp')
t = p.read_text(encoding='utf-8-sig').replace('\r\n', '\n')

old = "\t\tdefault:\n\t\t\tbreak;\n\t\t}\n\t};"
new = """\t\tdefault:
\t\t\tbreak;
\t\t}
\t\t// R44：自动模式必须自驱动帧——不能等 OS 鼠标移动才继续；超 60s 判失败并关窗。\t\tif (!g_finished) {
\t\t\tif (g_autoStartMs <= 0.0) {
\t\t\t\tg_autoStartMs = now;
\t\t\t}
\t\t\telse if (now - g_autoStartMs > 60000.0) {
\t\t\t\t++g_failures;
\t\t\t\tLog("scrollbar: AUTO TIMEOUT step={} elapsedMs={:.0f}", step, now - g_autoStartMs);
\t\t\t\tg_finished = true;
\t\t\t\tif (g_app != nullptr) {
\t\t\t\t\tg_closeRequestedMs = NowMs();
\t\t\t\t\tg_app->close();
\t\t\t\t}
\t\t\t}
\t\t\tfusion::platform::UiWindowLoop::Instance().RequestRedraw();
\t\t}
\t};"""
assert t.count(old) == 1, ('block', t.count(old))
t = t.replace(old, new)

old2 = "double g_closeRequestedMs = -1.0;"
new2 = "double g_closeRequestedMs = -1.0;\ndouble g_autoStartMs = 0.0;   // R44：自动模式自驱动帧 + 60s 超时"
assert t.count(old2) == 1
t = t.replace(old2, new2)

p.write_text(t, encoding='utf-8', newline='\n')
print('patched autoframe')
