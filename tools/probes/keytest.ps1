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
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
$dump = "$root\artifacts\tmp\dump_keytest.txt"
Remove-Item -LiteralPath $dump -Force -ErrorAction SilentlyContinue
$env:FUSION_UI_TEST_DUMP = $dump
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
$null = [E]::keybd_event(0x41,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
$null = [E]::keybd_event(0x42,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
$null = [E]::keybd_event(0x42,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
$null = [E]::keybd_event(0x41,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 150
$null = [E]::keybd_event(0x0D,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
$null = [E]::keybd_event(0x0D,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 150
$null = [E]::keybd_event(0x43,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
$null = [E]::keybd_event(0x44,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
$null = [E]::keybd_event(0x43,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
$null = [E]::keybd_event(0x0D,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
$null = [E]::keybd_event(0x0D,0,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds 900
Stop-Process -Id $proc.Id -Force
Start-Sleep -Milliseconds 700
$line = Get-Content -LiteralPath $dump -Tail 1
'  ' + ([regex]::Match($line, 'text=\d+ caret=\d+ anchor=\d+').Value)
'  ' + ([regex]::Match($line, 'undo=\d+ redo=\d+').Value)
'  ' + ([regex]::Match($line, 'layoutH=[\d.]+ lines=\d+ winChars=\d+').Value)
'  ' + ([regex]::Match($line, 'showV=\d maxScrollY=[\d.]+').Value)
