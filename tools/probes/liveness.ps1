$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class E {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
$env:FUSION_GALLERY_PAGE = '0'
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$proc = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
for ($i=0; $i -lt 100; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 1600
$h = $proc.MainWindowHandle
[E]::SetForegroundWindow($h) | Out-Null
[E]::SendMessageW($h, (0x8000 + 0x70), [IntPtr]13, [IntPtr]::Zero) | Out-Null
Start-Sleep -Milliseconds 900
$cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
$o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
$x = $o.x + [int]($cr.right * (1450.0/2304.0)); $y = $o.y + [int]($cr.bottom * (600.0/1396.0))
[E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 150
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 800
for ($i = 0; $i -lt 14; $i++) {
  foreach ($ch in @([char]'L',[char]'I',[char]'N',[char]'E',[char]' ',[char](48 + ($i % 10)))) {
    [E]::PostMessageW($h, 0x0102, [IntPtr][int]$ch, [IntPtr]1) | Out-Null
    Start-Sleep -Milliseconds 25
  }
  [E]::PostMessageW($h, 0x0102, [IntPtr]10, [IntPtr]1) | Out-Null
  Start-Sleep -Milliseconds 70
}
$py = "$env:TEMP\grab3.py"
$bbox = "$($o.x - 13), $($o.y - 58), $($o.x - 13 + ($w = 2322)), $($o.y - 58 + 1461)"
@"
import ctypes, time
from PIL import ImageGrab
ctypes.windll.shcore.SetProcessDpiAwareness(2)
for i in range(3):
    ImageGrab.grab(bbox=($($o.x - 13), $($o.y - 58), $($o.x - 13 + 2322), $($o.y - 58 + 1461)), all_screens=True).save(r'$root\artifacts\frames_scrollbar\live_' + str(i) + '.png')
    time.sleep(0.45)
"@ | Out-File -FilePath $py -Encoding utf8
& 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe' $py
'  grabbed 3'
# 再抖一下鼠标，然后抓第 4 张
[E]::SetCursorPos($x+3, $y) | Out-Null; Start-Sleep -Milliseconds 250
& 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe' $py
'  grabbed after nudge'
Start-Sleep -Milliseconds 300
Stop-Process -Id $proc.Id -Force
'  done'
