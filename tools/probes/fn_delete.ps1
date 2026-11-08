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
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, int msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, int msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, int msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
function Key([int]$vk,[int]$scan,[int]$hold = 40,[int]$after = 160){
  # 直接把 WM_KEYDOWN/WM_KEYUP 投给窗口：不依赖前台焦点，测试结果才可判定。
  [E]::PostMessageW($global:AppHwnd, 0x0100, [IntPtr]$vk, [IntPtr]0) | Out-Null
  Start-Sleep -Milliseconds $hold
  [E]::PostMessageW($global:AppHwnd, 0x0101, [IntPtr]$vk, [IntPtr]0) | Out-Null
  Start-Sleep -Milliseconds $after
}
function Kill($p) { try { if ($p -and -not $p.HasExited) { Stop-Process -Id $p.Id -Force -ErrorAction Stop } } catch { } }
function DumpLen($path) {
  if (-not (Test-Path $path)) { return -1 }
  $t = Get-Content $path -Tail 1
  if ($t -match 'text=(\d+)') { return [int]$Matches[1] }
  return -1
}
function UIAlive([IntPtr]$h) {
  $r = [IntPtr]::Zero
  $ok = [E]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 700, [ref]$r)
  return [bool]$ok
}
$results = [System.Collections.Generic.List[string]]::new()
for ($launch = 1; $launch -le 16; $launch++) {
  Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { Kill $_ }
  Start-Sleep -Milliseconds 500
  $dump = "$root\artifacts\tmp\fn_dump_$launch.txt"
  $trace = "$root\artifacts\tmp\fn_trace_$launch.txt"
  Remove-Item -LiteralPath $dump,$trace -Force -ErrorAction SilentlyContinue
  if ($env:FUSION_KEEP_TRACE -eq '1') { $env:FUSION_TSF_LOG = $trace }
  $env:FUSION_UI_TEST_DUMP = $dump
  $proc = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
  for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.HasExited -or $proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
  Start-Sleep -Milliseconds 2200
  $h = $proc.MainWindowHandle
  $global:AppHwnd = $h
  [E]::SetWindowPos($SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
  Start-Sleep -Milliseconds 300
  [E]::SetForegroundWindow($h) | Out-Null
  [E]::SendMessageW($h, (0x8000 + 0x70), [IntPtr]13, [IntPtr]::Zero) | Out-Null
  Start-Sleep -Milliseconds 1100
  $cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
  $o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
  $x = $o.x + [int]($cr.right * 0.60); $y = $o.y + [int]($cr.bottom * 0.36)
  [E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 120
  [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
  [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 450
  $len0 = DumpLen $dump
  Key 0x23 0x4F
  Start-Sleep -Milliseconds 300
  $lenEnd = DumpLen $dump
  for ($k = 0; $k -lt 6; $k++) { Key 0x08 0x0E }
  Start-Sleep -Milliseconds 400
  $lenAfter = DumpLen $dump
  $alive = UIAlive $h
  if ($lenEnd - 6 -eq $lenAfter -and $alive -and -not $proc.HasExited) {
    $results.Add("launch $launch : 正常  ($len0 -> $lenEnd -> $lenAfter，退格 6 次生效)")
  } else {
    $results.Add("launch $launch : 异常  len0=$len0 lenEnd=$lenEnd lenAfter=$lenAfter uiAlive=$alive exited=$($proc.HasExited)")
  }
  Kill $proc
  Start-Sleep -Milliseconds 300
}
Remove-Item Env:FUSION_TSF_LOG,Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { Kill $_ }
$results | ForEach-Object { '  ' + $_ }