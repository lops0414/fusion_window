# 10d: 6 trajectories x 64 targets, 5s each. Run 1 = perf + continuity trace;
# run 2 = 5s recording + contact sheet. Writes tr10d_<traj>.txt.
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$MediaDir,
    [Parameter(Mandatory = $true)][string]$EvidenceDir,
    [string]$Label = 'Release'
)
$ErrorActionPreference = 'Stop'
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class D10 {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
'@
[void][D10]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $MediaDir | Out-Null
New-Item -ItemType Directory -Force -Path $EvidenceDir | Out-Null
$ff = 'D:\Apps\ffmpeg\bin\ffmpeg.exe'
$trajectories = @('Lissajous', 'Bounce', 'Figure8', 'Spiral', 'PingPong', 'Steps')

function Start-App {
    param([string]$Trajectory, [string]$TracePath, [bool]$Targets = $false)
    if ($TracePath) { $env:FUSION_TARGET_TRACE = $TracePath } else { Remove-Item Env:\FUSION_TARGET_TRACE -ErrorAction SilentlyContinue }
    $env:FUSION_TARGET_COUNT = '64'
    $env:FUSION_TARGET_TRAJECTORY = $Trajectory
    $env:FUSION_TARGET_TRACE_FRAME_LINES = '0'
    $env:FUSION_TARGET_NO_DESPAWN = '1'
    if ($Targets) { $env:FUSION_TARGET_TRACE_TARGETS = '1' } else { Remove-Item Env:\FUSION_TARGET_TRACE_TARGETS -ErrorAction SilentlyContinue }
    $proc = Start-Process -FilePath $Exe -PassThru
    $hwnd = [IntPtr]::Zero
    $deadline = [DateTime]::UtcNow.AddSeconds(20)
    while ([DateTime]::UtcNow -lt $deadline) {
        Start-Sleep -Milliseconds 100
        $proc.Refresh()
        if ($proc.HasExited) { break }
        if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $proc.MainWindowHandle; break }
    }
    if ($hwnd -eq [IntPtr]::Zero) { if (-not $proc.HasExited) { $proc.Kill() }; throw "no window for $Trajectory" }
    for ($i = 0; $i -lt 30; $i++) {
        [D10]::SetForegroundWindow($hwnd) | Out-Null
        Start-Sleep -Milliseconds 50
        if ($proc.HasExited) { break }
    }
    return @{ Proc = $proc; Hwnd = $hwnd }
}
function Stop-App {
    param($App, [int]$TimeoutMs = 5000)
    $sw = [Diagnostics.Stopwatch]::StartNew()
    [D10]::PostMessage($App.Hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    $exited = $App.Proc.WaitForExit($TimeoutMs)
    $sw.Stop()
    if (-not $exited) { $App.Proc.Kill(); $App.Proc.WaitForExit() }
    $App.Proc.Refresh()
    return @{ Ms = $sw.ElapsedMilliseconds; Exit = $App.Proc.ExitCode }
}

$summary = @("10d combination [$Label]")
foreach ($trajectory in $trajectories) {
    $perfTrace = Join-Path $EvidenceDir "tr10d_${trajectory}_${Label}_perf.trace.txt"
    $trace = Join-Path $EvidenceDir "tr10d_${trajectory}_$Label.trace.txt"
    if (Test-Path -LiteralPath $perfTrace) { Remove-Item -LiteralPath $perfTrace -Force }
    if (Test-Path -LiteralPath $trace) { Remove-Item -LiteralPath $trace -Force }
    $perfApp = Start-App -Trajectory $trajectory -TracePath $perfTrace -Targets $false
    Start-Sleep -Seconds 5
    $perfClosed = Stop-App $perfApp -TimeoutMs 4000
    Start-Sleep -Milliseconds 200
    $perfLines = @(Get-Content -LiteralPath $perfTrace)
    if (Test-Path -LiteralPath $perfTrace) { Remove-Item -LiteralPath $perfTrace -Force }

    $app = Start-App -Trajectory $trajectory -TracePath $trace -Targets $true
    Start-Sleep -Seconds 5
    $closed = Stop-App $app -TimeoutMs 8000
    Start-Sleep -Milliseconds 300
    $lines = @(Get-Content -LiteralPath $trace)

    $perf = @($perfLines | Where-Object { $_ -match '^perf ' })[-1]
    if ($perf -notmatch 'p50=([0-9.]+) p99=([0-9.]+) drop=(\d+) dropRate=([0-9.]+) .*over=(\d+)') {
        throw "$trajectory bad perf: $perf"
    }
    $p50 = [double]$Matches[1]; $p99 = [double]$Matches[2]; $dropRate = [double]$Matches[4]; $over = [int]$Matches[5]

    $maxSpeed = @{}
    foreach ($line in $lines) {
        if ($line -match '^cycle begin id=(\d+) .*maxSpeed=([0-9.]+)') { $maxSpeed[[int]$Matches[1]] = [double]$Matches[2] }
    }
    $samples = @{}
    foreach ($line in $lines) {
        if ($line -match '^p id=(\d+) t=(\d+) cx=([-0-9.]+) cy=([-0-9.]+)') {
            $id = [int]$Matches[1]
            if (-not $samples.ContainsKey($id)) { $samples[$id] = New-Object System.Collections.Generic.List[object] }
            $samples[$id].Add([pscustomobject]@{ t = [int]$Matches[2]; x = [double]$Matches[3]; y = [double]$Matches[4] })
        }
    }
    $violations = 0; $points = 0; $worst = 0.0
    foreach ($id in $samples.Keys) {
        $list = $samples[$id]
        $speed = if ($maxSpeed.ContainsKey($id)) { $maxSpeed[$id] } else { 0.0 }
        for ($i = 1; $i -lt $list.Count; ++$i) {
            $dt = [Math]::Max(12, $list[$i].t - $list[$i - 1].t)
            $dx = $list[$i].x - $list[$i - 1].x
            $dy = $list[$i].y - $list[$i - 1].y
            $delta = [Math]::Sqrt($dx * $dx + $dy * $dy)
            $allowed = $speed * $dt / 1000.0 * 1.5 + 2.0
            if ($delta -gt $allowed) { ++$violations }
            if ($delta -gt $worst) { $worst = $delta }
            ++$points
        }
    }

    # Recording run (5s, same trajectory/64).
    $mp4 = Join-Path $MediaDir "10d_$trajectory`_$Label.mp4"
    $sheet = Join-Path $MediaDir "10d_$trajectory`_${Label}_sheet.png"
    if (Test-Path -LiteralPath $mp4) { Remove-Item -LiteralPath $mp4 -Force }
    if (Test-Path -LiteralPath $sheet) { Remove-Item -LiteralPath $sheet -Force }
    $app2 = Start-App -Trajectory $trajectory -TracePath $null -Targets $false
    $wr = New-Object D10+RECT
    [D10]::GetWindowRect($app2.Hwnd, [ref]$wr) | Out-Null
    $w = [int](($wr.right - $wr.left) / 2) * 2
    $h = [int](($wr.bottom - $wr.top) / 2) * 2
    $ffArgs = "-y -f gdigrab -framerate 30 -offset_x $($wr.left) -offset_y $($wr.top) -video_size ${w}x${h} -i desktop -t 5 -c:v libx264 -preset veryfast -crf 26 -pix_fmt yuv420p `"$mp4`""
    $encoder = Start-Process -FilePath $ff -ArgumentList $ffArgs -PassThru -WindowStyle Hidden
    Start-Sleep -Milliseconds 600
    $null = $encoder.WaitForExit(30000)
    Start-Sleep -Milliseconds 200
    $closed2 = Stop-App $app2 -TimeoutMs 2000
    $sheetArgs = "-y -i `"$mp4`" -vf `"fps=1,scale=480:-1,tile=5x1`" -frames:v 1 `"$sheet`""
    $sheetProc = Start-Process -FilePath $ff -ArgumentList $sheetArgs -PassThru -WindowStyle Hidden
    $null = $sheetProc.WaitForExit(30000)

    $line = "{0}: p50={1:F3} p99={2:F3} dropRate={3:F4} over={4} violations={5} points={6} worstDelta={7:F2} closeMs={8} exit={9}" -f `
        $trajectory, $p50, $p99, $dropRate, $over, $violations, $points, $worst, $closed.Ms, $closed.Exit
    $summary += $line
    $line | Set-Content -Encoding UTF8 (Join-Path $EvidenceDir "tr10d_${trajectory}_$Label.txt")
    if ($p99 -gt 20.0) { throw "$trajectory p99=$p99" }
    if ($dropRate -gt 0.01) { throw "$trajectory dropRate=$dropRate" }
    if ($over -ne 0) { throw "$trajectory over=$over" }
    if ($violations -ne 0) { throw "$trajectory violations=$violations" }
    if ($closed.Exit -ne 0) { throw "$trajectory exit=$($closed.Exit)" }
    if ($closed2.Ms -gt 2000) { throw "$trajectory record closeMs=$($closed2.Ms)" }
    Remove-Item -LiteralPath $trace -Force -ErrorAction SilentlyContinue
}
$summary -join [Environment]::NewLine
