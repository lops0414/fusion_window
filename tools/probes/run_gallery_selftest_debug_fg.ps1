param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Debug\ui_gallery.exe',
    [string]$Log = 'D:\contribute\fusion_window\artifacts\selftest_debug.txt'
)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class GSF {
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
for ($i = 0; $i -lt 150; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "ui_gallery 提前退出，exit=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { $p.Kill(); throw 'Debug 自检窗口 15s 内未出现' }
$fg = $false
for ($i = 0; $i -lt 30; $i++) {
    [GSF]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 100
    if ([GSF]::GetForegroundWindow() -eq $hwnd) { $fg = $true; break }
    # 后台进程没有前台锁：临时附加到当前前台线程再试（只影响焦点，不动窗口尺寸/位置）。
    $fgHwnd = [GSF]::GetForegroundWindow()
    if ($fgHwnd -ne [IntPtr]::Zero) {
        [uint32]$fgPid = 0
        $fgThread = [GSF]::GetWindowThreadProcessId($fgHwnd, [ref]$fgPid)
        $self = [GSF]::GetCurrentThreadId()
        if ($fgThread -ne 0 -and $fgThread -ne $self) {
            [GSF]::AttachThreadInput($self, $fgThread, $true) | Out-Null
            [GSF]::SetForegroundWindow($hwnd) | Out-Null
            [GSF]::AttachThreadInput($self, $fgThread, $false) | Out-Null
            Start-Sleep -Milliseconds 150
            if ([GSF]::GetForegroundWindow() -eq $hwnd) { $fg = $true; break }
        }
    }
}
$p | Wait-Process -Timeout 400 -ErrorAction SilentlyContinue
if (-not $p.HasExited) { $p.Kill(); $p.WaitForExit(3000) | Out-Null }
Remove-Item Env:FUSION_GALLERY_SELFTEST -ErrorAction SilentlyContinue
Remove-Item Env:FUSION_GALLERY_LOG -ErrorAction SilentlyContinue
Write-Output "foreground=$fg"
Get-Content $Log | Select-String -Pattern 'gallery: draw|gallery: selftest summary|gallery: selftest (PASS|FAIL)|gallery: page=16' | ForEach-Object { $_.Line.Trim() }
$fail = Get-Content $Log | Select-String -Pattern 'failures=0'
if (-not $fail) { exit 1 }
exit 0