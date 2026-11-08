# R13 probe: Win11-style frameless caption bar evidence.
# - capture uses DWMWA_EXTENDED_FRAME_BOUNDS + PrintWindow(hwnd, hdc, 2)
# - hover/press use the real cursor (SetCursorPos + mouse_event); the window is not
#   moved/resized/maximized by the script. The click target is found under the cursor.
# - the only synthetic message is WM_NCLBUTTONDBLCLK for the HTSYSMENU default-close
#   path (a real double click first opens the system menu, same as native).
# - outputs: screenshots + a text table in artifacts/r13/
param(
    [string]$Root = 'D:\contribute\fusion_window',
    [int]$SettleMs = 600
)

Add-Type -AssemblyName System.Drawing | Out-Null
Add-Type @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public class R13 {
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int attr, out RECT r, int size);
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint flags, uint dx, uint dy, uint data, IntPtr extra);
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, IntPtr extra);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr lp);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern IntPtr WindowFromPoint(POINT p);
    [DllImport("user32.dll")] public static extern bool AdjustWindowRectExForDpi(ref RECT r, uint style, bool menu, uint exstyle, uint dpi);
    public static int StandardCaptionHeight(IntPtr h, ref int rcTop) {
        RECT r = new RECT();
        AdjustWindowRectExForDpi(ref r, 0x00CF0000u, false, 0, GetDpiForWindow(h)); // WS_OVERLAPPEDWINDOW
        rcTop = r.Top;
        return -r.Top - 2;
    }
    public delegate bool EnumProc(IntPtr h, IntPtr lp);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }

    public static IntPtr FindMenuWindow(uint pid) {
        IntPtr result = IntPtr.Zero;
        EnumWindows(delegate(IntPtr h, IntPtr lp) {
            uint owner = 0;
            GetWindowThreadProcessId(h, out owner);
            if (owner == pid && IsWindowVisible(h)) {
                StringBuilder sb = new StringBuilder(64);
                GetClassName(h, sb, 64);
                if (sb.ToString() == "#32768") { result = h; return false; }
            }
            return true;
        }, IntPtr.Zero);
        return result;
    }
}
'@ | Out-Null

[void][R13]::SetProcessDpiAwarenessContext([IntPtr]-4)

$OutDir = Join-Path $Root 'artifacts\r13'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$Report = Join-Path $OutDir 'r13_evidence.txt'
$Exe = Join-Path $Root 'build\Release\ui_frameless.exe'
$script:Lines = New-Object System.Collections.Generic.List[string]
function Log([string]$text) {
    $script:Lines.Add($text)
    Write-Host $text
}

$WM_NCLBUTTONDOWN = 0x00A1
$WM_NCLBUTTONUP = 0x00A2
$WM_NCLBUTTONDBLCLK = 0x00A3
$WM_CLOSE = 0x0010
$WM_CANCELMODE = 0x001F
$WM_NCHITTEST = 0x0084
$HTCAPTION = 2
$HTSYSMENU = 3
$HTMINBUTTON = 8
$HTMAXBUTTON = 9
$HTLEFT = 10
$HTRIGHT = 11
$HTTOP = 12
$HTTOPLEFT = 13
$HTTOPRIGHT = 14
$HTBOTTOM = 15
$HTBOTTOMLEFT = 16
$HTBOTTOMRIGHT = 17
$HTCLOSE = 20

function HitName([int]$code) {
    switch ($code) {
        1 { 'HTCLIENT' } 2 { 'HTCAPTION' } 3 { 'HTSYSMENU' } 8 { 'HTMINBUTTON' }
        9 { 'HTMAXBUTTON' } 10 { 'HTLEFT' } 11 { 'HTRIGHT' } 12 { 'HTTOP' }
        13 { 'HTTOPLEFT' } 14 { 'HTTOPRIGHT' } 15 { 'HTBOTTOM' } 16 { 'HTBOTTOMLEFT' }
        17 { 'HTBOTTOMRIGHT' } 20 { 'HTCLOSE' } default { "UNKNOWN($code)" }
    }
}

function LParam([int]$x, [int]$y) {
    return [IntPtr](((($y -band 0xFFFF) -shl 16) -bor ($x -band 0xFFFF)))
}

function Start-App {
    Remove-Item (Join-Path $OutDir 'caption_trace.log') -ErrorAction SilentlyContinue
    Remove-Item (Join-Path $OutDir 'anim.log') -ErrorAction SilentlyContinue
    $env:FUSION_CAPTION_TRACE = Join-Path $OutDir 'caption_trace.log'
    $env:FUSION_CAPTION_ANIM_TRACE = Join-Path $OutDir 'anim.log'
    return Start-Process -FilePath $Exe -PassThru
}

function Wait-Window($proc, [int]$timeoutMs = 8000) {
    $watch = [System.Diagnostics.Stopwatch]::StartNew()
    while ($watch.ElapsedMilliseconds -lt $timeoutMs) {
        $proc.Refresh()
        if ($proc.HasExited) { return [IntPtr]::Zero }
        if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { return $proc.MainWindowHandle }
        Start-Sleep -Milliseconds 100
    }
    return [IntPtr]::Zero
}

function Read-Layout([int]$timeoutMs = 6000) {
    $path = Join-Path $OutDir 'caption_trace.log'
    $watch = [System.Diagnostics.Stopwatch]::StartNew()
    while ($watch.ElapsedMilliseconds -lt $timeoutMs) {
        if (Test-Path $path) {
            $line = Get-Content $path -ErrorAction SilentlyContinue | Select-Object -Last 1
            if ($line -match 'layout hwnd=0x[0-9a-f]+ caption=([0-9.]+) icon=\(([-0-9.]+),([-0-9.]+),([-0-9.]+),([-0-9.]+)\) min=\(([-0-9.]+),([-0-9.]+),([-0-9.]+),([-0-9.]+)\) max=\(([-0-9.]+),([-0-9.]+),([-0-9.]+),([-0-9.]+)\) close=\(([-0-9.]+),([-0-9.]+),([-0-9.]+),([-0-9.]+)\)') {
                return [pscustomobject]@{
                    Caption = [double]$Matches[1]
                    Icon    = @([double]$Matches[2], [double]$Matches[3], [double]$Matches[4], [double]$Matches[5])
                    Min     = @([double]$Matches[6], [double]$Matches[7], [double]$Matches[8], [double]$Matches[9])
                    Max     = @([double]$Matches[10], [double]$Matches[11], [double]$Matches[12], [double]$Matches[13])
                    Close   = @([double]$Matches[14], [double]$Matches[15], [double]$Matches[16], [double]$Matches[17])
                }
            }
        }
        Start-Sleep -Milliseconds 100
    }
    return $null
}

function Get-Geometry([IntPtr]$h) {
    $win = New-Object R13+RECT
    [void][R13]::GetWindowRect($h, [ref]$win)
    $client = New-Object R13+RECT
    [void][R13]::GetClientRect($h, [ref]$client)
    $origin = New-Object R13+POINT
    $origin.X = 0; $origin.Y = 0
    [void][R13]::ClientToScreen($h, [ref]$origin)
    $efb = New-Object R13+RECT
    [void][R13]::DwmGetWindowAttribute($h, 9, [ref]$efb, 16)
    $dpi = [R13]::GetDpiForWindow($h)
    return [pscustomobject]@{ Win = $win; Client = $client; Origin = $origin; Efb = $efb; Dpi = $dpi; Scale = ($dpi / 96.0) }
}

function Capture-Efb([IntPtr]$h, [string]$path) {
    $g = Get-Geometry $h
    $w = $g.Win.Right - $g.Win.Left
    $ht = $g.Win.Bottom - $g.Win.Top
    $bmp = New-Object System.Drawing.Bitmap $w, $ht
    $graphics = [System.Drawing.Graphics]::FromImage($bmp)
    $graphics.Clear([System.Drawing.Color]::FromArgb(255, 0, 255))
    $hdc = $graphics.GetHdc()
    $ok = [R13]::PrintWindow($h, $hdc, 2)
    $graphics.ReleaseHdc($hdc)
    $graphics.Dispose()
    $cw = $g.Efb.Right - $g.Efb.Left
    $ch = $g.Efb.Bottom - $g.Efb.Top
    $crop = New-Object System.Drawing.Bitmap $cw, $ch
    $cropG = [System.Drawing.Graphics]::FromImage($crop)
    $src = New-Object System.Drawing.Rectangle ($g.Efb.Left - $g.Win.Left), ($g.Efb.Top - $g.Win.Top), $cw, $ch
    $dst = New-Object System.Drawing.Rectangle 0, 0, $cw, $ch
    $cropG.DrawImage($bmp, $dst, $src, [System.Drawing.GraphicsUnit]::Pixel)
    $cropG.Dispose()
    $bmp.Dispose()
    $crop.Save($path)
    # outside-window check: the 1px ring of the EFB crop must not contain the magenta sentinel.
    $magenta = 0
    for ($x = 0; $x -lt $cw; $x++) {
        foreach ($y in @(0, ($ch - 1))) {
            $c = $crop.GetPixel($x, $y)
            if ($c.R -eq 255 -and $c.G -eq 0 -and $c.B -eq 255) { $magenta++ }
        }
    }
    for ($y = 0; $y -lt $ch; $y++) {
        foreach ($x in @(0, ($cw - 1))) {
            $c = $crop.GetPixel($x, $y)
            if ($c.R -eq 255 -and $c.G -eq 0 -and $c.B -eq 255) { $magenta++ }
        }
    }
    return [pscustomobject]@{ Bitmap = $crop; Ok = $ok; Magenta = $magenta; Rect = $g.Efb; Win = $g.Win; Origin = $g.Origin; Scale = $g.Scale; Client = $g.Client }
}

function Point-Dip([IntPtr]$h, [double]$dipX, [double]$dipY) {
    $g = Get-Geometry $h
    return [pscustomobject]@{ X = ($g.Origin.X + [int][math]::Round($dipX * $g.Scale)); Y = ($g.Origin.Y + [int][math]::Round($dipY * $g.Scale)) }
}

function Move-Real([IntPtr]$h, [double]$dipX, [double]$dipY) {
    $pt = Point-Dip $h $dipX $dipY
    [void][R13]::SetCursorPos($pt.X, $pt.Y)
}

function Pixel-At([System.Drawing.Bitmap]$bmp, $cap, [double]$dipX, [double]$dipY) {
    $x = $cap.Origin.X + [int][math]::Round($dipX * $cap.Scale) - $cap.Rect.Left
    $y = $cap.Origin.Y + [int][math]::Round($dipY * $cap.Scale) - $cap.Rect.Top
    if ($x -lt 0 -or $y -lt 0 -or $x -ge $bmp.Width -or $y -ge $bmp.Height) { return $null }
    return $bmp.GetPixel($x, $y)
}

function Capture-Button([IntPtr]$h, $layout, [string]$kind, [string]$file) {
    if ($kind -eq 'min') { $rect = $layout.Min }
    elseif ($kind -eq 'max') { $rect = $layout.Max }
    else { $rect = $layout.Close }
    $cap = Capture-Efb $h $file
    $fill = Pixel-At $cap.Bitmap $cap ($rect[0] + ($rect[2] - $rect[0]) * 0.18) (($rect[1] + $rect[3]) / 2.0)
    $x0 = $cap.Origin.X + [int][math]::Round($rect[0] * $cap.Scale) - $cap.Rect.Left
    $x1 = $cap.Origin.X + [int][math]::Round($rect[2] * $cap.Scale) - $cap.Rect.Left
    $y0 = $cap.Origin.Y + [int][math]::Round($rect[1] * $cap.Scale) - $cap.Rect.Top
    $y1 = $cap.Origin.Y + [int][math]::Round($rect[3] * $cap.Scale) - $cap.Rect.Top
    $best = $null
    for ($x = [math]::Max(0, $x0); $x -lt [math]::Min($cap.Bitmap.Width, $x1); $x++) {
        for ($y = [math]::Max(0, $y0); $y -lt [math]::Min($cap.Bitmap.Height, $y1); $y++) {
            $c = $cap.Bitmap.GetPixel($x, $y)
            if ($null -eq $best) { $best = $c; continue }
            if ($kind -eq 'close') {
                if (($c.R + $c.G + $c.B) -gt ($best.R + $best.G + $best.B)) { $best = $c }
            }
            else {
                if (($c.R + $c.G + $c.B) -lt ($best.R + $best.G + $best.B)) { $best = $c }
            }
        }
    }
    return [pscustomobject]@{ Fill = $fill; Icon = $best; Magenta = $cap.Magenta; Bitmap = $cap.Bitmap; Rect = $cap.Rect; Origin = $cap.Origin; Scale = $cap.Scale }
}

# ---------------------------------------------------------------- run 1
$Lines.Clear()
Log ('# R13 evidence ' + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'))
Log ('machine: Windows build ' + [System.Environment]::OSVersion.Version.Build)

$proc = Start-App
$hwnd = Wait-Window $proc
if ($hwnd -eq [IntPtr]::Zero) { throw 'ui_frameless window did not appear' }
Start-Sleep -Milliseconds 1200
$geom = Get-Geometry $hwnd
Log ("window: hwnd={0} dpi={1} win=({2},{3},{4},{5}) client={6}x{7} efb=({8},{9},{10},{11})" -f $hwnd, $geom.Dpi, $geom.Win.Left, $geom.Win.Top, $geom.Win.Right, $geom.Win.Bottom, $geom.Client.Right, $geom.Client.Bottom, $geom.Efb.Left, $geom.Efb.Top, $geom.Efb.Right, $geom.Efb.Bottom)
Log ("efb_vs_window: efb_size={0}x{1} window_size={2}x{3}" -f ($geom.Efb.Right - $geom.Efb.Left), ($geom.Efb.Bottom - $geom.Efb.Top), ($geom.Win.Right - $geom.Win.Left), ($geom.Win.Bottom - $geom.Win.Top))

$rcTop = 0
$standardPhysical = [R13]::StandardCaptionHeight($hwnd, [ref]$rcTop)
$standardDip = $standardPhysical / $geom.Scale
Log ("standard_caption: dpi={0} AdjustWindowRectExForDpi rc.top={1} physical={2}px dip={3:F2}" -f $geom.Dpi, $rcTop, $standardPhysical, $standardDip)

$layout = Read-Layout
if ($null -eq $layout) { throw 'caption layout was not published' }
Log ("caption_layout(DIP): caption={0} icon=({1}) min=({2}) max=({3}) close=({4})" -f $layout.Caption, ($layout.Icon -join ','), ($layout.Min -join ','), ($layout.Max -join ','), ($layout.Close -join ','))
Log ("caption_layout_vs_standard: layout_dip={0:F2} standard_dip={1:F2} delta={2:F2}" -f $layout.Caption, $standardDip, ($layout.Caption - $standardDip))

$titleDipX = ($layout.Icon[2] + $layout.Min[0]) / 2.0
$titleDipY = $layout.Caption / 2.0
$minCenterX = ($layout.Min[0] + $layout.Min[2]) / 2.0
$maxCenterX = ($layout.Max[0] + $layout.Max[2]) / 2.0
$closeCenterX = ($layout.Close[0] + $layout.Close[2]) / 2.0
$buttonY = ($layout.Min[1] + $layout.Min[3]) / 2.0

Move-Real $hwnd $titleDipX $titleDipY
Start-Sleep -Milliseconds $SettleMs
$capNormal = Capture-Efb $hwnd (Join-Path $OutDir 'r13_00_normal.png')
$normalFill = Pixel-At $capNormal.Bitmap $capNormal ($layout.Min[0] + ($layout.Min[2] - $layout.Min[0]) * 0.18) $buttonY
Log ("capture normal: PrintWindow={0} efb=({1},{2},{3},{4}) magenta_ring_px={5} min_bg=#{6:X2}{7:X2}{8:X2}" -f $capNormal.Ok, $capNormal.Rect.Left, $capNormal.Rect.Top, $capNormal.Rect.Right, $capNormal.Rect.Bottom, $capNormal.Magenta, $normalFill.R, $normalFill.G, $normalFill.B)
$capNormal.Bitmap.Dispose()

$hoverShots = @(
    @{ Key = 'min'; X = $minCenterX; File = 'r13_01_hover_min.png' },
    @{ Key = 'max'; X = $maxCenterX; File = 'r13_02_hover_max.png' },
    @{ Key = 'close'; X = $closeCenterX; File = 'r13_03_hover_close.png' }
)
foreach ($shot in $hoverShots) {
    Move-Real $hwnd $shot.X $buttonY
    Start-Sleep -Milliseconds $SettleMs
    $cap = Capture-Button $hwnd $layout $shot.Key (Join-Path $OutDir $shot.File)
    Log ("hover {0}: fill_rgb=#{1:X2}{2:X2}{3:X2} icon_rgb=#{4:X2}{5:X2}{6:X2} magenta_ring_px={7}" -f $shot.Key, $cap.Fill.R, $cap.Fill.G, $cap.Fill.B, $cap.Icon.R, $cap.Icon.G, $cap.Icon.B, $cap.Magenta)
    if ($shot.Key -eq 'close') {
        # measure the red fill height: it must equal the system standard caption height.
        $rect = $layout.Close
        $colX = $cap.Origin.X + [int][math]::Round(($rect[0] + 2.0) * $cap.Scale) - $cap.Rect.Left
        $redRun = 0
        for ($y = 0; $y -lt $cap.Bitmap.Height; $y++) {
            $p = $cap.Bitmap.GetPixel($colX, $y)
            if ($p.R -gt 150 -and $p.G -lt 80 -and $p.B -lt 80) { $redRun++ }
        }
        Log ("close_hover_fill_height_px={0} standard_caption_physical_px={1}" -f $redRun, $standardPhysical)
    }
    $cap.Bitmap.Dispose()
}

# press state (close): real down without up, capture, then release over the title
$closePt = Point-Dip $hwnd $closeCenterX $buttonY
[void][R13]::SetCursorPos($closePt.X, $closePt.Y)
Start-Sleep -Milliseconds 200
[R13]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 250
$capPress = Capture-Button $hwnd $layout 'close' (Join-Path $OutDir 'r13_04_press_close.png')
$titlePt = Point-Dip $hwnd $titleDipX $titleDipY
[void][R13]::SetCursorPos($titlePt.X, $titlePt.Y)
Start-Sleep -Milliseconds 120
[R13]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 300
Log ("press close: fill_rgb=#{0:X2}{1:X2}{2:X2}" -f $capPress.Fill.R, $capPress.Fill.G, $capPress.Fill.B)
$capPress.Bitmap.Dispose()

# hover transition trace (0 -> 1 -> 0), from FUSION_CAPTION_ANIM_TRACE
Remove-Item (Join-Path $OutDir 'anim.log') -ErrorAction SilentlyContinue
Move-Real $hwnd $minCenterX $buttonY
Start-Sleep -Milliseconds 450
Move-Real $hwnd $titleDipX $titleDipY
Start-Sleep -Milliseconds 450
$anim = Get-Content (Join-Path $OutDir 'anim.log') -ErrorAction SilentlyContinue
$minLines = @($anim | Where-Object { $_ -match 'key=min' })
if ($minLines.Count -gt 0) {
    $values = @($minLines | ForEach-Object { if ($_ -match 'hover=([0-9.]+)') { [double]$Matches[1] } })
    $mid = @($values | Where-Object { $_ -gt 0.02 -and $_ -lt 0.98 })
    Log ("hover_trace: samples={0} first={1} last={2}" -f $minLines.Count, $minLines[0], $minLines[$minLines.Count - 1])
    Log ("hover_trace: intermediate_values=" + (($mid | Select-Object -First 12) -join ','))
    Log ("hover_trace: raw_values=" + (($values | Select-Object -First 30) -join ','))
} else {
    Log 'hover_trace: no key=min samples'
}

# NCHITTEST probe table
function Probe([string]$name, [double]$dipX, [double]$dipY) {
    $pt = Point-Dip $hwnd $dipX $dipY
    $hit = [int][R13]::SendMessage($hwnd, $WM_NCHITTEST, [IntPtr]0, (LParam $pt.X $pt.Y))
    Log ("hittest {0,-12} dip=({1,6:F1},{2,5:F1}) -> {3,-14} code={4}" -f $name, $dipX, $dipY, (HitName $hit), $hit)
    return $hit
}
$clientW = $geom.Client.Right / $geom.Scale
$clientH = $geom.Client.Bottom / $geom.Scale
$i = $layout.Icon
$c = $layout.Close
Probe 'icon' (($i[0] + $i[2]) / 2.0) (($i[1] + $i[3]) / 2.0) | Out-Null
Probe 'min' $minCenterX $buttonY | Out-Null
Probe 'max' $maxCenterX $buttonY | Out-Null
Probe 'close' $closeCenterX $buttonY | Out-Null
Probe 'title' $titleDipX $titleDipY | Out-Null
Probe 'left' 2.0 ($clientH / 2.0) | Out-Null
Probe 'right' ($clientW - 2.0) ($clientH / 2.0) | Out-Null
Probe 'top' ($clientW / 2.0) 1.0 | Out-Null
Probe 'bottom' ($clientW / 2.0) ($clientH - 2.0) | Out-Null
Probe 'topleft' 2.0 2.0 | Out-Null
Probe 'topright' ($clientW - 2.0) 2.0 | Out-Null
Probe 'bottomleft' 2.0 ($clientH - 2.0) | Out-Null
Probe 'bottomright' ($clientW - 2.0) ($clientH - 2.0) | Out-Null

# single click on the app icon -> system menu.
# The icon sits in the top-left corner; if another window covers it, first click the
# title band on the exposed right side to activate/raise our window (a real user click,
# no SetWindowPos / no resize).
$iconPt = Point-Dip $hwnd (($i[0] + $i[2]) / 2.0) (($i[1] + $i[3]) / 2.0)
$probe = New-Object R13+POINT
$probe.X = $iconPt.X; $probe.Y = $iconPt.Y
if ([R13]::WindowFromPoint($probe) -ne $hwnd) {
    $activate = Point-Dip $hwnd ($layout.Min[0] - 40.0) $buttonY
    [void][R13]::SetCursorPos($activate.X, $activate.Y)
    Start-Sleep -Milliseconds 150
    [R13]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 60
    [R13]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 400
}
$iconUnder = [R13]::WindowFromPoint($probe)
$foreground = [R13]::GetForegroundWindow()
Log ("activate: foreground==window {0} icon_under_cursor {1}" -f ($foreground -eq $hwnd), ($iconUnder -eq $hwnd))
if ($iconUnder -eq $hwnd) {
    [void][R13]::SetCursorPos($iconPt.X, $iconPt.Y)
    Start-Sleep -Milliseconds 150
    [R13]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 60
    [R13]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
} else {
    # Occluded (another top-level window owns the point): post the same NC message
    # the system would send for HTSYSMENU.
    [void][R13]::PostMessage($hwnd, $WM_NCLBUTTONDOWN, [IntPtr]$HTSYSMENU, (LParam $iconPt.X $iconPt.Y))
}
Start-Sleep -Milliseconds 700
$menu = [R13]::FindMenuWindow([uint32]$proc.Id)
if ($menu -ne [IntPtr]::Zero) {
    $mr = New-Object R13+RECT
    [void][R13]::GetWindowRect($menu, [ref]$mr)
    $mw = $mr.Right - $mr.Left; $mh = $mr.Bottom - $mr.Top
    $mb = New-Object System.Drawing.Bitmap $mw, $mh
    $mg = [System.Drawing.Graphics]::FromImage($mb)
    $mg.Clear([System.Drawing.Color]::FromArgb(255, 0, 255))
    $mdc = $mg.GetHdc()
    $mok = [R13]::PrintWindow($menu, $mdc, 2)
    $mg.ReleaseHdc($mdc); $mg.Dispose()
    $mb.Save((Join-Path $OutDir 'r13_05_system_menu.png'))
    $mb.Dispose()
    Log ("icon_click_system_menu: hwnd={0} rect=({1},{2},{3},{4}) PrintWindow={5}" -f $menu, $mr.Left, $mr.Top, $mr.Right, $mr.Bottom, $mok)
    [R13]::keybd_event(0x1B, 0, 0, [IntPtr]::Zero)
    [R13]::keybd_event(0x1B, 0, 2, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 500
    Log ("icon_click_system_menu: closed={0}" -f (-not [R13]::IsWindow($menu)))
} else {
    Log 'icon_click_system_menu: FAILED (no #32768 menu window)'
}

# move the cursor away from the caption before closing
Move-Real $hwnd $titleDipX ($clientH - 40.0)
Start-Sleep -Milliseconds 150

# close timing (WM_CLOSE -> process exit)
$watch = [System.Diagnostics.Stopwatch]::StartNew()
[void][R13]::PostMessage($hwnd, $WM_CLOSE, [IntPtr]0, [IntPtr]0)
$exited = $proc.WaitForExit(5000)
$watch.Stop()
$closeMs = $watch.ElapsedMilliseconds
if (-not $exited) { $proc.Kill(); $proc.WaitForExit() }
Log ("wm_close: exited={0} elapsed_ms={1} exit_code={2}" -f $exited, $closeMs, $proc.ExitCode)

# ---------------------------------------------------------------- run 2: icon double click
$proc2 = Start-App
$hwnd2 = Wait-Window $proc2
if ($hwnd2 -eq [IntPtr]::Zero) { throw 'second ui_frameless window did not appear' }
Start-Sleep -Milliseconds 1000
$layout2 = Read-Layout
$i2 = $layout2.Icon
$icon2 = Point-Dip $hwnd2 (($i2[0] + $i2[2]) / 2.0) (($i2[1] + $i2[3]) / 2.0)
$watch2 = [System.Diagnostics.Stopwatch]::StartNew()
[void][R13]::PostMessage($hwnd2, $WM_NCLBUTTONDBLCLK, [IntPtr]$HTSYSMENU, (LParam $icon2.X $icon2.Y))
$exited2 = $proc2.WaitForExit(5000)
$watch2.Stop()
if (-not $exited2) { $proc2.Kill(); $proc2.WaitForExit() }
Log ("icon_double_click_close: exited={0} elapsed_ms={1} exit_code={2}" -f $exited2, $watch2.ElapsedMilliseconds, $proc2.ExitCode)

$script:Lines | Set-Content -Path $Report -Encoding UTF8
Write-Host ("report -> " + $Report)