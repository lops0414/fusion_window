Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class WA {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, IntPtr extra);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, IntPtr pid);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
  [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][WA]::SetProcessDpiAwarenessContext([IntPtr](-4))
$exe = "D:\contribute\fusion_window\build\Release\fusion_window.exe"
$dir = "D:\contribute\fusion_window\artifacts\frames_ime"
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { Write-Output "no-window"; exit 1 }
$okFg = $false
for ($i=0; $i -lt 12; $i++) {
  [void][WA]::SetForegroundWindow($h); Start-Sleep -Milliseconds 200
  if ([WA]::GetForegroundWindow() -eq $h) { $okFg = $true; break }
}
$tid = [WA]::GetWindowThreadProcessId($h, [IntPtr]::Zero)
$cur = [WA]::GetCurrentThreadId()
[void][WA]::AttachThreadInput($cur, $tid, $true)
[void][WA]::SetFocus($h)
[void][WA]::AttachThreadInput($cur, $tid, $false)
$r = New-Object WA+RECT
[void][WA]::GetWindowRect($h, [ref]$r)
$scale = ($r.Right - $r.Left) / 960.0
$w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top

[void][WA]::SetCursorPos($r.Left + [int](240*$scale), $r.Top + [int](14*$scale))
Start-Sleep -Milliseconds 150
[WA]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 60
[WA]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 800

function Snap([string]$name, [int]$n) {
  Start-Sleep -Milliseconds 380
  $bmp = New-Object System.Drawing.Bitmap $w, $ht
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hd = $g.GetHdc()
  [void][WA]::PrintWindow($h, $hd, 2)
  $g.ReleaseHdc($hd)
  $bmp.Save((Join-Path $dir $name), [System.Drawing.Imaging.ImageFormat]::Png)
  $g.Dispose(); $bmp.Dispose()
}
function Key([byte]$vk) {
  [WA]::keybd_event($vk, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 70
  [WA]::keybd_event($vk, 0, 2, [IntPtr]::Zero); Start-Sleep -Milliseconds 260
}
Key 0x28
Snap "r43w2_a_row.png" 1
Key 0x27
Snap "r43w2_b_flyout.png" 2
Key 0x28
Snap "r43w2_c_child2.png" 3
Key 0x0D
Snap "r43w2_d_enter.png" 4
[void][WA]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
Start-Sleep -Milliseconds 500
if (!$p.HasExited) { $p.Kill() }
Write-Output ("done fg=" + $okFg)