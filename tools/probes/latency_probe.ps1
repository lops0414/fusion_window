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
$global:r = [IntPtr]::Zero
$root = 'D:\contribute\fusion_window'
$dump = "$root\artifacts\tmp\lat_dump.txt"
Remove-Item -LiteralPath $dump -Force -ErrorAction SilentlyContinue
$env:FUSION_UI_TEST_DUMP = $dump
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
Start-Sleep -Milliseconds 1100
$cr = New-Object E+RECT; [E]::GetClientRect($hwnd, [ref]$cr) | Out-Null
$o = New-Object E+POINT; [E]::ClientToScreen($hwnd, [ref]$o) | Out-Null
$x = $o.x + [int]($cr.right * 0.60); $y = $o.y + [int]($cr.bottom * 0.36)
[E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 120
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 500
$samples = @()
for ($i = 0; $i -lt 10; $i++) {
  $before = [int](((Get-Content $dump -Tail 1) -replace '^.*?text=','') -replace ' .*','')
  $sw = [System.Diagnostics.Stopwatch]::StartNew()
  [E]::PostMessageW($hwnd, 0x0102, [IntPtr](97 + $i), [IntPtr]0) | Out-Null
  $seen = $false
  while ($sw.ElapsedMilliseconds -lt 200) {
    $now = [int](((Get-Content $dump -Tail 1) -replace '^.*?text=','') -replace ' .*','')
    if ($now -gt $before) { $seen = $true; break }
    Start-Sleep -Milliseconds 2
  }
  if ($seen) { $samples += $sw.Elapsed.TotalMilliseconds } else { $samples += 200 }
  Start-Sleep -Milliseconds 120
}
try { Stop-Process -Id $proc.Id -Force -ErrorAction Stop } catch {}
Remove-Item Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
$sorted = $samples | Sort-Object
'  字符输入到文本落地的延迟（ms，PostMessage 起算，含一帧派发）：'
'    ' + (($sorted | ForEach-Object { [math]::Round($_,1) }) -join ', ')
'    p50=' + [math]::Round($sorted[4],1) + '  max=' + [math]::Round($sorted[-1],1)