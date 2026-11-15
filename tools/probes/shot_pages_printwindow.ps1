param(
    [string]$Tag = 'pw',
    [int[]]$Pages = @(0),
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_gallery.exe',
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\m2',
    [int]$SettleMs = 700,
    [switch]$Freeze
)
# PrintWindow(hwnd, hdc, PW_RENDERFULLCONTENT) 抓窗口自己的内容：
# 另一路 agent 的窗口经常压在上面，CopyFromScreen 会抓到别人的窗口。
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class M2PW {
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr hWnd, ref POINT pt);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X; public int Y; }
}
"@
[M2PW]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
Get-Process ui_gallery,ui_gallery_base -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
if ($Freeze) { $env:FUSION_CAPTURE_FREEZE = '1' }
$p = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "ui_gallery exited early code=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { $p.Kill(); throw 'no main window' }
[M2PW]::SetForegroundWindow($hwnd) | Out-Null
Start-Sleep -Milliseconds 1500

$wr = New-Object M2PW+RECT
$cr = New-Object M2PW+RECT
$org = New-Object M2PW+POINT
[M2PW]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
[M2PW]::GetClientRect($hwnd, [ref]$cr) | Out-Null
[M2PW]::ClientToScreen($hwnd, [ref]$org) | Out-Null
$ww = $wr.Right - $wr.Left
$wh = $wr.Bottom - $wr.Top
$cw = $cr.Right - $cr.Left
$ch = $cr.Bottom - $cr.Top
if ($cw -lt 2000 -or $ch -lt 1000) { throw "client rect looks DPI-virtualized: ${cw}x${ch}" }
$offX = $org.X - $wr.Left
$offY = $org.Y - $wr.Top
Write-Output "window=${ww}x${wh} client=${cw}x${ch} clientOffset=($offX,$offY)"

foreach ($page in $Pages) {
    [M2PW]::SetCursorPos(2, 2) | Out-Null
    [M2PW]::PostMessage($hwnd, [uint32](0x8000 + 0x70), [IntPtr]$page, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds $SettleMs
    $full = New-Object System.Drawing.Bitmap $ww, $wh
    $g = [System.Drawing.Graphics]::FromImage($full)
    $hdc = $g.GetHdc()
    $ok = [M2PW]::PrintWindow($hwnd, $hdc, 2)
    $g.ReleaseHdc($hdc)
    $g.Dispose()
    if (-not $ok) { $full.Dispose(); throw "PrintWindow failed for page $page" }
    $crop = New-Object System.Drawing.Bitmap $cw, $ch
    $gc = [System.Drawing.Graphics]::FromImage($crop)
    $gc.DrawImage($full, (New-Object System.Drawing.Rectangle 0, 0, $cw, $ch), (New-Object System.Drawing.Rectangle $offX, $offY, $cw, $ch), [System.Drawing.GraphicsUnit]::Pixel)
    $gc.Dispose()
    $full.Dispose()
    $file = Join-Path $OutDir ("6a2_{0}_p{1}.png" -f $Tag, $page)
    $crop.Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
    $crop.Dispose()
    Write-Output "page=$page out=$file"
}

Remove-Item Env:FUSION_CAPTURE_FREEZE -ErrorAction SilentlyContinue
[M2PW]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
if (-not $p.WaitForExit(5000)) { $p.Kill(); throw 'did not close within 5s' }
Write-Output "exit=$($p.ExitCode)"
exit 0