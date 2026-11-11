# 10b: 64-target 10s perf (p50/p99/dropRate/over), no per-frame trace overhead.
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$TracePath,
    [string]$Label = 'Release',
    [int]$Seconds = 10
)
$ErrorActionPreference = 'Stop'
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class PF {
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
'@
[void][PF]::SetProcessDpiAwarenessContext([IntPtr](-4))
if (Test-Path -LiteralPath $TracePath) { Remove-Item -LiteralPath $TracePath -Force }
$env:FUSION_TARGET_TRACE = $TracePath
$env:FUSION_TARGET_COUNT = '64'
$env:FUSION_TARGET_TRAJECTORY = 'Lissajous'
$env:FUSION_TARGET_TRACE_FRAME_LINES = '0'
Remove-Item Env:\FUSION_TARGET_TRACE_TARGETS -ErrorAction SilentlyContinue
$proc = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
$deadline = [DateTime]::UtcNow.AddSeconds(20)
while ([DateTime]::UtcNow -lt $deadline) {
    Start-Sleep -Milliseconds 100
    $proc.Refresh()
    if ($proc.HasExited) { break }
    if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $proc.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { if (-not $proc.HasExited) { $proc.Kill() }; throw "window not found" }
for ($i = 0; $i -lt 30; $i++) {
    [PF]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 50
    if ($proc.HasExited) { break }
}
Start-Sleep -Seconds $Seconds
$sw = [Diagnostics.Stopwatch]::StartNew()
[PF]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$exited = $proc.WaitForExit(2000)
$sw.Stop()
if (-not $exited) { $proc.Kill(); $proc.WaitForExit() }
$proc.Refresh()
$perf = @(Get-Content -LiteralPath $TracePath | Where-Object { $_ -match '^perf ' })[-1]
if ($perf -notmatch 'p99=([0-9.]+).*dropRate=([0-9.]+).*over=(\d+).*activeTracks=(\d+)') { throw "bad perf line: $perf" }
$p99 = [double]$Matches[1]; $dropRate = [double]$Matches[2]; $over = [int]$Matches[3]; $tracks = [int]$Matches[4]
"perf64 [$Label] $perf closeMs=$($sw.ElapsedMilliseconds) exitCode=$($proc.ExitCode)"
if ($p99 -gt 20.0) { throw "p99=$p99 > 20ms" }
if ($dropRate -gt 0.01) { throw "dropRate=$dropRate > 1%" }
if ($over -ne 0) { throw "over=$over" }
if ($tracks -lt 128) { throw "activeTracks=$tracks < 128" }
if ($proc.ExitCode -ne 0) { throw "exitCode=$($proc.ExitCode)" }
