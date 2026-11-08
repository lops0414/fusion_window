param([string]$Tag = 'before', [int]$WheelNotches = 6, [int]$PasteChars = 6000, [int]$RecordSeconds = 18)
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
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$dump = "D:\contribute\fusion_window\artifacts\tmp\dump_$Tag.txt"
$video = "D:\contribute\fusion_window\artifacts\records\caret_scroll_$Tag.mp4"
Remove-Item -LiteralPath $dump,$video -Force -ErrorAction SilentlyContinue
$txt = Get-Content -LiteralPath 'D:\contribute\fusion_window\artifacts\samples\候补圣女.txt' -Raw -Encoding UTF8
if ($txt.Length -gt $PasteChars) { $txt = $txt.Substring(0, $PasteChars) }
Set-Clipboard -Value $txt
$env:FUSION_GALLERY_PAGE = '0'
$env:FUSION_UI_TEST_DUMP = $dump
Get-Process ui_gallery,ffmpeg -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$p = Start-Process -FilePath 'D:\contribute\fusion_window\build\Release\ui_gallery.exe' -PassThru
for ($i = 0; $i -lt 100; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 2000
$hwnd = $p.MainWindowHandle
# 窗口放到固定位置，方便录像裁切
[E]::SetWindowPos($SetWindowPos($hwnd, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
Start-Sleep -Milliseconds 400
[E]::SetForegroundWindow($hwnd) | Out-Null
[UInt32]$kWmGalleryPage = 0x8000 + 0x70
[E]::SendMessageW($hwnd, $kWmGalleryPage, [IntPtr]13, [IntPtr]::Zero) | Out-Null
Start-Sleep -Milliseconds 900
$wr = New-Object E+RECT; [E]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
$cr = New-Object E+RECT; [E]::GetClientRect($hwnd, [ref]$cr) | Out-Null
$o = New-Object E+POINT; [E]::ClientToScreen($hwnd, [ref]$o) | Out-Null
$cw = $cr.right; $ch = $cr.bottom
"  tag=$Tag client=${cw}x${ch} origin=$($o.x),$($o.y) window=$($wr.left),$($wr.top),$($wr.right),$($wr.bottom)"
$ww = $wr.right - $wr.left; $wh = $wr.bottom - $wr.top
$ff = Start-Process -FilePath 'D:\Apps\ffmpeg\bin\ffmpeg.exe' -ArgumentList @(
  '-v','error','-f','gdigrab','-framerate','30','-offset_x',"$($wr.left)",'-offset_y',"$($wr.top)",
  '-video_size',"${ww}x${wh}",'-i','desktop','-t',"$RecordSeconds",'-vf','scale=trunc(iw/2)*2:trunc(ih/2)*2','-c:v','libx264','-preset','veryfast',
  '-pix_fmt','yuv420p','-y',$video) -PassThru -WindowStyle Hidden
Start-Sleep -Milliseconds 1200
# 点进多行输入框
$x = $o.x + [int]($cw * (1450.0/2304.0)); $y = $o.y + [int]($ch * (600.0/1396.0))
[E]::SetCursorPos($x, $y) | Out-Null
Start-Sleep -Milliseconds 150
[E]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[E]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 900
"  focus line: " + ((Get-Content -LiteralPath $dump -Tail 1) -split ' ')[-1]
# Ctrl+V
[E]::keybd_event(0x11, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 70
[E]::keybd_event(0x56, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 70
[E]::keybd_event(0x56, 0, 2, [UIntPtr]::Zero); Start-Sleep -Milliseconds 70
[E]::keybd_event(0x11, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 2000
"  after paste: " + ((Get-Content -LiteralPath $dump -Tail 1) -split ' ')[2..4] -join ' '
# 滚轮：每次一格，中间留时间给录像
for ($i = 0; $i -lt $WheelNotches; $i++) {
  [E]::mouse_event(0x0800, 0, 0, -120, [UIntPtr]::Zero)
  Start-Sleep -Milliseconds 450
}
Start-Sleep -Milliseconds 3000
[E]::mouse_event(0x0800, 0, 0, 120, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 1500
$ff | Wait-Process -Timeout 40 -ErrorAction SilentlyContinue
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
"  dump lines: " + ((Get-Content -LiteralPath $dump -ErrorAction SilentlyContinue).Count)
"  video: " + (Test-Path $video)
