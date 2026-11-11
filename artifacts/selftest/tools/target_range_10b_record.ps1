# 10b: 64-target 10s recording + contact sheet (window region, ffmpeg gdigrab).
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$OutDir,
    [string]$Label = 'Release',
    [int]$Seconds = 10
)
$ErrorActionPreference = 'Stop'
Add-Type @'
using System;
using System.IO;
using System.Text.RegularExpressions;
using System.Runtime.InteropServices;
public static class REC {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, UIntPtr e);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    static string[] ReadLines(string p) {
        using (var fs = new FileStream(p, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
        using (var sr = new StreamReader(fs)) { return sr.ReadToEnd().Split('\n'); }
    }
    public static string ClickCurrent(string path, int ox, int oy) {
        string[] lines; try { lines = ReadLines(path); } catch { return "no-trace"; }
        var rx = new Regex(@"^frame t=(\d+) .*cxp=(-?\d+) cyp=(-?\d+)");
        for (int i = lines.Length - 1; i >= 0; --i) {
            Match m = rx.Match(lines[i]);
            if (m.Success) {
                int cx = int.Parse(m.Groups[2].Value), cy = int.Parse(m.Groups[3].Value);
                SetCursorPos(ox + cx, oy + cy);
                System.Threading.Thread.Sleep(8);
                mouse_event(0x0002, 0, 0, 0, UIntPtr.Zero);
                mouse_event(0x0004, 0, 0, 0, UIntPtr.Zero);
                return "click t=" + m.Groups[1].Value;
            }
        }
        return "no-frame";
    }
}
'@
[void][REC]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$trace = Join-Path $OutDir "tr10b_record_$Label.trace.txt"
$mp4 = Join-Path $OutDir "target_range_64_$Label.mp4"
$sheet = Join-Path $OutDir "target_range_64_${Label}_sheet.png"
$ff = 'D:\Apps\ffmpeg\bin\ffmpeg.exe'
if (Test-Path -LiteralPath $trace) { Remove-Item -LiteralPath $trace -Force }
if (Test-Path -LiteralPath $mp4) { Remove-Item -LiteralPath $mp4 -Force }
if (Test-Path -LiteralPath $sheet) { Remove-Item -LiteralPath $sheet -Force }

$env:FUSION_TARGET_TRACE = $trace
$env:FUSION_TARGET_COUNT = '64'
$env:FUSION_TARGET_TRAJECTORY = 'Lissajous'
$env:FUSION_TARGET_TRACE_FRAME_LINES = '0'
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
    [REC]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 50
    if ([REC]::GetForegroundWindow() -eq $hwnd) { break }
}
Start-Sleep -Milliseconds 900
$pt = New-Object REC+POINT
$pt.x = 0; $pt.y = 0
[REC]::ClientToScreen($hwnd, [ref]$pt) | Out-Null
$originX = $pt.x; $originY = $pt.y
$wr = New-Object REC+RECT
[REC]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
$w = [int](($wr.right - $wr.left) / 2) * 2
$h = [int](($wr.bottom - $wr.top) / 2) * 2
$args = "-y -f gdigrab -framerate 30 -offset_x $($wr.left) -offset_y $($wr.top) -video_size ${w}x${h} -i desktop -t $Seconds -c:v libx264 -preset veryfast -crf 26 -pix_fmt yuv420p `"$mp4`""
$encoder = Start-Process -FilePath $ff -ArgumentList $args -PassThru -WindowStyle Hidden
Start-Sleep -Milliseconds 700
# 录制期间每 ~450ms 点一次当前目标，画面里能看到 +1 与边框闪红。
$clicks = 0
$deadline = [DateTime]::UtcNow.AddSeconds($Seconds - 1)
while ([DateTime]::UtcNow -lt $deadline) {
    $null = [REC]::ClickCurrent($trace, $originX, $originY)
    ++$clicks
    Start-Sleep -Milliseconds 450
}
$null = $encoder.WaitForExit(60000)
Start-Sleep -Milliseconds 300
[REC]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$exited = $proc.WaitForExit(2000)
if (-not $exited) { $proc.Kill(); $proc.WaitForExit() }
$proc.Refresh()
Start-Sleep -Milliseconds 200
# contact sheet: 1 fps -> 10 帧，4x3 tile
$ff2 = "-y -i `"$mp4`" -vf `"fps=1,scale=480:-1,tile=5x2`" -frames:v 1 `"$sheet`""
$sheetProc = Start-Process -FilePath $ff -ArgumentList $ff2 -PassThru -WindowStyle Hidden
$null = $sheetProc.WaitForExit(30000)
$mp4Info = if (Test-Path $mp4) { Get-Item $mp4 } else { $null }
$sheetInfo = if (Test-Path $sheet) { Get-Item $sheet } else { $null }
"record [$Label] clicks=$clicks exitCode=$($proc.ExitCode) mp4=$($mp4Info.Length)Bytes sheet=$($sheetInfo.Length)Bytes"
"mp4=$mp4"
"sheet=$sheet"
