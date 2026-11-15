param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
    [string]$RecordDir = 'D:\contribute\fusion_window\artifacts\record',
    [string]$OutTxt = 'D:\contribute\fusion_window\artifacts\selftest\caption_fade_down.txt',
    [int]$Fps = 30,
    [int]$DownPx = 100,
    [int]$RampMs = 400,
    [string]$Mp4Name = 'caption_down_after.mp4',
    [int]$MaxAttempts = 3
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices; using System.Text;
public class CDF {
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
 [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h,IntPtr after,int x,int y,int cx,int cy,uint flags);
 [DllImport("user32.dll")] public static extern IntPtr GetDC(IntPtr h);
 [DllImport("user32.dll")] public static extern int ReleaseDC(IntPtr h,IntPtr dc);
 [DllImport("gdi32.dll")] public static extern uint GetPixel(IntPtr dc,int x,int y);
 [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h,int attr,out RECT v,int n);
 public delegate bool EnumProc(IntPtr h, IntPtr p);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left,Top,Right,Bottom; }
 [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X,Y; }
}
"@
[void][CDF]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $RecordDir | Out-Null
New-Item -ItemType Directory -Force -Path (Split-Path $OutTxt) | Out-Null
$mp4 = Join-Path $RecordDir $Mp4Name
$dbg = Join-Path $RecordDir 'caption_down_debug.txt'
$ncTraceOut = Join-Path $RecordDir 'caption_down_nctrace.txt'
$ffLog = Join-Path $RecordDir 'caption_down_ffmpeg.txt'

function ForceForeground([IntPtr]$hwnd) {
    if ([CDF]::GetForegroundWindow() -eq $hwnd) { return $true }
    $fg = [CDF]::GetForegroundWindow()
    [uint32]$fgPid = 0
    $fgThread = [CDF]::GetWindowThreadProcessId($fg, [ref]$fgPid)
    $myThread = [CDF]::GetCurrentThreadId()
    [void][CDF]::AttachThreadInput($myThread, $fgThread, $true)
    [void][CDF]::BringWindowToTop($hwnd)
    [void][CDF]::SetForegroundWindow($hwnd)
    [void][CDF]::SetFocus($hwnd)
    [void][CDF]::AttachThreadInput($myThread, $fgThread, $false)
    Start-Sleep -Milliseconds 120
    return ([CDF]::GetForegroundWindow() -eq $hwnd)
}

function Red-Count([IntPtr]$dc, [int]$x0, [int]$x1, [int]$y0, [int]$y1) {
    $n = 0
    for ($y = $y0; $y -le $y1; $y += 2) {
        for ($x = $x0; $x -le $x1; $x += 2) {
            $c = [CDF]::GetPixel($dc, $x, $y)
            $r = $c -band 0xFF; $g = ($c -shr 8) -band 0xFF; $b = ($c -shr 16) -band 0xFF
            if ($r -gt 150 -and $g -lt 80 -and $b -lt 80) { $n++ }
        }
    }
    return $n
}

function Run-Attempt {
    Remove-Item $mp4,$dbg,$ncTraceOut,$ffLog -ErrorAction SilentlyContinue
    $frameDir = Join-Path $RecordDir 'caption_down_frames'
    if (Test-Path $frameDir) { Remove-Item -Recurse -Force $frameDir }
    New-Item -ItemType Directory -Force -Path $frameDir | Out-Null

    Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Milliseconds 400
    $env:FUSION_NC_TRACE = $ncTraceOut
    $p = Start-Process -FilePath $Exe -PassThru
    $h = [IntPtr]::Zero
    for ($i = 0; $i -lt 200; $i++) {
        Start-Sleep -Milliseconds 100
        if ($p.HasExited) { throw "demo exited before window created (exit=$($p.ExitCode))" }
        $script:found = [IntPtr]::Zero
        $cb = [CDF+EnumProc]{ param($w,$x) [uint32]$q=0; [void][CDF]::GetWindowThreadProcessId($w,[ref]$q); if ($q -eq $p.Id) { $sb=New-Object System.Text.StringBuilder 256; [void][CDF]::GetClassName($w,$sb,256); if ($sb.ToString() -eq 'MainClass') { $script:found=$w; return $false } }; return $true }
        [void][CDF]::EnumWindows($cb, [IntPtr]::Zero)
        if ($script:found -ne [IntPtr]::Zero) { $h = $script:found; break }
    }
    if ($h -eq [IntPtr]::Zero) { throw 'MainClass window not found' }
    $fg = $false
    for ($i = 0; $i -lt 30; $i++) { if (ForceForeground $h) { $fg = $true; break }; Start-Sleep -Milliseconds 120 }
    if (-not $fg) { throw 'demo window cannot reach foreground' }
    if ([CDF]::GetForegroundWindow() -ne $h) { throw 'foreground assert failed before capture' }
    Start-Sleep -Milliseconds 1200

    $wr = New-Object CDF+RECT; [void][CDF]::GetWindowRect($h, [ref]$wr)
    $cl = New-Object CDF+RECT; [void][CDF]::GetClientRect($h, [ref]$cl)
    $co = New-Object CDF+POINT; [void][CDF]::ClientToScreen($h, [ref]$co)
    $dpi = [CDF]::GetDpiForWindow($h)
    $tmp = New-Object CDF+RECT
    [void][CDF]::AdjustWindowRectExForDpi([ref]$tmp, 0x00CF0000, $false, 0, $dpi)
    $capH = (-1 * $tmp.Top) - 2
    $screenW = [CDF]::GetSystemMetrics(0); $screenH = [CDF]::GetSystemMetrics(1)
    $saved = New-Object CDF+POINT; [void][CDF]::GetCursorPos([ref]$saved)
    $btns = New-Object CDF+RECT
    $hr = [CDF]::DwmGetWindowAttribute($h, 5, [ref]$btns, 16)
    if ($hr -ne 0 -or $btns.Right -le $btns.Left) { throw "DWMWA_CAPTION_BUTTON_BOUNDS failed hr=$hr" }
    $btnsW = $btns.Right - $btns.Left; $closeW = [int]($btnsW / 3); $bx0 = $btns.Left + 2 * $closeW
    # 红色检测区：关闭键左半纯色填充（避开 X 图标与圆角），屏幕坐标。
    $rx0 = $wr.Left + $bx0 + 6
    $rx1 = $wr.Left + $bx0 + [int]($closeW * 0.40)
    $ry0 = $wr.Top + $btns.Top + 10
    $ry1 = $wr.Top + $btns.Bottom - 10
    $closeSx = $wr.Left + [int](($bx0 + $btns.Right) / 2)
    $closeSy = $wr.Top + [int](($btns.Top + $btns.Bottom) / 2)
    $downSy = $closeSy + $DownPx
    $capBottom = $wr.Top + $capH
    if ($rx0 -lt 0 -or $rx1 -ge $screenW -or $ry0 -lt 0 -or $ry1 -ge $screenH) { throw "red region out of screen" }
    if ($downSy -le $capBottom) { throw "down point not below caption bottom" }
    if ($downSy -ge $wr.Bottom) { throw "down point outside window" }

    # topmost 只为不被别的窗口盖住；不改尺寸/位置，录完恢复。z-order 变更本身不注入鼠标输入。
    [void][CDF]::SetWindowPos($h, [IntPtr](-1), 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0010)
    $blankX = $co.X + [int]($cl.Right / 2); $blankY = $co.Y + [int]($cl.Bottom * 0.6)
    [void][CDF]::SetCursorPos($blankX, $blankY)
    Start-Sleep -Milliseconds 300
    [void][CDF]::SetCursorPos($closeSx, $closeSy)
    Start-Sleep -Milliseconds 800

    # 录制前先确认真实像素已变红；不红就重试，不浪费一支录屏。
    $dcProbe = [CDF]::GetDC([IntPtr]::Zero)
    $redBefore = Red-Count $dcProbe $rx0 $rx1 $ry0 $ry1
    [void][CDF]::ReleaseDC([IntPtr]::Zero, $dcProbe)
    if ([CDF]::GetForegroundWindow() -ne $h) { throw 'foreground lost before recording' }
    if ($redBefore -lt 200) { throw "close button not red before recording (redPixels=$redBefore)" }

    $ffArgs = @(
        '-hide_banner','-loglevel','warning','-y',
        '-f','gdigrab','-framerate',"$Fps",'-draw_mouse','0',
        '-i','desktop','-t','4.2',
        '-c:v','libx264','-preset','ultrafast','-qp','0','-pix_fmt','yuv444p',
        $mp4
    )
    $ff = Start-Process -FilePath 'D:\Apps\ffmpeg\bin\ffmpeg.exe' -ArgumentList $ffArgs -PassThru -WindowStyle Hidden -RedirectStandardError $ffLog
    Start-Sleep -Milliseconds 300
    if (-not (ForceForeground $h)) { $ff.Kill(); throw 'demo lost foreground before timeline' }
    if ([CDF]::GetForegroundWindow() -ne $h) { $ff.Kill(); throw 'demo lost foreground before timeline' }

    # 录屏起点已经红：0-1200ms 停按钮（给 gdigrab 预热），
    # 1200-1600ms 单向下移 100px，1600-4000ms 停客户区。
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $lost = $false
    while ($sw.ElapsedMilliseconds -lt 4000) {
        $ms = $sw.ElapsedMilliseconds
        if ($ms -lt 1200) { [void][CDF]::SetCursorPos($closeSx, $closeSy) }
        elseif ($ms -le 1200 + $RampMs) {
            $f = ($ms - 1200) / [double]$RampMs
            [void][CDF]::SetCursorPos($closeSx, [int][Math]::Round($closeSy + ($downSy - $closeSy) * $f))
        }
        else { [void][CDF]::SetCursorPos($closeSx, $downSy) }
        if (($ms % 60) -lt 3 -and [CDF]::GetForegroundWindow() -ne $h) { $lost = $true }
        Start-Sleep -Milliseconds 2
    }
    $ff.WaitForExit(8000) | Out-Null
    if (-not $ff.HasExited) { $ff.Kill() }
    [void][CDF]::SetCursorPos($saved.X, $saved.Y)
    [void][CDF]::SetWindowPos($h, [IntPtr](-2), 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0010)
    Start-Sleep -Milliseconds 250
    [void][CDF]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    if (-not $p.WaitForExit(2000)) { $p.Kill(); $p.WaitForExit(1000) | Out-Null }
    Remove-Item Env:FUSION_NC_TRACE -ErrorAction SilentlyContinue
    if ($lost) { throw 'foreground lost during timeline' }
    if (-not (Test-Path $mp4)) { throw 'ffmpeg produced no mp4' }

    & 'D:\Apps\ffmpeg\bin\ffmpeg.exe' -hide_banner -loglevel error -y -i $mp4 -vsync 0 (Join-Path $frameDir 'f_%04d.png')
    if ($LASTEXITCODE -ne 0) { throw "frame extraction failed: $LASTEXITCODE" }
    $frames = @(Get-ChildItem -LiteralPath $frameDir -Filter 'f_*.png' | Sort-Object Name)
    if ($frames.Count -lt 20) { throw "too few frames: $($frames.Count)" }
    $pts = @(& 'D:\Apps\ffmpeg\bin\ffprobe.exe' -v error -select_streams v:0 -show_entries frame=pts_time -of csv=p=0 $mp4 |
        ForEach-Object { $s = ($_ -replace ',','').Trim(); if ($s) { [double]::Parse($s, [System.Globalization.CultureInfo]::InvariantCulture) } })
    if ($pts.Count -ne $frames.Count) { $pts = @(0..($frames.Count - 1) | ForEach-Object { $_ / [double]$Fps }) }

    $probeBmp = [System.Drawing.Bitmap]::FromFile($frames[0].FullName)
    $frameW = $probeBmp.Width; $frameH = $probeBmp.Height
    $probeBmp.Dispose()
    $scaleX = $frameW / [double]$screenW; $scaleY = $frameH / [double]$screenH
    $fx0 = [int][Math]::Floor($rx0 * $scaleX); $fx1 = [int][Math]::Ceiling($rx1 * $scaleX)
    $fy0 = [int][Math]::Floor($ry0 * $scaleY); $fy1 = [int][Math]::Ceiling($ry1 * $scaleY)
    $reds = New-Object System.Collections.ArrayList
    foreach ($fr in $frames) {
        $bmp = [System.Drawing.Bitmap]::FromFile($fr.FullName)
        $n = 0
        for ($y = $fy0; $y -le $fy1; $y += 2) {
            for ($x = $fx0; $x -le $fx1; $x += 2) {
                $px = $bmp.GetPixel($x, $y)
                if ($px.R -gt 150 -and $px.G -lt 80 -and $px.B -lt 80) { $n++ }
            }
        }
        $bmp.Dispose()
        [void]$reds.Add($n)
    }
    $peak = ($reds | Measure-Object -Maximum).Maximum
    $first = $reds[0]
    $lastRed = -1
    for ($i = 0; $i -lt $reds.Count; $i++) { if ($reds[$i] -ge [Math]::Max(1, [int]($peak * 0.9))) { $lastRed = $i } }
    $base = -1
    if ($lastRed -ge 0) {
        for ($i = $lastRed; $i -lt $reds.Count; $i++) { if ($reds[$i] -eq 0) { $base = $i; break } }
    }
    $startRed = [int](($reds[0..([Math]::Min(3, $reds.Count - 1))] | Measure-Object -Minimum).Minimum)
    $endRed = [int](($reds[([Math]::Max(0, $reds.Count - 4))..($reds.Count - 1)] | Measure-Object -Maximum).Maximum)
    $baseMs = 99999
    if ($base -ge 0 -and $lastRed -ge 0) { $baseMs = [int][Math]::Round([Math]::Max(0.0, ($pts[$base] - $pts[$lastRed]) * 1000.0)) }
    $stuck = 0
    if ($peak -lt 200) { $stuck = 1 }
    if ($startRed -lt 200) { $stuck = 1 }
    if ($endRed -ne 0) { $stuck = 1 }
    if ($base -lt 0 -or $baseMs -gt 200) { $stuck = 1 }
    # 离开后必须单调下降（容忍 1 帧噪声 ≤ peak*2%）。
    $mono = 1
    if ($lastRed -ge 0 -and $base -gt $lastRed) {
        for ($i = $lastRed + 1; $i -le $base; $i++) { if ($reds[$i] -gt $reds[$i-1] + [Math]::Max(2, [int]($peak * 0.02))) { $mono = 0 } }
    }
    else { $mono = 0 }
    if ($mono -eq 0) { $stuck = 1 }
    $pass = if ($stuck -eq 0) { 1 } else { 0 }
    $seq = @()
    for ($i = 0; $i -lt $reds.Count; $i++) { $seq += ("{0,4} t={1,6:N3} red={2,5}" -f $i, $pts[$i], $reds[$i]) }
    $summary = ("caption_down fps={0} frames={1} redAtExitFrame={2} baseWithinMs={3} startRed={4} endRed={5} stuck={6} mono={7} repro=pure-move clicks=0 injected=0 pass={8}" -f
        $Fps, $reds.Count, $lastRed, $baseMs, $startRed, $endRed, $stuck, $mono, $pass)
    $detail = @(
        $summary,
        ("# repro=pure-move clicks=0 injected=0: only SetCursorPos; foreground asserted; topmost during capture (z-order only, geometry untouched); draw_mouse=0"),
        ("# window=({0},{1}) {2}x{3} dpi={4} capH={5} close=({6},{7}) down=({6},{8}) deltaY={9} redRegion=({10},{11})-({12},{13}) redBeforeRec={14}" -f $wr.Left, $wr.Top, ($wr.Right-$wr.Left), ($wr.Bottom-$wr.Top), $dpi, $capH, $closeSx, $closeSy, $downSy, $DownPx, $rx0, $ry0, $rx1, $ry1, $redBefore),
        ("# redPixels per frame: threshold r>150,g<80,b<80, 2px sampling; peak={0} lastRedFrame={1} baseFrame={2} mono={3}" -f $peak, $lastRed, $base, $mono)
    ) + $seq
    $detail | Set-Content -LiteralPath $OutTxt -Encoding utf8
    Copy-Item -LiteralPath $OutTxt -Destination (Join-Path (Split-Path $OutTxt) 'caption_down.txt') -Force
    $seq | Set-Content -LiteralPath $dbg -Encoding utf8
    return [pscustomobject]@{ pass = $pass; frames = $reds.Count; baseMs = $baseMs; startRed = $startRed; endRed = $endRed; peak = $peak; mono = $mono }
}

$result = $null
for ($attempt = 1; $attempt -le $MaxAttempts; $attempt++) {
    try {
        $result = Run-Attempt
        if ($result.pass -eq 1) { break }
        Write-Output ("attempt {0}: self-check failed (startRed={1} endRed={2} baseMs={3})" -f $attempt, $result.startRed, $result.endRed, $result.baseMs)
    }
    catch {
        Write-Output ("attempt {0}: {1}" -f $attempt, $_.Exception.Message)
        Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
        Start-Sleep -Milliseconds 600
    }
}
if ($result -eq $null) { throw 'all attempts failed' }
Get-Content $OutTxt | Select-Object -First 4
Write-Output ("mp4={0}" -f $mp4)
if ($result.pass -ne 1) { exit 1 }