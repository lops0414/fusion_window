param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_gallery.exe',
    [string]$Log = 'D:\contribute\fusion_window\artifacts\selftest_release.txt'
)
# 自检期间持续保持窗口在前台：另一路 agent 的 UI 测试会抢前台，
# 而 gallery 自检的滚动/焦点契约依赖前台（否则 scroll-not-swept / focusFails 假失败）。
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class GSFL {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint idAttach, uint idAttachTo, bool attach);
}
"@
Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); $_.WaitForExit(2000) | Out-Null }
Remove-Item -LiteralPath $Log -Force -ErrorAction SilentlyContinue
$env:FUSION_GALLERY_SELFTEST = '1'
$env:FUSION_GALLERY_LOG = $Log
$p = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "ui_gallery exited early exit=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { $p.Kill(); throw 'no main window' }
$lost = 0
$end = [DateTime]::UtcNow.AddSeconds(120)
while (-not $p.HasExited -and [DateTime]::UtcNow -lt $end) {
    if ([GSFL]::GetForegroundWindow() -ne $hwnd) {
        $lost++
        $fg = [GSFL]::GetForegroundWindow()
        if ($fg -ne [IntPtr]::Zero) {
            [uint32]$fgPid = 0
            $fgThread = [GSFL]::GetWindowThreadProcessId($fg, [ref]$fgPid)
            $self = [GSFL]::GetCurrentThreadId()
            if ($fgThread -ne 0 -and $fgThread -ne $self) {
                [GSFL]::AttachThreadInput($self, $fgThread, $true) | Out-Null
                [GSFL]::SetForegroundWindow($hwnd) | Out-Null
                [GSFL]::AttachThreadInput($self, $fgThread, $false) | Out-Null
            }
        }
        [GSFL]::SetForegroundWindow($hwnd) | Out-Null
    }
    Start-Sleep -Milliseconds 120
}
$p | Wait-Process -Timeout 120 -ErrorAction SilentlyContinue
if (-not $p.HasExited) { $p.Kill(); $p.WaitForExit(3000) | Out-Null }
Remove-Item Env:FUSION_GALLERY_SELFTEST -ErrorAction SilentlyContinue
Remove-Item Env:FUSION_GALLERY_LOG -ErrorAction SilentlyContinue
Write-Output "foregroundLosses=$lost exit=$($p.ExitCode)"
Get-Content $Log | Select-String -Pattern 'gallery: draw firstMs|gallery: selftest summary|gallery: selftest (PASS|FAIL)' | ForEach-Object { $_.Line.Trim() }
$fail = Get-Content $Log | Select-String -Pattern 'failures=0'
if (-not $fail) { exit 1 }
exit 0