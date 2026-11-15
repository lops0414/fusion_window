param([int]$PasteChars = 6000, [int]$WheelNotches = 3, [int]$WheelDelta = -120)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class D {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[D]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$Dump = 'D:\contribute\fusion_window\artifacts\tmp\ui_dump4.txt'
Remove-Item -LiteralPath $Dump -Force -ErrorAction SilentlyContinue
$txt = Get-Content -LiteralPath 'D:\contribute\fusion_window\artifacts\samples\候补圣女.txt' -Raw -Encoding UTF8
if ($txt.Length -gt $PasteChars) { $txt = $txt.Substring(0, $PasteChars) }
Set-Clipboard -Value $txt
$env:FUSION_GALLERY_PAGE = '0'
$env:FUSION_UI_TEST_DUMP = $Dump
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath 'D:\contribute\fusion_window\build\Release\ui_gallery.exe' -PassThru
for ($i = 0; $i -lt 100; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 1800
$hwnd = $p.MainWindowHandle
[UInt32]$kWmGalleryPage = 0x8000 + 0x70
[D]::SendMessageW($hwnd, $kWmGalleryPage, [IntPtr]13, [IntPtr]::Zero) | Out-Null
Start-Sleep -Milliseconds 800
$cr = New-Object D+RECT; [D]::GetClientRect($hwnd, [ref]$cr) | Out-Null
$o = New-Object D+POINT; [D]::ClientToScreen($hwnd, [ref]$o) | Out-Null
$cw = $cr.right; $ch = $cr.bottom
"  client=${cw}x${ch} origin=$($o.x),$($o.y) lines=" + ((Get-Content -LiteralPath $Dump -ErrorAction SilentlyContinue | Measure-Object).Count)
# 点进多行输入框（画面 2304x1396 里的 749..2177 x 503..691）
$x = $o.x + [int]($cw * (1450.0/2304.0)); $y = $o.y + [int]($ch * (600.0/1396.0))
[D]::SetCursorPos($x, $y) | Out-Null
Start-Sleep -Milliseconds 150
[D]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 80
[D]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 900
$lines = Get-Content -LiteralPath $Dump -ErrorAction SilentlyContinue
"  after click point=$x,$y lines=$($lines.Count) focus=" + (($lines[-1] -split ' ')[-1])
# Ctrl+V
[D]::keybd_event(0x11, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[D]::keybd_event(0x56, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[D]::keybd_event(0x56, 0, 2, [UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[D]::keybd_event(0x11, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 1500
$lines = Get-Content -LiteralPath $Dump
"  after paste lines=$($lines.Count) last=" + (($lines[-1] -split ' ')[2])
"  paste line: " + $lines[-1]
# 滚轮
for ($i = 0; $i -lt $WheelNotches; $i++) {
  [D]::mouse_event(0x0800, 0, 0, $WheelDelta, [UIntPtr]::Zero)
  Start-Sleep -Milliseconds 500
}
Start-Sleep -Milliseconds 800
"  after wheel lines=" + ((Get-Content -LiteralPath $Dump).Count)
Copy-Item $Dump 'D:\contribute\fusion_window\artifacts\tmp\ui_dump4_snapshot.txt' -Force
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
