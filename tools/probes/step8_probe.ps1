param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_step8_test.exe',
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\step8',
    [string]$Config = 'release',
    [int]$SettleMs = 1600
)
# v2 step8 probe: real HWND + real window messages.
#   - all coordinates come from the target's FUSION_STEP8_TRACE (layout lines); no hardcoded DIP;
#   - only SetForegroundWindow / PostMessage(WM_*) / PrintWindow; never resize/move the window (R6);
#   - assertions rely on trace numbers + screenshots (screenshots only for RunRect pixel colour).
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class S8 {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X; public int Y; }
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr hWnd, ref POINT pt);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int index);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint processId);
    [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint attach, uint attachTo, bool value);
    [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool ShowWindowAsync(IntPtr hWnd, int cmd);
    [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr hWnd);
}
"@

try { [S8]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null } catch { [S8]::SetProcessDPIAware() | Out-Null }

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$traceRaw = Join-Path (Split-Path -Parent $Exe) ("step8_trace_{0}.log" -f $Config)
$trace = Join-Path $OutDir 'trace.log'
$summaryPath = Join-Path $OutDir 'probe_summary.txt'
Remove-Item -LiteralPath $traceRaw, $trace, $summaryPath -Force -ErrorAction SilentlyContinue

Get-Process ui_step8_test -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); $_.WaitForExit(2000) | Out-Null }
Start-Sleep -Milliseconds 400

# R49: launch via CreateProcess, not ShellExecute (avoids the publisher prompt).
$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $Exe
$psi.WorkingDirectory = Split-Path -Parent $Exe
$psi.UseShellExecute = $false
$psi.EnvironmentVariables['FUSION_STEP8_TRACE'] = $traceRaw
$p = [System.Diagnostics.Process]::Start($psi)
if ($null -eq $p) { throw "CreateProcess failed: $Exe" }
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "ui_step8_test exited early code=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { $p.Kill(); throw 'no main window' }

function ForceForeground([IntPtr]$target) {
    if ([S8]::GetForegroundWindow() -eq $target) { return $true }
    $fg = [S8]::GetForegroundWindow()
    $fgPid = 0
    $fgThread = [S8]::GetWindowThreadProcessId($fg, [ref]$fgPid)
    $myThread = [S8]::GetCurrentThreadId()
    [void][S8]::AttachThreadInput($myThread, $fgThread, $true)
    [void][S8]::ShowWindowAsync($target, 5)
    [void][S8]::BringWindowToTop($target)
    [void][S8]::SetForegroundWindow($target)
    [void][S8]::SetFocus($target)
    [void][S8]::AttachThreadInput($myThread, $fgThread, $false)
    Start-Sleep -Milliseconds 350
    return ([S8]::GetForegroundWindow() -eq $target)
}

# The window rect must be captured before Park (the old script used $wr before assigning it).
$wr = New-Object S8+RECT; [S8]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
$cr = New-Object S8+RECT; [S8]::GetClientRect($hwnd, [ref]$cr) | Out-Null
$org = New-Object S8+POINT; [S8]::ClientToScreen($hwnd, [ref]$org) | Out-Null
$scale = [double]([S8]::GetDpiForWindow($hwnd)) / 96.0
$cw = $cr.Right - $cr.Left; $ch = $cr.Bottom - $cr.Top
$offX = $org.X - $wr.Left; $offY = $org.Y - $wr.Top
Write-Host "window=$($wr.Right - $wr.Left)x$($wr.Bottom - $wr.Top) client=${cw}x${ch} dpi=$scale offset=($offX,$offY)"
if ($cw -lt 400 -or $ch -lt 400) { throw "client rect suspicious: ${cw}x${ch}" }

$screenW = [S8]::GetSystemMetrics(0); $screenH = [S8]::GetSystemMetrics(1)
$script:parkX = 0; $script:parkY = 0
foreach ($pt in @(@(0,0), @(($screenW-2),0), @(0,($screenH-2)), @(($screenW-2),($screenH-2)))) {
    $inside = ($pt[0] -ge $wr.Left -and $pt[0] -le $wr.Right -and $pt[1] -ge $wr.Top -and $pt[1] -le $wr.Bottom)
    if (-not $inside) { $script:parkX = $pt[0]; $script:parkY = $pt[1]; break }
}
function Park { [S8]::SetCursorPos($script:parkX, $script:parkY) | Out-Null }
Park

[void](ForceForeground $hwnd)
Start-Sleep -Milliseconds $SettleMs
if (-not (ForceForeground $hwnd)) {
    $p.Kill(); throw "not foreground, refuse to capture/input (fg=$([S8]::GetForegroundWindow()) hwnd=$hwnd)"
}

$script:failures = New-Object System.Collections.Generic.List[string]
function Check([bool]$ok, [string]$what) {
    if ($ok) { Write-Host "PASS $what" } else { Write-Host "FAIL $what"; $script:failures.Add($what) | Out-Null }
}

function P([double]$lx, [double]$ly) {
    $x = [int][math]::Round($lx * $scale)
    $y = [int][math]::Round($ly * $scale)
    return [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))
}
function DownLeft([double]$lx, [double]$ly) { [S8]::PostMessage($hwnd, 0x0201, [IntPtr]1, (P $lx $ly)) | Out-Null }
function UpLeft([double]$lx, [double]$ly) { [S8]::PostMessage($hwnd, 0x0202, [IntPtr]0, (P $lx $ly)) | Out-Null }
function DownRight([double]$lx, [double]$ly) { [S8]::PostMessage($hwnd, 0x0204, [IntPtr]2, (P $lx $ly)) | Out-Null }
function UpRight([double]$lx, [double]$ly) { [S8]::PostMessage($hwnd, 0x0205, [IntPtr]0, (P $lx $ly)) | Out-Null }
function MoveP([double]$lx, [double]$ly, [int]$buttons) { [S8]::PostMessage($hwnd, 0x0200, [IntPtr]$buttons, (P $lx $ly)) | Out-Null }

function ClickAt([double]$lx, [double]$ly) {
    Park
    DownLeft $lx $ly; Start-Sleep -Milliseconds 45; UpLeft $lx $ly
}

# ---------------- live trace ----------------
function ReadTrace {
    $lines = @()
    if (Test-Path -LiteralPath $traceRaw) {
        try {
            $fs = New-Object System.IO.FileStream($traceRaw, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
            $sr = New-Object System.IO.StreamReader($fs)
            $text = $sr.ReadToEnd()
            $sr.Dispose(); $fs.Dispose()
            $lines = @($text -split "`r?`n")
        } catch { $lines = @() }
    }
    return $lines
}
function WaitTrace([string]$pattern, [int]$timeoutMs = 3000) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $timeoutMs) {
        $lines = ReadTrace
        foreach ($line in $lines) {
            if ($line -match $pattern) { return $line }
        }
        Start-Sleep -Milliseconds 40
    }
    return $null
}
function LatestLine([string]$pattern) {
    $lines = ReadTrace
    for ($i = $lines.Count - 1; $i -ge 0; $i--) {
        if ($lines[$i] -match $pattern) { return $lines[$i] }
    }
    return $null
}
function GetRect([string]$name) {
    $line = LatestLine ("layout: rect {0}=" -f [regex]::Escape($name))
    if ($null -eq $line) { return $null }
    $m = [regex]::Match($line, '=(-?[0-9.]+),(-?[0-9.]+),(-?[0-9.]+),(-?[0-9.]+)')
    if (-not $m.Success) { return $null }
    return @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value, [double]$m.Groups[3].Value, [double]$m.Groups[4].Value)
}
function GetPoint([string]$name) {
    $line = LatestLine ("layout: point {0}=" -f [regex]::Escape($name))
    if ($null -eq $line) { return $null }
    $m = [regex]::Match($line, '=(-?[0-9.]+),(-?[0-9.]+)')
    if (-not $m.Success) { return $null }
    return @([double]$m.Groups[1].Value, [double]$m.Groups[2].Value)
}
function RectCenter($r) { return @((($r[0] + $r[2]) / 2.0), (($r[1] + $r[3]) / 2.0)) }
function Inside([double]$x, [double]$y, $r) { return ($x -ge $r[0] -and $x -le $r[2] -and $y -ge $r[1] -and $y -le $r[3]) }

function Shot([string]$name) {
    $bmp = New-Object System.Drawing.Bitmap ($wr.Right - $wr.Left), ($wr.Bottom - $wr.Top)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    $ok = [S8]::PrintWindow($hwnd, $hdc, 2)
    $g.ReleaseHdc($hdc); $g.Dispose()
    if (-not $ok) { $bmp.Dispose(); throw "PrintWindow failed: $name" }
    $crop = New-Object System.Drawing.Bitmap $cw, $ch
    $gc = [System.Drawing.Graphics]::FromImage($crop)
    $gc.DrawImage($bmp, (New-Object System.Drawing.Rectangle 0, 0, $cw, $ch), (New-Object System.Drawing.Rectangle $offX, $offY, $cw, $ch), [System.Drawing.GraphicsUnit]::Pixel)
    $gc.Dispose(); $bmp.Dispose()
    $file = Join-Path $OutDir "$name.png"
    $crop.Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
    $crop.Dispose()
    Write-Host "shot=$file"
}

# Quantify "RunRect matches the screenshot": count blue pixels (link colour rgba 25,107,230).
function BluePixels([string]$name, $rect, [double]$dpiScale) {
    $file = Join-Path $OutDir "$name.png"
    if (-not (Test-Path -LiteralPath $file)) { return 0 }
    $bmp = [System.Drawing.Bitmap]::FromFile($file)
    $x0 = [int][math]::Floor($rect[0] * $dpiScale); $x1 = [int][math]::Ceiling($rect[2] * $dpiScale)
    $y0 = [int][math]::Floor($rect[1] * $dpiScale); $y1 = [int][math]::Ceiling($rect[3] * $dpiScale)
    $x0 = [math]::Max(0, $x0); $y0 = [math]::Max(0, $y0)
    $x1 = [math]::Min($bmp.Width - 1, $x1); $y1 = [math]::Min($bmp.Height - 1, $y1)
    $count = 0
    for ($y = $y0; $y -le $y1; $y++) {
        for ($x = $x0; $x -le $x1; $x++) {
            $c = $bmp.GetPixel($x, $y)
            if ($c.B -gt ($c.R + 50) -and $c.B -gt 120) { $count++ }
        }
    }
    $bmp.Dispose()
    return $count
}

$init = WaitTrace 'layout: tag=initial:end' 5000
Check ($null -ne $init) 'layout.initial'
if ($null -eq $init) { $p.Kill(); throw 'no initial layout trace' }

$rectTap = GetRect 'tap'; $rectDrag = GetRect 'drag'; $rectAnim = GetRect 'anim'
$rectDestroy = GetRect 'destroy'; $rectL = GetRect 'cardL'; $rectR = GetRect 'cardR'
$rectUnder = GetRect 'under'; $rectAbove = GetRect 'above'; $rectBring = GetRect 'bring'
$rectSend = GetRect 'sendback'; $rectToggle = GetRect 'toggle'; $rectScrollDown = GetRect 'scrolldown'
$rectPopup = GetRect 'popup'; $rectScroll = GetRect 'scroll'; $rectRun1 = GetRect 'linkRun1'
$ptZ = GetPoint 'zPoint'; $ptPopup = GetPoint 'popupPoint'; $ptLink2 = GetPoint 'link2'; $ptBlank = GetPoint 'blank'
foreach ($pair in @(@($rectTap,'tap'),@($rectDrag,'drag'),@($rectAnim,'anim'),@($rectDestroy,'destroy'),
    @($rectL,'cardL'),@($rectR,'cardR'),@($rectUnder,'under'),@($rectAbove,'above'),
    @($rectBring,'bring'),@($rectSend,'sendback'),@($rectToggle,'toggle'),
    @($rectScrollDown,'scrolldown'),@($rectPopup,'popup'),@($rectScroll,'scroll'),
    @($rectRun1,'linkRun1'),@($ptZ,'zPoint'),@($ptPopup,'popupPoint'),@($ptLink2,'link2'),@($ptBlank,'blank'))) {
    Check ($null -ne $pair[0]) ("layout.has_" + $pair[1])
}
if ($script:failures.Count -gt 0) { $p.Kill(); throw 'initial layout incomplete' }
Check (($rectScroll[2] - $rectScroll[0]) -gt 500) "layout.scroll_width ($([math]::Round($rectScroll[2]-$rectScroll[0],1)))"

# ---------------- 8b: 1 line -> 10 lines (capture 1-line state first, then rich-text hit) ----
Shot '8b_1line'

# ---------------- 8c: click the 2nd link + blank area triggers nothing ----------------
$linkHitsBefore = @((ReadTrace) | Where-Object { $_ -match '^hit: link=' }).Count
ClickAt $ptLink2[0] $ptLink2[1]
Start-Sleep -Milliseconds 500
$hit2 = LatestLine 'hit: link=doc://open'
Check ($null -ne $hit2) 'richtext.link2_clicked'
$hitRun = 0
if ($null -ne $hit2) {
    $mr = [regex]::Match($hit2, 'charOffset=(\d+) run=(-?\d+)')
    if ($mr.Success) { $hitRun = [int]$mr.Groups[2].Value }
}
Check ($hitRun -eq 1) "richtext.link2_run ($hitRun)"
Check (Inside $ptLink2[0] $ptLink2[1] $rectRun1) 'richtext.link2_point_inside_runrect'
Shot '8c_link_click'
$blue1 = BluePixels '8c_link_click' $rectRun1 $scale
Check ($blue1 -ge 5) "richtext.runrect_blue_pixels ($blue1)"

ClickAt $ptBlank[0] $ptBlank[1]
Start-Sleep -Milliseconds 450
$linkHitsAfterBlank = @((ReadTrace) | Where-Object { $_ -match '^hit: link=' }).Count
Check ($linkHitsAfterBlank -eq $linkHitsBefore + 1) "richtext.blank_click_no_link ($linkHitsBefore->$linkHitsAfterBlank)"

# ---------------- 8b: toggle -> 10 lines + maxScrollY follows ----------------
Park
$tc = RectCenter $rectToggle
ClickAt $tc[0] $tc[1]
$sh1line = LatestLine 'sizehint: mode=1line'
$sh10 = WaitTrace 'sizehint: mode=10line' 3500
Check ($null -ne $sh1line) 'sizehint.initial_record'
Check ($null -ne $sh10) 'sizehint.10line_record'
Start-Sleep -Milliseconds 300
Shot '8b_10line'
$h1 = 0.0; $h2 = 0.0; $m1 = 0.0; $m2 = 0.0; $b1 = 0.0; $b2 = 0.0
if ($null -ne $sh1line) {
    $m = [regex]::Match($sh1line, 'h=([0-9.]+) preferred=([0-9.]+) boundsH=([0-9.]+) maxScrollY=([0-9.]+)')
    if ($m.Success) { $h1=[double]$m.Groups[1].Value; $b1=[double]$m.Groups[3].Value; $m1=[double]$m.Groups[4].Value }
}
if ($null -ne $sh10) {
    $m = [regex]::Match($sh10, 'lines=(\d+) h=([0-9.]+) preferred=([0-9.]+) boundsH=([0-9.]+) maxScrollY=([0-9.]+)')
    if ($m.Success) { $h2=[double]$m.Groups[2].Value; $b2=[double]$m.Groups[4].Value; $m2=[double]$m.Groups[5].Value }
}
Check (($h2 - $h1) -ge 120.0) "sizehint.h2-h1 ($([math]::Round($h1,2))->$([math]::Round($h2,2)) delta=$([math]::Round($h2-$h1,2)))"
Check ([math]::Abs(($b2 - $b1) - ($h2 - $h1)) -le 3.0) "sizehint.bounds_follow_layout ($([math]::Round($b1,2))->$([math]::Round($b2,2)))"
Check (($m2 - $m1) -ge 100.0) "sizehint.maxScrollY_follows ($([math]::Round($m1,2))->$([math]::Round($m2,2)))"

# ---------------- 8c: the same link still hits after scrolling ----------------
Park
$sc = RectCenter $rectScrollDown
ClickAt $sc[0] $sc[1]
$scrolled = WaitTrace 'layout: tag=scrolled:end' 3500
Check ($null -ne $scrolled) 'richtext.scrolled_layout'
Start-Sleep -Milliseconds 400
$rectRun1s = GetRect 'linkRun1'
$ptLink2s = GetPoint 'link2'
$scrollLine = LatestLine 'layout: scroll offset='
$offset = 0.0
if ($null -ne $scrollLine) {
    $mo = [regex]::Match($scrollLine, 'offset=([0-9.]+)')
    if ($mo.Success) { $offset = [double]$mo.Groups[1].Value }
}
Check ($offset -ge 19.0) "richtext.scroll_offset ($offset)"
Check (([math]::Abs($ptLink2s[1] - $ptLink2[1]) -ge 15.0)) "richtext.link_moved_by_scroll (y $($ptLink2[1])->$($ptLink2s[1]))"
ClickAt $ptLink2s[0] $ptLink2s[1]
Start-Sleep -Milliseconds 500
$hitScroll = LatestLine 'hit: link=doc://open'
$hits = @((ReadTrace) | Where-Object { $_ -match '^hit: link=doc://open' }).Count
Check ($hits -ge 2) "richtext.scrolled_link_clicked ($hits)"
Check (Inside $ptLink2s[0] $ptLink2s[1] $rectRun1s) 'richtext.scrolled_point_inside_runrect'
Shot '8c_link_scrolled'
$blue2 = BluePixels '8c_link_scrolled' $rectRun1s $scale
Check ($blue2 -ge 5) "richtext.scrolled_runrect_blue_pixels ($blue2)"

# ---------------- 8a: tap (release within <4 DIP = click, not drag) ----------------
$tapC = RectCenter $rectTap
Park
DownLeft $tapC[0] $tapC[1]
Start-Sleep -Milliseconds 40
MoveP ($tapC[0] + 2.0) ($tapC[1] + 1.5) 1
Start-Sleep -Milliseconds 40
UpLeft ($tapC[0] + 2.0) ($tapC[1] + 1.5)
Start-Sleep -Milliseconds 450
Check ($null -ne (LatestLine '^click: id=tap')) 'drag.tap_click_fired'
Check ($null -eq (LatestLine '^drag: id=tap phase=start')) 'drag.tap_no_dragstart'

# ---------------- 8a: drag (>4 DIP = drag, no click) ----------------
$dragC = RectCenter $rectDrag
Park
DownLeft $dragC[0] $dragC[1]
Start-Sleep -Milliseconds 40
MoveP ($dragC[0] + 12.0) ($dragC[1] + 8.0) 1
Start-Sleep -Milliseconds 70
MoveP ($dragC[0] + 30.0) ($dragC[1] + 18.0) 1
Start-Sleep -Milliseconds 70
UpLeft ($dragC[0] + 30.0) ($dragC[1] + 18.0)
Start-Sleep -Milliseconds 450
$dragMoves = @((ReadTrace) | Where-Object { $_ -match '^drag: id=drag phase=move' }).Count
Check ($null -ne (LatestLine '^drag: id=drag phase=start')) 'drag.start'
Check ($dragMoves -ge 1) "drag.moves ($dragMoves)"
Check ($null -ne (LatestLine '^drag: id=drag phase=end .*cancelled=0')) 'drag.end'
Check ($null -eq (LatestLine '^click: id=drag_unexpected')) 'drag.no_click_after_threshold'

# ---------------- 8a: two independent pointers (left L + right R) ----------------
$Lc = RectCenter $rectL; $Rc = RectCenter $rectR
Park
DownLeft $Lc[0] $Lc[1]
Start-Sleep -Milliseconds 40
MoveP ($Lc[0] + 12.0) ($Lc[1] + 8.0) 1
Start-Sleep -Milliseconds 70
DownRight $Rc[0] $Rc[1]
Start-Sleep -Milliseconds 40
MoveP ($Lc[0] + 24.0) ($Rc[1] + 10.0) 3
Start-Sleep -Milliseconds 70
UpLeft ($Lc[0] + 24.0) ($Rc[1] + 10.0)
Start-Sleep -Milliseconds 90
MoveP ($Lc[0] + 30.0) ($Rc[1] + 18.0) 2
Start-Sleep -Milliseconds 70
UpRight ($Lc[0] + 30.0) ($Rc[1] + 18.0)
Start-Sleep -Milliseconds 500
$lines = ReadTrace
$iLstart = -1; $iRstart = -1; $iLend = -1; $iRend = -1; $iRmoveAfterL = -1
for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($iLstart -lt 0 -and $lines[$i] -match '^drag: id=L phase=start pointer=1') { $iLstart = $i }
    if ($iRstart -lt 0 -and $lines[$i] -match '^drag: id=R phase=start pointer=2') { $iRstart = $i }
    if ($iLend -lt 0 -and $lines[$i] -match '^drag: id=L phase=end pointer=1') { $iLend = $i }
    if ($iLend -ge 0 -and $iRmoveAfterL -lt 0 -and $i -gt $iLend -and $lines[$i] -match '^drag: id=R phase=move pointer=2') { $iRmoveAfterL = $i }
    if ($iRend -lt 0 -and $lines[$i] -match '^drag: id=R phase=end pointer=2') { $iRend = $i }
}
Check ($iLstart -ge 0 -and $iRstart -gt $iLstart) 'drag.two_pointers_started_independently'
Check ($iLend -gt $iRstart) 'drag.left_ended_after_right_start'
Check ($iRmoveAfterL -gt $iLend) 'drag.right_continues_after_left_end'
Check ($iRend -gt $iRmoveAfterL) 'drag.right_ended_last'
Shot '8a_two_pointers'

# ---------------- 8a: animation during drag (infinite translate) keeps tracking, capture kept ----
$animC = RectCenter $rectAnim
Park
DownLeft $animC[0] $animC[1]
Start-Sleep -Milliseconds 40
MoveP ($animC[0] + 10.0) ($animC[1] + 6.0) 1
Start-Sleep -Milliseconds 90
for ($k = 1; $k -le 6; $k++) {
    MoveP ($animC[0] + 10.0 + $k * 8.0) ($animC[1] + 6.0 + $k * 4.0) 1
    Start-Sleep -Milliseconds 70
}
Shot '8a_drag_mid'
UpLeft ($animC[0] + 58.0) ($animC[1] + 30.0)
Start-Sleep -Milliseconds 600
$animLines = @((ReadTrace) | Where-Object { $_ -match '^drag: id=anim phase=move' })
Check ($animLines.Count -ge 3) "drag.anim_moves ($($animLines.Count))"
Check ($null -ne (LatestLine '^drag: id=anim phase=end .*cancelled=0')) 'drag.anim_end'
$animTrace = @((ReadTrace) | Where-Object { $_ -match '^anim: id=anim' })
Check ($animTrace.Count -ge 3) "drag.anim_frames ($($animTrace.Count))"
$txs = @()
foreach ($line in $animTrace) { $m = [regex]::Match($line, 'tx=(-?[0-9.]+)'); if ($m.Success) { $txs += [double]$m.Groups[1].Value } }
$txSpread = if ($txs.Count -gt 1) { ($txs | Measure-Object -Maximum).Maximum - ($txs | Measure-Object -Minimum).Minimum } else { 0.0 }
Check ($txSpread -ge 2.0) "drag.anim_geometry_moving (txSpread=$([math]::Round($txSpread,2)))"
$offs = @()
foreach ($line in $animLines) { $m = [regex]::Match($line, 'delta=\((-?[0-9.]+),(-?[0-9.]+)\)'); if ($m.Success) { $offs += [double]$m.Groups[1].Value } }
# 8a/R15: animation changes translate/geometry, but delta is still the per-event pointer delta; sum must equal total.
$animStartLine = LatestLine '^drag: id=anim phase=start'
$animEndLine = LatestLine '^drag: id=anim phase=end'
$animTotalX = 0.0; $animTotalY = 0.0; $animStartDX = 0.0; $animStartDY = 0.0
$animMoveSumX = 0.0; $animMoveSumY = 0.0
if ($null -ne $animStartLine) {
    $m = [regex]::Match($animStartLine, 'delta=\((-?[0-9.]+),(-?[0-9.]+)\).*total=\((-?[0-9.]+),(-?[0-9.]+)\)')
    if ($m.Success) { $animStartDX=[double]$m.Groups[1].Value; $animStartDY=[double]$m.Groups[2].Value }
}
foreach ($line in $animLines) {
    $m = [regex]::Match($line, 'delta=\((-?[0-9.]+),(-?[0-9.]+)\).*total=\((-?[0-9.]+),(-?[0-9.]+)\)')
    if ($m.Success) {
        $animMoveSumX += [double]$m.Groups[1].Value; $animMoveSumY += [double]$m.Groups[2].Value
        $animTotalX = [double]$m.Groups[3].Value; $animTotalY = [double]$m.Groups[4].Value
    }
}
Check ([math]::Abs(($animStartDX + $animMoveSumX) - $animTotalX) -le 1.0 -and
       [math]::Abs(($animStartDY + $animMoveSumY) - $animTotalY) -le 1.0) `
    "drag.anim_delta_sums_to_total (sum=$([math]::Round($animStartDX+$animMoveSumX,1)),$([math]::Round($animStartDY+$animMoveSumY,1)) total=$animTotalX,$animTotalY)"
$animFollowOk = $false
if ($null -ne $animEndLine) {
    $m = [regex]::Match($animEndLine, 'total=\((-?[0-9.]+),(-?[0-9.]+)\).*bounds=\((-?[0-9.]+),(-?[0-9.]+)')
    if ($m.Success) {
        $dx = [double]$m.Groups[3].Value - $rectAnim[0]
        $dy = [double]$m.Groups[4].Value - $rectAnim[1]
        $animFollowOk = ([math]::Abs($dx - [double]$m.Groups[1].Value) -le 10.0 -and
                         [math]::Abs($dy - [double]$m.Groups[2].Value) -le 10.0)
    }
}
Check $animFollowOk 'drag.anim_geometry_follows_pointer'
Check ((@($animLines) | Where-Object { $_ -match 'captured=1' }).Count -ge 1) 'drag.anim_pointer_captured'

# ---------------- 8a: capture owner destroyed -> OnDragEnd cancelled=1 ----------------
$dc = RectCenter $rectDestroy
Park
DownLeft $dc[0] $dc[1]
Start-Sleep -Milliseconds 40
MoveP ($dc[0] + 20.0) ($dc[1] + 8.0) 1
Start-Sleep -Milliseconds 80
MoveP ($dc[0] + 32.0) ($dc[1] + 12.0) 1
Start-Sleep -Milliseconds 300
UpLeft ($dc[0] + 40.0) ($dc[1] + 16.0)
Start-Sleep -Milliseconds 400
Check ($null -ne (LatestLine '^destroy: removed')) 'drag.destroy_removed'
$destroyEnd = LatestLine '^drag: id=destroy phase=end'
Check ($null -ne $destroyEnd -and $destroyEnd -match 'cancelled=1') 'drag.destroy_end_cancelled'
$p.Refresh(); Check (-not $p.HasExited) 'drag.destroy_no_crash'

# ---------------- 8d: Overlay z-order ----------------
Park
ClickAt $ptZ[0] $ptZ[1]
Start-Sleep -Milliseconds 450
$aboveCount1 = @((ReadTrace) | Where-Object { $_ -match '^click: id=above' }).Count
Check ($aboveCount1 -eq 1) "overlay.first_click_above ($aboveCount1)"
Shot '8d_zorder'

$bc = RectCenter $rectBring
ClickAt $bc[0] $bc[1]
$hiBring = WaitTrace 'hitindex: phase=bring' 3500
Check ($null -ne $hiBring) 'overlay.bring_index_logged'
$bringDelta = -1; $zUnder=0; $zAbove=0
if ($null -ne $hiBring) {
    $m = [regex]::Match($hiBring, 'delta=(\d+).*zUnder=(-?\d+) zAbove=(-?\d+)')
    if ($m.Success) { $bringDelta=[int]$m.Groups[1].Value; $zUnder=[int]$m.Groups[2].Value; $zAbove=[int]$m.Groups[3].Value }
}
Check ($bringDelta -eq 1) "overlay.bring_one_index_rebuild ($bringDelta)"
Check ($zUnder -gt $zAbove) "overlay.bring_z_order ($zUnder>$zAbove)"
Start-Sleep -Milliseconds 350
ClickAt $ptZ[0] $ptZ[1]
Start-Sleep -Milliseconds 450
$underCount = @((ReadTrace) | Where-Object { $_ -match '^click: id=under' }).Count
Check ($underCount -eq 1) "overlay.after_bring_hit_under ($underCount)"
Shot '8d_after_bring'

$sbc = RectCenter $rectSend
ClickAt $sbc[0] $sbc[1]
$hiSend = WaitTrace 'hitindex: phase=sendback' 3500
Check ($null -ne $hiSend) 'overlay.sendback_index_logged'
$sendDelta = -1; $zUnder2=0; $zAbove2=0
if ($null -ne $hiSend) {
    $m = [regex]::Match($hiSend, 'delta=(\d+).*zUnder=(-?\d+) zAbove=(-?\d+)')
    if ($m.Success) { $sendDelta=[int]$m.Groups[1].Value; $zUnder2=[int]$m.Groups[2].Value; $zAbove2=[int]$m.Groups[3].Value }
}
Check ($sendDelta -eq 1) "overlay.sendback_one_index_rebuild ($sendDelta)"
Check ($zAbove2 -gt $zUnder2) "overlay.sendback_z_order ($zAbove2>$zUnder2)"
Start-Sleep -Milliseconds 350
ClickAt $ptZ[0] $ptZ[1]
Start-Sleep -Milliseconds 450
$aboveCount2 = @((ReadTrace) | Where-Object { $_ -match '^click: id=above' }).Count
Check ($aboveCount2 -eq 2) "overlay.sendback_hit_above_again ($aboveCount2)"

$zLine = LatestLine 'layout: z under='
$zPopup = -1
if ($null -ne $zLine) { $m = [regex]::Match($zLine, 'popup=(-?\d+)'); if ($m.Success) { $zPopup = [int]$m.Groups[1].Value } }
Check ($zPopup -ge 2000) "overlay.popup_z_top ($zPopup)"
ClickAt $ptPopup[0] $ptPopup[1]
Start-Sleep -Milliseconds 450
$popupCount = @((ReadTrace) | Where-Object { $_ -match '^click: id=popup' }).Count
Check ($popupCount -ge 1) "overlay.popup_hit_while_overlay_changed ($popupCount)"
Shot '8d_popup'

# ---------------- close < 2s ----------------
Park
$sw = [System.Diagnostics.Stopwatch]::StartNew()
[S8]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$closed = $false
for ($i = 0; $i -lt 40; $i++) {
    Start-Sleep -Milliseconds 50
    $p.Refresh()
    if ($p.HasExited) { $closed = $true; break }
}
$sw.Stop()
$closeMs = $sw.ElapsedMilliseconds
$exitCode = -999
if ($closed) { $exitCode = $p.ExitCode } else { $p.Kill() }
Check $closed 'close.exited'
Check ($closeMs -lt 2000) "close.under2s ($closeMs ms)"
Check ($exitCode -eq 0) "exit.code ($exitCode)"
Start-Sleep -Milliseconds 300
if (Test-Path -LiteralPath $traceRaw) { Copy-Item -LiteralPath $traceRaw -Destination $trace -Force }
$lines = ReadTrace
$all = $lines -join "`n"
Check ($lines.Count -gt 0) 'trace.exists'

# ---------------- perf / leak ----------------
$perf = [regex]::Match($all, 'perf: frames=(\d+) firstMs=([0-9.]+) peakCpuMs=([0-9.]+) wallPeakMs=([0-9.]+) over=(\d+)')
$frames=0; $firstMs=0.0; $peakCpu=0.0; $peakWall=0.0; $over=0
if ($perf.Success) {
    $frames=[int]$perf.Groups[1].Value; $firstMs=[double]$perf.Groups[2].Value
    $peakCpu=[double]$perf.Groups[3].Value; $peakWall=[double]$perf.Groups[4].Value; $over=[int]$perf.Groups[5].Value
}
Check $perf.Success 'perf.record'
Check ($over -eq 0) "perf.over_zero (over=$over)"
Check ($peakCpu -lt 3.0 -and $peakCpu -gt 0.0) "perf.peak_under_3ms ($([math]::Round($peakCpu,3)) ms)"
$leakBlocks = 0
$leakBytes = 0
$sceneLeak = $false
if ($Config -eq 'debug') {
    $leakMark = LatestLine 'leak: config=debug'
    Check ($null -ne $leakMark) 'leak.trace_marker'
    $leakExit = Join-Path (Split-Path -Parent $Exe) 'leak_exit.txt'
    $leakText = ''
    if (Test-Path -LiteralPath $leakExit) { $leakText = Get-Content -LiteralPath $leakExit -Raw }
    Copy-Item -LiteralPath $leakExit -Destination (Join-Path $OutDir 'leak_exit.txt') -Force -ErrorAction SilentlyContinue
    foreach ($m in [regex]::Matches($leakText, 'normal block at 0x[0-9A-Fa-f]+, (\d+) bytes')) {
        $leakBlocks++
        $leakBytes += [int]$m.Groups[1].Value
    }
    # Scene/widget leaks carry text (button labels, font names); CRT/D2D static blocks do not.
    $sceneLeak = ($leakText -match 'Segoe UI|BringToF|SendToBack|ScrollView|SizeHint|popup lane')
    Check (($leakBlocks -le 8) -and ($leakBytes -le 1024) -and (-not $sceneLeak)) `
        "leak.crt_exit_clean (blocks=$leakBlocks bytes=$leakBytes sceneObjects=$sceneLeak)"
}

# ---------------- summary ----------------
$summary = @()
$summary += "PASS=$($script:failures.Count -eq 0) FAILURES=$($script:failures.Count)"
$summary += "config=$Config exit=$exitCode closeMs=$closeMs"
$summary += "perf frames=$frames firstMs=$([math]::Round($firstMs,3)) peakCpuMs=$([math]::Round($peakCpu,3)) wallPeakMs=$([math]::Round($peakWall,3)) over=$over"
$summary += "sizehint h1=$([math]::Round($h1,2)) h2=$([math]::Round($h2,2)) delta=$([math]::Round($h2-$h1,2)) maxScrollY1=$([math]::Round($m1,2)) maxScrollY2=$([math]::Round($m2,2))"
$summary += "drag moves=$dragMoves animMoves=$($animLines.Count) animTxSpread=$([math]::Round($txSpread,2)) animDeltaSum=$([math]::Round($animStartDX+$animMoveSumX,1)),$([math]::Round($animStartDY+$animMoveSumY,1))"
$summary += "richtext link2Run=$($rectRun1 -join ',') clickPoint=$($ptLink2 -join ',') scrolledY=$($ptLink2s -join ',') bluePixels=$blue1/$blue2"
$summary += "overlay above1=$aboveCount1 under=$underCount above2=$aboveCount2 bringDelta=$bringDelta sendDelta=$sendDelta zPopup=$zPopup popupHits=$popupCount"
$summary += "leak blocks=$leakBlocks bytes=$leakBytes sceneObjects=$sceneLeak"
if ($script:failures.Count -gt 0) { $summary += "FAILED: " + ($script:failures -join '; ') }
$summary | Set-Content -LiteralPath $summaryPath -Encoding UTF8
Write-Host ($summary -join "`n")

if ($script:failures.Count -gt 0) { exit 1 }
exit 0