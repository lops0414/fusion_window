Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W2 {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
$exe = "D:\contribute\fusion_window\build\Release\fusion_window.exe"
$out = "D:\contribute\fusion_window\artifacts\frames_ime\r38_verify2.png"
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2500
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { Write-Output "no-window"; exit 1 }
[void][W2]::SetForegroundWindow($h)
Start-Sleep -Milliseconds 600
# Alt+F
$lp = [IntPtr](1 -bor (0x3A -shl 16) -bor (1 -shl 29))
[void][W2]::PostMessage($h, 0x0104, [IntPtr]0x46, $lp)
Start-Sleep -Milliseconds 700
$r = New-Object W2+RECT
[void][W2]::GetWindowRect($h, [ref]$r)
$w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
$bmp = New-Object System.Drawing.Bitmap $w, $ht
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc()
$ok = [W2]::PrintWindow($h, $hdc, 2)   # PW_RENDERFULLCONTENT
$g.ReleaseHdc($hdc)
$bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
[void][W2]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
Start-Sleep -Milliseconds 500
if (!$p.HasExited) { $p.Kill() }
Write-Output ("printwindow=" + $ok + " saved " + $out + " rect=" + $w + "x" + $ht)