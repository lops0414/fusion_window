param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_hello.exe',
    [string]$Shot = 'D:\contribute\fusion_window\artifacts\tmp\ui_hello.png'
)
$ErrorActionPreference = 'Stop'

Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class HelloWin {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool IsHungAppWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr ctx);
}
"@

Get-Process ui_hello -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); $_.WaitForExit(2000) | Out-Null }
Remove-Item -LiteralPath $Shot -Force -ErrorAction SilentlyContinue

$p = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "ui_hello 提前退出，exit=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { $p.Kill(); throw 'ui_hello 启动 15s 内没有出现主窗口' }

Start-Sleep -Milliseconds 1500
$p.Refresh()
if ($p.HasExited) { throw "ui_hello 在等待首帧时退出，exit=$($p.ExitCode)" }

$sb = New-Object System.Text.StringBuilder 256
[HelloWin]::GetWindowTextW($hwnd, $sb, 256) | Out-Null
$title = $sb.ToString()
$hung = [HelloWin]::IsHungAppWindow($hwnd)

$fg = [HelloWin]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 300
$foreground = ([HelloWin]::GetForegroundWindow() -eq $hwnd)

# 脚本进程默认是 DPI 不感知的；只把本线程切到 Per-Monitor V2 再读窗口矩形/截图，
# 否则 200% 屏上 GetWindowRect 给的是虚拟化坐标，截图会错位（R26 的同一坑）。
$probeRect = New-Object HelloWin+RECT
[HelloWin]::GetWindowRect($hwnd, [ref]$probeRect) | Out-Null
$previousDpiContext = [HelloWin]::SetThreadDpiAwarenessContext([IntPtr](-4))
$r = New-Object HelloWin+RECT
[HelloWin]::GetWindowRect($hwnd, [ref]$r) | Out-Null
$w = $r.right - $r.left
$h = $r.bottom - $r.top

$shotOk = $false
if ($foreground -and $w -gt 0 -and $h -gt 0) {
    Add-Type -AssemblyName System.Drawing
    $bmp = New-Object System.Drawing.Bitmap($w, $h)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($r.left, $r.top, 0, 0, $bmp.Size)
    $g.Dispose()
    $bmp.Save($Shot, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    $shotOk = $true
}
# 进程马上退出，不需要恢复线程 DPI 上下文（返回值可能是 NULL，恢复会抛转换错误）。

$sw = [System.Diagnostics.Stopwatch]::StartNew()
[HelloWin]::PostMessageW($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$closed = $false
for ($i = 0; $i -lt 300; $i++) {
    Start-Sleep -Milliseconds 20
    $p.Refresh()
    if ($p.HasExited) { $closed = $true; break }
}
$sw.Stop()
$closeMs = $sw.ElapsedMilliseconds
if (-not $closed) {
    $p.Kill()
    $p.WaitForExit(3000) | Out-Null
}

Write-Output ("title='{0}' hwnd={1} rect={2}x{3} probe={4}x{5} hung={6} fg={7} shot={8} closeMs={9} exited={10}" -f `
    $title, $hwnd, $w, $h, ($probeRect.right - $probeRect.left), ($probeRect.bottom - $probeRect.top), $hung, $foreground, $shotOk, $closeMs, $closed)
if (-not $closed -or $closeMs -gt 2000) { exit 1 }
exit 0