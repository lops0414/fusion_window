param(
    [string]$Tag = 'after',
    [int[]]$Pages = @(0, 1, 2, 3, 4),
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_gallery.exe',
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\m2'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class M2Pages {
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr hWnd, ref POINT pt);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X; public int Y; }
}
"@
[M2Pages]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null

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
    [M2Pages]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 100
    if ([M2Pages]::GetForegroundWindow() -eq $hwnd) { $fg = $true; break }
}
if (-not $fg) { [M2Pages]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null; throw 'not foreground (R26)' }
Start-Sleep -Milliseconds 1500

$rc = New-Object M2Pages+RECT
[M2Pages]::GetClientRect($hwnd, [ref]$rc) | Out-Null
$origin = New-Object M2Pages+POINT
[M2Pages]::ClientToScreen($hwnd, [ref]$origin) | Out-Null
$w = $rc.Right - $rc.Left
$h = $rc.Bottom - $rc.Top
if ($w -lt 2000 -or $h -lt 1000) { throw "client rect looks DPI-virtualized: ${w}x${h}" }

foreach ($page in $Pages) {
    # 光标停在屏幕角落：避免指针悬停改变控件状态（R26 只禁改窗口尺寸/位置）。
    [M2Pages]::SetCursorPos(2, 2) | Out-Null
    [M2Pages]::PostMessage($hwnd, [uint32](0x8000 + 0x70), [IntPtr]$page, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 700
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($origin.X + $rc.Left, $origin.Y + $rc.Top, 0, 0, (New-Object System.Drawing.Size $w, $h))
    $g.Dispose()
    $file = Join-Path $OutDir ("6a2_{0}_p{1}.png" -f $Tag, $page)
    $bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output "page=$page ${w}x${h} out=$file"
}

$sw = [System.Diagnostics.Stopwatch]::StartNew()
[M2Pages]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$closed = $p.WaitForExit(5000)
$sw.Stop()
if (-not $closed) { $p.Kill(); throw 'did not close within 5s' }
Write-Output ("closeMs={0} exit={1} fg={2}" -f $sw.ElapsedMilliseconds, $p.ExitCode, $fg)
exit 0