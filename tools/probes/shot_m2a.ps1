param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_gallery.exe',
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\m2'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class M2Shot {
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
}
"@

[M2Shot]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null

$root = 'D:\contribute\fusion_window'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400

$p = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "ui_gallery exited early code=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { $p.Kill(); throw 'no main window' }

$fg = $false
for ($i = 0; $i -lt 30; $i++) {
    [M2Shot]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 100
    if ([M2Shot]::GetForegroundWindow() -eq $hwnd) { $fg = $true; break }
}
if (-not $fg) {
    [M2Shot]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    throw 'window is not foreground; screenshot abandoned (R26)'
}

# Let the warmup pass finish (17 pages are recorded before the first present).
Start-Sleep -Milliseconds 1500

function Capture([int]$page, [string]$file) {
    # WM_APP + 0x70 = gallery page request (kWmGalleryPage).
    [M2Shot]::PostMessage($hwnd, [uint32](0x8000 + 0x70), [IntPtr]$page, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 700
    $rect = New-Object M2Shot+RECT
    [M2Shot]::GetWindowRect($hwnd, [ref]$rect) | Out-Null
    $w = $rect.Right - $rect.Left
    $h = $rect.Bottom - $rect.Top
    if ($w -lt 2000 -or $h -lt 1000) { throw "window rect looks DPI-virtualized: ${w}x${h}" }
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($rect.Left, $rect.Top, 0, 0, (New-Object System.Drawing.Size $w, $h))
    $g.Dispose()
    $bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output "page=$page rect=($($rect.Left),$($rect.Top)) ${w}x${h} out=$file"
}

Capture 0 (Join-Path $OutDir 'gallery_p0.png')
Capture 13 (Join-Path $OutDir 'gallery_p13.png')

$sw = [System.Diagnostics.Stopwatch]::StartNew()
[M2Shot]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$closed = $p.WaitForExit(5000)
$sw.Stop()
$closeMs = $sw.ElapsedMilliseconds
if (-not $closed) { $p.Kill(); throw "window did not close within 5s" }
Write-Output "closeMs=$closeMs exit=$($p.ExitCode) fg=$fg"
if ($closeMs -ge 2000) { throw "close took ${closeMs}ms (R24: must be < 2000ms)" }
exit 0