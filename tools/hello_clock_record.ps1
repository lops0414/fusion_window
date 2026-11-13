param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_hello.exe',
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\record\clock_run',
    [string]$Mp4 = '',
    [string]$Trace = '',
    [int]$Fps = 30,
    [int]$DurationSec = 62,
    [int]$WarmupMs = 1500
)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System; using System.Runtime.InteropServices; using System.Text;
public class HRC {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
 [DllImport("user32.dll")] public static extern int GetWindowText(IntPtr h, StringBuilder sb, int n);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
 [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
 [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
 [DllImport("user32.dll")] public static extern uint GetCurrentThreadId();
 [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr h);
 public delegate bool EnumProc(IntPtr h, IntPtr p);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left,Top,Right,Bottom; }
}
"@
[void][HRC]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
if (-not $Mp4) { $Mp4 = Join-Path $OutDir 'clock.mp4' }
Remove-Item $Mp4 -ErrorAction SilentlyContinue

function Find-AppWindow([int]$procId, [string]$titlePart) {
    $script:found = [IntPtr]::Zero
    $cb = [HRC+EnumProc]{ param($w,$x)
        [uint32]$q = 0
        [void][HRC]::GetWindowThreadProcessId($w, [ref]$q)
        if ($q -eq $procId -and [HRC]::IsWindowVisible($w)) {
            $sb = New-Object System.Text.StringBuilder 256
            [void][HRC]::GetWindowText($w, $sb, 256)
            if ($sb.ToString().Contains($titlePart)) { $script:found = $w; return $false }
        }
        return $true
    }
    [void][HRC]::EnumWindows($cb, [IntPtr]::Zero)
    return $script:found
}
function ForceForeground([IntPtr]$hwnd) {
    if ([HRC]::GetForegroundWindow() -eq $hwnd) { return $true }
    $fg = [HRC]::GetForegroundWindow()
    [uint32]$fgPid = 0
    $fgThread = [HRC]::GetWindowThreadProcessId($fg, [ref]$fgPid)
    $myThread = [HRC]::GetCurrentThreadId()
    [void][HRC]::AttachThreadInput($myThread, $fgThread, $true)
    [void][HRC]::BringWindowToTop($hwnd)
    [void][HRC]::SetForegroundWindow($hwnd)
    [void][HRC]::SetFocus($hwnd)
    [void][HRC]::AttachThreadInput($myThread, $fgThread, $false)
    return ([HRC]::GetForegroundWindow() -eq $hwnd)
}

Get-Process ui_hello -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 300
if ($Trace) { Remove-Item $Trace -ErrorAction SilentlyContinue; $env:FUSION_HELLO_TRACE = $Trace }
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) {
    Start-Sleep -Milliseconds 100
    if ($p.HasExited) { throw "ui_hello exited before window (exit=$($p.ExitCode))" }
    $h = Find-AppWindow $p.Id 'Hello'
    if ($h -ne [IntPtr]::Zero) { break }
}
if ($h -eq [IntPtr]::Zero) { throw 'ui_hello window not found' }
$fg = $false
for ($i = 0; $i -lt 20; $i++) { if (ForceForeground $h) { $fg = $true; break }; Start-Sleep -Milliseconds 100 }
if (-not $fg) { throw 'ui_hello cannot reach foreground' }
Start-Sleep -Milliseconds $WarmupMs
$wr = New-Object HRC+RECT
[void][HRC]::GetWindowRect($h, [ref]$wr)
$dpi = [HRC]::GetDpiForWindow($h)
$ww = $wr.Right - $wr.Left; $wh = $wr.Bottom - $wr.Top
Write-Output ("window=({0},{1}) {2}x{3} dpi={4} hwnd={5}" -f $wr.Left, $wr.Top, $ww, $wh, $dpi, $h)

# 保持窗口在其他窗口之上（只改 z-order，不改几何）。
[void][HRC]::SetWindowPos($h, [IntPtr](-1), 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0010)
$startWall = Get-Date
$ffArgs = @(
    '-hide_banner','-loglevel','error','-y',
    '-f','gdigrab','-framerate',"$Fps",'-draw_mouse','0',
    '-offset_x',"$($wr.Left)",'-offset_y',"$($wr.Top)",
    '-video_size',"${ww}x${wh}",
    '-i','desktop',
    '-t',"$DurationSec",
    '-c:v','libx264','-preset','ultrafast','-qp','0','-pix_fmt','yuv444p',
    $Mp4
)
$ff = Start-Process -FilePath 'D:\Apps\ffmpeg\bin\ffmpeg.exe' -ArgumentList $ffArgs -PassThru -WindowStyle Hidden
Start-Sleep -Milliseconds 200
[void](ForceForeground $h)
$ff.WaitForExit(($DurationSec + 15) * 1000) | Out-Null
if (-not $ff.HasExited) { $ff.Kill(); throw 'ffmpeg did not finish' }
[void][HRC]::SetWindowPos($h, [IntPtr](-2), 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0010)
$recEnd = Get-Date
$probe = Get-Process -Id $p.Id -ErrorAction SilentlyContinue
$sw = [Diagnostics.Stopwatch]::StartNew()
[void][HRC]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
$closed = $p.WaitForExit(2000)
if (-not $closed) { $p.Kill(); $p.WaitForExit(1000) | Out-Null }
Write-Output ("record mp4={0} start={1:o} end={2:o} seconds={3:N2} ffmpeg={4}" -f $Mp4, $startWall, $recEnd, ($recEnd - $startWall).TotalSeconds, $ff.ExitCode)
if ($Trace) { Remove-Item Env:FUSION_HELLO_TRACE -ErrorAction SilentlyContinue; Write-Output "trace=$Trace" }
Write-Output ("close exit={0} closeMs={1}" -f $p.ExitCode, $sw.ElapsedMilliseconds)
if (-not (Test-Path $Mp4)) { throw 'no recording produced' }