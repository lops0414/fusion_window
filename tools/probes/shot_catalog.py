import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

from PIL import ImageGrab

ROOT = r"D:\contribute\fusion_window"
DEFAULT_EXE = os.path.join(ROOT, "build", "Release", "ui_gallery.exe")

try:
    ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
except Exception:
    ctypes.windll.shcore.SetProcessDpiAwareness(2)

user32 = ctypes.windll.user32
user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.GetClientRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.ClientToScreen.argtypes = [wt.HWND, ctypes.POINTER(wt.POINT)]
user32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
user32.SetForegroundWindow.argtypes = [wt.HWND]
user32.GetForegroundWindow.restype = wt.HWND
user32.IsWindowVisible.argtypes = [wt.HWND]
user32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
user32.SystemParametersInfoW.argtypes = [wt.UINT, wt.UINT, ctypes.c_void_p, wt.UINT]

WM_CLOSE = 0x0010
SPI_GETWORKAREA = 0x0030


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


def client_rect(hwnd):
    cr = wt.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(cr))
    origin = wt.POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(origin))
    return origin.x, origin.y, cr.right - cr.left, cr.bottom - cr.top


def close(proc, hwnd):
    user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
    try:
        proc.wait(timeout=3)
    except subprocess.TimeoutExpired:
        proc.kill()


def main():
    page = int(sys.argv[1])
    out = sys.argv[2]
    exe = sys.argv[3] if len(sys.argv) > 3 else DEFAULT_EXE

    work = wt.RECT()
    user32.SystemParametersInfoW(SPI_GETWORKAREA, 0, ctypes.byref(work), 0)

    subprocess.run(["taskkill", "/F", "/IM", "ui_gallery.exe"], capture_output=True)
    time.sleep(0.4)

    for attempt in range(6):
        env = dict(os.environ)
        env["FUSION_GALLERY_PAGE"] = str(page)
        proc = subprocess.Popen([exe], env=env)

        hwnd = None
        for _ in range(100):
            time.sleep(0.1)
            if proc.poll() is not None:
                raise SystemExit(f"ui_gallery exited early code={proc.returncode}")
            wins = windows_of(proc.pid)
            if wins:
                hwnd = wins[0]
                break
        if hwnd is None:
            raise SystemExit("no main window")

        fg = False
        for _ in range(20):
            user32.SetForegroundWindow(hwnd)
            time.sleep(0.15)
            if user32.GetForegroundWindow() == hwnd:
                fg = True
                break
        if not fg:
            close(proc, hwnd)
            raise SystemExit("window is not foreground; screenshot abandoned (R26)")

        # 预热结束后再切页：FUSION_GALLERY_PAGE 会被 FinishWarmup() 的 ShowPage(0) 覆盖。
        time.sleep(1.2)
        x, y, w, h = client_rect(hwnd)
        if w < 2000 or h < 1000:
            close(proc, hwnd)
            raise SystemExit(f"client rect looks DPI-virtualized: {w}x{h}")
        # R26 不许挪窗口：启动位置若压到任务栏（客户区被任务栏盖住），
        # 直接关掉重开，等 CW_USEDEFAULT 级联出一个完整可见的位置。
        if not (x >= work.left and y >= work.top and x + w <= work.right and y + h <= work.bottom):
            print(f"attempt {attempt}: client=({x},{y},{w},{h}) work=({work.left},{work.top},{work.right},{work.bottom}) -> relaunch")
            close(proc, hwnd)
            time.sleep(0.8)
            continue

        if page != 0:
            user32.PostMessageW(hwnd, 0x8000 + 0x70, page, 0)
        time.sleep(1.0)

        # 只截客户区矩形（R26：不截整屏，也不截别的窗口）。
        image = ImageGrab.grab(bbox=(x, y, x + w, y + h), all_screens=True)
        image.save(out)
        print(f"page={page} client=({x},{y},{w},{h}) work=({work.left},{work.top},{work.right},{work.bottom}) out={out}")
        close(proc, hwnd)
        return

    raise SystemExit("could not get a fully visible window position in 6 attempts")


main()