Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W9 {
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
[void][W9]::SetProcessDpiAwarenessContext([IntPtr](-4))
$exe = "D:\contribute\fusion_window\build\Release\fusion_window.exe"
$dir = "D:\contribute\fusion_window\artifacts\frames_ime"
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { Write-Output "no-window"; exit 1 }
$okFg = $false
for ($i=0; $i -lt 12; $i++) {
  [void][W9]::SetForegroundWindow($h); Start-Sleep -Milliseconds 200
  if ([W9]::GetForegroundWindow() -eq $h) { $okFg = $true; break }
}
# 鎶婇敭鐩樼劍鐐瑰己鍒舵媺鍒颁富绐楀彛锛堣法绾跨▼ AttachThreadInput + SetFocus锛?$tid = [W9]::GetWindowThreadProcessId($h, [IntPtr]::Zero)
$cur = [W9]::GetCurrentThreadId()
[void][W9]::AttachThreadInput($cur, $tid, $true)
[void][W9]::SetFocus($h)
[void][W9]::AttachThreadInput($cur, $tid, $false)
Write-Output ("foreground=" + $okFg + " focusSet=" + $h)
$r = New-Object W9+RECT
[void][W9]::GetWindowRect($h, [ref]$r)
$scale = ($r.Right - $r.Left) / 960.0
$w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top

[void][W9]::SetCursorPos($r.Left + [int](240*$scale), $r.Top + [int](14*$scale))
Start-Sleep -Milliseconds 150
[W9]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 60
[W9]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 800

function Key([byte]$vk) {
  [W9]::keybd_event($vk, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 60
  [W9]::keybd_event($vk, 0, 2, [IntPtr]::Zero); Start-Sleep -Milliseconds 260
}
Key 0x28; Key 0x27; Key 0x28
Start-Sleep -Milliseconds 350
$bmp = New-Object System.Drawing.Bitmap $w, $ht
$g = [System.Drawing.Graphics]::FromImage($bmp); $hd = $g.GetHdc()
[void][W9]::PrintWindow($h, $hd, 2); $g.ReleaseHdc($hd)
$bmp.Save((Join-Path $dir "r43w2_b_flyout.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
Key 0x28
Start-Sleep -Milliseconds 350
$bmp2 = New-Object System.Drawing.Bitmap $w, $ht
$g2 = [System.Drawing.Graphics]::FromImage($bmp2); $hd2 = $g2.GetHdc()
[void][W9]::PrintWindow($h, $hd2, 2); $g2.ReleaseHdc($hd2)
$bmp2.Save((Join-Path $dir "r43w2_c_child2.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$g2.Dispose(); $bmp2.Dispose()
[void][W9]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
Start-Sleep -Milliseconds 500
if (!$p.HasExited) { $p.Kill() }
Write-Output "done"
