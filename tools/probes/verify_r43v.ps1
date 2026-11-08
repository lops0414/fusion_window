Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W8 {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, IntPtr extra);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][W8]::SetProcessDpiAwarenessContext([IntPtr](-4))
$exe = "D:\contribute\fusion_window\build\Release\fusion_window.exe"
$dir = "D:\contribute\fusion_window\artifacts\frames_ime"
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { Write-Output "no-window"; exit 1 }
$okFg = $false
for ($i=0; $i -lt 12; $i++) {
  [void][W8]::SetForegroundWindow($h)
  Start-Sleep -Milliseconds 200
  if ([W8]::GetForegroundWindow() -eq $h) { $okFg = $true; break }
}
Write-Output ("foreground=" + $okFg)
$r = New-Object W8+RECT
[void][W8]::GetWindowRect($h, [ref]$r)
$scale = ($r.Right - $r.Left) / 960.0
$w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top

[void][W8]::SetCursorPos($r.Left + [int](240*$scale), $r.Top + [int](14*$scale))
Start-Sleep -Milliseconds 150
[W8]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 60
[W8]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 800

$bmp = New-Object System.Drawing.Bitmap $w, $ht
$g = [System.Drawing.Graphics]::FromImage($bmp); $hd = $g.GetHdc()
[void][W8]::PrintWindow($h, $hd, 2); $g.ReleaseHdc($hd)
$bmp.Save((Join-Path $dir "r43v_a_open.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()

function Key([byte]$vk) {
  [W8]::keybd_event($vk, 0, 0, [IntPtr]::Zero)
  Start-Sleep -Milliseconds 60
  [W8]::keybd_event($vk, 0, 2, [IntPtr]::Zero)
  Start-Sleep -Milliseconds 260
}
Key 0x28
Key 0x28
Key 0x27
Start-Sleep -Milliseconds 300
$bmp2 = New-Object System.Drawing.Bitmap $w, $ht
$g2 = [System.Drawing.Graphics]::FromImage($bmp2); $hd2 = $g2.GetHdc()
[void][W8]::PrintWindow($h, $hd2, 2); $g2.ReleaseHdc($hd2)
$bmp2.Save((Join-Path $dir "r43v_b_right.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$g2.Dispose(); $bmp2.Dispose()
Key 0x28
Start-Sleep -Milliseconds 300
$bmp3 = New-Object System.Drawing.Bitmap $w, $ht
$g3 = [System.Drawing.Graphics]::FromImage($bmp3); $hd3 = $g3.GetHdc()
[void][W8]::PrintWindow($h, $hd3, 2); $g3.ReleaseHdc($hd3)
$bmp3.Save((Join-Path $dir "r43v_c_down.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$g3.Dispose(); $bmp3.Dispose()
Key 0x0D
Start-Sleep -Milliseconds 300
$bmp4 = New-Object System.Drawing.Bitmap $w, $ht
$g4 = [System.Drawing.Graphics]::FromImage($bmp4); $hd4 = $g4.GetHdc()
[void][W8]::PrintWindow($h, $hd4, 2); $g4.ReleaseHdc($hd4)
$bmp4.Save((Join-Path $dir "r43v_d_enter.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$g4.Dispose(); $bmp4.Dispose()
[void][W8]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
Start-Sleep -Milliseconds 500
if (!$p.HasExited) { $p.Kill() }
Write-Output "done"