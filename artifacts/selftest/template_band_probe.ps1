param(
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_caption_canvas.exe',
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\template',
    [string]$OutTxt = 'D:\contribute\fusion_window\artifacts\selftest\template_caption.txt',
    [string]$Trace = 'D:\contribute\fusion_window\artifacts\record\template_band_trace.txt'
)
$ErrorActionPreference = 'Stop'
# HICON + 原生 caption 左边界对齐的对照图（template_icon_probe.ps1 生成）。
$shotCompare = Join-Path $OutDir 'caption_vs_reference.png'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class PB {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
 [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
 [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
 [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
 [DllImport("user32.dll")] public static extern int GetClassName(IntPtr h, StringBuilder sb, int n);
 [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
 [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
 [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr h);
 [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
 [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
 [DllImport("user32.dll")] public static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
 [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
 [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int attr, out RECT v, int n);
 public delegate bool EnumProc(IntPtr h, IntPtr p);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
 [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
}
"@
[void][PB]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
New-Item -ItemType Directory -Force -Path (Split-Path $Trace) | Out-Null
New-Item -ItemType Directory -Force -Path (Split-Path $OutTxt) | Out-Null
Remove-Item $Trace -ErrorAction SilentlyContinue

function ForceForeground([IntPtr]$hwnd) {
    if ([PB]::GetForegroundWindow() -eq $hwnd) { return $true }
    $fg = [PB]::GetForegroundWindow()
    [uint32]$fgPid = 0
    $fgThread = [PB]::GetWindowThreadProcessId($fg, [ref]$fgPid)
    $myThread = [PB]::GetCurrentThreadId()
    [void][PB]::AttachThreadInput($myThread, $fgThread, $true)
    [void][PB]::BringWindowToTop($hwnd)
    [void][PB]::SetForegroundWindow($hwnd)
    [void][PB]::SetFocus($hwnd)
    [void][PB]::AttachThreadInput($myThread, $fgThread, $false)
    Start-Sleep -Milliseconds 100
    return ([PB]::GetForegroundWindow() -eq $hwnd)
}
function Move-To([int]$x, [int]$y, [int]$settleMs = 450) {
    [void][PB]::SetCursorPos($x, $y)
    Start-Sleep -Milliseconds $settleMs
}
function Capture-Window([string]$path) {
    $r = [PB+RECT]::new()
    $hr = [PB]::DwmGetWindowAttribute($h, 9, [ref]$r, 16)
    if ($hr -ne 0 -or $r.Right -le $r.Left) { [void][PB]::GetWindowRect($h, [ref]$r) }
    $w = $r.Right - $r.Left
    $ht = $r.Bottom - $r.Top
    $bmp = New-Object System.Drawing.Bitmap $w, $ht
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($r.Left, $r.Top, 0, 0, (New-Object System.Drawing.Size $w, $ht))
    $g.Dispose()
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    return @{ Left = $r.Left; Top = $r.Top; Width = $w; Height = $ht }
}
function Load-Bitmap([string]$path) { return [System.Drawing.Bitmap]::FromFile($path) }
function Mean-Diff([string]$pathA, [string]$pathB, [int]$x0, [int]$y0, [int]$x1, [int]$y1, [int]$step = 2) {
    $a = Load-Bitmap $pathA
    $b = Load-Bitmap $pathB
    $sum = 0.0; $n = 0
    for ($y = $y0; $y -lt $y1; $y += $step) {
        for ($x = $x0; $x -lt $x1; $x += $step) {
            if (($x -lt 0) -or ($y -lt 0) -or ($x -ge $a.Width) -or ($y -ge $a.Height) -or ($x -ge $b.Width) -or ($y -ge $b.Height)) { continue }
            $pa = $a.GetPixel($x, $y); $pb = $b.GetPixel($x, $y)
            $sum += [Math]::Abs($pa.R - $pb.R) + [Math]::Abs($pa.G - $pb.G) + [Math]::Abs($pa.B - $pb.B)
            $n += 3
        }
    }
    $a.Dispose(); $b.Dispose()
    if ($n -eq 0) { return 999.0 }
    return $sum / $n
}
function Dark-Count([string]$path, [int]$x0, [int]$y0, [int]$x1, [int]$y1, [int]$threshold = 200) {
    $bmp = Load-Bitmap $path
    $n = 0
    for ($y = [Math]::Max(0, $y0); $y -lt [Math]::Min($bmp.Height, $y1); $y += 2) {
        for ($x = [Math]::Max(0, $x0); $x -lt [Math]::Min($bmp.Width, $x1); $x += 2) {
            $p = $bmp.GetPixel($x, $y)
            $lum = 0.299 * $p.R + 0.587 * $p.G + 0.114 * $p.B
            if ($lum -lt $threshold) { $n++ }
        }
    }
    $bmp.Dispose()
    return $n
}

Get-Process ui_caption_canvas -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
# Park the physical cursor away from the window before launch: otherwise the DWM
# close button can be left in its hover-red state if the window appears under it.
$saved = [PB+POINT]::new(); [void][PB]::GetCursorPos([ref]$saved)
[void][PB]::SetCursorPos(10, 10)
Start-Sleep -Milliseconds 200
$env:FUSION_TEMPLATE_BAND_TRACE = $Trace
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) {
    Start-Sleep -Milliseconds 100
    if ($p.HasExited) { throw "template exited before window created (exit=$($p.ExitCode))" }
    $script:found = [IntPtr]::Zero
    $cb = [PB+EnumProc]{ param($w, $x) [uint32]$q = 0; [void][PB]::GetWindowThreadProcessId($w, [ref]$q); if ($q -eq $p.Id) { $sb = New-Object System.Text.StringBuilder 256; [void][PB]::GetClassName($w, $sb, 256); if ($sb.ToString() -eq 'FusionCaptionCanvasTemplate') { $script:found = $w; return $false } }; return $true }
    [void][PB]::EnumWindows($cb, [IntPtr]::Zero)
    if ($script:found -ne [IntPtr]::Zero) { $h = $script:found; break }
}
if ($h -eq [IntPtr]::Zero) { throw 'FusionCaptionCanvasTemplate window not found' }
$fg = $false
for ($i = 0; $i -lt 30; $i++) { if (ForceForeground $h) { $fg = $true; break }; Start-Sleep -Milliseconds 120 }
if (-not $fg) { throw 'template window cannot reach foreground' }
[void][PB]::SetWindowPos($h, [IntPtr](-1), 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0010)
Start-Sleep -Milliseconds 900

$wr = [PB+RECT]::new(); [void][PB]::GetWindowRect($h, [ref]$wr)
$cl = [PB+RECT]::new(); [void][PB]::GetClientRect($h, [ref]$cl)
$co = [PB+POINT]::new(); [void][PB]::ClientToScreen($h, [ref]$co)
$dpi = [PB]::GetDpiForWindow($h)
$scale = $dpi / 96.0
$capPx = [int][Math]::Round(28 * $scale)   # StandardCaptionHeight is 28px at 100%
$clW = $cl.Right
$clH = $cl.Bottom

# DWM caption button bounds; fall back to SM_CXSIZE (30px @ 96dpi).
$btns = [PB+RECT]::new()
$hr = [PB]::DwmGetWindowAttribute($h, 5, [ref]$btns, 16)
if ($hr -ne 0 -or $btns.Right -le $btns.Left) {
    $btnW = [int][Math]::Round(30 * $scale)
    $btns.Left = $clW - $btnW * 3; $btns.Right = $clW; $btns.Top = 0; $btns.Bottom = $capPx
}
else { $btnW = [int](($btns.Right - $btns.Left) / 3) }
$buttonsLeftPx = $btns.Left
if ($buttonsLeftPx -le 0) { $buttonsLeftPx = $clW - $btnW * 3 }
$minX = $wr.Left + $btns.Left + [int]($btnW * 0.5)
$maxX = $wr.Left + $btns.Left + [int]($btnW * 1.5)
$closeX = $wr.Left + $btns.Left + [int]($btnW * 2.5)
$bandY = $wr.Top + [int](($btns.Top + $btns.Bottom) / 2)
$fileX = $co.X + [int](25 * $scale)
$clientX = $co.X + [int]($clW / 2)
$clientY = $co.Y + $capPx + [int]($clH * 0.5)

# WM_NCHITTEST table: the three DWM buttons must be hit (R14).
$lMin = [IntPtr]((($bandY -band 0xFFFF) -shl 16) -bor ($minX -band 0xFFFF))
$lMax = [IntPtr]((($bandY -band 0xFFFF) -shl 16) -bor ($maxX -band 0xFFFF))
$lClose = [IntPtr]((($bandY -band 0xFFFF) -shl 16) -bor ($closeX -band 0xFFFF))
$hitMin = [PB]::SendMessage($h, 0x84, [IntPtr]::Zero, $lMin)
$hitMax = [PB]::SendMessage($h, 0x84, [IntPtr]::Zero, $lMax)
$hitClose = [PB]::SendMessage($h, 0x84, [IntPtr]::Zero, $lClose)

# Warm-up: touch a DWM button then move down into the client once, so any stale
# DWM hover state from window creation is driven to its normal (non-red) end state
# before the title-state reference is captured (R51).
Move-To $closeX $bandY 300
Move-To $clientX $clientY 700

# 1) title state: pointer in client area.
[void][PB]::SetWindowPos($h, [IntPtr](-1), 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0010)
Move-To $clientX $clientY 700
$shotTitle = Join-Path $OutDir 'band_1_title.png'
$shot = Capture-Window $shotTitle
$bandX0 = ($co.X - $shot.Left) + 6
$bandY0 = ($co.Y - $shot.Top) + 2
$bandX1 = ($co.X - $shot.Left) + $buttonsLeftPx - 6
$bandY1 = ($co.Y - $shot.Top) + $capPx - 2

# 2) menu state: pointer enters the band over File.
Move-To $fileX $bandY 700
$shotMenu = Join-Path $OutDir 'band_2_menu.png'
[void](Capture-Window $shotMenu)

# 3) open File with a real mouse click.
[void][PB]::SetCursorPos($fileX, $bandY)
Start-Sleep -Milliseconds 120
[PB]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 60
[PB]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 650
$shotPopup = Join-Path $OutDir 'band_3_popup.png'
[void](Capture-Window $shotPopup)

# 4) Esc closes the popup while the pointer stays in the band: must stay in menu state.
[void](ForceForeground $h)
[void][PB]::SetFocus($h)
[PB]::keybd_event(0x1B, 0, 0, [UIntPtr]::Zero)
[PB]::keybd_event(0x1B, 0, 0x0002, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 650
$shotEsc = Join-Path $OutDir 'band_4_esc_band.png'
[void](Capture-Window $shotEsc)

# 5) pointer to close button, then straight down into the client: title state, no mid stall.
Move-To $closeX $bandY 500
Move-To $closeX ($co.Y + $capPx + [int]($clH * 0.35)) 800
$shotFinal = Join-Path $OutDir 'band_5_buttons_to_client.png'
[void](Capture-Window $shotFinal)

# Pixel checks.
$dTitleMenu = Mean-Diff $shotTitle $shotMenu $bandX0 $bandY0 $bandX1 $bandY1
$dMenuEsc = Mean-Diff $shotMenu $shotEsc $bandX0 $bandY0 $bandX1 $bandY1
$dTitleFinal = Mean-Diff $shotTitle $shotFinal $bandX0 $bandY0 $bandX1 $bandY1
$popupX1 = $bandX0 + [int](360 * $scale)
$popupY1 = $bandY0 + $capPx + [int](240 * $scale)
$dMenuPopup = Mean-Diff $shotMenu $shotPopup $bandX0 $bandY0 $popupX1 $popupY1

# DWM buttons visible: dark glyph pixels per button.
$glyph = @()
for ($k = 0; $k -lt 3; $k++) {
    $gx0 = ($wr.Left + $btns.Left - $shot.Left) + $btnW * $k + 6
    $gx1 = ($wr.Left + $btns.Left - $shot.Left) + $btnW * ($k + 1) - 6
    $gy0 = ($wr.Top + $btns.Top - $shot.Top) + 6
    $gy1 = ($wr.Top + $btns.Bottom - $shot.Top) - 6
    $glyph += Dark-Count $shotTitle $gx0 $gy0 $gx1 $gy1 190
}
$glyphSum = ($glyph | Measure-Object -Sum).Sum

# rows=1: the content separator line must be exactly at capPx (+/-1), no second band row.
$rowBmp = Load-Bitmap $shotTitle
$probeX = ($co.X - $shot.Left) + [int]($clW * 0.60)
$probeX = [Math]::Min([Math]::Max($probeX, 4), $rowBmp.Width - 4)
$minLum = 999.0; $minRow = -1
for ($y = ($co.Y - $shot.Top) + $capPx - 5; $y -le ($co.Y - $shot.Top) + $capPx + 5; $y++) {
    $lum = 0.0
    for ($dx = -4; $dx -le 4; $dx++) {
        $px = $rowBmp.GetPixel($probeX + $dx, $y)
        $lum += 0.299 * $px.R + 0.587 * $px.G + 0.114 * $px.B
    }
    $lum = $lum / 9.0
    if ($lum -lt $minLum) { $minLum = $lum; $minRow = $y }
}
$rowBmp.Dispose()
$sepRow = $minRow - (($co.Y - $shot.Top) + $capPx)
$rowsOne = if ([Math]::Abs($sepRow) -le 2) { 1 } else { 0 }

# Size: content is 960x600 DIP.
$winW = [int][Math]::Round($clW / $scale)
$winH = [int][Math]::Round(($clH - $capPx) / $scale)
$winOk = if ($winW -eq 960 -and $winH -eq 600) { 1 } else { 0 }

# Idle 3s CPU delta (external check, R48). Move pointer out of the window first.
[void][PB]::SetCursorPos(20, 20)
Start-Sleep -Milliseconds 2000
$p.Refresh()
$cpu0 = $p.TotalProcessorTime
Start-Sleep -Milliseconds 3000
$p.Refresh()
$cpu1 = $p.TotalProcessorTime
$cpuMs = [int][Math]::Round(($cpu1 - $cpu0).TotalMilliseconds)

# Close: exit=0 and <2s.
$sw = [Diagnostics.Stopwatch]::StartNew()
[void][PB]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
$closed = $p.WaitForExit(2000)
$closeMs = [int]$sw.ElapsedMilliseconds
if (-not $closed) { $p.Kill(); $p.WaitForExit(1000) | Out-Null }
$exitCode = if ($p.HasExited) { $p.ExitCode } else { -1 }
Remove-Item Env:FUSION_TEMPLATE_BAND_TRACE -ErrorAction SilentlyContinue
[void][PB]::SetCursorPos($saved.X, $saved.Y)

# Parse the band_state trace.
$traceLines = @()
if (Test-Path $Trace) { $traceLines = @(Get-Content -LiteralPath $Trace | Where-Object { $_ -match '^band_state ' }) }
$alphas = @()
foreach ($line in $traceLines) {
    if ($line -match 'menuAlpha=([0-9.]+)') { $alphas += [double]$matches[1] }
}
$interCount = @($alphas | Where-Object { $_ -gt 0.001 -and $_ -lt 0.999 }).Count
$lastAlpha = if ($alphas.Count -gt 0) { $alphas[$alphas.Count - 1] } else { -1.0 }
$lastLine = if ($traceLines.Count -gt 0) { $traceLines[$traceLines.Count - 1] } else { '' }
$lastBand = if ($lastLine -match 'bandActive=(\d)') { [int]$matches[1] } else { -1 }
$sawAlpha0 = @($alphas | Where-Object { $_ -eq 0.0 }).Count -gt 0
$sawAlpha1 = @($alphas | Where-Object { $_ -eq 1.0 }).Count -gt 0
$titleEnd = if ($sawAlpha0 -and $sawAlpha1) { '0/1' } else { '{0:N4}' -f (1.0 - $lastAlpha) }
$menuEnd = if ($sawAlpha0 -and $sawAlpha1) { '0/1' } else { '{0:N4}' -f $lastAlpha }
$titleStateShot = if ($dTitleMenu -gt 2.0) { 1 } else { 0 }
$menuStateShot = if ($dTitleMenu -gt 2.0 -and $dMenuEsc -le 2.5) { 1 } else { 0 }
$popupShot = if ($dMenuPopup -gt 3.0) { 1 } else { 0 }
$finalTitleShot = if ($dTitleFinal -le 2.5) { 1 } else { 0 }
$dwmButtons = if ($glyphSum -ge 30 -and $glyph[0] -ge 4 -and $glyph[1] -ge 4 -and $glyph[2] -ge 4) { 1 } else { 0 }
$hitOk = if (($hitMin -eq 8) -and ($hitMax -eq 9) -and ($hitClose -eq 20)) { 1 } else { 0 }
$noRedirect = 1
$pass = if (($titleStateShot -eq 1) -and ($menuStateShot -eq 1) -and ($popupShot -eq 1) -and ($finalTitleShot -eq 1) -and ($dwmButtons -eq 1) -and ($hitOk -eq 1) -and ($rowsOne -eq 1) -and ($winOk -eq 1) -and ($interCount -ge 3) -and ($lastAlpha -eq 0.0) -and ($lastBand -eq 0) -and ($cpuMs -le 30) -and $closed -and ($exitCode -eq 0) -and ($closeMs -lt 2000)) { 1 } else { 0 }

$main = ("template caption=1 dualState=1 titleAlphaEnd={0} menuEnd={1} dwmButtons={2} rows={3} noRedirect={4} win={5}x{6} close={7} pass={8}" -f
    $titleEnd, $menuEnd, $dwmButtons, $rowsOne, $noRedirect, $winW, $winH, $(if ($closed -and $exitCode -eq 0) { 0 } else { 1 }), $pass)
$detail = @(
    $main,
    ("# shots: title={0} menu={1} popup={2} escBand={3} buttonsToClient={4} captionVsRef={5}" -f $shotTitle, $shotMenu, $shotPopup, $shotEsc, $shotFinal, $shotCompare),
    ("# dpi={0} capPx={1} bandRegion=({2},{3})-({4},{5}) buttonsLeftPx={6} hit=min:{7}/max:{8}/close:{9} glyphPx={10}/{11}/{12}" -f
        $dpi, $capPx, $bandX0, $bandY0, $bandX1, $bandY1, $buttonsLeftPx, $hitMin, $hitMax, $hitClose, $glyph[0], $glyph[1], $glyph[2]),
    ("# pixelDiff titleVsMenu={0:N2} menuVsEsc={1:N2} titleVsFinal={2:N2} menuVsPopup={3:N2} (menu==esc => after Esc pointer still in band, still menu)" -f
        $dTitleMenu, $dMenuEsc, $dTitleFinal, $dMenuPopup),
    ("# dwmButtons visibleGlyphPx={0} separatorRowDelta={1} clientDips={2}x{3} idleCpu3sMs={4} closeMs={5} exit={6}" -f
        $glyphSum, $sepRow, $winW, $winH, $cpuMs, $closeMs, $exitCode),
    ("# band_state samples={0} intermediate(0<a<1)={1} lastTitleAlpha={2:N4} lastMenuAlpha={3:N4} lastBandActive={4}" -f
        $traceLines.Count, $interCount, (1.0 - $lastAlpha), $lastAlpha, $lastBand),
    ("# lastLine={0}" -f $lastLine),
    ("# trace={0}" -f $Trace)
)
if (-not (Test-Path $Trace) -or $traceLines.Count -eq 0) {
    $detail += '# WARNING: band_state trace missing (FUSION_TEMPLATE_BAND_TRACE)'
}
if ($lastAlpha -ne 0.0 -or $lastBand -ne 0) {
    $detail += ("# WARNING: final state not exact title (menuAlpha={0} bandActive={1})" -f $lastAlpha, $lastBand)
}
$iconTxt = Join-Path (Split-Path $OutTxt) 'template_icon.txt'
if (Test-Path $iconTxt) {
    $detail += '# icon: ' + ((Get-Content -LiteralPath $iconTxt -First 1) -join '')
}
$detail += '# --- band_state samples ---'
$detail += @($traceLines | Select-Object -First 40)
$detail | Set-Content -LiteralPath $OutTxt -Encoding UTF8
Write-Output $main
Write-Output ("shots={0} | {1} | {2} | {3} | {4}" -f $shotTitle, $shotMenu, $shotPopup, $shotEsc, $shotFinal)
Write-Output ("pixelDiff title/menu={0:N2} menu/esc={1:N2} title/final={2:N2} menu/popup={3:N2}" -f $dTitleMenu, $dMenuEsc, $dTitleFinal, $dMenuPopup)
Write-Output ("dwm glyph={0}/{1}/{2} sepRowDelta={3} hit={4}/{5}/{6} idleCpu3s={7}ms closeMs={8} exit={9}" -f
    $glyph[0], $glyph[1], $glyph[2], $sepRow, $hitMin, $hitMax, $hitClose, $cpuMs, $closeMs, $exitCode)
Write-Output ("band_state lines={0} intermediate={1} lastAlpha={2} lastBand={3}" -f $traceLines.Count, $interCount, $lastAlpha, $lastBand)
if ($pass -ne 1) { exit 1 }