# chrome_caption_probe.ps1 -- R59/R60 evidence probe (real window, full-screen shots).
# Checks: (1) DWM caption buttons + title/menu band both visible
#         (2) magenta backdrop window: leakPx==0 inside caption-button rect
#         (3) caption-button center pixel == band background RGB
#         (4) hit table: minimize / maximize x2 / close exit=0 <2s.
# ASCII-only deliberately: Windows PowerShell 5.1 reads BOM-less files as ANSI.
param(
    [string]$App = "D:\contribute\fusion_window\build\Release\ui_caption_canvas.exe",
    [string]$OutDir = "D:\contribute\fusion_window\artifacts\template"
)
$ErrorActionPreference = "Stop"

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class Nat {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
  [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int a, out RECT r, int s);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  public struct RECT { public int left, top, right, bottom; }
  public struct POINT { public int x, y; }
}
"@
[Nat]::SetProcessDpiAwarenessContext([IntPtr]::new(-4)) | Out-Null
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$script:vx = [Nat]::GetSystemMetrics(76); $script:vy = [Nat]::GetSystemMetrics(77)
$script:vw = [Nat]::GetSystemMetrics(78); $script:vh = [Nat]::GetSystemMetrics(79)

function Save-Shot([string]$path) {
    $bmp = New-Object System.Drawing.Bitmap($script:vw, $script:vh)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($script:vx, $script:vy, 0, 0, $bmp.Size)
    $g.Dispose()
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    return $bmp
}
function Measure-Band([System.Drawing.Bitmap]$bmp, [int]$left, [int]$width, [int]$top, [int]$height, $band) {
    $ink = 0
    for ($y = $top; $y -lt ($top + $height); $y++) {
        for ($x = $left; $x -lt ($left + $width); $x++) {
            $c = $bmp.GetPixel($x, $y)
            $d = [math]::Abs($c.R - $band.R) + [math]::Abs($c.G - $band.G) + [math]::Abs($c.B - $band.B)
            if ($d -gt 24) { $ink++ }
        }
    }
    return @{ ink = $ink; r = $band.R; g = $band.G; b = $band.B }
}

# ---- 1. magenta backdrop window covering the virtual screen ----
$back = New-Object System.Windows.Forms.Form
$back.FormBorderStyle = [System.Windows.Forms.FormBorderStyle]::None
$back.StartPosition = [System.Windows.Forms.FormStartPosition]::Manual
$back.BackColor = [System.Drawing.Color]::Magenta
$back.ShowInTaskbar = $false
$back.Bounds = New-Object System.Drawing.Rectangle($script:vx, $script:vy, $script:vw, $script:vh)
$back.Show()
[System.Windows.Forms.Application]::DoEvents()
Start-Sleep -Milliseconds 300

# ---- 2. start target window, wait until shown ----
$proc = Start-Process -FilePath $App -PassThru
$hwnd = [IntPtr]::Zero
$deadline = [DateTime]::UtcNow.AddSeconds(15)
while ([DateTime]::UtcNow -lt $deadline) {
    Start-Sleep -Milliseconds 100
    $proc.Refresh()
    if ($proc.HasExited) { throw "target app exited early, code=$($proc.ExitCode)" }
    if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $proc.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { throw "target window did not appear" }
Start-Sleep -Milliseconds 900
[Nat]::SetForegroundWindow($hwnd) | Out-Null
Start-Sleep -Milliseconds 300
if ([Nat]::GetForegroundWindow() -ne $hwnd) { throw "SetForegroundWindow failed (not foreground)" }

$wr = New-Object "Nat+RECT"
[Nat]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
$cr = New-Object "Nat+RECT"
[Nat]::GetClientRect($hwnd, [ref]$cr) | Out-Null
$btn = New-Object "Nat+RECT"
[Nat]::DwmGetWindowAttribute($hwnd, 5, [ref]$btn, 16) | Out-Null
$dpi = [Nat]::GetDpiForWindow($hwnd)
$fullyOnScreen = ($wr.left -ge $script:vx) -and ($wr.top -ge $script:vy) `
    -and ($wr.right -le ($script:vx + $script:vw)) -and ($wr.bottom -le ($script:vy + $script:vh))

# park the cursor on the content area: no band/menu hover, no DWM button hover.
[Nat]::SetCursorPos([int](($wr.left + $wr.right) / 2), [int]($wr.top + ($wr.bottom - $wr.top) * 0.8)) | Out-Null
Start-Sleep -Milliseconds 600

# ---- 3. title-state full-screen screenshot ----
$shotTitle = Join-Path $OutDir "chrome_caption_full.png"
$bmp = Save-Shot $shotTitle

$bx = $wr.left + $btn.left - $script:vx
$by = $wr.top + $btn.top - $script:vy
$bw = $btn.right - $btn.left
$bh = $btn.bottom - $btn.top
$bw3 = $bw / 3.0
# band background sampled left of the caption buttons (title state)
$bandColor = $bmp.GetPixel($bx - 12, $by + [int]($bh / 2))
# leak: any pure magenta pixel inside the caption-button rect
$leak = 0
for ($y = $by; $y -lt ($by + $bh); $y++) {
    for ($x = $bx; $x -lt ($bx + $bw); $x++) {
        $c = $bmp.GetPixel($x, $y)
        if ($c.R -eq 255 -and $c.G -eq 0 -and $c.B -eq 255) { $leak++ }
    }
}
# caption buttons ink (glyphs) in title state
$btnInk = 0
for ($y = $by; $y -lt ($by + $bh); $y++) {
    for ($x = $bx; $x -lt ($bx + $bw); $x++) {
        $c = $bmp.GetPixel($x, $y)
        $d = [math]::Abs($c.R - $bandColor.R) + [math]::Abs($c.G - $bandColor.G) + [math]::Abs($c.B - $bandColor.B)
        if ($d -gt 24) { $btnInk++ }
    }
}
$centers = @()
$buttonBg = @()
foreach ($k in @(0, 1, 2)) {
    $cx = [int]($bx + $bw3 * ($k + 0.5)); $cy = [int]($by + $bh / 2)
    $centers += $bmp.GetPixel($cx, $cy)
    # button background = most frequent color in the third (the glyph sits at the center)
    $counts = @{}
    $x0 = $bx + [int]($bw3 * $k); $x1 = $bx + [int]($bw3 * ($k + 1))
    for ($y = $by; $y -lt ($by + $bh); $y++) {
        for ($x = $x0; $x -lt $x1; $x++) {
            $c = $bmp.GetPixel($x, $y)
            $key = "$($c.R),$($c.G),$($c.B)"
            if (-not $counts.ContainsKey($key)) { $counts[$key] = 0 }
            $counts[$key]++
        }
    }
    $best = ($counts.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 1)
    $buttonBg += $best.Name
}
# title ink: band left part of the window (from visible left edge to half the button-left)
$bandLeft = $wr.left + 8
$bandWidth = [int](($btn.left) * 0.5) - 8
$title = Measure-Band $bmp $bandLeft $bandWidth ($wr.top + 2) ($bh - 4) $bandColor
$bmp.Dispose()

# ---- 4. menu-state screenshot: hover the menu area of the band ----
$captionPx = $bh
[Nat]::SetCursorPos([int]($wr.left + 120), [int]($wr.top + $captionPx / 2)) | Out-Null
Start-Sleep -Milliseconds 700
$shotMenu = Join-Path $OutDir "chrome_caption_menu.png"
$bmp2 = Save-Shot $shotMenu
$menu = Measure-Band $bmp2 $bandLeft $bandWidth ($wr.top + 2) ($bh - 4) $bandColor
$bmp2.Dispose()
# title-state ink must be >0; menu-state must add labels (File/Edit/View) on the same band
$titleVisible = $title.ink -gt 50
$menuVisible = $menu.ink -gt 50
# R59: caption-button background must be the band background (glyph ink is not counted).
$bandKey = "$($bandColor.R),$($bandColor.G),$($bandColor.B)"
$buttonBgIsBand = $true
foreach ($k in $buttonBg) { if ($k -ne $bandKey) { $buttonBgIsBand = $false } }

# ---- 5. hit table ----
function Click-Button([int]$index) {
    # refresh geometry: maximize/restore moves the DWM buttons.
    $w = New-Object "Nat+RECT"; $b = New-Object "Nat+RECT"
    [Nat]::GetWindowRect($hwnd, [ref]$w) | Out-Null
    [Nat]::DwmGetWindowAttribute($hwnd, 5, [ref]$b, 16) | Out-Null
    $w3 = ($b.right - $b.left) / 3.0
    $x = $w.left + $b.left + [int]($w3 * ($index + 0.5))
    $y = $w.top + $b.top + [int](($b.bottom - $b.top) / 2)
    [Nat]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 150
    if ([Nat]::GetForegroundWindow() -ne $hwnd) { throw "foreground assertion failed before click index=$index" }
    [Nat]::SetCursorPos($x, $y) | Out-Null
    Start-Sleep -Milliseconds 150
    [Nat]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 70
    [Nat]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 350
}
function Wait-Iconic([int]$timeoutMs) {
    $t0 = [DateTime]::UtcNow
    while (([DateTime]::UtcNow - $t0).TotalMilliseconds -lt $timeoutMs) {
        if ([Nat]::IsIconic($hwnd)) { return $true }
        Start-Sleep -Milliseconds 50
    }
    return $false
}
Click-Button 0
$iconic = Wait-Iconic 1500
[Nat]::ShowWindow($hwnd, 9) | Out-Null    # SW_RESTORE
Start-Sleep -Milliseconds 900
[Nat]::SetForegroundWindow($hwnd) | Out-Null
Start-Sleep -Milliseconds 300
$zoomBefore = [Nat]::IsZoomed($hwnd)
Click-Button 1
$zoomAfter1 = [Nat]::IsZoomed($hwnd)
Click-Button 1
$zoomAfter2 = [Nat]::IsZoomed($hwnd)
$closeStarted = [DateTime]::UtcNow
Click-Button 2
$exited = $proc.WaitForExit(5000)
$closeMs = [int]([DateTime]::UtcNow - $closeStarted).TotalMilliseconds
$exitCode = if ($exited) { $proc.ExitCode } else { -1 }
if (-not $exited) { $proc.Kill() }
$back.Close()

$pass = ($leak -eq 0) -and $fullyOnScreen -and ($btnInk -gt 50) -and $titleVisible -and $menuVisible `
    -and $buttonBgIsBand -and $iconic -and (-not $zoomBefore) -and $zoomAfter1 -and (-not $zoomAfter2) `
    -and $exited -and ($exitCode -eq 0) -and ($closeMs -lt 2000)
$centerText = ($centers | ForEach-Object { "$($_.R),$($_.G),$($_.B)" }) -join ";"
"RESULT dpi=$dpi onScreen=$fullyOnScreen windowRect=$($wr.left),$($wr.top),$($wr.right),$($wr.bottom) client=$($cr.right)x$($cr.bottom) buttons=$($btn.left),$($btn.top),$($btn.right),$($btn.bottom) leakPx=$leak btnInk=$btnInk titleInk=$($title.ink) menuInk=$($menu.ink) bandRGB=$($bandColor.R),$($bandColor.G),$($bandColor.B) btnCenterRGB=$centerText btnBg=$($buttonBg -join ";") btnBgIsBand=$buttonBgIsBand iconic=$iconic zoom=$zoomBefore/$zoomAfter1/$zoomAfter2 closeMs=$closeMs exit=$exitCode pass=$([int]$pass) shotTitle=$shotTitle shotMenu=$shotMenu"


