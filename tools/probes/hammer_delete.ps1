$ErrorActionPreference = 'Stop'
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
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, int msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, int msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
  [DllImport("user32.dll")] public static extern bool IsHungAppWindow(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
function Key([int]$vk,[int]$scan,[int]$hold = 30,[int]$after = 45){
  [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds $hold
  [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds $after
}
function DumpLine {
  if (-not (Test-Path $global:dumpPath)) { return '' }
  return (Get-Content $global:dumpPath -Tail 1)
}
function UIAlive([IntPtr]$h) {
  $r = [IntPtr]::Zero
  $ok = [E]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 600, [ref]$r)
  return ([bool]$ok -and -not [E]::IsHungAppWindow($h))
}
$results = @()
for ($launch = 1; $launch -le 5; $launch++) {
  Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 500
  $global:dumpPath = "$root\artifacts\tmp\hammer_dump_$launch.txt"
  $trace = "$root\artifacts\tmp\hammer_trace_$launch.txt"
  Remove-Item -LiteralPath $global:dumpPath,$trace -Force -ErrorAction SilentlyContinue
  $env:FUSION_TSF_LOG = $trace
  $env:FUSION_UI_TEST_DUMP = $global:dumpPath
  $proc = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
  for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.HasExited -or $proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
  Start-Sleep -Milliseconds 2200
  $h = $proc.MainWindowHandle
  [E]::SetWindowPos($SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
  Start-Sleep -Milliseconds 300
  [E]::SetForegroundWindow($h) | Out-Null
  [E]::SendMessageW($h, (0x8000 + 0x70), [IntPtr]13, [IntPtr]::Zero) | Out-Null
  Start-Sleep -Milliseconds 1100
  $cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
  $o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
  $focused = $false
  foreach ($fy in @(0.36, 0.30, 0.42, 0.24, 0.48)) {
    foreach ($fx in @(0.60, 0.72, 0.84)) {
      $x = $o.x + [int]($cr.right * $fx); $y = $o.y + [int]($cr.bottom * $fy)
      [E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 70
      [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
      [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 230
      if ((DumpLine) -match 'focused=1') { $focused = $true; break }
    }
    if ($focused) { break }
  }
  if (-not $focused) { $results += "launch $launch : 未命中输入框"; continue }
  $hung = $false
  $round = 0
  for ($round = 1; $round -le 14 -and -not $hung; $round++) {
    Key 0x23 0x4F
    for ($k = 0; $k -lt 5; $k++) { Key 0x08 0x0E }
    foreach ($k in @(@(0x4E,0x31), @(0x49,0x17), @(0x48,0x23))) { Key $k[0] $k[1] }
    Key 0x1B 0x01
    # 判卡死：渲染线程不再写 dump（有动画 = 每帧都写）
    $stamp0 = (Get-Item $global:dumpPath).LastWriteTime
    Start-Sleep -Milliseconds 700
    $stamp1 = (Get-Item $global:dumpPath).LastWriteTime
    $ui = UIAlive $h
    if ($stamp0 -eq $stamp1) {
      Start-Sleep -Milliseconds 700
      $stamp2 = (Get-Item $global:dumpPath).LastWriteTime
      if ($stamp2 -eq $stamp1) {
        $hung = $true
        $results += "launch $launch round $round : 卡死 dump 停止刷新 uiAlive=$ui  dump=" + (DumpLine)
      }
    }
    if ($proc.HasExited) { $results += "launch $launch round $round : 进程崩溃 exit=$($proc.ExitCode)"; $hung = $true }
  }
  if (-not $hung) { $results += "launch $launch : 14 轮无异常" }
  if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }
  Start-Sleep -Milliseconds 400
}
Remove-Item Env:FUSION_TSF_LOG,Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
$results | ForEach-Object { '  ' + $_ }