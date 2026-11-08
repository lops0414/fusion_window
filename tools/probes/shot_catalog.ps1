param(
    [int]$Page = 0,
    [string]$Out = 'D:\contribute\fusion_window\artifacts\frames_ime\catalog_shot.png'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class Win32Shot {
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
}
"@

# 本机 200% 缩放；脚本必须 DPI 感知，否则 GetWindowRect 拿到的是虚拟化坐标（R26 同源问题）。
[Win32Shot]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null

$root = 'D:\contribute\fusion_window'
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400

$env:FUSION_GALLERY_PAGE = "$Page"
$p = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
Remove-Item Env:FUSION_GALLERY_PAGE -ErrorAction SilentlyContinue

$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 100; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "ui_gallery exited early code=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { throw 'no main window' }

$fg = $false
for ($i = 0; $i -lt 20; $i++) {
    [Win32Shot]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 150
    if ([Win32Shot]::GetForegroundWindow() -eq $hwnd) { $fg = $true; break }
}
if (-not $fg) {
    [Win32Shot]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    throw 'window is not foreground; screenshot abandoned (R26)'
}

# 等预热/布局稳定：预热在首帧前画完 17 页，这里再给一秒。
Start-Sleep -Milliseconds 1500

$rect = New-Object Win32Shot+RECT
[Win32Shot]::GetWindowRect($hwnd, [ref]$rect) | Out-Null
$w = $rect.Right - $rect.Left
$h = $rect.Bottom - $rect.Top
if ($w -lt 2000 -or $h -lt 1000) { throw "window rect looks DPI-virtualized: ${w}x${h}" }

$bmp = New-Object System.Drawing.Bitmap $w, $h
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($rect.Left, $rect.Top, 0, 0, (New-Object System.Drawing.Size $w, $h))
$g.Dispose()
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
Write-Output "page=$Page hwnd=$hwnd rect=($($rect.Left),$($rect.Top)) ${w}x${h} out=$Out"

[Win32Shot]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
if (-not $p.WaitForExit(3000)) {
    Stop-Process -Id $p.Id -Force
    throw 'window did not close within 3s'
}