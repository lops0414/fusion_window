param(
    [string]$BuildDir = 'D:\contribute\fusion_window\build\Release',
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\step8',
    [int]$SettleMs = 2200
)
# 第 8 步回归冒烟：所有受布局/事件改动影响的 target 都要能起窗口、能抓图、WM_CLOSE < 2s。
# R11/R49：只从 build\Release 启动，且用 CreateProcess（UseShellExecute=false）。
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class SM8 {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X; public int Y; }
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr hWnd, ref POINT pt);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
}
"@
[SM8]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$targets = @(
    'ui_step8_test',
    'ui_widgets_smoke',
    'ui_layout_repro',
    'ui_app_scene',
    'ui_menu_test',
    'ui_frameless',
    'ui_hello',
    'ui_canvas_test',
    'fusion_window',
    'ui_gallery'
)

$failures = New-Object System.Collections.Generic.List[string]
foreach ($name in $targets) {
    $exe = Join-Path $BuildDir "$name.exe"
    if (-not (Test-Path -LiteralPath $exe)) { Write-Host "SKIP $name (missing)"; continue }
    Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); $_.WaitForExit(2000) | Out-Null }
    Start-Sleep -Milliseconds 250

    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $exe
    $psi.WorkingDirectory = 'D:\contribute\fusion_window'
    $psi.UseShellExecute = $false
    $p = [System.Diagnostics.Process]::Start($psi)
    $hwnd = [IntPtr]::Zero
    for ($i = 0; $i -lt 120; $i++) {
        Start-Sleep -Milliseconds 100
        $p.Refresh()
        if ($p.HasExited) { break }
        if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
    }
    if ($hwnd -eq [IntPtr]::Zero) {
        $code = $null
        if ($p.HasExited) { $code = $p.ExitCode } else { $p.Kill() }
        Write-Host "FAIL $name no-window exit=$code"
        $failures.Add("$name no-window") | Out-Null
        continue
    }
    Start-Sleep -Milliseconds $SettleMs

    $wr = New-Object SM8+RECT; [SM8]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
    $cr = New-Object SM8+RECT; [SM8]::GetClientRect($hwnd, [ref]$cr) | Out-Null
    $org = New-Object SM8+POINT; [SM8]::ClientToScreen($hwnd, [ref]$org) | Out-Null
    $ww = $wr.Right - $wr.Left; $wh = $wr.Bottom - $wr.Top
    $offX = $org.X - $wr.Left; $offY = $org.Y - $wr.Top
    $file = Join-Path $OutDir "smoke_$name.png"
    if ($ww -gt 0 -and $wh -gt 0) {
        $bmp = New-Object System.Drawing.Bitmap $ww, $wh
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $hdc = $g.GetHdc()
        $ok = [SM8]::PrintWindow($hwnd, $hdc, 2)
        $g.ReleaseHdc($hdc); $g.Dispose()
        if ($ok) { $bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png) }
        $bmp.Dispose()
    }

    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    [SM8]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    $closed = $false
    for ($i = 0; $i -lt 40; $i++) {
        Start-Sleep -Milliseconds 50
        $p.Refresh()
        if ($p.HasExited) { $closed = $true; break }
    }
    $sw.Stop()
    $ms = $sw.ElapsedMilliseconds
    $exit = $null
    if ($closed) { $exit = $p.ExitCode } else { $p.Kill(); $exit = -1 }
    Write-Host "SMOKE $name window=${ww}x${wh} closeMs=$ms exited=$closed exit=$exit shot=$(Split-Path -Leaf $file)"
    if (-not $closed -or $ms -ge 2000 -or ($null -ne $exit -and $exit -ne 0)) {
        $failures.Add("$name close=${ms}ms closed=$closed exit=$exit") | Out-Null
    }
    Start-Sleep -Milliseconds 400
}

Write-Host ("smoke: targets={0} failures={1}" -f $targets.Count, $failures.Count)
if ($failures.Count -gt 0) {
    $failures | ForEach-Object { Write-Host "FAILED: $_" }
    exit 1
}
exit 0