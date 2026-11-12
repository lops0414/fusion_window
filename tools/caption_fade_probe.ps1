param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
    [string]$RecordDir = 'D:\contribute\fusion_window\artifacts\record',
    [string]$OutTxt = 'D:\contribute\fusion_window\artifacts\selftest\caption_fade_frames.txt',
    [string]$NcTraceOut = 'D:\contribute\fusion_window\artifacts\selftest\nctrace.txt',
    [int]$Fps = 30,
    [double]$DurationSec = 4.8
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices; using System.Text;
public class CFP {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
 [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
 [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
 [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
 [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb,IntPtr p);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
 [DllImport("user32.dll")] public static extern int GetClassName(IntPtr h,StringBuilder sb,int n);
 [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern int GetSystemMetricsForDpi(int i,uint dpi);
 [DllImport("user32.dll")] public static extern bool AdjustWindowRectExForDpi(ref RECT r,uint style,bool menu,uint ex,uint dpi);
 [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a,uint b,bool attach);
 [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
 [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr h);
 [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h,IntPtr after,int x,int y,int cx,int cy,uint flags);
 [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h,int attr,out RECT v,int n);
 public delegate bool EnumProc(IntPtr h, IntPtr p);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left,Top,Right,Bottom; }
 [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X,Y; }
}
"@
[void][CFP]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $RecordDir | Out-Null
New-Item -ItemType Directory -Force -Path (Split-Path $OutTxt) | Out-Null
$frameDir = Join-Path $RecordDir 'caption_fade_frames'
if (Test-Path $frameDir) { Remove-Item -Recurse -Force $frameDir }
New-Item -ItemType Directory -Force -Path $frameDir | Out-Null
$mp4 = Join-Path $RecordDir 'caption_fade_after.mp4'
$sheet = Join-Path $RecordDir 'sheet_after.png'
$dbg = Join-Path $RecordDir 'caption_fade_frames_debug.txt'
Remove-Item $mp4,$sheet,$dbg,$NcTraceOut -ErrorAction SilentlyContinue

function ForceForeground([IntPtr]$hwnd) {
    if ([CFP]::GetForegroundWindow() -eq $hwnd) { return $true }
    $fg = [CFP]::GetForegroundWindow()
    [uint32]$fgPid = 0
    $fgThread = [CFP]::GetWindowThreadProcessId($fg, [ref]$fgPid)
    $myThread = [CFP]::GetCurrentThreadId()
    [void][CFP]::AttachThreadInput($myThread, $fgThread, $true)
    [void][CFP]::BringWindowToTop($hwnd)
    [void][CFP]::SetForegroundWindow($hwnd)
    [void][CFP]::SetFocus($hwnd)
    [void][CFP]::AttachThreadInput($myThread, $fgThread, $false)
    return ([CFP]::GetForegroundWindow() -eq $hwnd)
}

Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
$env:FUSION_NC_TRACE = $NcTraceOut
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) {
    Start-Sleep -Milliseconds 100
    if ($p.HasExited) { throw "demo exited before window created (exit=$($p.ExitCode))" }
    $script:found = [IntPtr]::Zero
    $cb = [CFP+EnumProc]{ param($w,$x) [uint32]$q=0; [void][CFP]::GetWindowThreadProcessId($w,[ref]$q); if ($q -eq $p.Id) { $sb=New-Object System.Text.StringBuilder 256; [void][CFP]::GetClassName($w,$sb,256); if ($sb.ToString() -eq 'MainClass') { $script:found=$w; return $false } }; return $true }
    [void][CFP]::EnumWindows($cb, [IntPtr]::Zero)
    if ($script:found -ne [IntPtr]::Zero) { $h = $script:found; break }
}
if ($h -eq [IntPtr]::Zero) { throw 'MainClass window not found' }
$fg = $false
for ($i = 0; $i -lt 20; $i++) {
    if (ForceForeground $h) { $fg = $true; break }
    Start-Sleep -Milliseconds 120
}
if (-not $fg) { throw 'demo window cannot reach foreground' }
Start-Sleep -Milliseconds 1800

$wr = New-Object CFP+RECT; [void][CFP]::GetWindowRect($h, [ref]$wr)
$cl = New-Object CFP+RECT; [void][CFP]::GetClientRect($h, [ref]$cl)
$co = New-Object CFP+POINT; [void][CFP]::ClientToScreen($h, [ref]$co)
$dpi = [CFP]::GetDpiForWindow($h)
$tmp = New-Object CFP+RECT
[void][CFP]::AdjustWindowRectExForDpi([ref]$tmp, 0x00CF0000, $false, 0, $dpi)
$capH = (-1 * $tmp.Top) - 2
$ww = $wr.Right - $wr.Left; $wh = $wr.Bottom - $wr.Top
$saved = New-Object CFP+POINT; [void][CFP]::GetCursorPos([ref]$saved)

# Region: DWM's actual caption button rect (window coords), close = right third.
$btns = New-Object CFP+RECT
$hr = [CFP]::DwmGetWindowAttribute($h, 5, [ref]$btns, 16)  # DWMWA_CAPTION_BUTTON_BOUNDS
if ($hr -ne 0 -or $btns.Right -le $btns.Left) { throw "DWMWA_CAPTION_BUTTON_BOUNDS failed hr=$hr" }
$btnsW = $btns.Right - $btns.Left
$closeW = [int]($btnsW / 3)
$bx0 = $btns.Left + 2 * $closeW
# Sample a pure-fill strip at the left side of the close button (avoids the X icon
# and rounded corners): expected hover fill is #C42B1C.
$rx0 = $bx0 + [int][Math]::Max(6, $closeW * 0.10)
$rx1 = $bx0 + [int][Math]::Max(18, $closeW * 0.28)
$ry0 = $btns.Top + [int](($btns.Bottom - $btns.Top) * 0.28)
$ry1 = $btns.Top + [int](($btns.Bottom - $btns.Top) * 0.72)
$closeSx = $wr.Left + [int](($bx0 + $btns.Right) / 2)
$closeSy = $wr.Top + [int](($btns.Top + $btns.Bottom) / 2)
if ($rx0 -lt 0 -or $rx1 -ge $ww -or $ry0 -lt 0 -or $ry1 -ge $wh) { throw "close region out of window: $rx0..$rx1, $ry0..$ry1" }
Write-Output ("rec window=({0},{1}) {2}x{3} dpi={4} capH={5} buttons={6},{7},{8},{9} fillStrip={10},{11},{12},{13}" -f
    $wr.Left, $wr.Top, $ww, $wh, $dpi, $capH, $btns.Left, $btns.Top, $btns.Right, $btns.Bottom, $rx0, $ry0, $rx1, $ry1)

# Keep the demo above other windows while recording; Save/restore z-order only, never geometry.
[void][CFP]::SetWindowPos($h, [IntPtr](-1), 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0010)
$ffArgs = @(
    '-hide_banner','-loglevel','error','-y',
    '-f','gdigrab','-framerate',"$Fps",'-draw_mouse','0',
    '-offset_x',"$($wr.Left)",'-offset_y',"$($wr.Top)",
    '-video_size',"${ww}x${wh}",
    '-i','desktop',
    '-t',"$DurationSec",
    $mp4
)
$ff = Start-Process -FilePath 'D:\Apps\ffmpeg\bin\ffmpeg.exe' -ArgumentList $ffArgs -PassThru -WindowStyle Hidden
Start-Sleep -Milliseconds 250
if (-not (ForceForeground $h)) { $ff.Kill(); throw 'demo lost foreground before recording timeline' }

# Timeline: 0.0 client blank -> 0.8 close -> 1.6 client -> 2.4 close -> 3.2 outside -> 4.4 end.
$blankX = $co.X + [int]($cl.Right / 2); $blankY = $co.Y + [int]($cl.Bottom / 2)
[void][CFP]::SetCursorPos($blankX, $blankY)
$sw = [Diagnostics.Stopwatch]::StartNew()
$timeline = @(
    @{ t = 800;  x = $closeSx; y = $closeSy },
    @{ t = 1600; x = $blankX;  y = $blankY },
    @{ t = 2400; x = $closeSx; y = $closeSy },
    @{ t = 3200; x = $wr.Left - 60; y = $wr.Bottom + 60 }
)
foreach ($step in $timeline) {
    while ($sw.ElapsedMilliseconds -lt $step.t) { Start-Sleep -Milliseconds 2 }
    [void](ForceForeground $h)
    [void][CFP]::SetCursorPos($step.x, $step.y)
}
while ($sw.ElapsedMilliseconds -lt 4400) { Start-Sleep -Milliseconds 5 }
$ff.WaitForExit(6000) | Out-Null
if (-not $ff.HasExited) { $ff.Kill() }
[void][CFP]::SetCursorPos($saved.X, $saved.Y)
[void][CFP]::SetWindowPos($h, [IntPtr](-2), 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0010)
Start-Sleep -Milliseconds 300
if (-not (Test-Path $mp4)) { throw 'ffmpeg produced no mp4' }

[void][CFP]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
$closed = $p.WaitForExit(2000)
if (-not $closed) { $p.Kill(); $p.WaitForExit(1000) | Out-Null }
Remove-Item Env:FUSION_NC_TRACE -ErrorAction SilentlyContinue

& 'D:\Apps\ffmpeg\bin\ffmpeg.exe' -hide_banner -loglevel error -y -i $mp4 -vsync 0 (Join-Path $frameDir 'f_%04d.png')
if ($LASTEXITCODE -ne 0) { throw "ffmpeg frame extraction failed: $LASTEXITCODE" }
$frames = Get-ChildItem -LiteralPath $frameDir -Filter 'f_*.png' | Sort-Object Name
if ($frames.Count -lt 30) { throw "too few frames: $($frames.Count)" }

$step = 4
function Measure-Frame([string]$path) {
    $bmp = [System.Drawing.Bitmap]::FromFile($path)
    $rs = 0.0; $gs = 0.0; $bs = 0.0; $n = 0
    for ($y = $ry0; $y -le $ry1; $y += $step) {
        for ($x = $rx0; $x -le $rx1; $x += $step) {
            $px = $bmp.GetPixel($x, $y)
            $rs += $px.R; $gs += $px.G; $bs += $px.B; $n++
        }
    }
    $bmp.Dispose()
    if ($n -eq 0) { return @(0.0, 0.0, 0.0) }
    $mr = $rs / $n; $mg = $gs / $n; $mb = $bs / $n
    return @($mr, $mg, $mb)
}

$samples = New-Object System.Collections.ArrayList
$idx = 0
foreach ($f in $frames) {
    $c = Measure-Frame $f.FullName
    [void]$samples.Add([pscustomobject]@{
        i = $idx; t = $idx / $Fps
        r = $c[0]; g = $c[1]; b = $c[2]
        l = 0.299 * $c[0] + 0.587 * $c[1] + 0.114 * $c[2]
    })
    $idx++
}
$lines = New-Object System.Collections.ArrayList
foreach ($s in $samples) { [void]$lines.Add(("{0,4} t={1,5:N2} rgb=({2,5:N1},{3,5:N1},{4,5:N1}) L={5,6:N1}" -f $s.i, $s.t, $s.r, $s.g, $s.b, $s.l)) }
$lines | Set-Content -LiteralPath $dbg -Encoding utf8
Write-Output '--- first 10 frames ---'
$lines | Select-Object -First 10 | ForEach-Object { Write-Output $_ }
Write-Output '--- last 10 frames ---'
$lines | Select-Object -Last 10 | ForEach-Object { Write-Output $_ }

$idleItems = @($samples | Where-Object { $_.g -gt 240 })
if ($idleItems.Count -lt 5) { $idleItems = @($samples | Select-Object -First 10) }
function Median-Channel([object[]]$items, [string]$ch) {
    $vals = $items | ForEach-Object { $_.$ch } | Sort-Object
    if ($vals.Count -eq 0) { return 0.0 }
    return [double]$vals[[int]($vals.Count / 2)]
}
$idleR = Median-Channel $idleItems 'r'; $idleG = Median-Channel $idleItems 'g'; $idleB = Median-Channel $idleItems 'b'
# Ground truth for the DWM close-button hover fill (R13/R14): #C42B1C.
$hovR = 196.0; $hovG = 43.0; $hovB = 28.0
$idleL = 0.299 * $idleR + 0.587 * $idleG + 0.114 * $idleB
$hovL = 0.299 * $hovR + 0.587 * $hovG + 0.114 * $hovB
function Progress([double]$l) { return ($idleL - $l) / ($idleL - $hovL) }
$prog = @($samples | ForEach-Object { Progress $_.l })
if ([Math]::Abs($idleL - $hovL) -lt 8) { throw ("idle/hover contrast too small: idleL={0:N1} hovL={1:N1}; region may not be on the close button" -f $idleL, $hovL) }

# Data-driven transitions: contiguous frames whose progress changes by >2%.
$runs = New-Object System.Collections.ArrayList
$cur = $null
for ($k = 1; $k -lt $samples.Count; $k++) {
    if ([Math]::Abs($prog[$k] - $prog[$k-1]) -gt 0.02) {
        if ($cur -ne $null -and $k - $cur.end -le 1) { $cur.end = $k }
        else {
            if ($cur -ne $null -and ($cur.end - $cur.start) -ge 1) { [void]$runs.Add($cur) }
            $cur = [pscustomobject]@{ start = $k - 1; end = $k }
        }
    }
}
if ($cur -ne $null -and ($cur.end - $cur.start) -ge 1) { [void]$runs.Add($cur) }
$transitions = @($runs | Where-Object { [Math]::Abs($prog[$_.end] - $prog[$_.start]) -ge 0.4 -and ($_.end - $_.start) -ge 1 })
Write-Output ("transitions=" + (($transitions | ForEach-Object { "[$($_.start)..$($_.end)]" }) -join ' '))
if ($transitions.Count -lt 4) {
    throw ("expected 4 fade transitions, got {0}: {1}" -f $transitions.Count, (($transitions | ForEach-Object { "[$($_.start)..$($_.end)]" }) -join ' '))
}
$inRuns = @($transitions | Where-Object { $prog[$_.end] -gt $prog[$_.start] })
$outRuns = @($transitions | Where-Object { $prog[$_.end] -lt $prog[$_.start] })
if ($inRuns.Count -lt 2 -or $outRuns.Count -lt 2) {
    throw ("need 2 fade-in and 2 fade-out runs, got in={0} out={1}" -f $inRuns.Count, $outRuns.Count)
}

function Run-Monotonic([object]$run, [int]$mode) {
    for ($k = $run.start + 1; $k -le $run.end; $k++) {
        $d = $prog[$k] - $prog[$k-1]
        if ($mode -eq 1 -and $d -lt -0.02) { return 0 }
        if ($mode -eq 0 -and $d -gt 0.02) { return 0 }
    }
    return 1
}
# Plateau: >=3 consecutive frames with per-frame RGB delta < 1, away from the settled ends.
$plateauFrames = 0; $run = 0
for ($k = 1; $k -lt $samples.Count; $k++) {
    $dr = [Math]::Abs($samples[$k].r - $samples[$k-1].r)
    $dg = [Math]::Abs($samples[$k].g - $samples[$k-1].g)
    $db = [Math]::Abs($samples[$k].b - $samples[$k-1].b)
    $delta = [Math]::Max($dr, [Math]::Max($dg, $db))
    $interior = ($prog[$k] -gt 0.05 -and $prog[$k] -lt 0.95)
    if ($interior -and $delta -lt 1.0) { $run++ }
    else { if ($run -ge 2) { $plateauFrames = [Math]::Max($plateauFrames, $run) }; $run = 0 }
}
if ($run -ge 2) { $plateauFrames = [Math]::Max($plateauFrames, $run) }
$maxPlateauMs = [int][Math]::Round([Math]::Max(0, $plateauFrames - 1) * 1000.0 / $Fps)

function Run-EndDelta([object]$run, [double]$er, [double]$eg, [double]$eb) {
    $idx = [Math]::Min($run.end + 1, $samples.Count - 1)
    $s = $samples[$idx]
    return [int][Math]::Ceiling([Math]::Max([Math]::Abs($s.r-$er), [Math]::Max([Math]::Abs($s.g-$eg), [Math]::Abs($s.b-$eb))))
}
$monotonicIn = [int](($inRuns | ForEach-Object { Run-Monotonic $_ 1 } | Where-Object { $_ -eq 0 }).Count -eq 0)
$monotonicOut = [int](($outRuns | ForEach-Object { Run-Monotonic $_ 0 } | Where-Object { $_ -eq 0 }).Count -eq 0)
$endDeltaIn = ($inRuns | ForEach-Object { Run-EndDelta $_ $hovR $hovG $hovB } | Measure-Object -Maximum).Maximum
$endDeltaOut = ($outRuns | ForEach-Object { Run-EndDelta $_ $idleR $idleG $idleB } | Measure-Object -Maximum).Maximum
$endDelta = [int][Math]::Max($endDeltaIn, $endDeltaOut)
$pass = ($monotonicIn -eq 1) -and ($monotonicOut -eq 1) -and ($maxPlateauMs -le 100) -and ($endDelta -le 2)

# Contact sheet: 4 middle frames of the second fade-in + 4 of the last fade-out.
$cellW = $btns.Right - $bx0 + 8
$cellH = $btns.Bottom - $btns.Top + 8
$cropLeft = [Math]::Max(0, $bx0 - 4); $cropTop = [Math]::Max(0, $btns.Top - 4)
$picks = New-Object System.Collections.ArrayList
foreach ($k in $inB.start..$inB.end) { [void]$picks.Add($k) }
$lastOut = $outRuns[$outRuns.Count - 1]
foreach ($k in $lastOut.start..$lastOut.end) { [void]$picks.Add($k) }
$sheetBmp = New-Object System.Drawing.Bitmap ($cellW * 4), ($cellH * 2)
$gfx = [System.Drawing.Graphics]::FromImage($sheetBmp)
$gfx.Clear([System.Drawing.Color]::White)
for ($k = 0; $k -lt 8; $k++) {
    $pi = $picks[[Math]::Min($k, $picks.Count - 1)]
    $src = [System.Drawing.Bitmap]::FromFile($frames[$pi].FullName)
    $dst = New-Object System.Drawing.Rectangle (($k % 4) * $cellW), ([int][Math]::Floor($k / 4) * $cellH), $cellW, $cellH
    $srcR = New-Object System.Drawing.Rectangle $cropLeft, $cropTop, $cellW, $cellH
    $gfx.DrawImage($src, $dst, $srcR, [System.Drawing.GraphicsUnit]::Pixel)
    $src.Dispose()
}
$gfx.Dispose()
$sheetBmp.Save($sheet, [System.Drawing.Imaging.ImageFormat]::Png)
$sheetBmp.Dispose()

$line = ("caption_fade fps={0} frames={1} monotonicIn={2} monotonicOut={3} maxPlateauMs={4} endDelta={5} pass={6}" -f
    $Fps, $samples.Count, $monotonicIn, $monotonicOut, $maxPlateauMs, $endDelta, [int]$pass)
$line | Set-Content -LiteralPath $OutTxt -Encoding utf8
Write-Output $line
Write-Output ("mp4={0} sheet={1} nctrace={2}" -f $mp4, $sheet, $NcTraceOut)
$runInStr = ($inRuns | ForEach-Object { "$($_.start)-$($_.end)" }) -join ','
$runOutStr = ($outRuns | ForEach-Object { "$($_.start)-$($_.end)" }) -join ','
Write-Output ("idle=({0:N0},{1:N0},{2:N0}) hover=({3:N0},{4:N0},{5:N0}) inRuns={6} outRuns={7}" -f
    $idleR, $idleG, $idleB, $hovR, $hovG, $hovB, $runInStr, $runOutStr)
if (-not $pass) { exit 1 }
