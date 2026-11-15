$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class E {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
function SetClip([string]$text) {
  for ($k = 0; $k -lt 20; $k++) { try { Set-Clipboard -Value $text; return } catch { Start-Sleep -Milliseconds 120 } }
  throw 'clipboard busy'
}
function Paste([string]$text) {
  SetClip $text
  [E]::keybd_event(0x11,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
  [E]::keybd_event(0x56,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
  [E]::keybd_event(0x56,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
  [E]::keybd_event(0x11,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 200
}
function Grab([string]$name) {
  $py = "$env:TEMP\grabfw_$name.py"
  @"
import ctypes
from PIL import ImageGrab
ctypes.windll.shcore.SetProcessDpiAwareness(2)
ImageGrab.grab(bbox=($($script:wr.left), $($script:wr.top), $($script:wr.right), $($script:wr.bottom)), all_screens=True).save(r'$root\artifacts\frames_scrollbar\demo_$name.png')
"@ | Out-File -FilePath $py -Encoding utf8
  & 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe' $py
  '  shot ' + $name
}
Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$proc = Start-Process -FilePath "$root\build\Release\fusion_window.exe" -PassThru
for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 2500
$h = $proc.MainWindowHandle
$script:wr = New-Object E+RECT; [E]::GetWindowRect($h, [ref]$script:wr) | Out-Null
$cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
$o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
'  client=' + $cr.right + 'x' + $cr.bottom + ' origin=' + $o.x + ',' + $o.y + ' window=' + ($script:wr.right-$script:wr.left) + 'x' + ($script:wr.bottom-$script:wr.top)
[E]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 400
$x = $o.x + [int]($cr.right * 0.785); $y = $o.y + [int]($cr.bottom * 0.394)
[E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 250
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 900
Grab 'a_before'
for ($i = 0; $i -lt 14; $i++) { Paste ("第 {0} 行：逐行输入，测试滚动条是否出现。`r`n" -f $i) }
Start-Sleep -Milliseconds 900
Grab 'b_typed14'
Start-Sleep -Milliseconds 400
Stop-Process -Id $proc.Id -Force
Start-Sleep -Milliseconds 400
'  done'
