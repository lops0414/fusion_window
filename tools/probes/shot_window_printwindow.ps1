# shot_window_printwindow.ps1 -- generic single-window screenshot (R6: PrintWindow(h,hdc,2)).
# No size/position changes, no input injection: launch -> settle -> PrintWindow -> WM_CLOSE.
# ASCII-only deliberately: Windows PowerShell 5.1 reads BOM-less files as ANSI.
param(
    [Parameter(Mandatory=$true)][string]$Exe,
    [Parameter(Mandatory=$true)][string]$Out,
    [Parameter(Mandatory=$true)][string]$ProcessName,
    [int]$SettleMs = 2500,
    [string[]]$Arguments = @()
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class ShotPW {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
}
"@
[ShotPW]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$outDir = Split-Path -Parent $Out
if ($outDir) { New-Item -ItemType Directory -Force -Path $outDir | Out-Null }
Get-Process $ProcessName -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath $Exe -ArgumentList $Arguments -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "$ProcessName exited early code=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
}
if ($h -eq [IntPtr]::Zero) { $p.Kill(); throw "$ProcessName main window not found" }
Start-Sleep -Milliseconds $SettleMs
$wr = New-Object ShotPW+RECT
$cr = New-Object ShotPW+RECT
$org = New-Object ShotPW+POINT
[ShotPW]::GetWindowRect($h, [ref]$wr) | Out-Null
[ShotPW]::GetClientRect($h, [ref]$cr) | Out-Null
[ShotPW]::ClientToScreen($h, [ref]$org) | Out-Null
$ww = $wr.R - $wr.L
$wh = $wr.B - $wr.T
$cw = $cr.R - $cr.L
$ch = $cr.B - $cr.T
$ox = $org.X - $wr.L
$oy = $org.Y - $wr.T
Write-Host "window=${ww}x${wh} client=${cw}x${ch} offset=($ox,$oy)"
$full = New-Object System.Drawing.Bitmap $ww, $wh
$g = [System.Drawing.Graphics]::FromImage($full)
$hdc = $g.GetHdc()
$ok = [ShotPW]::PrintWindow($h, $hdc, 2)
$g.ReleaseHdc($hdc)
$g.Dispose()
if (-not $ok) { $p.Kill(); throw "PrintWindow failed" }
$crop = New-Object System.Drawing.Bitmap $cw, $ch
$gc = [System.Drawing.Graphics]::FromImage($crop)
$gc.DrawImage($full, (New-Object System.Drawing.Rectangle 0, 0, $cw, $ch), (New-Object System.Drawing.Rectangle $ox, $oy, $cw, $ch), [System.Drawing.GraphicsUnit]::Pixel)
$gc.Dispose()
$full.Dispose()
$crop.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$crop.Dispose()
Write-Host "shot: $Out ${cw}x${ch}"
$sw = [System.Diagnostics.Stopwatch]::StartNew()
[ShotPW]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
for ($i = 0; $i -lt 40; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { break }
}
if (-not $p.HasExited) { $p.Kill(); Write-Host "close: KILLED" } else { Write-Host "close: OK $($sw.ElapsedMilliseconds)ms exit=$($p.ExitCode)" }
