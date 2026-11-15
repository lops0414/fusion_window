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
function Key([int]$vk,[int]$scan,[int]$hold = 50,[int]$after = 250){
  [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds $hold
  [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds $after
}
function DumpState {
  if (-not (Test-Path $global:dumpPath)) { return $null }
  $last = (Get-Content $global:dumpPath -Tail 1)
  if ($last -match 'text=(\d+) caret=(\d+) anchor=(\d+) win=(\d+) scrollY=(\S+) .*?lines=(\d+).*?ime=(\d+) compose=(\d+) focused=(\d+)') {
    return [pscustomobject]@{ text=[int]$Matches[1]; caret=[int]$Matches[2]; lines=[int]$Matches[6]; ime=[int]$Matches[7]; compose=[int]$Matches[8]; focused=[int]$Matches[9] }
  }
  return $null
}
function Probe([IntPtr]$h) {
  $r = [IntPtr]::Zero
  $ok = [E]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 700, [ref]$r)
  return ([bool]$ok -and -not [E]::IsHungAppWindow($h))
}
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 600
$global:dumpPath = "$root\artifacts\tmp\del3_dump.txt"
$trace = "$root\artifacts\tmp\del3_trace.txt"
Remove-Item -LiteralPath $global:dumpPath,$trace -Force -ErrorAction SilentlyContinue
$env:FUSION_TSF_LOG = $trace
$env:FUSION_UI_TEST_DUMP = $global:dumpPath
$proc = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.HasExited -or $proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 2200
$h = $proc.MainWindowHandle
[E]::SetWindowPos($SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
Start-Sleep -Milliseconds 400
[E]::SetForegroundWindow($h) | Out-Null
[E]::SendMessageW($h, (0x8000 + 0x70), [IntPtr]13, [IntPtr]::Zero) | Out-Null
Start-Sleep -Milliseconds 1300
$cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
$o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
'  client=' + $cr.right + 'x' + $cr.bottom + ' origin=' + $o.x + ',' + $o.y
$found = $false
foreach ($fy in @(0.30, 0.36, 0.42, 0.48, 0.54, 0.60)) {
  foreach ($fx in @(0.60, 0.75, 0.88)) {
    $x = $o.x + [int]($cr.right * $fx); $y = $o.y + [int]($cr.bottom * $fy)
    [E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 90
    [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
    [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 260
    $s = DumpState
    $f = if ($s) { $s.focused } else { -1 }
    '  click(' + $fx + ',' + $fy + ') focused=' + $f + ' text=' + $(if ($s) { $s.text } else { '?' })
    if ($f -eq 1) { $found = $true; break }
  }
  if ($found) { break }
}
if (-not $found) { '  没找到多行输入框，退出'; if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }; exit 0 }
'  === 退格 12 次 ==='
for ($k = 1; $k -le 12; $k++) {
  Key 0x08 0x0E 50 300
  $alive = Probe $h
  $s = DumpState
  '  bs#' + $k + ' responsive=' + $alive + ' text=' + $(if ($s) { $s.text } else { '?' }) + ' caret=' + $(if ($s) { $s.caret } else { '?' }) + ' focused=' + $(if ($s) { $s.focused } else { '?' })
  if ($proc.HasExited) { '  进程退出 exit=' + $proc.ExitCode; break }
}
'  === 敲 n / i ==='
Key 0x4E 0x31 60 500
'  after n responsive=' + (Probe $h) + ' dump=' + ($(DumpState) | Out-String).Trim()
Key 0x49 0x17 60 500
'  after i responsive=' + (Probe $h) + ' dump=' + ($(DumpState) | Out-String).Trim()
$py = "$env:TEMP\shot_del3.py"
@"
import ctypes
from PIL import ImageGrab
ctypes.windll.shcore.SetProcessDpiAwareness(2)
ImageGrab.grab(all_screens=True).save(r'$root\artifacts\frames_delete\repro3_state.png')
"@ | Out-File -FilePath $py -Encoding utf8
& 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe' $py
if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }
Remove-Item Env:FUSION_TSF_LOG,Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue
'  === 轨迹尾部 22 行 ==='
if (Test-Path $trace) { Get-Content $trace -Tail 22 | ForEach-Object { '  ' + (($_ -split '\] ')[-1]) } }