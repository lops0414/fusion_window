Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W7 {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][W7]::SetProcessDpiAwarenessContext([IntPtr](-4))
$exe = "D:\contribute\fusion_window\build\Release\fusion_window.exe"
$dir = "D:\contribute\fusion_window\artifacts\frames_ime"
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { Write-Output "no-window"; exit 1 }
[void][W7]::SetForegroundWindow($h)
Start-Sleep -Milliseconds 800
$r = New-Object W7+RECT
[void][W7]::GetWindowRect($h, [ref]$r)
$scale = ($r.Right - $r.Left) / 960.0
$w = $r.Right - $r.Left
$ht = $r.Bottom - $r.Top

[void][W7]::SetCursorPos($r.Left + [int](240*$scale), $r.Top + [int](14*$scale))
Start-Sleep -Milliseconds 150
[W7]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 60
[W7]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 800

$bmp = New-Object System.Drawing.Bitmap $w, $ht
$g = [System.Drawing.Graphics]::FromImage($bmp); $hd = $g.GetHdc()
[void][W7]::PrintWindow($h, $hd, 2); $g.ReleaseHdc($hd)
$bmp.Save((Join-Path $dir "r43k_a_open.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()

# keyboard: move selection to parent row (Down twice) then Right
foreach ($vk in @(0x28,0x28,0x27)) {
  [void][W7]::PostMessage($h, 0x0100, [IntPtr]$vk, [IntPtr]1)
  Start-Sleep -Milliseconds 80
  [void][W7]::PostMessage($h, 0x0101, [IntPtr]$vk, [IntPtr]1)
  Start-Sleep -Milliseconds 200
}
Start-Sleep -Milliseconds 400
$bmp2 = New-Object System.Drawing.Bitmap $w, $ht
$g2 = [System.Drawing.Graphics]::FromImage($bmp2); $hd2 = $g2.GetHdc()
[void][W7]::PrintWindow($h, $hd2, 2); $g2.ReleaseHdc($hd2)
$bmp2.Save((Join-Path $dir "r43k_b_right.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$g2.Dispose(); $bmp2.Dispose()

# Down inside flyout
[void][W7]::PostMessage($h, 0x0100, [IntPtr]0x28, [IntPtr]1)
Start-Sleep -Milliseconds 80
[void][W7]::PostMessage($h, 0x0101, [IntPtr]0x28, [IntPtr]1)
Start-Sleep -Milliseconds 400
$bmp3 = New-Object System.Drawing.Bitmap $w, $ht
$g3 = [System.Drawing.Graphics]::FromImage($bmp3); $hd3 = $g3.GetHdc()
[void][W7]::PrintWindow($h, $hd3, 2); $g3.ReleaseHdc($hd3)
$bmp3.Save((Join-Path $dir "r43k_c_down.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$g3.Dispose(); $bmp3.Dispose()

[void][W7]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
Start-Sleep -Milliseconds 500
if (!$p.HasExited) { $p.Kill() }
Write-Output ("ok scale=" + $scale)