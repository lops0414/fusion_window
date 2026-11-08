Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W3 {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
$exe = "D:\contribute\fusion_window\build\Release\fusion_window.exe"
$out = "D:\contribute\fusion_window\artifacts\frames_ime\r38_verify3.png"
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { Write-Output "no-window"; exit 1 }
[void][W3]::SetForegroundWindow($h)
Start-Sleep -Milliseconds 600
$r = New-Object W3+RECT
[void][W3]::GetWindowRect($h, [ref]$r)
$dpi = [W3]::GetDpiForWindow($h)
if ($dpi -eq 0) { $dpi = 96 }
$s = $dpi / 96.0
# 点击 band 内"文件"（逻辑坐标 240,14）
$x = $r.Left + [int](240 * $s)
$y = $r.Top + [int](14 * $s)
[void][W3]::SetCursorPos($x, $y)
Start-Sleep -Milliseconds 120
[W3]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)   # LEFTDOWN
Start-Sleep -Milliseconds 60
[W3]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)   # LEFTUP
Start-Sleep -Milliseconds 900
# 悬停到"打开近期"父行（逻辑 240,79）以触发展开
[void][W3]::SetCursorPos($r.Left + [int](240 * $s), $r.Top + [int](79 * $s))
Start-Sleep -Milliseconds 900
$w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
$bmp = New-Object System.Drawing.Bitmap $w, $ht
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc()
$ok = [W3]::PrintWindow($h, $hdc, 2)
$g.ReleaseHdc($hdc)
$bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
[void][W3]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
Start-Sleep -Milliseconds 600
if (!$p.HasExited) { $p.Kill() }
Write-Output ("dpi=" + $dpi + " scale=" + $s + " printwindow=" + $ok + " saved " + $out + " size=" + $w + "x" + $ht)