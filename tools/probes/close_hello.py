import ctypes
import ctypes.wintypes as wt
import subprocess
import sys
import time

EXE = r'D:\contribute\fusion_window\build\Release\ui_hello.exe'
WM_CLOSE = 0x0010

user32 = ctypes.windll.user32
user32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
user32.IsWindowVisible.argtypes = [wt.HWND]
user32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]


def windows_of(pid):
    found = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(hwnd, _):
        proc = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(proc))
        if proc.value == pid and user32.IsWindowVisible(hwnd):
            found.append(hwnd)
        return True

    user32.EnumWindows(cb, 0)
    return found


proc = subprocess.Popen([EXE])
hwnd = None
for _ in range(100):
    time.sleep(0.1)
    if proc.poll() is not None:
        raise SystemExit(f'exited early code={proc.returncode}')
    wins = windows_of(proc.pid)
    if wins:
        hwnd = wins[0]
        break
if hwnd is None:
    raise SystemExit('no window')

# 等首帧稳定（进程刚起来就关会把启动期算进退出耗时）。
time.sleep(1.5)
start = time.perf_counter()
user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
try:
    proc.wait(timeout=10)
except subprocess.TimeoutExpired:
    proc.kill()
    raise SystemExit('HANG: ui_hello did not exit within 10s')
elapsed = (time.perf_counter() - start) * 1000.0
print(f'ui_hello exit_ms={elapsed:.1f} exit_code={proc.returncode} hang={elapsed > 2000.0}')