Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class WC {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, IntPtr p);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool t);
  [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][WC]::SetProcessDpiAwarenessContext([IntPtr](-4))
$env:FUSION_DEMO_SIZE = "520x360"
$exe = "D:\contribute\fusion_window\build\Release\fusion_window.exe"
$dir = "D:\contribute\fusion_window\artifacts\frames_ime"
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { Write-Output "no-window"; exit 1 }
for ($i=0; $i -lt 12; $i++) { [void][WC]::SetForegroundWindow($h); Start-Sleep -Milliseconds 180; if ([WC]::GetForegroundWindow() -eq $h) { break } }
$tid = [WC]::GetWindowThreadProcessId($h, [IntPtr]::Zero)
$cur = [WC]::GetCurrentThreadId()
[void][WC]::AttachThreadInput($cur, $tid, $true); [void][WC]::SetFocus($h); [void][WC]::AttachThreadInput($cur, $tid, $false)
$r = New-Object WC+RECT
[void][WC]::GetWindowRect($h, [ref]$r)
$w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
$scale = $w / 520.0
Write-Output ("window=" + $w + "x" + $ht + " scale=" + $scale)
[void][WC]::SetCursorPos($r.Left + [int](240*$scale), $r.Top + [int](14*$scale))
Start-Sleep -Milliseconds 150
[WC]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 60
[WC]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 700
[void][WC]::SetCursorPos($r.Left + [int](240*$scale), $r.Top + [int](79*$scale))
Start-Sleep -Milliseconds 700
$b = New-Object System.Drawing.Bitmap $w, $ht
$g = [System.Drawing.Graphics]::FromImage($b); $hd = $g.GetHdc()
[void][WC]::PrintWindow($h, $hd, 2); $g.ReleaseHdc($hd)
$b.Save((Join-Path $dir "r6c_small.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $b.Dispose()
[void][WC]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
Start-Sleep -Milliseconds 500
if (!$p.HasExited) { $p.Kill() }
Write-Output "done"