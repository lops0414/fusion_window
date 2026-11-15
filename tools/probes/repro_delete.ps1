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
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, int msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, int msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
  [DllImport("user32.dll")] public static extern bool IsHungAppWindow(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
function Key([int]$vk,[int]$scan,[int]$hold = 60,[int]$after = 200){
  [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds $hold
  [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds $after
}
function Probe([IntPtr]$h, [string]$tag) {
  $r = [IntPtr]::Zero
  $ok = [E]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 800, [ref]$r)
  $hung = [E]::IsHungAppWindow($h)
  $line = '  ' + $tag + '  responsive=' + [bool]$ok + '  IsHung=' + $hung
  return $line
}
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 600
$trace = "$root\artifacts\tmp\del_trace.txt"
$dump  = "$root\artifacts\tmp\del_dump.txt"
Remove-Item -LiteralPath $trace,$dump -Force -ErrorAction SilentlyContinue
$env:FUSION_TSF_LOG = $trace
$env:FUSION_UI_TEST_DUMP = $dump
$env:FUSION_GALLERY_PAGE = '16'
$proc = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.HasExited -or $proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 2500
$h = $proc.MainWindowHandle
[E]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 400
$cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
$o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
'  client=' + $cr.right + 'x' + $cr.bottom + ' origin=' + $o.x + ',' + $o.y
$x = $o.x + [int]($cr.right * 0.642); $y = $o.y + [int]($cr.bottom * 0.580)
[E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 200
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 900
Probe $h 'click'
Key 0x23 0x4F 50 200     # End
Probe $h 'End'
if (Test-Path $dump) { '  dump: ' + ((Get-Content $dump -Tail 1) -replace '^.*const\] ', '').Trim() }
for ($k = 1; $k -le 10; $k++) {
  Key 0x08 0x0E 50 320   # Backspace
  Probe $h ("backspace#" + $k)
  if ($proc.HasExited) { '  进程已退出 exit=' + $proc.ExitCode; break }
  if (Test-Path $dump) {
    $last = (Get-Content $dump -Tail 1)
    if ($last -match 'text=(\S+) caret=(\S+) anchor=(\S+)') { '    text=' + $Matches[1] + ' caret=' + $Matches[2] + ' anchor=' + $Matches[3] }
  }
}
'  === 再敲 N 看输入法还理不理 ==='
Key 0x4E 0x31 60 600
Probe $h 'N'
if (Test-Path $dump) { '  dump: ' + ((Get-Content $dump -Tail 1) -replace '^.*const\] ', '').Trim() }
$py = "$env:TEMP\shot_del.py"
@"
import ctypes
from PIL import ImageGrab
ctypes.windll.shcore.SetProcessDpiAwareness(2)
ImageGrab.grab(all_screens=True).save(r'$root\artifacts\frames_delete\repro_state.png')
"@ | Out-File -FilePath $py -Encoding utf8
& 'C:\Users\xiaoy\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe' $py
if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }
Remove-Item Env:FUSION_TSF_LOG,Env:FUSION_UI_TEST_DUMP,Env:FUSION_GALLERY_PAGE -ErrorAction SilentlyContinue
'  === TSF 轨迹尾部 ==='
if (Test-Path $trace) { Get-Content $trace -Tail 18 | ForEach-Object { '  ' + (($_ -split '\] ')[-1]) } } else { '  （没有轨迹）' }