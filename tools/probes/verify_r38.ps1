Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
$exe = "D:\contribute\fusion_window\build\Release\fusion_window.exe"
$out = "D:\contribute\fusion_window\artifacts\frames_ime\r38_verify.png"
$p = Start-Process -FilePath $exe -PassThru
Start-Sleep -Milliseconds 2200
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { Write-Output "no-window"; exit 1 }
[void][W]::SetForegroundWindow($h)
Start-Sleep -Milliseconds 400
$fg = [W]::GetForegroundWindow()
if ($fg -ne $h) { Write-Output "not-foreground skip"; [void][W]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero); exit 2 }
# Alt+F : WM_SYSKEYDOWN VK_F with context bit
$lp = [IntPtr](1 -bor (0x3A -shl 16) -bor (1 -shl 29))
[void][W]::PostMessage($h, 0x0104, [IntPtr]0x46, $lp)
Start-Sleep -Milliseconds 500
$r = New-Object W+RECT
[void][W]::GetWindowRect($h, [ref]$r)
$w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
$bmp = New-Object System.Drawing.Bitmap $w, $ht
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size)
$bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
[void][W]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
Start-Sleep -Milliseconds 600
if (!$p.HasExited) { $p.Kill() }
Write-Output ("saved " + $out + " rect=" + $r.Left + "," + $r.Top + "," + $w + "x" + $ht)