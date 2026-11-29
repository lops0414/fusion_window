param(
    [int]$Page = 17,
    [string]$Out = "D:\contribute\fusion_window\artifacts\gallery\page.png",
    [string]$Exe = "D:\contribute\fusion_window\build\Release\ui_gallery.exe"
)
# R6: in-process DPI awareness -> foreground retry -> PrintWindow(hwnd,hdc,2); no resize/move.
[void][System.Reflection.Assembly]::LoadWithPartialName("System.Drawing")
Add-Type @"
using System; using System.Runtime.InteropServices;
public class GCAP {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][GCAP]::SetProcessDpiAwarenessContext([IntPtr](-4))
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
$env:FUSION_GALLERY_PAGE = "$Page"
$env:FUSION_CAPTURE_FREEZE = "1"
$env:FUSION_GALLERY_SELFTEST = $null
$logPath = Join-Path $env:TEMP "gallery_capture_$PID.log"
$env:FUSION_GALLERY_LOG = $logPath
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
if ($h -eq [IntPtr]::Zero) { Write-Output "NO_WINDOW"; exit 1 }
for ($i = 0; $i -lt 40; $i++) { [void][GCAP]::SetForegroundWindow($h); Start-Sleep -Milliseconds 120; if ([GCAP]::GetForegroundWindow() -eq $h) { break } }
# Warmup paints every page once (incl. the 10k-node tree); wait for 'requested page=' then capture.
for ($i = 0; $i -lt 300; $i++) {
    Start-Sleep -Milliseconds 100
    if ((Test-Path $logPath) -and (Select-String -Path $logPath -Pattern "requested page=" -Quiet)) { break }
}
Start-Sleep -Milliseconds 1500
$cl = New-Object GCAP+RECT
[void][GCAP]::GetClientRect($h, [ref]$cl)
$w = $cl.Right - $cl.Left
$ht = $cl.Bottom - $cl.Top
if ($w -le 0 -or $ht -le 0) { Write-Output "BAD_CLIENT"; exit 1 }
$dir = Split-Path -Parent $Out
if (-not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
$bmp = [System.Drawing.Bitmap]::new($w, $ht)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hd = $g.GetHdc()
$ok = [GCAP]::PrintWindow($h, $hd, 2)
$g.ReleaseHdc($hd)
$g.Dispose()
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
[void][GCAP]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
Start-Sleep -Milliseconds 900
$p.Refresh()
if (-not $p.HasExited) { $p.Kill() }
Write-Output "page=$Page out=$Out client=${w}x${ht} print=$ok"