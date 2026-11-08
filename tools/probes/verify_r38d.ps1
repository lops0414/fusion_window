Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W4 {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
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
[void][W4]::SetProcessDpiAwarenessContext([IntPtr](-4))
$exe = "D:\contribute\fusion_window\build\Release\fusion_window.exe"
$out = "D:\contribute\fusion_window\artifacts\frames_ime\r38_verify4.png"
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2600
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { Write-Output "no-window"; exit 1 }
[void][W4]::SetForegroundWindow($h)
Start-Sleep -Milliseconds 700
$r = New-Object W4+RECT
[void][W4]::GetWindowRect($h, [ref]$r)
$dpi = [W4]::GetDpiForWindow($h); if ($dpi -eq 0) { $dpi = 96 }
$s = $dpi / 96.0
Write-Output ("rect=" + $r.Left + "," + $r.Top + " " + ($r.Right - $r.Left) + "x" + ($r.Bottom - $r.Top) + " dpi=" + $dpi)
# 宽度已知 960 逻辑 → 用窗口宽度推断：文件项中心约在客户区 x=240 逻辑
$scale = ($r.Right - $r.Left) / 960.0
if ($scale -le 0) { $scale = $s }
$x = $r.Left + [int](240 * $scale)
$y = $r.Top + [int](14 * $scale)
[void][W4]::SetCursorPos($x, $y); Start-Sleep -Milliseconds 150
[W4]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 60
[W4]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 900
[void][W4]::SetCursorPos($r.Left + [int](240 * $scale), $r.Top + [int](79 * $scale))
Start-Sleep -Milliseconds 900
$w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
$bmp = New-Object System.Drawing.Bitmap $w, $ht
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc(); $ok = [W4]::PrintWindow($h, $hdc, 2); $g.ReleaseHdc($hdc)
$bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
[void][W4]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero); Start-Sleep -Milliseconds 500
if (!$p.HasExited) { $p.Kill() }
Write-Output ("scale=" + $scale + " printwindow=" + $ok + " saved " + $out + " size=" + $w + "x" + $ht)