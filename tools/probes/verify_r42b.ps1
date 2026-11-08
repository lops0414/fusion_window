Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W6 {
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
[void][W6]::SetProcessDpiAwarenessContext([IntPtr](-4))
$exe = "D:\contribute\fusion_window\build\Release\fusion_window.exe"
$dir = "D:\contribute\fusion_window\artifacts\frames_ime"
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { Write-Output "no-window"; exit 1 }
[void][W6]::SetForegroundWindow($h)
Start-Sleep -Milliseconds 800
$r = New-Object W6+RECT
[void][W6]::GetWindowRect($h, [ref]$r)
$scale = ($r.Right - $r.Left) / 960.0
$w = $r.Right - $r.Left
$ht = $r.Bottom - $r.Top

[void][W6]::SetCursorPos($r.Left + [int](240*$scale), $r.Top + [int](14*$scale))
Start-Sleep -Milliseconds 150
[W6]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero)
Start-Sleep -Milliseconds 60
[W6]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero)
Start-Sleep -Milliseconds 900

$bmp1 = New-Object System.Drawing.Bitmap $w, $ht
$g1 = [System.Drawing.Graphics]::FromImage($bmp1)
$hd1 = $g1.GetHdc()
[void][W6]::PrintWindow($h, $hd1, 2)
$g1.ReleaseHdc($hd1)
$bmp1.Save((Join-Path $dir "r42_a_folded.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$g1.Dispose(); $bmp1.Dispose()

[void][W6]::SetCursorPos($r.Left + [int](240*$scale), $r.Top + [int](79*$scale))
Start-Sleep -Milliseconds 900

$bmp2 = New-Object System.Drawing.Bitmap $w, $ht
$g2 = [System.Drawing.Graphics]::FromImage($bmp2)
$hd2 = $g2.GetHdc()
[void][W6]::PrintWindow($h, $hd2, 2)
$g2.ReleaseHdc($hd2)
$bmp2.Save((Join-Path $dir "r42_b_hover.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$g2.Dispose(); $bmp2.Dispose()

for ($i=1; $i -le 8; $i++) {
  $x = $r.Left + [int]((240 + 160.0*$i/8.0) * $scale)
  [void][W6]::SetCursorPos($x, $r.Top + [int](79*$scale))
  Start-Sleep -Milliseconds 45
}
Start-Sleep -Milliseconds 400

$bmp3 = New-Object System.Drawing.Bitmap $w, $ht
$g3 = [System.Drawing.Graphics]::FromImage($bmp3)
$hd3 = $g3.GetHdc()
[void][W6]::PrintWindow($h, $hd3, 2)
$g3.ReleaseHdc($hd3)
$bmp3.Save((Join-Path $dir "r42_c_into_flyout.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$g3.Dispose(); $bmp3.Dispose()

[void][W6]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
Start-Sleep -Milliseconds 500
if (!$p.HasExited) { $p.Kill() }
Write-Output ("ok scale=" + $scale + " size=" + $w + "x" + $ht)