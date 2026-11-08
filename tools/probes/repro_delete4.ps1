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
  [DllImport("imm32.dll")] public static extern IntPtr ImmGetContext(IntPtr h);
  [DllImport("imm32.dll")] public static extern bool ImmSetOpenStatus(IntPtr himc, bool open);
  [DllImport("imm32.dll")] public static extern bool ImmGetOpenStatus(IntPtr himc);
  [DllImport("imm32.dll")] public static extern bool ImmReleaseContext(IntPtr h, IntPtr himc);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
function Key([int]$vk,[int]$scan,[int]$hold = 40,[int]$after = 200){
  [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds $hold
  [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds $after
}
function DumpState {
  if (-not (Test-Path $global:dumpPath)) { return '?' }
  $last = (Get-Content $global:dumpPath -Tail 1)
  if ($last -match 'text=(\d+) caret=(\d+) anchor=(\d+).*?lines=(\d+).*?ime=(\d+) compose=(\d+) focused=(\d+)') {
    return ('text=' + $Matches[1] + ' caret=' + $Matches[2] + ' lines=' + $Matches[4] + ' ime=' + $Matches[5] + ' compose=' + $Matches[6] + ' focused=' + $Matches[7])
  }
  return '?'
}
function Probe([IntPtr]$h) {
  $r = [IntPtr]::Zero
  $ok = [E]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 700, [ref]$r)
  return ([bool]$ok -and -not [E]::IsHungAppWindow($h))
}
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 600
$global:dumpPath = "$root\artifacts\tmp\del5_dump.txt"
$trace = "$root\artifacts\tmp\del5_trace.txt"
Remove-Item -LiteralPath $global:dumpPath,$trace -Force -ErrorAction SilentlyContinue
$env:FUSION_TSF_LOG = $trace
$env:FUSION_UI_TEST_DUMP = $global:dumpPath
$proc = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.HasExited -or $proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 2400
$h = $proc.MainWindowHandle
[E]::SetWindowPos($SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
Start-Sleep -Milliseconds 400
[E]::SetForegroundWindow($h) | Out-Null
# 中文输入法打开
$himc = [E]::ImmGetContext($h)
$openBefore = [E]::ImmGetOpenStatus($himc)
[E]::ImmSetOpenStatus($himc, $true) | Out-Null
$openAfter = [E]::ImmGetOpenStatus($himc)
[E]::ImmReleaseContext($h, $himc) | Out-Null
'  IME open: ' + $openBefore + ' -> ' + $openAfter
[E]::SendMessageW($h, (0x8000 + 0x70), [IntPtr]13, [IntPtr]::Zero) | Out-Null
Start-Sleep -Milliseconds 1300
$cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
$o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
$found = $false
foreach ($fy in @(0.36, 0.30, 0.42, 0.48, 0.54, 0.24)) {
  foreach ($fx in @(0.60, 0.72, 0.84)) {
    $x = $o.x + [int]($cr.right * $fx); $y = $o.y + [int]($cr.bottom * $fy)
    [E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 80
    [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 40
    [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 240
    $s = DumpState
    '  click(' + $fx + ',' + $fy + ') ' + $s
    if ($s -match 'focused=1') { $found = $true; break }
  }
  if ($found) { break }
}
if (-not $found) { '  未命中多行框'; if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }; exit 0 }
$himc = [E]::ImmGetContext($h)
'  IME open after click: ' + [E]::ImmGetOpenStatus($himc)
[E]::ImmReleaseContext($h, $himc) | Out-Null
Key 0x23 0x4F 50 250
'  End -> ' + (DumpState)
'  === 快速退格 40 次 ==='
for ($k = 1; $k -le 40; $k++) {
  Key 0x08 0x0E 30 40
  if ($k % 5 -eq 0) {
    $alive = Probe $h
    '  bs#' + $k + ' responsive=' + $alive + ' ' + (DumpState)
    if ($proc.HasExited) { '  进程退出 exit=' + $proc.ExitCode; break }
    if (-not $alive) { '  >>> 卡住了'; break }
  }
}
'  === 卡住后敲 n（应无反应）==='
Key 0x4E 0x31 60 500
'  n -> responsive=' + (Probe $h) + ' ' + (DumpState)
$py = "$env:TEMP\shot_del5.py"
@"
import ctypes
from PIL import ImageGrab
ctypes.windll.shcore.SetProcessDpiAwareness(2)
ImageGrab.grab(all_screens=True).save(r'$root\artifacts\frames_delete\repro5_state.png')
"@ | Out-File -FilePath $py -Encoding utf8
& 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe' $py
if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }
Remove-Item Env:FUSION_TSF_LOG,Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
'  === 轨迹尾部 28 行 ==='
if (Test-Path $trace) { Get-Content $trace -Tail 28 | ForEach-Object { '  ' + (($_ -split '\] ')[-1]) } }