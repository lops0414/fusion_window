# 9f evidence: launch demo, sample progress trace, WM_CLOSE and time the close.
# Only R6-allowed actions: SetForegroundWindow (verified) and WM_CLOSE; no resize/move.
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$TracePath,
    [int]$HoldMs = 4500
)
$ErrorActionPreference = 'Stop'

Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class DemoProbe {
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
}
'@

if (Test-Path -LiteralPath $TracePath) { Remove-Item -LiteralPath $TracePath -Force }
$env:FUSION_PROGRESS_TRACE = $TracePath
$proc = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
$deadline = [DateTime]::UtcNow.AddSeconds(15)
while ([DateTime]::UtcNow -lt $deadline) {
    Start-Sleep -Milliseconds 100
    $proc.Refresh()
    if ($proc.HasExited) { break }
    if ($proc.MainWindowHandle -ne [IntPtr]::Zero) {
        $hwnd = $proc.MainWindowHandle
        break
    }
}
if ($hwnd -eq [IntPtr]::Zero) {
    if (-not $proc.HasExited) { $proc.Kill() }
    throw "demo window not found (exited=$($proc.HasExited))"
}

$foreground = $false
for ($i = 0; $i -lt 20; $i++) {
    [DemoProbe]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 50
    $proc.Refresh()
    if ($proc.HasExited) { break }
    if ([DemoProbe]::GetForegroundWindow() -eq $hwnd) { $foreground = $true; break }
}

Start-Sleep -Milliseconds $HoldMs
$sw = [Diagnostics.Stopwatch]::StartNew()
[DemoProbe]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null   # WM_CLOSE
$exited = $proc.WaitForExit(2000)
$sw.Stop()
if (-not $exited) {
    $proc.Kill()
    $proc.WaitForExit()
}
$proc.Refresh()
"window=0x{0:X} foreground={1} closeMs={2} exited={3} exitCode={4}" -f `
    $hwnd.ToInt64(), $foreground, $sw.ElapsedMilliseconds, $exited, $proc.ExitCode
