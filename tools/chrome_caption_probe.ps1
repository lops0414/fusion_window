# ChromeWindow caption-button opacity probe.
#
# Method (no guessing):
#   1. Put a solid MAGENTA full-screen window BEHIND the target window. Any pixel that
#      shows magenta inside the target's caption-button rect is a transparent leak
#      (the window behind is visible through it).
#   2. Read the target's real button rect via DWMWA_CAPTION_BUTTON_BOUNDS (attribute 5),
#      convert to screen coordinates, and sample: the 3 button centers, 2 blank points of
#      the caption band right of the menu, and one content-area reference point.
#   3. Full-screen screenshot (CopyFromScreen over the primary screen).
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\chrome_caption_probe.ps1 -Tag before
#   powershell -ExecutionPolicy Bypass -File tools\chrome_caption_probe.ps1 -Exe build\Release\ui_frameless_demo.exe -Tag frameless

param(
    [string]$Exe = "build\Release\ui_chrome_demo.exe",
    [string]$Tag = "before",
    [switch]$CaptionMagenta
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$recDir = Join-Path $root "artifacts\record"
New-Item -ItemType Directory -Force -Path $recDir | Out-Null
$shot = Join-Path $recDir ("chrome_caption_" + $Tag + ".png")
if (Test-Path $shot) { Remove-Item $shot -Force }

Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class C {
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern IntPtr GetDC(IntPtr h);
    [DllImport("user32.dll")] public static extern int ReleaseDC(IntPtr h, IntPtr dc);
    [DllImport("gdi32.dll")] public static extern uint GetPixel(IntPtr dc, int x, int y);
    [DllImport("dwmapi.dll")] public static extern int DwmSetWindowAttribute(IntPtr h, int attr, ref uint val, int size);
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int attr, out RECT r, int size);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L; public int T; public int R; public int B; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X; public int Y; }
}
"@
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms

[void][C]::SetProcessDpiAwarenessContext([IntPtr](-4))

# Solid magenta backdrop, maximized; the target window is brought to the front afterwards.
$back = New-Object System.Windows.Forms.Form
$back.FormBorderStyle = [System.Windows.Forms.FormBorderStyle]::None
$back.BackColor = [System.Drawing.Color]::Magenta
$back.StartPosition = [System.Windows.Forms.FormStartPosition]::Manual
$b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$back.Bounds = $b
$back.TopMost = $true
$back.Show()
Start-Sleep -Milliseconds 400

$proc = Start-Process -FilePath $Exe -PassThru
$deadline = (Get-Date).AddMilliseconds(20000)
while ((Get-Date) -lt $deadline) {
    Start-Sleep -Milliseconds 150
    $proc.Refresh()
    if ($proc.HasExited) { break }
    if ($proc.MainWindowHandle -ne 0) { break }
}
if ($proc.HasExited -or $proc.MainWindowHandle -eq 0) {
    "FAIL window not created"
    $back.Close()
    exit 1
}
$hwnd = $proc.MainWindowHandle
Start-Sleep -Milliseconds 1200
# The backdrop must stay BEHIND: drop TopMost before bringing the target to the front
# (a TopMost window would otherwise cover the target regardless of foreground).
$back.TopMost = $false
for ($i = 0; $i -lt 20; ++$i) {
    [void][C]::SetForegroundWindow($hwnd)
    Start-Sleep -Milliseconds 120
    if ([C]::GetForegroundWindow() -eq $hwnd) { break }
}
Start-Sleep -Milliseconds 700

if ($CaptionMagenta) {
    # DWMWA_CAPTION_COLOR(35): paint DWM own caption plate magenta. The app does not paint
    # the caption-protect rect, so any magenta inside it proves our pixels there are alpha 0.
    $mag = [uint32]0x00FF00FF
    [void][C]::DwmSetWindowAttribute($hwnd, 35, [ref]$mag, 4)
    Start-Sleep -Milliseconds 800
}
$wr = New-Object C+RECT
[void][C]::GetWindowRect($hwnd, [ref]$wr)
$br = New-Object C+RECT
$hr = [C]::DwmGetWindowAttribute($hwnd, 5, [ref]$br, 16)
"window=($($wr.L),$($wr.T),$($wr.R),$($wr.B)) hr=$hr buttonRel=($($br.L),$($br.T),$($br.R),$($br.B))"
# DWMWA_CAPTION_BUTTON_BOUNDS is relative to the window rect.
$bl = $wr.L + $br.L
$bt = $wr.T + $br.T
$brr = $wr.L + $br.R
$bbb = $wr.T + $br.B
"buttonScreen=($bl,$bt,$brr,$bbb)"

$dc = [C]::GetDC([IntPtr]::Zero)
function Sample([string]$name, [int]$x, [int]$y) {
    $v = [C]::GetPixel($dc, $x, $y)
    $r = $v -band 0xFF
    $g = ($v -shr 8) -band 0xFF
    $bl2 = ($v -shr 16) -band 0xFF
    $isMagenta = ($r -gt 230 -and $g -lt 25 -and $bl2 -gt 230)
    "$name at ($x,$y) rgb=($r,$g,$bl2) magentaLeak=$([int]$isMagenta)"
}
$h = $bbb - $bt
$midY = [int](($bt + $bbb) / 2)
$bw = ($brr - $bl) / 3
Sample "minCenter" ([int]($bl + $bw / 2)) $midY
Sample "maxCenter" ([int]($bl + $bw * 1.5)) $midY
Sample "closeCenter" ([int]($bl + $bw * 2.5)) $midY
# Blank band area just left of the buttons and one at the very right edge of the window.
Sample "bandBlankLeft" ($bl - 40) $midY
Sample "bandBlankFarRight" ($wr.R - 6) $midY
Sample "contentRef" ($wr.L + 60) ($wr.B - 60)

# PrintWindow(hwnd, hdc, 2) renders the WINDOW'S OWN pixels (no DWM caption plate, no
# desktop behind). A transparent hole punched over the button rect therefore shows up here
# as near-black / garbage instead of the band background -- this is the direct alpha test.
$pwW = $wr.R - $wr.L
$pwH = $wr.B - $wr.T
$pwBmp = New-Object System.Drawing.Bitmap $pwW, $pwH
$pwG = [System.Drawing.Graphics]::FromImage($pwBmp)
$pwDc = $pwG.GetHdc()
$pwOk = [C]::PrintWindow($hwnd, $pwDc, 2)
$pwG.ReleaseHdc($pwDc)
$pwG.Dispose()
"printWindow ok=$([int]$pwOk) size=$($pwW)x$($pwH)"
foreach ($name in @("minCenter", "maxCenter", "closeCenter", "bandBlankLeft")) {
    $px = switch ($name) {
        "minCenter" { [int]($br.L + ($br.R - $br.L) / 6) }
        "maxCenter" { [int]($br.L + ($br.R - $br.L) / 2) }
        "closeCenter" { [int]($br.L + ($br.R - $br.L) * 5 / 6) }
        default { [int](($br.L - 40)) }
    }
    $py = [int](($br.T + $br.B) / 2)
    if ($px -ge 0 -and $px -lt $pwW -and $py -ge 0 -and $py -lt $pwH) {
        $c = $pwBmp.GetPixel($px, $py)
        $dark = ($c.R -lt 40 -and $c.G -lt 40 -and $c.B -lt 40)
        "printWindow $name at ($px,$py) rgb=($($c.R),$($c.G),$($c.B)) dark=$([int]$dark)"
    }
}
# Count near-black pixels over the button rect: a transparent hole is black here.
$darkCount = 0
$darkTotal = 0
for ($y = [int]$br.T + 3; $y -lt [int]$br.B - 2; $y += 3) {
    for ($x = [int]$br.L + 3; $x -lt [int]$br.R - 2; $x += 3) {
        $c = $pwBmp.GetPixel($x, $y)
        $darkTotal++
        if ($c.R -lt 40 -and $c.G -lt 40 -and $c.B -lt 40) { $darkCount++ }
    }
}
"printWindow buttonRect darkPx=$darkCount sampled=$darkTotal"
# Points inside the caption-protect rect (app trace: dpi*2 -> local 1776..1920 x 0..36),
# away from the glyph strokes: these must be the band background when the hole is filled.
foreach ($pt in @(@(1800, 8), @(1840, 8), @(1900, 8), @(1800, 30), @(1900, 30))) {
    $x = $pt[0]; $y = $pt[1]
    if ($x -lt $pwW -and $y -lt $pwH) {
        $c = $pwBmp.GetPixel($x, $y)
        "printWindow protectRect at ($x,$y) rgb=($($c.R),$($c.G),$($c.B))"
    }
}
$pwPath = $shot -replace '\.png$', '_printwindow.png'
$pwBmp.Save($pwPath, [System.Drawing.Imaging.ImageFormat]::Png)
"printWindow image=$pwPath"
$pwBmp.Dispose()

# Count magenta pixels inside the button rect: any > 0 means the caption area is see-through.
function CountLeak([int]$x0, [int]$y0, [int]$x1, [int]$y1, [int]$step) {
    $leak = 0
    $total = 0
    for ($y = $y0 + 2; $y -lt $y1 - 1; $y += $step) {
        for ($x = $x0 + 2; $x -lt $x1 - 1; $x += $step) {
            $v = [C]::GetPixel($dc, $x, $y)
            $r = $v -band 0xFF; $g = ($v -shr 8) -band 0xFF; $bb2 = ($v -shr 16) -band 0xFF
            $total++
            if ($r -gt 230 -and $g -lt 25 -and $bb2 -gt 230) { $leak++ }
        }
    }
    return @($leak, $total)
}
function Capture-Screen([string]$path) {
    $bounds = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    $bmp = New-Object System.Drawing.Bitmap $bounds.Width, $bounds.Height
    $gr = [System.Drawing.Graphics]::FromImage($bmp)
    $gr.CopyFromScreen($bounds.Location, [System.Drawing.Point]::Empty, $bounds.Size)
    $gr.Dispose()
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    "screenshot=$path ($($bounds.Width)x$($bounds.Height))"
}

$r1 = CountLeak $bl $bt $brr $bbb 3
"active: buttonRectMagenta leakPx=$($r1[0]) sampled=$($r1[1])"
$shotActive = $shot -replace '\.png$', '_active.png'
Capture-Screen $shotActive

# Same measurement with the window INACTIVE (foreground moved away): DWM does not paint the
# caption background of a deactivated window, so an area the app leaves transparent shows
# whatever is behind it -- this is exactly the reported "see-through caption" state.
# A real click on the backdrop is the only reliable way to move the foreground.
[void][C]::SetCursorPos(10, 10)
Start-Sleep -Milliseconds 120
[void][C]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 60
[void][C]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 900
"inactive: foregroundIsTarget=$([int]([C]::GetForegroundWindow() -eq $hwnd))"
Sample "minCenter" ([int]($bl + $bw / 2)) $midY
Sample "maxCenter" ([int]($bl + $bw * 1.5)) $midY
Sample "closeCenter" ([int]($bl + $bw * 2.5)) $midY
Sample "bandBlankLeft" ($bl - 40) $midY
Sample "bandBlankFarRight" ($wr.R - 6) $midY
Sample "bandTitleLeft" ($wr.L + 120) $midY
Sample "contentRef" ($wr.L + 60) ($wr.B - 60)
$r2 = CountLeak $bl $bt $brr $bbb 3
"inactive: buttonRectMagenta leakPx=$($r2[0]) sampled=$($r2[1])"
Capture-Screen $shot
[void][C]::SetForegroundWindow($hwnd)
Start-Sleep -Milliseconds 400

[void][C]::PostMessageW($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
Start-Sleep -Milliseconds 800
if (-not $proc.HasExited) { $proc.Kill() }
$back.Close()
"activeLeakPx=$($r1[0])/$($r1[1]) inactiveLeakPx=$($r2[0])/$($r2[1])"



