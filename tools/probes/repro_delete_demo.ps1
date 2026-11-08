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
  [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, int msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
  [DllImport("user32.dll")] public static extern bool IsHungAppWindow(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
function Key([int]$vk,[int]$scan,[int]$hold = 50,[int]$after = 250){
  [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds $hold
  [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds $after
}
function State([IntPtr]$h, [string]$tag) {
  $r = [IntPtr]::Zero
  $ok = [E]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 800, [ref]$r)
  $hung = [E]::IsHungAppWindow($h)
  $dump = ''
  if (Test-Path $global:dumpPath) {
    $last = (Get-Content $global:dumpPath -Tail 1)
    if ($last -match 'text=(\d+) caret=(\d+) anchor=(\d+).*?undo=(\d+) redo=(\d+) ime=(\d+) compose=(\d+) focused=(\d+)') {
      $dump = 'text=' + $Matches[1] + ' caret=' + $Matches[2] + ' undo=' + $Matches[4] + ' ime=' + $Matches[6] + ' compose=' + $Matches[7] + ' focused=' + $Matches[8]
    }
  }
  '  ' + $tag.PadRight(14) + ' responsive=' + [bool]$ok + ' IsHung=' + $hung + '  ' + $dump
}
Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 600
$global:dumpPath = "$root\artifacts\tmp\del2_dump.txt"
$trace = "$root\artifacts\tmp\del2_trace.txt"
Remove-Item -LiteralPath $global:dumpPath,$trace -Force -ErrorAction SilentlyContinue
$env:FUSION_TSF_LOG = $trace
$env:FUSION_UI_TEST_DUMP = $global:dumpPath
$proc = Start-Process -FilePath "$root\build\Release\fusion_window.exe" -PassThru
for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.HasExited -or $proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 2400
$h = $proc.MainWindowHandle
$cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
$o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
[E]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 350
$x = $o.x + [int]($cr.right * 0.785); $y = $o.y + [int]($cr.bottom * 0.394)
[E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 200
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 900
State $h 'click'
Key 0x23 0x4F 50 250
State $h 'End'
for ($k = 1; $k -le 12; $k++) {
  Key 0x08 0x0E 50 300
  if ($proc.HasExited) { '  进程已退出 exit=' + $proc.ExitCode; break }
  State $h ("backspace#" + $k)
}
'  === 再敲 n 看输入法还理不理 ==='
Key 0x4E 0x31 60 700
State $h 'N'
Key 0x49 0x17 60 700
State $h 'I'
Key 0x1B 0x01 60 400
State $h 'Esc'
if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }
Remove-Item Env:FUSION_TSF_LOG,Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
'  === TSF 轨迹尾部 24 行 ==='
if (Test-Path $trace) { Get-Content $trace -Tail 24 | ForEach-Object { '  ' + (($_ -split '\] ')[-1]) } } else { '  （无轨迹）' }