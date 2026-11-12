param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
    [string]$RecordDir = 'D:\contribute\fusion_window\artifacts\record',
    [string]$OutTxt = 'D:\contribute\fusion_window\artifacts\selftest\caption_fade_down.txt',
    [int]$Fps = 30,
    [double]$DurationSec = 7.0,
    [int]$DownPx = 100,
    [int]$RampMs = 400,
    [string]$Mp4Name = 'caption_down_after.mp4'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices; using System.Text;
public class CDP {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
 [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
 [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
 [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb,IntPtr p);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
 [DllImport("user32.dll")] public static extern int GetClassName(IntPtr h,StringBuilder sb,int n);
 [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
 [DllImport("user32.dll")] public static extern bool AdjustWindowRectExForDpi(ref RECT r,uint style,bool menu,uint ex,uint dpi);
 [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a,uint b,bool attach);
 [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
 [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr h);
 [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h,int c);
 [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h,int attr,out RECT v,int n);
 public delegate bool EnumProc(IntPtr h, IntPtr p);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left,Top,Right,Bottom; }
 [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X,Y; }
}
"@
[void][CDP]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $RecordDir | Out-Null
New-Item -ItemType Directory -Force -Path (Split-Path $OutTxt) | Out-Null
$frameDir = Join-Path $RecordDir 'caption_down_after_frames'
if (Test-Path $frameDir) { Remove-Item -Recurse -Force $frameDir }
New-Item -ItemType Directory -Force -Path $frameDir | Out-Null
$mp4 = Join-Path $RecordDir $Mp4Name
$dbg = Join-Path $RecordDir 'caption_down_after_debug.txt'
$ncTraceOut = Join-Path $RecordDir 'caption_down_after_nctrace.txt'
$ffLog = Join-Path $RecordDir 'caption_down_after_ffmpeg.txt'
Remove-Item $mp4,$dbg,$ncTraceOut,$ffLog -ErrorAction SilentlyContinue

function ForceForeground([IntPtr]$hwnd) {
    if ([CDP]::GetForegroundWindow() -eq $hwnd) { return $true }
    $fg = [CDP]::GetForegroundWindow()
    [uint32]$fgPid = 0
    $fgThread = [CDP]::GetWindowThreadProcessId($fg, [ref]$fgPid)
    $myThread = [CDP]::GetCurrentThreadId()
    [void][CDP]::AttachThreadInput($myThread, $fgThread, $true)
    [void][CDP]::BringWindowToTop($hwnd)
    [void][CDP]::SetForegroundWindow($hwnd)
    [void][CDP]::SetFocus($hwnd)
    [void][CDP]::AttachThreadInput($myThread, $fgThread, $false)
    return ([CDP]::GetForegroundWindow() -eq $hwnd)
}

Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
$env:FUSION_NC_TRACE = $ncTraceOut
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) {
    Start-Sleep -Milliseconds 100
    if ($p.HasExited) { throw "demo exited before window created (exit=$($p.ExitCode))" }
    $script:found = [IntPtr]::Zero
    $cb = [CDP+EnumProc]{ param($w,$x) [uint32]$q=0; [void][CDP]::GetWindowThreadProcessId($w,[ref]$q); if ($q -eq $p.Id) { $sb=New-Object System.Text.StringBuilder 256; [void][CDP]::GetClassName($w,$sb,256); if ($sb.ToString() -eq 'MainClass') { $script:found=$w; return $false } }; return $true }
    [void][CDP]::EnumWindows($cb, [IntPtr]::Zero)
    if ($script:found -ne [IntPtr]::Zero) { $h = $script:found; break }
}
if ($h -eq [IntPtr]::Zero) { throw 'MainClass window not found' }
$fg = $false
for ($i = 0; $i -lt 25; $i++) {
    if (ForceForeground $h) { $fg = $true; break }
    Start-Sleep -Milliseconds 120
}
if (-not $fg) { throw 'demo window cannot reach foreground' }
Start-Sleep -Milliseconds 1200

$wr = New-Object CDP+RECT; [void][CDP]::GetWindowRect($h, [ref]$wr)
$cl = New-Object CDP+RECT; [void][CDP]::GetClientRect($h, [ref]$cl)
$co = New-Object CDP+POINT; [void][CDP]::ClientToScreen($h, [ref]$co)
$dpi = [CDP]::GetDpiForWindow($h)
$tmp = New-Object CDP+RECT
[void][CDP]::AdjustWindowRectExForDpi([ref]$tmp, 0x00CF0000, $false, 0, $dpi)
$capH = (-1 * $tmp.Top) - 2
$ww = $wr.Right - $wr.Left; $wh = $wr.Bottom - $wr.Top
$screenW = [CDP]::GetSystemMetrics(0); $screenH = [CDP]::GetSystemMetrics(1)
$saved = New-Object CDP+POINT; [void][CDP]::GetCursorPos([ref]$saved)

# DWM's actual caption button rect (window coords), close = right third.
$btns = New-Object CDP+RECT
$hr = [CDP]::DwmGetWindowAttribute($h, 5, [ref]$btns, 16)  # DWMWA_CAPTION_BUTTON_BOUNDS
if ($hr -ne 0 -or $btns.Right -le $btns.Left) { throw "DWMWA_CAPTION_BUTTON_BOUNDS failed hr=$hr" }
$btnsW = $btns.Right - $btns.Left
$closeW = [int]($btnsW / 3)
$bx0 = $btns.Left + 2 * $closeW
# 纯填充采样带（避开 X 图标与圆角）：关闭键 hover 填充 #C42B1C。
$rx0 = $wr.Left + $bx0 + [int][Math]::Max(6, $closeW * 0.10)
$rx1 = $wr.Left + $bx0 + [int][Math]::Max(18, $closeW * 0.28)
$ry0 = $wr.Top + $btns.Top + [int](($btns.Bottom - $btns.Top) * 0.28)
$ry1 = $wr.Top + $btns.Top + [int](($btns.Bottom - $btns.Top) * 0.72)
$closeSx = $wr.Left + [int](($bx0 + $btns.Right) / 2)
$closeSy = $wr.Top + [int](($btns.Top + $btns.Bottom) / 2)
$downSy = $closeSy + $DownPx
$capBottom = $wr.Top + $capH
if ($rx0 -lt 0 -or $rx1 -ge $screenW -or $ry0 -lt 0 -or $ry1 -ge $screenH) { throw "close region out of screen: $rx0..$rx1, $ry0..$ry1" }
if ($downSy -le $capBottom) { throw "down point y=$downSy not below caption bottom=$capBottom" }
if ($downSy -ge $wr.Bottom) { throw "down point y=$downSy outside window" }
Write-Output ("rec window=({0},{1}) {2}x{3} dpi={4} capH={5} buttons={6},{7},{8},{9} fillStrip={10},{11},{12},{13}" -f
    $wr.Left, $wr.Top, $ww, $wh, $dpi, $capH, $btns.Left, $btns.Top, $btns.Right, $btns.Bottom, $rx0, $ry0, $rx1, $ry1)
Write-Output ("path close=({0},{1}) -> down=({0},{2}) deltaY={3} rampMs={4} captionBottom={5} crossingAtMs={6}" -f
    $closeSx, $closeSy, $downSy, $DownPx, $RampMs, $capBottom, ($RampMs * ($capBottom - $closeSy) / [double]($downSy - $closeSy)))

# 纯鼠标移动复现：全程只 SetCursorPos，不点击、不注入任何输入消息。
# 全桌面录制（offset 版本在本机不可靠）。-draw_mouse 0 避免光标半帧闪烁干扰取色。
$ffArgs = @(
    '-hide_banner','-loglevel','warning','-y',
    '-f','gdigrab','-framerate',"$Fps",'-draw_mouse','0',
    '-i','desktop',
    '-t',"$DurationSec",
    '-c:v','libx264','-preset','ultrafast','-qp','0','-pix_fmt','yuv444p',
    $mp4
)
$ff = Start-Process -FilePath 'D:\Apps\ffmpeg\bin\ffmpeg.exe' -ArgumentList $ffArgs -PassThru -WindowStyle Hidden -RedirectStandardError $ffLog
Start-Sleep -Milliseconds 300
# ffmpeg 启动会短暂抢前台；录屏开始前把 demo 放回前台，之后不再碰焦点。
if (-not (ForceForeground $h)) { $ff.Kill(); throw 'demo lost foreground before recording timeline' }
Start-Sleep -Milliseconds 250
if ([CDP]::GetForegroundWindow() -ne $h) { $ff.Kill(); throw 'demo lost foreground before recording timeline' }

$blankX = $co.X + [int]($cl.Right / 2); $blankY = $co.Y + [int]($cl.Bottom * 0.6)
[void][CDP]::SetCursorPos($blankX, $blankY)
# Timeline: 0.3-1.1 停按钮 -> 1.1-1.5 单向下移 -> 1.5-3.0 停客户区
#           -> 3.0-3.8 停按钮 -> 3.8-4.2 单向下移 -> 4.2-5.4 停 -> 恢复光标。
$ramp1 = @{ a = 1100; b = 1100 + $RampMs }
$ramp2 = @{ a = 3800; b = 3800 + $RampMs }
$steps = @(@{ t = 300; x = $closeSx; y = $closeSy }, @{ t = 3000; x = $closeSx; y = $closeSy }, @{ t = 5400; x = $blankX; y = $blankY })
$sw = [Diagnostics.Stopwatch]::StartNew()
$si = 0
while ($sw.ElapsedMilliseconds -lt ($DurationSec * 1000)) {
    $ms = $sw.ElapsedMilliseconds
    while ($si -lt $steps.Count -and $ms -ge $steps[$si].t) {
        [void][CDP]::SetCursorPos($steps[$si].x, $steps[$si].y)
        $si++
    }
    foreach ($r in @($ramp1, $ramp2)) {
        if ($ms -ge $r.a -and $ms -le $r.b) {
            $frac = ($ms - $r.a) / [double]($r.b - $r.a)
            $yy = [int][Math]::Round($closeSy + ($downSy - $closeSy) * $frac)
            [void][CDP]::SetCursorPos($closeSx, $yy)
        }
    }
    Start-Sleep -Milliseconds 2
}
$ff.WaitForExit(8000) | Out-Null
if (-not $ff.HasExited) { $ff.Kill() }
[void][CDP]::SetCursorPos($saved.X, $saved.Y)
Start-Sleep -Milliseconds 300
if (-not (Test-Path $mp4)) { throw 'ffmpeg produced no mp4' }
$ffErr = if (Test-Path $ffLog) { (Get-Content -LiteralPath $ffLog -Raw) } else { '' }

[void][CDP]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
$closed = $p.WaitForExit(2000)
if (-not $closed) { $p.Kill(); $p.WaitForExit(1000) | Out-Null }
Remove-Item Env:FUSION_NC_TRACE -ErrorAction SilentlyContinue

& 'D:\Apps\ffmpeg\bin\ffmpeg.exe' -hide_banner -loglevel error -y -i $mp4 -vsync 0 (Join-Path $frameDir 'f_%04d.png')
if ($LASTEXITCODE -ne 0) { throw "ffmpeg frame extraction failed: $LASTEXITCODE" }
$frames = @(Get-ChildItem -LiteralPath $frameDir -Filter 'f_*.png' | Sort-Object Name)
if ($frames.Count -lt 60) { throw "too few frames: $($frames.Count)" }

# 帧坐标系 = 全桌面物理像素；确认与屏幕一致，否则按比例换算。
$probeBmp = [System.Drawing.Bitmap]::FromFile($frames[0].FullName)
$frameW = $probeBmp.Width; $frameH = $probeBmp.Height
$probeBmp.Dispose()
$scaleX = $frameW / [double]$screenW; $scaleY = $frameH / [double]$screenH
if ([Math]::Abs($scaleX - 1.0) -gt 0.01 -or [Math]::Abs($scaleY - 1.0) -gt 0.01) {
    Write-Output ("frame/screen scale = {0:N3},{1:N3} (frame {2}x{3} screen {4}x{5})" -f $scaleX, $scaleY, $frameW, $frameH, $screenW, $screenH)
}
$sx0 = [int][Math]::Floor($rx0 * $scaleX); $sx1 = [int][Math]::Ceiling($rx1 * $scaleX)
$sy0 = [int][Math]::Floor($ry0 * $scaleY); $sy1 = [int][Math]::Ceiling($ry1 * $scaleY)

function Measure-Frame([string]$path) {
    $bmp = [System.Drawing.Bitmap]::FromFile($path)
    $rs = 0.0; $gs = 0.0; $bs = 0.0; $n = 0
    for ($y = $sy0; $y -le $sy1; $y++) {
        for ($x = $sx0; $x -le $sx1; $x++) {
            $px = $bmp.GetPixel($x, $y)
            $rs += $px.R; $gs += $px.G; $bs += $px.B; $n++
        }
    }
    $bmp.Dispose()
    if ($n -eq 0) { return @(0.0, 0.0, 0.0) }
    return @(($rs / $n), ($gs / $n), ($bs / $n))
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

# gdigrab 会丢帧：帧时间必须用容器 PTS，不能拿 index/Fps 当墙钟。
$pts = @(& 'D:\Apps\ffmpeg\bin\ffprobe.exe' -v error -select_streams v:0 -show_entries frame=pts_time -of csv=p=0 $mp4 |
    ForEach-Object { $s = ($_ -replace ',','').Trim(); if ($s) { [double]::Parse($s, [System.Globalization.CultureInfo]::InvariantCulture) } })
if ($pts.Count -ne $samples.Count) {
    Write-Output ("PTS count {0} != frames {1}; falling back to index/fps" -f $pts.Count, $samples.Count)
    $pts = @(0..($samples.Count - 1) | ForEach-Object { $_ / [double]$Fps })
}
for ($k = 0; $k -lt $samples.Count; $k++) { $samples[$k].t = $pts[$k] }

$idleItems = @($samples | Select-Object -First 12)
function Median-Channel([object[]]$items, [string]$ch) {
    $vals = @($items | ForEach-Object { $_.$ch } | Sort-Object)
    if ($vals.Count -eq 0) { return 0.0 }
    return [double]$vals[[int]($vals.Count / 2)]
}
$idleR = Median-Channel $idleItems 'r'; $idleG = Median-Channel $idleItems 'g'; $idleB = Median-Channel $idleItems 'b'
$hovR = 196.0; $hovG = 43.0; $hovB = 28.0   # R13 基准：#C42B1C
$idleL = 0.299 * $idleR + 0.587 * $idleG + 0.114 * $idleB
$hovL = 0.299 * $hovR + 0.587 * $hovG + 0.114 * $hovB
if ([Math]::Abs($idleL - $hovL) -lt 8) { throw ("idle/hover contrast too small: idleL={0:N1} hovL={1:N1}" -f $idleL, $hovL) }
function Progress([double]$l) { return ($idleL - $l) / ($idleL - $hovL) }
$prog = @($samples | ForEach-Object { Progress $_.l })

$lines = New-Object System.Collections.ArrayList
foreach ($s in $samples) {
    [void]$lines.Add(("{0,4} t={1,6:N3} rgb=({2,6:N1},{3,6:N1},{4,6:N1}) L={5,6:N1} p={6,5:N3}" -f
        $s.i, $s.t, $s.r, $s.g, $s.b, $s.l, $prog[$s.i]))
}
$lines | Set-Content -LiteralPath $dbg -Encoding utf8

# 标定：hover 淡入的第一帧 = 时间线 300ms（光标落到关闭键）。
$firstChange = -1
for ($k = 0; $k -lt $prog.Count; $k++) { if ($prog[$k] -ge 0.02) { $firstChange = $k; break } }
if ($firstChange -lt 0) { throw 'close button never lit up: recording/sampling invalid' }
$recT0 = $pts[$firstChange] - 0.3
# 指针越过 caption 底边（进入客户区）的时刻。
$crossFrac = ($capBottom - $closeSy) / [double]($downSy - $closeSy)
$cross1 = $recT0 + 1.1 + ($RampMs / 1000.0) * $crossFrac
$cross2 = $recT0 + 3.8 + ($RampMs / 1000.0) * $crossFrac

function Exit-Metrics([double]$exitTime) {
    $redFrame = -1
    for ($k = 0; $k -lt $prog.Count; $k++) {
        if ($pts[$k] -le $exitTime + 0.001 -and $prog[$k] -ge 0.90) { $redFrame = $k }
    }
    $baseFrame = -1
    for ($k = 0; $k -lt $prog.Count; $k++) {
        if ($pts[$k] -ge $exitTime - 0.001 -and $prog[$k] -le 0.05) { $baseFrame = $k; break }
    }
    $baseMs = 99999
    if ($baseFrame -ge 0) { $baseMs = [int][Math]::Round([Math]::Max(0.0, ($pts[$baseFrame] - $exitTime) * 1000.0)) }
    return [pscustomobject]@{ exitTime = $exitTime; red = $redFrame; base = $baseFrame; baseMs = $baseMs }
}
$m1 = Exit-Metrics $cross1
$m2 = Exit-Metrics $cross2

# 停滞判定：中途出现 >100ms 的"半红"平台（相邻帧进度差 <0.02 且不在两端）。
$maxPlateauMs = 0
$runStart = -1
for ($k = 1; $k -lt $samples.Count; $k++) {
    $interior = ($prog[$k] -gt 0.05 -and $prog[$k] -lt 0.95)
    $still = ([Math]::Abs($prog[$k] - $prog[$k-1]) -lt 0.02)
    if ($interior -and $still) {
        if ($runStart -lt 0) { $runStart = $k - 1 }
        $span = [int][Math]::Round(($pts[$k] - $pts[$runStart]) * 1000.0)
        if ($span -gt $maxPlateauMs) { $maxPlateauMs = $span }
    }
    else { $runStart = -1 }
}

$redAtExit = $m1.red
$progAtExit = if ($m1.red -ge 0) { $prog[$m1.red] } else { 0.0 }
$stuck = 0
if ($m1.baseMs -gt 200 -or $m2.baseMs -gt 200) { $stuck = 1 }
if ($maxPlateauMs -gt 100) { $stuck = 1 }
if ($progAtExit -lt 0.85) { $stuck = 1 }
if ($m1.base -lt 0 -or $m2.base -lt 0) { $stuck = 1 }
$pass = if ($stuck -eq 0) { 1 } else { 0 }

$summary = ("caption_down fps={0} frames={1} redAtExitFrame={2} baseWithinMs={3} stuck={4} repro=pure-move clicks=0 injected=0 pass={5}" -f
    $Fps, $samples.Count, $redAtExit, $m1.baseMs, $stuck, $pass)
$detail = @(
    $summary,
    ("# repro=pure-move clicks=0 injected=0: only SetCursorPos (single direction, <=10px steps), no click/SendInput/mouse_event/PostMessage during capture; draw_mouse=0"),
    ("# path close=({0},{1}) -> down=({0},{2}) deltaY={3} rampMs={4} capH={5} captionBottom={6}" -f $closeSx, $closeSy, $downSy, $DownPx, $RampMs, $capH, $capBottom),
    ("# idle=({0:N1},{1:N1},{2:N1}) hover=({3:N1},{4:N1},{5:N1}) firstChangePts={6:N3} recT0={7:N3} cross1Pts={8:N3} cross2Pts={9:N3}" -f $idleR, $idleG, $idleB, $hovR, $hovG, $hovB, $pts[$firstChange], $recT0, $cross1, $cross2),
    ("# cycle1 redFrame={0} progAtExit={1:N3} baseFrame={2} baseMs={3} rgbAtRed=({4:N1},{5:N1},{6:N1})" -f $m1.red, $progAtExit, $m1.base, $m1.baseMs, $(if ($m1.red -ge 0) { $samples[$m1.red].r } else { 0 }), $(if ($m1.red -ge 0) { $samples[$m1.red].g } else { 0 }), $(if ($m1.red -ge 0) { $samples[$m1.red].b } else { 0 })),
    ("# cycle2 redFrame={0} baseFrame={1} baseMs={2}" -f $m2.red, $m2.base, $m2.baseMs),
    ("# maxPlateauMs={0}" -f $maxPlateauMs)
) + @($lines)
$detail | Set-Content -LiteralPath $OutTxt -Encoding utf8

$lo = [Math]::Max(0, $(if ($m1.red -ge 0) { $m1.red - 4 } else { 0 }))
$hi = [Math]::Min($samples.Count - 1, $(if ($m1.base -ge 0) { $m1.base + 5 } else { $lo + 14 }))
Write-Output ("--- frames {0}..{1} (around first exit) ---" -f $lo, $hi)
$lines[$lo..$hi] | ForEach-Object { Write-Output $_ }
$lo2 = [Math]::Max(0, $(if ($m2.red -ge 0) { $m2.red - 4 } else { 0 }))
$hi2 = [Math]::Min($samples.Count - 1, $(if ($m2.base -ge 0) { $m2.base + 5 } else { $lo2 + 14 }))
Write-Output ("--- frames {0}..{1} (around second exit) ---" -f $lo2, $hi2)
$lines[$lo2..$hi2] | ForEach-Object { Write-Output $_ }
Write-Output $summary
Write-Output ("mp4={0} debug={1} nctrace={2}" -f $mp4, $dbg, $ncTraceOut)
if ($ffErr) { Write-Output "--- ffmpeg stderr ---"; Write-Output $ffErr }
if (-not $pass) { exit 1 }