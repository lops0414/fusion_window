# 10b trajectory continuity: 6 trajectories x 5s, every target's adjacent-frame delta
# must stay <= maxSpeed*dt*1.5 + 2px (maxSpeed from cycle begin trace).
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$OutDir,
    [string]$Label = 'Release'
)
$ErrorActionPreference = 'Stop'
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class TT {
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
'@
[void][TT]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$trajectories = @('Lissajous', 'Bounce', 'Figure8', 'Spiral', 'PingPong', 'Steps')
$summary = @("trajectory continuity [$Label]")
foreach ($trajectory in $trajectories) {
    $trace = Join-Path $OutDir "tr10b_${trajectory}_$Label.txt"
    if (Test-Path -LiteralPath $trace) { Remove-Item -LiteralPath $trace -Force }
    $env:FUSION_TARGET_TRACE = $trace
    $env:FUSION_TARGET_COUNT = '8'
    $env:FUSION_TARGET_TRAJECTORY = $trajectory
    $env:FUSION_TARGET_TRACE_FRAME_LINES = '0'
    $env:FUSION_TARGET_TRACE_TARGETS = '1'
    $proc = Start-Process -FilePath $Exe -PassThru
    $hwnd = [IntPtr]::Zero
    $deadline = [DateTime]::UtcNow.AddSeconds(20)
    while ([DateTime]::UtcNow -lt $deadline) {
        Start-Sleep -Milliseconds 100
        $proc.Refresh()
        if ($proc.HasExited) { break }
        if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $proc.MainWindowHandle; break }
    }
    if ($hwnd -eq [IntPtr]::Zero) { if (-not $proc.HasExited) { $proc.Kill() }; throw "$trajectory no window" }
    for ($i = 0; $i -lt 20; $i++) {
        [TT]::SetForegroundWindow($hwnd) | Out-Null
        Start-Sleep -Milliseconds 50
        if ($proc.HasExited) { break }
    }
    Start-Sleep -Seconds 5
    $sw = [Diagnostics.Stopwatch]::StartNew()
    [TT]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    $exited = $proc.WaitForExit(2000)
    $sw.Stop()
    if (-not $exited) { $proc.Kill(); $proc.WaitForExit() }
    $proc.Refresh()
    $lines = @(Get-Content -LiteralPath $trace)
    $maxSpeed = 0.0
    foreach ($line in $lines) {
        if ($line -match '^cycle begin id=0 .*maxSpeed=([-0-9.]+)') { $maxSpeed = [double]$Matches[1]; break }
    }
    $samples = @{}
    foreach ($line in $lines) {
        if ($line -match '^p id=(\d+) t=(\d+) cx=([-0-9.]+) cy=([-0-9.]+)') {
            $id = [int]$Matches[1]
            if (-not $samples.ContainsKey($id)) { $samples[$id] = New-Object System.Collections.Generic.List[object] }
            $samples[$id].Add([pscustomobject]@{ t = [int]$Matches[2]; x = [double]$Matches[3]; y = [double]$Matches[4] })
        }
    }
    $worstDelta = 0.0; $worstAllowed = 0.0; $violations = 0; $points = 0
    foreach ($id in $samples.Keys) {
        $list = $samples[$id]
        for ($i = 1; $i -lt $list.Count; $i++) {
            $dt = [Math]::Max(12, $list[$i].t - $list[$i - 1].t)
            $dx = $list[$i].x - $list[$i - 1].x
            $dy = $list[$i].y - $list[$i - 1].y
            $delta = [Math]::Sqrt($dx * $dx + $dy * $dy)
            $allowed = $maxSpeed * $dt / 1000.0 * 1.5 + 2.0
            if ($delta -gt $allowed) { ++$violations }
            if ($delta -gt $worstDelta) { $worstDelta = $delta; $worstAllowed = $allowed }
            ++$points
        }
    }
    $summary += ("{0}: points={1} maxSpeed={2:F1} worstDelta={3:F2}px allowed={4:F2}px violations={5} closeMs={6} exit={7}" -f `
        $trajectory, $points, $maxSpeed, $worstDelta, $worstAllowed, $violations, $sw.ElapsedMilliseconds, $proc.ExitCode)
    if ($violations -gt 0) { throw "$trajectory continuity violations=$violations" }
    if ($proc.ExitCode -ne 0) { throw "$trajectory exit=$($proc.ExitCode)" }
    if ($sw.ElapsedMilliseconds -gt 2000) { throw "$trajectory closeMs=$($sw.ElapsedMilliseconds)" }
}
$summary -join [Environment]::NewLine
