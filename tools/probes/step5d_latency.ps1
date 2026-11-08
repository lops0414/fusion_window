param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$TraceLog,
    [int]$Samples = 10
)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class LatencyProbe {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool ScreenToClient(IntPtr h, ref POINT p);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
}
"@
[LatencyProbe]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$exeName = [System.IO.Path]::GetFileNameWithoutExtension($Exe)
Get-Process -Name $exeName -ErrorAction SilentlyContinue | ForEach-Object { try { if ($_.Path -ieq $Exe) { $_.Kill(); $_.WaitForExit(2000) | Out-Null } } catch {} }
Remove-Item -LiteralPath $TraceLog -Force -ErrorAction SilentlyContinue
$env:FUSION_INPUT_TRACE = $TraceLog
$p = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "exited early code=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { throw 'no main window' }
for ($i = 0; $i -lt 100; $i++) {
    [LatencyProbe]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 100
    if ([LatencyProbe]::GetForegroundWindow() -eq $hwnd) { break }
}
Start-Sleep -Milliseconds 500
[LatencyProbe+RECT]$client = New-Object LatencyProbe+RECT
[LatencyProbe]::GetClientRect($hwnd, [ref]$client) | Out-Null
$dpi = [LatencyProbe]::GetDpiForWindow($hwnd)
if ($dpi -eq 0) { $dpi = 96 }
$scale = $dpi / 96.0
$pt = New-Object LatencyProbe+POINT
$pt.X = [int](380.0 * $scale)
$pt.Y = [int](100.0 * $scale)
[LatencyProbe]::ClientToScreen($hwnd, [ref]$pt) | Out-Null
[LatencyProbe]::ScreenToClient($hwnd, [ref]$pt) | Out-Null
$click = [IntPtr]((($pt.Y -shl 16) -bor ($pt.X -band 0xFFFF)))
[LatencyProbe]::PostMessage($hwnd, 0x0200, [IntPtr]0, $click) | Out-Null
Start-Sleep -Milliseconds 60
[LatencyProbe]::PostMessage($hwnd, 0x0201, [IntPtr]1, $click) | Out-Null
Start-Sleep -Milliseconds 80
[LatencyProbe]::PostMessage($hwnd, 0x0202, [IntPtr]0, $click) | Out-Null
Start-Sleep -Milliseconds 600

$freq = [double][System.Diagnostics.Stopwatch]::Frequency
$measurements = New-Object System.Collections.Generic.List[double]
$lastSeq = 0
for ($i = 0; $i -lt $Samples; $i++) {
    $t0 = [System.Diagnostics.Stopwatch]::GetTimestamp()
    [LatencyProbe]::PostMessage($hwnd, 0x0102, [IntPtr]0x61, [IntPtr]1) | Out-Null
    $deadline = [DateTime]::UtcNow.AddMilliseconds(1000)
    $found = $false
    while ([DateTime]::UtcNow -lt $deadline) {
        if (Test-Path $TraceLog) {
            $lines = Get-Content -LiteralPath $TraceLog -ErrorAction SilentlyContinue
            foreach ($line in $lines) {
                $parts = $line.Trim() -split '\s+'
                if ($parts.Count -ge 3 -and $parts[0] -eq 'change') {
                    $seq = [long]$parts[1]
                    if ($seq -gt $lastSeq) {
                        $lastSeq = $seq
                        $qpc = [double]$parts[2]
                        $measurements.Add((($qpc - $t0) * 1000.0) / $freq)
                        $found = $true
                        break
                    }
                }
            }
        }
        if ($found) { break }
        Start-Sleep -Milliseconds 2
    }
    if (-not $found) { throw "sample $i timed out waiting for change line" }
    Start-Sleep -Milliseconds 120
}
$sorted = $measurements | Sort-Object
$p50 = $sorted[[int]($sorted.Count / 2)]
$max = $sorted[$sorted.Count - 1]
$values = ($sorted | ForEach-Object { '{0:F1}' -f $_ }) -join ' / '
Write-Output "latency samples n=$($sorted.Count) ms: $values"
Write-Output ("latency p50={0:F1}ms max={1:F1}ms" -f $p50, $max)
$sw = [System.Diagnostics.Stopwatch]::StartNew()
[LatencyProbe]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$exited = $p.WaitForExit(5000)
$sw.Stop()
Write-Output "wm_close exitMs=$($sw.ElapsedMilliseconds) exited=$exited code=$(if($exited){$p.ExitCode}else{'n/a'})"