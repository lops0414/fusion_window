param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_gallery.exe',
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\m2'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class M2Client {
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr hWnd, ref POINT pt);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X; public int Y; }
}
"@
[M2Client]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null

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
    [M2Client]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 100
    if ([M2Client]::GetForegroundWindow() -eq $hwnd) { $fg = $true; break }
}
if (-not $fg) { [M2Client]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null; throw 'not foreground' }
Start-Sleep -Milliseconds 1500

function CaptureClient([int]$page, [string]$file) {
    [M2Client]::PostMessage($hwnd, [uint32](0x8000 + 0x70), [IntPtr]$page, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 700
    $rc = New-Object M2Client+RECT
    [M2Client]::GetClientRect($hwnd, [ref]$rc) | Out-Null
    $origin = New-Object M2Client+POINT
    [M2Client]::ClientToScreen($hwnd, [ref]$origin) | Out-Null
    $w = $rc.Right - $rc.Left
    $h = $rc.Bottom - $rc.Top
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($origin.X + $rc.Left, $origin.Y + $rc.Top, 0, 0, (New-Object System.Drawing.Size $w, $h))
    $g.Dispose()
    $bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output "client page=$page ${w}x${h} origin=($($origin.X),$($origin.Y)) out=$file"
}

CaptureClient 0 (Join-Path $OutDir 'client_p0.png')
CaptureClient 13 (Join-Path $OutDir 'client_p13.png')
[M2Client]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
if (-not $p.WaitForExit(3000)) { $p.Kill(); throw 'did not close' }
Write-Output "exit=$($p.ExitCode) fg=$fg"
exit 0