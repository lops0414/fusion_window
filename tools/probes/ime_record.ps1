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
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, int msg, IntPtr w, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null

$root = 'D:\contribute\fusion_window'
$ff   = 'D:\Apps\ffmpeg\bin\ffmpeg.exe'
$outDir = "$root\artifacts\frames_ime"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

function Key([int]$vk,[int]$scan,[int]$holdMs = 70) {
  [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds $holdMs
  [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero)
}

function Record([string]$exe, [string]$tag, [bool]$gallery) {
  Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
  Get-Process ui_gallery     -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 700
  $proc = Start-Process -FilePath $exe -PassThru
  for ($i = 0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
  Start-Sleep -Milliseconds 2200
  $h = $proc.MainWindowHandle
  [E]::SetWindowPos($SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
  Start-Sleep -Milliseconds 400
  [E]::SetForegroundWindow($h) | Out-Null
  Start-Sleep -Milliseconds 300
  if ($gallery) {
    [E]::SendMessageW($h, (0x8000 + 0x70), [IntPtr]13, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 1100
  }
  $wr = New-Object E+RECT; [E]::GetWindowRect($h, [ref]$wr) | Out-Null
  $cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
  $o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
  $w = $wr.right - $wr.left
  $ht = $wr.bottom - $wr.top
  $w2 = [int]($w / 2) * 2; $h2 = [int]($ht / 2) * 2
  $out = "$outDir\$tag.mp4"
  Remove-Item -LiteralPath $out -Force -ErrorAction SilentlyContinue
  $ffArgs = "-y -f gdigrab -framerate 25 -offset_x $($wr.left) -offset_y $($wr.top) -video_size ${w2}x${h2} -i desktop -t 11 -c:v libx264 -preset veryfast -crf 26 -pix_fmt yuv420p $out"
  $enc = Start-Process -FilePath $ff -ArgumentList $ffArgs -PassThru -WindowStyle Hidden
  Start-Sleep -Milliseconds 900
  # 点进多行输入框
  if ($gallery) {
    $x = $o.x + [int]($cr.right * (1450.0 / 2304.0)); $y = $o.y + [int]($cr.bottom * (600.0 / 1396.0))
  } else {
    $x = $o.x + [int]($cr.right * 0.785); $y = $o.y + [int]($cr.bottom * 0.394)
  }
  [E]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 200
  [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
  [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 900
  Key 0x23 0x4F            # End
  Start-Sleep -Milliseconds 300
  Key 0x0D 0x1C            # Enter（宿主自己插换行，不经过 TSF）
  Start-Sleep -Milliseconds 500
  foreach ($k in @(@(0x4E,0x31), @(0x49,0x17), @(0x48,0x23), @(0x41,0x1E), @(0x4F,0x18))) {
    Key $k[0] $k[1]; Start-Sleep -Milliseconds 520
  }
  Start-Sleep -Milliseconds 2600
  Key 0x1B 0x01            # Esc 取消合成，露出已上屏/未上屏的文本
  Start-Sleep -Milliseconds 300
  $enc | Wait-Process -Timeout 40 -ErrorAction SilentlyContinue
  Start-Sleep -Milliseconds 400
  Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
  Start-Sleep -Milliseconds 500
  "  video -> $out  ($((Get-Item $out).Length) bytes)  crop=${w2}x${h2}+$($wr.left)+$($wr.top)"
}

Record "$root\artifacts\tmp\before\fusion_window_before.exe" 'demo_before' $false
Record "$root\artifacts\tmp\before\fusion_window_after.exe"  'demo_after'  $false
Record "$root\artifacts\tmp\before\ui_gallery_before.exe"    'gallery_before' $true
Record "$root\artifacts\tmp\before\ui_gallery_after.exe"     'gallery_after'  $true
Get-Process fusion_window, ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force