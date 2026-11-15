param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
    [string]$RecordDir = 'D:\contribute\fusion_window\artifacts\record',
    [string]$OutTxt = 'D:\contribute\fusion_window\artifacts\selftest\band_state.txt',
    [int]$Fps = 30,
    [double]$DurationSec = 7.0
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices; using System.Text;
public class BSP {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
 [DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);
 [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
 [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb,IntPtr p);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
 [DllImport("user32.dll")] public static extern int GetClassName(IntPtr h,StringBuilder sb,int n);
 [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
 [DllImport("user32.dll")] public static extern bool AdjustWindowRectExForDpi(ref RECT r,uint style,bool menu,uint ex,uint dpi);
 [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a,uint b,bool at);
 [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
 [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr h);
 [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h,IntPtr after,int x,int y,int cx,int cy,uint flags);
 [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h,int a,out RECT v,int n);
 public delegate bool EnumProc(IntPtr h,IntPtr p);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left,Top,Right,Bottom; }
 [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X,Y; }
}
"@
[void][BSP]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $RecordDir | Out-Null
New-Item -ItemType Directory -Force -Path (Split-Path $OutTxt) | Out-Null
$frameDir = Join-Path $RecordDir 'band_state_frames'
if (Test-Path $frameDir) { Remove-Item -Recurse -Force $frameDir }
New-Item -ItemType Directory -Force -Path $frameDir | Out-Null
$mp4 = Join-Path $RecordDir 'band_state.mp4'
$dbg = Join-Path $RecordDir 'band_state_debug.txt'
$ffLog = Join-Path $RecordDir 'band_state_ffmpeg.txt'
Remove-Item $mp4,$dbg,$ffLog -ErrorAction SilentlyContinue

function ForceForeground([IntPtr]$hwnd) {
    if ([BSP]::GetForegroundWindow() -eq $hwnd) { return $true }
    $fg = [BSP]::GetForegroundWindow()
    [uint32]$fgPid = 0
    $fgThread = [BSP]::GetWindowThreadProcessId($fg, [ref]$fgPid)
    $myThread = [BSP]::GetCurrentThreadId()
    [void][BSP]::AttachThreadInput($myThread, $fgThread, $true)
    [void][BSP]::BringWindowToTop($hwnd)
    [void][BSP]::SetForegroundWindow($hwnd)
    [void][BSP]::SetFocus($hwnd)
    [void][BSP]::AttachThreadInput($myThread, $fgThread, $false)
    return ([BSP]::GetForegroundWindow() -eq $hwnd)
}

Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) {
    Start-Sleep -Milliseconds 100
    if ($p.HasExited) { throw "demo exited before window created (exit=$($p.ExitCode))" }
    $script:found = [IntPtr]::Zero
    $cb = [BSP+EnumProc]{ param($w,$x) [uint32]$q=0; [void][BSP]::GetWindowThreadProcessId($w,[ref]$q); if ($q -eq $p.Id) { $sb=New-Object System.Text.StringBuilder 256; [void][BSP]::GetClassName($w,$sb,256); if ($sb.ToString() -eq 'MainClass') { $script:found=$w; return $false } }; return $true }
    [void][BSP]::EnumWindows($cb, [IntPtr]::Zero)
    if ($script:found -ne [IntPtr]::Zero) { $h = $script:found; break }
}
if ($h -eq [IntPtr]::Zero) { throw 'MainClass window not found' }
$fg = $false
for ($i = 0; $i -lt 25; $i++) { if (ForceForeground $h) { $fg = $true; break }; Start-Sleep -Milliseconds 120 }
if (-not $fg) { throw 'demo window cannot reach foreground' }
Start-Sleep -Milliseconds 1500

$wr = New-Object BSP+RECT; [void][BSP]::GetWindowRect($h, [ref]$wr)
$co = New-Object BSP+POINT; [void][BSP]::ClientToScreen($h, [ref]$co)
$dpi = [BSP]::GetDpiForWindow($h)
$scale = $dpi / 96.0
$tmp = New-Object BSP+RECT
[void][BSP]::AdjustWindowRectExForDpi([ref]$tmp, 0x00CF0000, $false, 0, $dpi)
$capH = (-1 * $tmp.Top) - 2
$screenW = [BSP]::GetSystemMetrics(0); $screenH = [BSP]::GetSystemMetrics(1)
$bt = New-Object BSP+RECT
$hr = [BSP]::DwmGetWindowAttribute($h, 5, [ref]$bt, 16)
if ($hr -ne 0 -or $bt.Right -le $bt.Left) { throw "DWMWA_CAPTION_BUTTON_BOUNDS failed hr=$hr" }
$btnsW = $bt.Right - $bt.Left; $closeW = [int]($btnsW / 3); $bx0 = $bt.Left + 2 * $closeW
$closeSx = $wr.Left + [int](($bx0 + $bt.Right) / 2)
$closeSy = $wr.Top + [int](($bt.Top + $bt.Bottom) / 2)
$downSy = $closeSy + 100
# band 采样窗：客户区左上角起 1000 x capH，包含标题与菜单文字（三键在右侧之外）。
$bandW = 1000; $bandH = $capH
if ($co.X + $bandW -ge $screenW -or $co.Y + $bandH -ge $screenH) { throw 'band crop out of screen' }
$menuX = $co.X + [int](300 * $scale); $menuY = $co.Y + [int](14 * $scale)
$blankX = $co.X + [int](400 * $scale); $blankY = $co.Y + [int](400 * $scale)
$save = New-Object BSP+POINT; [void][BSP]::GetCursorPos([ref]$save)
"window=($($wr.Left),$($wr.Top)) dpi=$dpi capH=$capH close=($closeSx,$closeSy) down=($closeSx,$downSy) bandCrop=($($co.X),$($co.Y),$bandW,$bandH)"

function Capture-Band([string]$path) {
    $bmp = New-Object System.Drawing.Bitmap $bandW, $bandH
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($co.X, $co.Y, 0, 0, (New-Object System.Drawing.Size $bandW, $bandH))
    $g.Dispose()
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
}
$refTitle = Join-Path $RecordDir 'band_ref_title.png'
$refMenu = Join-Path $RecordDir 'band_ref_menu.png'
if (Test-Path $refTitle) { Remove-Item $refTitle }
if (Test-Path $refMenu) { Remove-Item $refMenu }
# topmost + 前台断言在任何截图之前：被别的窗口盖住时 hover/menu 不会激活。
[void][BSP]::SetWindowPos($h, [IntPtr](-1), 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0010)
if (-not (ForceForeground $h)) { throw 'foreground assert failed before refs' }
Start-Sleep -Milliseconds 250
# 参考态 1：指客户区空白 -> 标题态（menu alpha 0）
[void][BSP]::SetCursorPos($blankX, $blankY)
Start-Sleep -Milliseconds 800
Capture-Band $refTitle
# 参考态 2：指针进菜单带 -> 菜单态（menu alpha 1，标题 alpha 0）
[void][BSP]::SetCursorPos($menuX, $menuY)
Start-Sleep -Milliseconds 900
Capture-Band $refMenu
[void][BSP]::SetCursorPos($blankX, $blankY)
Start-Sleep -Milliseconds 600
# topmost（只改 z-order，不改几何）+ 前台断言：别的窗口盖住 demo 时 hover/band 不会激活。
[void][BSP]::SetWindowPos($h, [IntPtr](-1), 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0010)
if (-not (ForceForeground $h)) { throw 'foreground assert failed before recording' }
Start-Sleep -Milliseconds 250
if ([BSP]::GetForegroundWindow() -ne $h) { throw 'foreground assert failed before recording' }

$ffArgs = @(
    '-hide_banner','-loglevel','warning','-y',
    '-f','gdigrab','-framerate',"$Fps",'-draw_mouse','0',
    '-i','desktop','-t',"$DurationSec",
    '-c:v','libx264','-preset','ultrafast','-qp','0','-pix_fmt','yuv444p',
    $mp4
)
$ff = Start-Process -FilePath 'D:\Apps\ffmpeg\bin\ffmpeg.exe' -ArgumentList $ffArgs -PassThru -WindowStyle Hidden -RedirectStandardError $ffLog
Start-Sleep -Milliseconds 300
if (-not (ForceForeground $h)) { $ff.Kill(); throw 'demo lost foreground before recording' }
Start-Sleep -Milliseconds 250
if ([BSP]::GetForegroundWindow() -ne $h) { $ff.Kill(); throw 'demo lost foreground before recording' }
Start-Sleep -Milliseconds 200
if ([BSP]::GetForegroundWindow() -ne $h) { $ff.Kill(); throw 'demo lost foreground before recording' }

# Timeline（纯移动）: 0.5 关闭键 -> 1.0-1.4 竖直下移进客户区 -> 2.6 前停客户区
#          -> 2.6 进菜单带 -> 4.0 -> 4.0 回客户区 -> 5.4 -> 恢复。
$sw = [Diagnostics.Stopwatch]::StartNew()
$lost = $false
while ($sw.ElapsedMilliseconds -lt ($DurationSec * 1000)) {
    $ms = $sw.ElapsedMilliseconds
    if (($ms % 60) -lt 3 -and [BSP]::GetForegroundWindow() -ne $h) { $lost = $true }
    if ($ms -ge 500 -and $ms -lt 1000) { [void][BSP]::SetCursorPos($closeSx, $closeSy) }
    elseif ($ms -ge 1000 -and $ms -le 1400) {
        $f = ($ms - 1000) / 400.0
        [void][BSP]::SetCursorPos($closeSx, [int][Math]::Round($closeSy + ($downSy - $closeSy) * $f))
    }
    elseif ($ms -gt 1400 -and $ms -lt 2600) { [void][BSP]::SetCursorPos($closeSx, $downSy) }
    elseif ($ms -ge 2600 -and $ms -lt 4000) { [void][BSP]::SetCursorPos($menuX, $menuY) }
    elseif ($ms -ge 4000 -and $ms -lt 5400) { [void][BSP]::SetCursorPos($blankX, $blankY) }
    Start-Sleep -Milliseconds 2
}
$ff.WaitForExit(8000) | Out-Null
if (-not $ff.HasExited) { $ff.Kill() }
if ($lost) { throw 'foreground lost during band timeline' }
[void][BSP]::SetCursorPos($save.X, $save.Y)
[void][BSP]::SetWindowPos($h, [IntPtr](-2), 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0010)
Start-Sleep -Milliseconds 300
[void][BSP]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
if (-not $p.WaitForExit(2000)) { $p.Kill(); $p.WaitForExit(1000) | Out-Null }
if (-not (Test-Path $mp4)) { throw 'ffmpeg produced no mp4' }

& 'D:\Apps\ffmpeg\bin\ffmpeg.exe' -hide_banner -loglevel error -y -i $mp4 -vsync 0 (Join-Path $frameDir 'f_%04d.png')
if ($LASTEXITCODE -ne 0) { throw "frame extraction failed: $LASTEXITCODE" }
$frames = @(Get-ChildItem -LiteralPath $frameDir -Filter 'f_*.png' | Sort-Object Name)
if ($frames.Count -lt 40) { throw "too few frames: $($frames.Count)" }
$pts = @(& 'D:\Apps\ffmpeg\bin\ffprobe.exe' -v error -select_streams v:0 -show_entries frame=pts_time -of csv=p=0 $mp4 |
    ForEach-Object { $s = ($_ -replace ',','').Trim(); if ($s) { [double]::Parse($s, [System.Globalization.CultureInfo]::InvariantCulture) } })
if ($pts.Count -ne $frames.Count) { $pts = @(0..($frames.Count - 1) | ForEach-Object { $_ / [double]$Fps }) }

function Load-Rgb([string]$path) {
    $bmp = [System.Drawing.Bitmap]::FromFile($path)
    $arr = New-Object 'double[]' ($bmp.Width * $bmp.Height * 3)
    $k = 0
    for ($y = 0; $y -lt $bmp.Height; $y++) {
        for ($x = 0; $x -lt $bmp.Width; $x++) {
            $px = $bmp.GetPixel($x, $y)
            $arr[$k++] = $px.R; $arr[$k++] = $px.G; $arr[$k++] = $px.B
        }
    }
    $bmp.Dispose()
    return $arr
}
$refT = Load-Rgb $refTitle
$refM = Load-Rgb $refMenu
$cropRect = New-Object System.Drawing.Rectangle $co.X, $co.Y, $bandW, $bandH
function Band-Diff([string]$path) {
    $bmp = [System.Drawing.Bitmap]::FromFile($path)
    $crop = New-Object System.Drawing.Bitmap $bandW, $bandH
    $g = [System.Drawing.Graphics]::FromImage($crop)
    $g.DrawImage($bmp, (New-Object System.Drawing.Rectangle 0, 0, $bandW, $bandH), $cropRect, [System.Drawing.GraphicsUnit]::Pixel)
    $g.Dispose(); $bmp.Dispose()
    $dT = 0.0; $dM = 0.0; $k = 0
    for ($y = 0; $y -lt $bandH; $y++) {
        for ($x = 0; $x -lt $bandW; $x++) {
            $px = $crop.GetPixel($x, $y)
            $dT += [Math]::Abs($px.R - $refT[$k]) + [Math]::Abs($px.G - $refT[$k+1]) + [Math]::Abs($px.B - $refT[$k+2])
            $dM += [Math]::Abs($px.R - $refM[$k]) + [Math]::Abs($px.G - $refM[$k+1]) + [Math]::Abs($px.B - $refM[$k+2])
            $k += 3
        }
    }
    $crop.Dispose()
    $n = $bandW * $bandH * 3.0
    return [pscustomobject]@{ dT = ($dT / $n); dM = ($dM / $n); arr = $null }
}

$rows = New-Object System.Collections.ArrayList
$prevState = ''
$transitions = 0
$midStart = -1.0
$maxMidMs = 0
$stallStart = -1.0
$maxStallMs = 0
for ($i = 0; $i -lt $frames.Count; $i++) {
    $d = Band-Diff $frames[$i].FullName
    $dT = $d.dT; $dM = $d.dM
    $state = if ($dT -le 2.0 -and $dT -le $dM) { 'title' } elseif ($dM -le 2.0 -and $dM -lt $dT) { 'menu' } else { 'mid' }
    # 帧间变化：mid 态下画面是否还在动（停滞 = 相邻帧几乎不变）。
    $frameDiff = 999.0
    if ($i -gt 0) {
        $a = [System.Drawing.Bitmap]::FromFile($frames[$i-1].FullName)
        $b = [System.Drawing.Bitmap]::FromFile($frames[$i].FullName)
        $ca = New-Object System.Drawing.Bitmap $bandW, $bandH; $ga = [System.Drawing.Graphics]::FromImage($ca)
        $ga.DrawImage($a, (New-Object System.Drawing.Rectangle 0,0,$bandW,$bandH), $cropRect, [System.Drawing.GraphicsUnit]::Pixel); $ga.Dispose(); $a.Dispose()
        $cb = New-Object System.Drawing.Bitmap $bandW, $bandH; $gb = [System.Drawing.Graphics]::FromImage($cb)
        $gb.DrawImage($b, (New-Object System.Drawing.Rectangle 0,0,$bandW,$bandH), $cropRect, [System.Drawing.GraphicsUnit]::Pixel); $gb.Dispose(); $b.Dispose()
        $sum = 0.0
        for ($y = 0; $y -lt $bandH; $y++) {
            for ($x = 0; $x -lt $bandW; $x++) {
                $pa = $ca.GetPixel($x,$y); $pb = $cb.GetPixel($x,$y)
                $sum += [Math]::Abs($pa.R-$pb.R) + [Math]::Abs($pa.G-$pb.G) + [Math]::Abs($pa.B-$pb.B)
            }
        }
        $ca.Dispose(); $cb.Dispose()
        $frameDiff = $sum / ($bandW * $bandH * 3.0)
    }
    if ($state -ne $prevState) {
        if ($prevState -ne '' -and $state -ne 'mid') { $transitions++ }
        if ($state -eq 'mid') { $midStart = $pts[$i] }
        if ($prevState -eq 'mid' -and $midStart -ge 0) {
            $span = [int][Math]::Round(($pts[$i] - $midStart) * 1000)
            if ($span -gt $maxMidMs) { $maxMidMs = $span }
            $midStart = -1.0
        }
        $prevState = $state
    }
    if ($state -eq 'mid') {
        if ($frameDiff -lt 0.6) {
            if ($stallStart -lt 0) { $stallStart = $pts[$i-1] }
            $span = [int][Math]::Round(($pts[$i] - $stallStart) * 1000)
            if ($span -gt $maxStallMs) { $maxStallMs = $span }
        }
        else { $stallStart = -1.0 }
    }
    else { $stallStart = -1.0 }
    [void]$rows.Add(("{0,4} t={1,6:N3} dTitle={2,6:N2} dMenu={3,6:N2} state={4} frameDiff={5,5:N2}" -f $i, $pts[$i], $dT, $dM, $state, $frameDiff))
}
if ($prevState -eq 'mid' -and $midStart -ge 0) {
    $span = [int][Math]::Round(($pts[$pts.Count - 1] - $midStart) * 1000)
    if ($span -gt $maxMidMs) { $maxMidMs = $span }
}
$endState = $prevState
$endTitle = if ($endState -eq 'title') { 1.0 } else { 0.0 }
$endMenu = if ($endState -eq 'menu') { 1.0 } else { 0.0 }
$pass = if (($endState -eq 'title' -or $endState -eq 'menu') -and $maxStallMs -le 100 -and $transitions -ge 2) { 1 } else { 0 }
$summary = ("band_state transitions={0} maxMidStayMs={1} endTitleAlpha={2} endMenuAlpha={3} endState={4} frames={5} midTransitionMs={6} pass={7}" -f
    $transitions, $maxStallMs, $endTitle, $endMenu, $endState, $frames.Count, $maxMidMs, $pass)
@(
    $summary,
    ("# repro=pure-move clicks=0 injected=0 draw_mouse=0: SetCursorPos only; close button -> straight down into client -> menu band -> client"),
    ("# window=({0},{1}) dpi={2} capH={3} close=({4},{5}) down=({4},{6}) bandCrop={7}x{8}" -f $wr.Left, $wr.Top, $dpi, $capH, $closeSx, $closeSy, $downSy, $bandW, $bandH),
    ("# refs: band_ref_title.png (menuAlpha=0) band_ref_menu.png (menuAlpha=1); classify by mean |rgb| diff <= 2.0"),
    ("# maxMidStayMs = longest run of mid-state frames whose frame-to-frame diff < 0.6 (真正的停滞); midTransitionMs = 正常过渡总长"),
    ("# endState={0} => endTitleAlpha={1} endMenuAlpha={2}" -f $endState, $endTitle, $endMenu)
) + $rows | Set-Content -LiteralPath $OutTxt -Encoding utf8
$rows | Set-Content -LiteralPath $dbg -Encoding utf8
$lines = @($rows)
$lines | Select-Object -First 6 | ForEach-Object { Write-Output $_ }
Write-Output '...'
$lines | Select-Object -Last 6 | ForEach-Object { Write-Output $_ }
Write-Output $summary
Write-Output ("mp4={0}" -f $mp4)
if ($pass -eq 0) { exit 1 }