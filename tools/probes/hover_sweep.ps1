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
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { try { Stop-Process -Id $_.Id -Force -ErrorAction Stop } catch {} }
Start-Sleep -Milliseconds 500
$proc = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.HasExited) { break }; if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $proc.MainWindowHandle; break } }
Start-Sleep -Milliseconds 2200
[E]::SetWindowPos($SetWindowPos($hwnd, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
Start-Sleep -Milliseconds 300
[E]::SetForegroundWindow($hwnd) | Out-Null
Start-Sleep -Milliseconds 500
$cr = New-Object E+RECT; [E]::GetClientRect($hwnd, [ref]$cr) | Out-Null
$o = New-Object E+POINT; [E]::ClientToScreen($hwnd, [ref]$o) | Out-Null
# 导航区依次扫过 4 项（约每项 44px）
$navX = $o.x + [int]($cr.right * 0.12)
$navY = $o.y + [int]($cr.bottom * 0.24)
foreach ($i in 0..3) {
  [E]::SetCursorPos($navX, $navY + $i * 44) | Out-Null
  Start-Sleep -Milliseconds 260
}
# 再扫过列表项 2..4
$listX = $o.x + [int]($cr.right * 0.60)
$listY = $o.y + [int]($cr.bottom * 0.55)
foreach ($i in 0..3) {
  [E]::SetCursorPos($listX, $listY + $i * 47) | Out-Null
  Start-Sleep -Milliseconds 240
}
# 鼠标移开
[E]::SetCursorPos($o.x + 30, $o.y + 30) | Out-Null
Start-Sleep -Milliseconds 900
$py = "$env:TEMP\shot_hover.py"
@"
import ctypes
from PIL import ImageGrab
ctypes.windll.shcore.SetProcessDpiAwareness(2)
ImageGrab.grab(all_screens=True).save(r'$root\artifacts\frames_delete\hover_after_fix.png')
"@ | Out-File -FilePath $py -Encoding utf8
& 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe' $py
'  shot ok'
try { Stop-Process -Id $proc.Id -Force -ErrorAction Stop } catch {}