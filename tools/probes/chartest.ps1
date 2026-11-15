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
$dump = "$root\artifacts\tmp\dump_chartest.txt"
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
# 直接投 WM_CHAR：绕过 IME，等价于"逐行键入文本 + 回车"
for ($i = 0; $i -lt 14; $i++) {
  foreach ($ch in @([char]'L',[char]'I',[char]'N',[char]'E',[char]' ',[char](48 + ($i % 10)))) {
    [E]::PostMessageW($h, 0x0102, [IntPtr][int]$ch, [IntPtr]1) | Out-Null
    Start-Sleep -Milliseconds 25
  }
  [E]::PostMessageW($h, 0x0102, [IntPtr]10, [IntPtr]1) | Out-Null   # LF
  Start-Sleep -Milliseconds 60
}
Start-Sleep -Milliseconds 900
Stop-Process -Id $proc.Id -Force
Start-Sleep -Milliseconds 700
$line = Get-Content -LiteralPath $dump -Tail 1
'  ' + ([regex]::Match($line, 'text=\d+ caret=\d+ anchor=\d+').Value)
'  ' + ([regex]::Match($line, 'layoutH=[\d.]+ lines=\d+ winChars=\d+').Value)
'  ' + ([regex]::Match($line, 'showV=\d maxScrollY=[\d.]+').Value)
'  ' + ([regex]::Match($line, 'undo=\d+ redo=\d+').Value)
