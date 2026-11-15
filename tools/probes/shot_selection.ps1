$ErrorActionPreference = 'Continue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class E {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, int msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, int msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
$global:r = [IntPtr]::Zero
Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { try { Stop-Process -Id $_.Id -Force -ErrorAction Stop } catch {} }
Start-Sleep -Milliseconds 400
$proc = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.HasExited) { break }; if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $proc.MainWindowHandle; break } }
Start-Sleep -Milliseconds 2200
[E]::SetWindowPos($SetWindowPos($hwnd, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
Start-Sleep -Milliseconds 300
[E]::SetForegroundWindow($hwnd) | Out-Null
$null = [E]::SendMessageTimeoutW($hwnd, (0x8000 + 0x70), [IntPtr]13, [IntPtr]::Zero, 0x0002, 1500, [ref]$global:r)
Start-Sleep -Milliseconds 1200
$cr = New-Object E+RECT; [E]::GetClientRect($hwnd, [ref]$cr) | Out-Null
$o = New-Object E+POINT; [E]::ClientToScreen($hwnd, [ref]$o) | Out-Null
$x = $o.x + [int]($cr.right * 0.60); $y = $o.y + [int]($cr.bottom * 0.36)
[E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 120
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 400
# 全选：Ctrl+A
[E]::PostMessageW($hwnd, 0x0100, [IntPtr]0x11, [IntPtr]0) | Out-Null
Start-Sleep -Milliseconds 40
[E]::PostMessageW($hwnd, 0x0100, [IntPtr]0x41, [IntPtr]0) | Out-Null
Start-Sleep -Milliseconds 40
[E]::PostMessageW($hwnd, 0x0101, [IntPtr]0x41, [IntPtr]0) | Out-Null
Start-Sleep -Milliseconds 40
[E]::PostMessageW($hwnd, 0x0101, [IntPtr]0x11, [IntPtr]0) | Out-Null
Start-Sleep -Milliseconds 600
$py = "$env:TEMP\shot_sel.py"
@"
import ctypes
from PIL import ImageGrab
ctypes.windll.shcore.SetProcessDpiAwareness(2)
img = ImageGrab.grab(all_screens=True)
img.save(r'$root\artifacts\frames_delete\selection_light.png')
img.crop(($($proc.MainWindowHandle -eq [IntPtr]::Zero), 0, 0, 0)) if False else None
"@ | Out-File -FilePath $py -Encoding utf8
& 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe' $py
'  shot ok'
try { Stop-Process -Id $proc.Id -Force -ErrorAction Stop } catch {}