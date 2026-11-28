#!/usr/bin/env python3
"""关窗耗时探针（R0 第四项：关窗 <2s）。

做法：CreateProcess 起 exe → 等它出现自己的顶层窗口 → PostMessage(WM_CLOSE)
→ 等到进程退出，记墙钟。**不改窗口大小/位置/最大化**（R6），只 SetForegroundWindow
之前先校验；这里连前台都不需要，纯 WM_CLOSE。

用法：python tools/probes/close_ms_probe.py build/Release/ui_gallery.exe [--auto]
"""
from __future__ import annotations

import ctypes
import ctypes.wintypes as wt
import subprocess
import sys
import time

user32 = ctypes.WinDLL("user32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

WM_CLOSE = 0x0010
EnumWindowsProc = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)


def window_pid(hwnd: int) -> int:
    pid = wt.DWORD()
    user32.GetWindowThreadProcessId(wt.HWND(hwnd), ctypes.byref(pid))
    return pid.value


def windows_of(pid: int) -> list[int]:
    found: list[int] = []

    def cb(hwnd, _lparam):
        if user32.IsWindowVisible(wt.HWND(hwnd)) and window_pid(hwnd) == pid:
            found.append(hwnd)
        return True

    user32.EnumWindows(EnumWindowsProc(cb), 0)
    return found


def find_window(pid: int, timeout_s: float) -> int:
    deadline = time.monotonic() + timeout_s
    found: list[int] = []

    def cb(hwnd, _lparam):
        if user32.IsWindowVisible(wt.HWND(hwnd)) and window_pid(hwnd) == pid:
            found.append(hwnd)
            return False
        return True

    while time.monotonic() < deadline:
        found.clear()
        user32.EnumWindows(EnumWindowsProc(cb), 0)
        if found:
            return found[0]
        time.sleep(0.02)
    return 0


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: close_ms_probe.py <exe> [args...]")
        return 2
    exe = sys.argv[1]
    extra = sys.argv[2:]
    started = time.monotonic()
    proc = subprocess.Popen([exe, *extra])
    hwnd = find_window(proc.pid, 30.0)
    if hwnd == 0:
        proc.kill()
        print(f"close_probe exe={exe} window=0 result=FAIL 原因=30s 内没等到窗口")
        return 1
    ready_ms = (time.monotonic() - started) * 1000.0
    t0 = time.monotonic()
    # 同进程的可见顶层窗口可能不止一个（弹层/工具窗）：全部投 WM_CLOSE。
    targets = windows_of(proc.pid) or [hwnd]
    for h in targets:
        user32.PostMessageW(wt.HWND(h), WM_CLOSE, 0, 0)
    try:
        code = proc.wait(timeout=5.0)
    except subprocess.TimeoutExpired:
        proc.kill()
        print(f"close_probe exe={exe} readyMs={ready_ms:.1f} closeMs=timeout result=FAIL")
        return 1
    close_ms = (time.monotonic() - t0) * 1000.0
    ok = close_ms < 2000.0 and code == 0
    print(f"close_probe exe={exe} readyMs={ready_ms:.1f} closeMs={close_ms:.1f} exit={code} "
          f"pass={1 if ok else 0}")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
