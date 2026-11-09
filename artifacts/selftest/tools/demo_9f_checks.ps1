# 9f acceptance: demo launch/progress/3003/close-ms for both configs + gallery selftest.
param(
    [string]$Root = 'D:\contribute\fusion_window'
)
$ErrorActionPreference = 'Stop'
Add-Type @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class Check9f {
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowText(IntPtr hWnd, StringBuilder text, int count);
}
'@

function Get-ProgressStats([string]$TracePath) {
    $values = @()
    foreach ($line in Get-Content -LiteralPath $TracePath) {
        if ($line -match 'progress t=(\d+)ms value=([0-9.]+) running=(\d)') {
            $values += [pscustomobject]@{ t = [int]$Matches[1]; v = [double]$Matches[2]; r = [int]$Matches[3] }
        }
    }
    if ($values.Count -eq 0) { return [pscustomobject]@{ count = 0; min = 0; max = 0; distinct = 0; running = '' } }
    $distinct = ($values | Select-Object -ExpandProperty v -Unique).Count
    $running = (($values | Select-Object -ExpandProperty r -Unique) -join ',')
    return [pscustomobject]@{
        count = $values.Count
        min = ($values | Measure-Object v -Minimum).Minimum
        max = ($values | Measure-Object v -Maximum).Maximum
        distinct = $distinct
        running = $running
    }
}

function Test-Demo([string]$Config) {
    $exe = Join-Path $Root "build\$Config\fusion_window.exe"
    $trace = Join-Path $Root "artifacts\selftest\progress_trace_$($Config.ToLower()).raw.txt"
    if (Test-Path -LiteralPath $trace) { Remove-Item -LiteralPath $trace -Force }
    $env:FUSION_PROGRESS_TRACE = $trace
    $proc = Start-Process -FilePath $exe -PassThru
    $hwnd = [IntPtr]::Zero
    $deadline = [DateTime]::UtcNow.AddSeconds(20)
    while ([DateTime]::UtcNow -lt $deadline) {
        Start-Sleep -Milliseconds 100
        $proc.Refresh()
        if ($proc.HasExited) { break }
        if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $proc.MainWindowHandle; break }
    }
    if ($hwnd -eq [IntPtr]::Zero) { if (-not $proc.HasExited) { $proc.Kill() }; throw "$Config demo window not found" }
    $foreground = $false
    for ($i = 0; $i -lt 20; $i++) {
        [Check9f]::SetForegroundWindow($hwnd) | Out-Null
        Start-Sleep -Milliseconds 50
        $proc.Refresh()
        if ($proc.HasExited) { break }
        if ([Check9f]::GetForegroundWindow() -eq $hwnd) { $foreground = $true; break }
    }
    Start-Sleep -Milliseconds 2500

    # 3003 placeholder: same WM_COMMAND path the menu command callback posts.
    [Check9f]::PostMessage($hwnd, 0x0111, [IntPtr]3003, [IntPtr]::Zero) | Out-Null   # WM_COMMAND
    Start-Sleep -Milliseconds 400
    $sb = New-Object System.Text.StringBuilder 512
    [void][Check9f]::GetWindowText($hwnd, $sb, $sb.Capacity)
    $title = $sb.ToString()
    $placeholder = $title.Contains('ui_target_range')

    $sw = [Diagnostics.Stopwatch]::StartNew()
    [Check9f]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null     # WM_CLOSE
    $exited = $proc.WaitForExit(2000)
    $sw.Stop()
    if (-not $exited) { $proc.Kill(); $proc.WaitForExit() }
    $proc.Refresh()
    $stats = Get-ProgressStats $trace
    "demo[$Config] foreground=$foreground traceSamples=$($stats.count) valueMin=$('{0:F4}' -f $stats.min) valueMax=$('{0:F4}' -f $stats.max) distinct=$($stats.distinct) running=$($stats.running) title3003=$placeholder closeMs=$($sw.ElapsedMilliseconds) exited=$exited exitCode=$($proc.ExitCode)"
}

function Test-Gallery([string]$Config) {
    $exe = Join-Path $Root "build\$Config\ui_gallery.exe"
    $log = Join-Path $Root "artifacts\selftest\gallery_selftest_$($Config.ToLower()).txt"
    if (Test-Path -LiteralPath $log) { Remove-Item -LiteralPath $log -Force }
    $env:FUSION_GALLERY_SELFTEST = '1'
    $env:FUSION_GALLERY_LOG = $log
    $proc = Start-Process -FilePath $exe -PassThru
    $exited = $proc.WaitForExit(180000)
    if (-not $exited) { $proc.Kill(); $proc.WaitForExit(); throw "$Config gallery selftest timeout" }
    $proc.Refresh()
    $text = Get-Content -LiteralPath $log -Raw
    $summary = [regex]::Match($text, 'gallery: selftest summary[^\r\n]*').Value
    $over = [regex]::Match($text, 'gallery: draw[^\r\n]*').Value
    $pass = $text.Contains('gallery: selftest PASS')
    "gallery[$Config] exitCode=$($proc.ExitCode) pass=$pass $summary $over"
}

Test-Demo 'Release'
Test-Demo 'Debug'
Test-Gallery 'Release'
Test-Gallery 'Debug'
