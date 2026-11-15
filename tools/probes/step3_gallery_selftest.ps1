param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$Log,
    [int]$TimeoutSec = 400
)
$ErrorActionPreference = 'Stop'

Add-Type @"
using System;
using System.Runtime.InteropServices;
public class Step3Fg {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint idAttach, uint idAttachTo, bool attach);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT rect);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT pt);
  [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT pt);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X; public int Y; }
}
"@

# 抢前台 + 保持前台（R26 允许的唯一窗口操作）。返回当前是否前台。
function Ensure-Fg([IntPtr]$h) {
    if ([Step3Fg]::GetForegroundWindow() -eq $h) { return $true }
    [Step3Fg]::SetForegroundWindow($h) | Out-Null
    Start-Sleep -Milliseconds 100
    if ([Step3Fg]::GetForegroundWindow() -eq $h) { return $true }
    $fgHwnd = [Step3Fg]::GetForegroundWindow()
    if ($fgHwnd -ne [IntPtr]::Zero) {
        [uint32]$fgPid = 0
        $fgThread = [Step3Fg]::GetWindowThreadProcessId($fgHwnd, [ref]$fgPid)
        $self = [Step3Fg]::GetCurrentThreadId()
        if ($fgThread -ne 0 -and $fgThread -ne $self) {
            [Step3Fg]::AttachThreadInput($self, $fgThread, $true) | Out-Null
            [Step3Fg]::SetForegroundWindow($h) | Out-Null
            [Step3Fg]::AttachThreadInput($self, $fgThread, $false) | Out-Null
            Start-Sleep -Milliseconds 100
        }
    }
    return ([Step3Fg]::GetForegroundWindow() -eq $h)
}

if (-not (Test-Path -LiteralPath $Exe)) { throw "exe 不存在: $Exe" }
$exeName = [System.IO.Path]::GetFileNameWithoutExtension($Exe)
Get-Process -Name $exeName -ErrorAction SilentlyContinue | ForEach-Object {
    try {
        if ($_.Path -and ($_.Path -ieq $Exe)) { $_.Kill(); $_.WaitForExit(3000) | Out-Null }
    } catch { }
}
Remove-Item -LiteralPath $Log -Force -ErrorAction SilentlyContinue

$origCursor = New-Object Step3Fg+POINT
[Step3Fg]::GetCursorPos([ref]$origCursor) | Out-Null

$env:FUSION_GALLERY_SELFTEST = '1'
$env:FUSION_GALLERY_LOG = $Log
try {
    $p = Start-Process -FilePath $Exe -PassThru
    $hwnd = [IntPtr]::Zero
    for ($i = 0; $i -lt 300; $i++) {
        Start-Sleep -Milliseconds 100
        $p.Refresh()
        if ($p.HasExited) { throw "$exeName 提前退出，exit=$($p.ExitCode)" }
        if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
    }
    if ($hwnd -eq [IntPtr]::Zero) { throw '30s 内没有出现自检窗口' }

    $fg = $false
    for ($i = 0; $i -lt 50; $i++) {
        if (Ensure-Fg $hwnd) { $fg = $true; break }
        Start-Sleep -Milliseconds 100
    }
    Write-Output "foreground=$fg"

    # 自检的"真实点击"用的是当前光标位置（它自己只算 target 不 SetCursorPos），
    # 光标若停在别的窗口上，这一下会把前台抢走、后面的滚轮就送去别处。
    # 把光标放到被测窗口客户区中心：只动光标，不动窗口几何（R26）。
    [Step3Fg+RECT]$client = New-Object Step3Fg+RECT
    [Step3Fg]::GetClientRect($hwnd, [ref]$client) | Out-Null
    $pt = New-Object Step3Fg+POINT
    $pt.X = [int](($client.Right - $client.Left) / 2)
    $pt.Y = [int](($client.Bottom - $client.Top) / 2)
    [Step3Fg]::ClientToScreen($hwnd, [ref]$pt) | Out-Null
    [Step3Fg]::SetCursorPos($pt.X, $pt.Y) | Out-Null

    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    $fgLosses = 0
    while ((Get-Date) -lt $deadline) {
        $p.Refresh()
        if ($p.HasExited) { break }
        if ([Step3Fg]::GetForegroundWindow() -ne $hwnd) {
            ++$fgLosses
            Ensure-Fg $hwnd | Out-Null
        }
        Start-Sleep -Milliseconds 200
    }
    if (-not $p.HasExited) {
        $p.Kill(); $p.WaitForExit(3000) | Out-Null
        throw "自检超时（>${TimeoutSec}s）"
    }
    Write-Output "foregroundLossesDuringRun=$fgLosses finalForeground=$([Step3Fg]::GetForegroundWindow() -eq $hwnd)"
    Write-Output "selftest exitCode=$($p.ExitCode)"
}
finally {
    [Step3Fg]::SetCursorPos($origCursor.X, $origCursor.Y) | Out-Null
    Remove-Item Env:FUSION_GALLERY_SELFTEST -ErrorAction SilentlyContinue
    Remove-Item Env:FUSION_GALLERY_LOG -ErrorAction SilentlyContinue
}

Get-Content -LiteralPath $Log | Select-String -Pattern 'gallery: draw firstMs|gallery: selftest summary|gallery: selftest (PASS|FAIL)|FAIL reason|gallery: loop exit' | ForEach-Object { $_.Line.Trim() }
$summary = Get-Content -LiteralPath $Log | Select-String -Pattern 'pages=17 navItems=17 failures=0'
if (-not $summary) { Write-Output 'SUMMARY_CHECK=FAIL'; exit 1 }
Write-Output 'SUMMARY_CHECK=PASS'