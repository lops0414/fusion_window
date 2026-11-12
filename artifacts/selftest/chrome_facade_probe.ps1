param(
    [string]$ChromeExe = 'D:\contribute\fusion_window\build\Release\ui_chrome_demo.exe',
    [string]$FramelessExe = 'D:\contribute\fusion_window\build\Release\ui_frameless_demo.exe',
    [string]$PlainExe = 'D:\contribute\fusion_window\build\Release\ui_plain_demo.exe',
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\template',
    [string]$OutTxt = 'D:\contribute\fusion_window\artifacts\selftest\chrome_facade.txt'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class CF {
 [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
 [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
 [DllImport("user32.dll")] public static extern int GetClassName(IntPtr h, StringBuilder sb, int n);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
 [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
 [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int a, out RECT r, int n);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
 [DllImport("user32.dll")] public static extern bool GetCursorPos(out POINT p);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, IntPtr p);
 [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool attach);
 [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
 [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr h);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
 [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
 [DllImport("user32.dll")] public static extern int GetSystemMetricsForDpi(int i, uint d);
 public delegate bool EnumProc(IntPtr h, IntPtr p);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
 [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
}
"@
[void][CF]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
New-Item -ItemType Directory -Force -Path (Split-Path $OutTxt) | Out-Null

$script:FindPid = 0
function ForceForeground([IntPtr]$hwnd) {
    if ([CF]::GetForegroundWindow() -eq $hwnd) { return $true }
    $fg = [CF]::GetForegroundWindow()
    [uint32]$fgPid = 0
    $fgThread = [CF]::GetWindowThreadProcessId($fg, [ref]$fgPid)
    $myThread = [CF]::GetCurrentThreadId()
    [void][CF]::AttachThreadInput($myThread, $fgThread, $true)
    [void][CF]::BringWindowToTop($hwnd)
    [void][CF]::SetForegroundWindow($hwnd)
    [void][CF]::SetFocus($hwnd)
    [void][CF]::AttachThreadInput($myThread, $fgThread, $false)
    Start-Sleep -Milliseconds 180
    return ([CF]::GetForegroundWindow() -eq $hwnd)
}
function Find-Window([int]$processId, [string]$className) {
    $script:FindPid = $processId
    $script:Found = [IntPtr]::Zero
    $cb = [CF+EnumProc]{
        param($w, $x)
        [uint32]$q = 0
        [void][CF]::GetWindowThreadProcessId($w, [ref]$q)
        if ($q -eq $script:FindPid -and [CF]::IsWindowVisible($w)) {
            $sb = New-Object System.Text.StringBuilder 256
            [void][CF]::GetClassName($w, $sb, 256)
            if ($className -ne '') {
                if ($sb.ToString() -eq $className) { $script:Found = $w; return $false }
            }
            else {
                # className 留空 = 让 App 自动生成唯一类名；按 pid + 客户区宽度找主窗口。
                $cr = [CF+RECT]::new()
                if ([CF]::GetClientRect($w, [ref]$cr) -and $cr.Right -gt 300) {
                    $script:Found = $w; return $false
                }
            }
        }
        return $true
    }
    [void][CF]::EnumWindows($cb, [IntPtr]::Zero)
    return $script:Found
}
function Capture-ExtendedScreen([IntPtr]$hwnd) {
    $wr = [CF+RECT]::new()
    [void][CF]::GetWindowRect($hwnd, [ref]$wr)
    $r = [CF+RECT]::new()
    $hr = [CF]::DwmGetWindowAttribute($hwnd, 9, [ref]$r, 16)
    if ($hr -ne 0 -or $r.Right -le $r.Left) { $r = $wr }
    $w = $r.Right - $r.Left
    $h = $r.Bottom - $r.Top
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($r.Left, $r.Top, 0, 0, (New-Object System.Drawing.Size $w, $h))
    $g.Dispose()
    return @{ Bitmap = $bmp; Rect = $r; WindowRect = $wr }
}
function Save-Crop([System.Drawing.Bitmap]$src, [string]$path, [int]$x, [int]$y, [int]$w, [int]$h) {
    $crop = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($crop)
    $g.DrawImage($src, (New-Object System.Drawing.Rectangle 0, 0, $w, $h),
        (New-Object System.Drawing.Rectangle $x, $y, $w, $h), [System.Drawing.GraphicsUnit]::Pixel)
    $g.Dispose()
    $crop.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $crop.Dispose()
}
function Mean-Diff([string]$pathA, [string]$pathB, [int]$x0, [int]$y0, [int]$x1, [int]$y1) {
    $a = [System.Drawing.Bitmap]::FromFile($pathA)
    $b = [System.Drawing.Bitmap]::FromFile($pathB)
    $sum = 0.0; $n = 0
    for ($y = $y0; $y -lt $y1; $y += 2) {
        for ($x = $x0; $x -lt $x1; $x += 2) {
            if ($x -lt 0 -or $y -lt 0 -or $x -ge $a.Width -or $y -ge $a.Height -or $x -ge $b.Width -or $y -ge $b.Height) { continue }
            $pa = $a.GetPixel($x, $y); $pb = $b.GetPixel($x, $y)
            $sum += [Math]::Abs($pa.R - $pb.R) + [Math]::Abs($pa.G - $pb.G) + [Math]::Abs($pa.B - $pb.B)
            $n += 3
        }
    }
    $a.Dispose(); $b.Dispose()
    if ($n -eq 0) { return 999.0 }
    return $sum / $n
}
function Dark-Count([System.Drawing.Bitmap]$bmp, [int]$x0, [int]$y0, [int]$x1, [int]$y1, [int]$threshold = 190) {
    $n = 0
    for ($y = [Math]::Max(0, $y0); $y -lt [Math]::Min($bmp.Height, $y1); $y += 2) {
        for ($x = [Math]::Max(0, $x0); $x -lt [Math]::Min($bmp.Width, $x1); $x += 2) {
            $p = $bmp.GetPixel($x, $y)
            if ((0.299 * $p.R + 0.587 * $p.G + 0.114 * $p.B) -lt $threshold) { $n++ }
        }
    }
    return $n
}
function Red-Count([System.Drawing.Bitmap]$bmp, [int]$x0, [int]$y0, [int]$x1, [int]$y1) {
    $n = 0
    for ($y = [Math]::Max(0, $y0); $y -lt [Math]::Min($bmp.Height, $y1); $y += 1) {
        for ($x = [Math]::Max(0, $x0); $x -lt [Math]::Min($bmp.Width, $x1); $x += 1) {
            $p = $bmp.GetPixel($x, $y)
            if ($p.R -ge 150 -and $p.G -le 90 -and $p.B -le 80) { $n++ }
        }
    }
    return $n
}

function Run-Demo([string]$exe, [string]$className, [string]$tag, [bool]$frameless) {
    $tracePath = Join-Path $OutDir ("{0}_window_trace.txt" -f $tag)
    Remove-Item -LiteralPath $tracePath -ErrorAction SilentlyContinue
    $env:FUSION_WINDOW_TRACE_LOG = $tracePath
    $proc = Start-Process -FilePath $exe -PassThru
    $hwnd = [IntPtr]::Zero
    try {
        for ($i = 0; $i -lt 80; $i++) {
            Start-Sleep -Milliseconds 100
            $hwnd = Find-Window $proc.Id $className
            if ($hwnd -ne [IntPtr]::Zero) { break }
        }
        if ($hwnd -eq [IntPtr]::Zero) { throw "$tag window not found" }
        $fg = $false
        for ($i = 0; $i -lt 20; $i++) {
            if (ForceForeground $hwnd) { $fg = $true; break }
            Start-Sleep -Milliseconds 150
        }
        if (-not $fg) { throw "$tag window cannot reach foreground" }
        # 让 demo 在顶层（不移动/不缩放），否则 DSH GUI 可能盖住截图；与模板探针一致。
        [void][CF]::SetWindowPos($hwnd, [IntPtr](-1), 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0010)
        Start-Sleep -Milliseconds 350
        $co = [CF+POINT]::new(); [void][CF]::ClientToScreen($hwnd, [ref]$co)
        $cl = [CF+RECT]::new(); [void][CF]::GetClientRect($hwnd, [ref]$cl)
        $dpi = [CF]::GetDpiForWindow($hwnd)
        $scale = $dpi / 96.0
        $capPx = [int][Math]::Round(28.0 * $scale)
        $btnW = [int][Math]::Round([CF]::GetSystemMetricsForDpi(30, $dpi))   # SM_CXSIZE

        # 1) title state: pointer in content area.
        [void][CF]::SetCursorPos($co.X + 500, $co.Y + $capPx + 300)
        Start-Sleep -Milliseconds 900
        $title = Capture-ExtendedScreen $hwnd
        $clientOffsetY = $co.Y - $title.Rect.Top
        $titlePath = Join-Path $OutDir ("{0}_title_full.png" -f $tag)
        $title.Bitmap.Save($titlePath, [System.Drawing.Imaging.ImageFormat]::Png)
        $bandX = ($co.X - $title.Rect.Left) + 2
        $bandY = ($co.Y - $title.Rect.Top) + 2
        $cropW = $cl.Right
        $cropH = $capPx + 4
        $titleCrop = Join-Path $OutDir ("{0}_title_band.png" -f $tag)
        $menuCrop = Join-Path $OutDir ("{0}_menu_band.png" -f $tag)
        Save-Crop $title.Bitmap $titleCrop $bandX $bandY $cropW $cropH

        # 2) menu state: pointer in the menu region over the first item.
        [void][CF]::SetCursorPos($co.X + [int](30 * $scale), $co.Y + [int]($capPx / 2))
        Start-Sleep -Milliseconds 900
        $menu = Capture-ExtendedScreen $hwnd
        $menuPath = Join-Path $OutDir ("{0}_menu_full.png" -f $tag)
        $menu.Bitmap.Save($menuPath, [System.Drawing.Imaging.ImageFormat]::Png)
        $menuBandX = ($co.X - $menu.Rect.Left) + 2
        $menuBandY = ($co.Y - $menu.Rect.Top) + 2
        Save-Crop $menu.Bitmap $menuCrop $menuBandX $menuBandY $cropW $cropH
        $dualDiff = Mean-Diff $titleCrop $menuCrop 0 0 $cropW ($capPx - 2)

        # 3) three buttons: Chrome = DWM glyphs; Frameless = self-drawn glyphs + close hover red.
        $glyphs = @(0, 0, 0)
        $closeRed = 0
        if (-not $frameless) {
            $btns = [CF+RECT]::new()
            $hr = [CF]::DwmGetWindowAttribute($hwnd, 5, [ref]$btns, 16)
            if ($hr -eq 0 -and $btns.Right -gt $btns.Left) {
                $bw = [int](($btns.Right - $btns.Left) / 3)
                # DWMWA_CAPTION_BUTTON_BOUNDS 以窗口左上角为原点；截图以 ext 左上角为原点。
                $offX = $title.WindowRect.Left - $title.Rect.Left
                $offY = $title.WindowRect.Top - $title.Rect.Top
                for ($k = 0; $k -lt 3; $k++) {
                    $gx0 = $offX + $btns.Left + $bw * $k + 6
                    $gx1 = $offX + $btns.Left + $bw * ($k + 1) - 6
                    $gy0 = $offY + $btns.Top + 6
                    $gy1 = $offY + $btns.Bottom - 6
                    $glyphs[$k] = Dark-Count $title.Bitmap $gx0 $gy0 $gx1 $gy1 190
                }
            }
        }
        else {
            $buttonsLeft = $cl.Right - $btnW * 3
            for ($k = 0; $k -lt 3; $k++) {
                $gx0 = ($co.X - $title.Rect.Left) + $buttonsLeft + $btnW * $k + 6
                $gx1 = ($co.X - $title.Rect.Left) + $buttonsLeft + $btnW * ($k + 1) - 6
                $glyphs[$k] = Dark-Count $title.Bitmap $gx0 ($bandY + 6) $gx1 ($bandY + $capPx - 6) 190
            }
            [void][CF]::SetCursorPos($co.X + $cl.Right - [int]($btnW / 2), $co.Y + [int]($capPx / 2))
            Start-Sleep -Milliseconds 600
            $hover = Capture-ExtendedScreen $hwnd
            $hx0 = ($co.X - $hover.Rect.Left) + $cl.Right - $btnW + 6
            $hx1 = ($co.X - $hover.Rect.Left) + $cl.Right - 6
            $closeRed = Red-Count $hover.Bitmap $hx0 ($bandY + 6) $hx1 ($bandY + $capPx - 6)
            $hover.Bitmap.Dispose()
        }

        # 4) idle 3s CPU (cursor outside the window).
        [void][CF]::SetCursorPos(20, 20)
        Start-Sleep -Milliseconds 2500
        $proc.Refresh()
        $cpu0 = $proc.TotalProcessorTime
        Start-Sleep -Milliseconds 3000
        $proc.Refresh()
        $cpu1 = $proc.TotalProcessorTime
        $idleMs = [int][Math]::Round(($cpu1 - $cpu0).TotalMilliseconds)

        # 5) close <2s / exit=0.
        $sw = [Diagnostics.Stopwatch]::StartNew()
        [void][CF]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
        $closed = $proc.WaitForExit(2000)
        $closeMs = [int]$sw.ElapsedMilliseconds
        if (-not $closed) { $proc.Kill(); $proc.WaitForExit(1000) | Out-Null }
        $exitCode = if ($proc.HasExited) { $proc.ExitCode } else { -1 }
        $hwnd = [IntPtr]::Zero
        $trace = Get-Content -Raw -LiteralPath $tracePath -ErrorAction SilentlyContinue
        $windowAtDecorator = if ($trace -match 'apply chrome' -and $trace -match 'ensure window') { 1 } else { 0 }
        $ensureCount = ([regex]::Matches($trace, 'ensure window')).Count
        $runNoCreate = if ($ensureCount -eq 1) { 1 } else { 0 }
        Remove-Item Env:FUSION_WINDOW_TRACE_LOG -ErrorAction SilentlyContinue

        # 6) composite: title band on top, menu band below.
        $composite = New-Object System.Drawing.Bitmap $cropW, ($cropH * 2 + 2)
        $gc = [System.Drawing.Graphics]::FromImage($composite)
        $tc = [System.Drawing.Bitmap]::FromFile($titleCrop)
        $mc = [System.Drawing.Bitmap]::FromFile($menuCrop)
        $gc.DrawImage($tc, 0, 0, $cropW, $cropH)
        $gc.FillRectangle([System.Drawing.Brushes]::Black, 0, $cropH, $cropW, 2)
        $gc.DrawImage($mc, 0, ($cropH + 2), $cropW, $cropH)
        $gc.Dispose(); $tc.Dispose(); $mc.Dispose()
        $compositePath = Join-Path $OutDir ("{0}_demo.png" -f $tag)
        $composite.Save($compositePath, [System.Drawing.Imaging.ImageFormat]::Png)
        $composite.Dispose()
        $title.Bitmap.Dispose(); $menu.Bitmap.Dispose()

        return @{
            Found = 1; DualDiff = $dualDiff; Glyphs = $glyphs; CloseRed = $closeRed
            IdleMs = $idleMs; CloseMs = $closeMs; ExitCode = $exitCode; Closed = $closed
            Composite = $compositePath; TitleFull = $titlePath; MenuFull = $menuPath
            Dpi = $dpi; ClientOffsetY = $clientOffsetY
            WindowAtDecorator = $windowAtDecorator; RunNoCreate = $runNoCreate
        }
    }
    finally {
        if ($hwnd -ne [IntPtr]::Zero) { [void][CF]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }
        Start-Sleep -Milliseconds 500
        if (-not $proc.HasExited) { $proc.Kill(); $proc.WaitForExit(1000) | Out-Null }
    }
}

function Run-Plain([string]$exe, [string]$tag) {
    $proc = Start-Process -FilePath $exe -PassThru
    $hwnd = [IntPtr]::Zero
    try {
        for ($i = 0; $i -lt 80; $i++) {
            Start-Sleep -Milliseconds 100
            $hwnd = Find-Window $proc.Id ''
            if ($hwnd -ne [IntPtr]::Zero) { break }
        }
        if ($hwnd -eq [IntPtr]::Zero) { throw 'plain demo window not found' }
        $fg = $false
        for ($i = 0; $i -lt 20; $i++) {
            if (ForceForeground $hwnd) { $fg = $true; break }
            Start-Sleep -Milliseconds 150
        }
        if (-not $fg) { throw 'plain demo cannot reach foreground' }
        [void][CF]::SetWindowPos($hwnd, [IntPtr](-1), 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0010)
        Start-Sleep -Milliseconds 350
        $co = [CF+POINT]::new(); [void][CF]::ClientToScreen($hwnd, [ref]$co)
        $dpi = [CF]::GetDpiForWindow($hwnd)
        $scale = $dpi / 96.0
        $capPx = [int][Math]::Round(28.0 * $scale)
        [void][CF]::SetCursorPos($co.X + 500, $co.Y + $capPx + 300)
        Start-Sleep -Milliseconds 900
        $shot = Capture-ExtendedScreen $hwnd
        $shotPath = Join-Path $OutDir ("{0}_demo.png" -f $tag)
        $shot.Bitmap.Save($shotPath, [System.Drawing.Imaging.ImageFormat]::Png)
        $clientOffsetY = $co.Y - $shot.Rect.Top
        [void][CF]::SetCursorPos(20, 20)
        Start-Sleep -Milliseconds 2500
        $proc.Refresh(); $cpu0 = $proc.TotalProcessorTime
        Start-Sleep -Milliseconds 3000
        $proc.Refresh(); $cpu1 = $proc.TotalProcessorTime
        $idleMs = [int][Math]::Round(($cpu1 - $cpu0).TotalMilliseconds)
        $sw = [Diagnostics.Stopwatch]::StartNew()
        [void][CF]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
        $closed = $proc.WaitForExit(2000)
        $closeMs = [int]$sw.ElapsedMilliseconds
        if (-not $closed) { $proc.Kill(); $proc.WaitForExit(1000) | Out-Null }
        $exitCode = if ($proc.HasExited) { $proc.ExitCode } else { -1 }
        $shot.Bitmap.Dispose()
        $hwnd = [IntPtr]::Zero
        return @{ Found = 1; ClientOffsetY = $clientOffsetY; CapPx = $capPx; IdleMs = $idleMs
            CloseMs = $closeMs; ExitCode = $exitCode; Closed = $closed; Shot = $shotPath }
    }
    finally {
        if ($hwnd -ne [IntPtr]::Zero) { [void][CF]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }
        Start-Sleep -Milliseconds 500
        if (-not $proc.HasExited) { $proc.Kill(); $proc.WaitForExit(1000) | Out-Null }
    }
}

$chrome = Run-Demo $ChromeExe '' 'chrome' $false
$frameless = Run-Demo $FramelessExe '' 'frameless' $true
$plain = Run-Plain $PlainExe 'plain'

# ---- source checks: pipe usage / app-first / config freedom / menus via app ----
$chromeSrc = Get-Content -Raw -Encoding UTF8 'D:\contribute\fusion_window\examples\chrome_window_demo.cpp'
$frameSrc = Get-Content -Raw -Encoding UTF8 'D:\contribute\fusion_window\examples\frameless_window_demo.cpp'
$pipeOp = if ($chromeSrc -match '\|\s*ui::ChromeWindow' -and $frameSrc -match '\|\s*ui::FramelessWindow') { 1 } else { 0 }
$appFirst = if ($chromeSrc -match 'ui::App app\(config, hooks\)' -and $frameSrc -match 'ui::App app\(config, hooks\)') { 1 } else { 0 }
$menusViaApp = if ($chromeSrc -match 'app\.menus\s*=' -and $frameSrc -match 'app\.menus\s*=') { 1 } else { 0 }
$titleViaConfig = if ($chromeSrc -match 'config\.title\s*=' -and $frameSrc -match 'config\.title\s*=') { 1 } else { 0 }
$noOptionsArg = if ($chromeSrc -notmatch 'ChromeWindow\s*\(' -and $frameSrc -notmatch 'FramelessWindow\s*\(') { 1 } else { 0 }
$configFreedom = if ($chromeSrc -match 'hooks\.onFrame' -and $frameSrc -match 'hooks\.onFrame' -and $frameSrc -match 'hooks\.hostViewport') { 1 } else { 0 }
$configLineCount = [regex]::Matches($chromeSrc + "`n" + $frameSrc, '(?m)^\s*config\.[A-Za-z]').Count
$minimalConfig = if ($configLineCount -le 5) { 1 } else { 0 }
$defaultsCover = if (($chromeSrc + $frameSrc) -notmatch 'config\.(resizable|manageTextService|noRedirectionBitmap|logicalWidth|logicalHeight|className|clearColor)') { 1 } else { 0 }
$chromeHeader = Get-Content -Raw -Encoding UTF8 'D:\contribute\fusion_window\include\ui\chrome_window.hpp'
$frameHeader = Get-Content -Raw -Encoding UTF8 'D:\contribute\fusion_window\include\ui\frameless_window.hpp'
$decoratorOverrides = if ($chromeHeader -match 'ApplyChrome\(ChromeMode::System\)' -and $frameHeader -match 'ApplyChrome\(ChromeMode::Frameless\)') { 1 } else { 0 }
$plainSrc = Get-Content -Raw -Encoding UTF8 'D:\contribute\fusion_window\examples\plain_app_demo.cpp'
$decoratorOptional = if ($plain.Found -eq 1 -and $plain.ClientOffsetY -gt 10 -and $plain.ExitCode -eq 0 -and $plainSrc -notmatch '\|\s*ui::') { 1 } else { 0 }
$defaultAppUnchanged = if ($plain.Found -eq 1 -and $plain.ExitCode -eq 0 -and $plain.ClientOffsetY -gt 10 -and $plain.IdleMs -le 30 -and $plain.CloseMs -lt 2000) { 1 } else { 0 }
$singleRow = if ($chrome.ClientOffsetY -le 2 -and $frameless.ClientOffsetY -le 2) { 1 } else { 0 }
$nativeCaptionGone = $singleRow
$windowAtDecorator = if ($chrome.WindowAtDecorator -eq 1 -and $frameless.WindowAtDecorator -eq 1) { 1 } else { 0 }
$runNoCreate = if ($chrome.RunNoCreate -eq 1 -and $frameless.RunNoCreate -eq 1) { 1 } else { 0 }
$createdAfterDecorator = $windowAtDecorator
$lazyBuild = if ($windowAtDecorator -eq 1 -and $runNoCreate -eq 1) { 1 } else { 0 }
$contentCustom = if ($chromeSrc -match 'Add<ui::TextInput>' -and $chromeSrc -match 'Add<ui::Button>' -and $chromeSrc -match 'Add<ui::ProgressBar>' -and $chromeSrc -notmatch 'Add<ui::Canvas>' -and $frameSrc -match 'Add<ui::TextInput>' -and $frameSrc -match 'Add<ui::Button>' -and $frameSrc -match 'Add<ui::ProgressBar>' -and $frameSrc -notmatch 'Add<ui::Canvas>') { 1 } else { 0 }
$rootSpec = if ($chromeSrc -match 'app\.Root\(ui::Column\{' -and $frameSrc -match 'app\.Root\(ui::Column\{') { 1 } else { 0 }
$seamless = if ($chromeSrc -match 'form\.Add<' -and $frameSrc -match 'form\.Add<' -and $chromeSrc -notmatch 'win\.Root\s*\(' -and $frameSrc -notmatch 'win\.Root\s*\(') { 1 } else { 0 }

$dwmButtons = if ($chrome.Glyphs[0] -ge 4 -and $chrome.Glyphs[1] -ge 4 -and $chrome.Glyphs[2] -ge 4) { 1 } else { 0 }
$customButtons = if ($frameless.Glyphs[0] -ge 4 -and $frameless.Glyphs[1] -ge 4 -and $frameless.Glyphs[2] -ge 4 -and $frameless.CloseRed -ge 100) { 1 } else { 0 }
$dualState = if ($chrome.DualDiff -gt 2.0 -and $frameless.DualDiff -gt 2.0) { 1 } else { 0 }
$close = if ($chrome.Closed -and $chrome.ExitCode -eq 0 -and $chrome.CloseMs -lt 2000 -and $frameless.Closed -and $frameless.ExitCode -eq 0 -and $frameless.CloseMs -lt 2000) { 0 } else { 1 }
$pass = 0
if ($chrome.Found -eq 1 -and $frameless.Found -eq 1 -and $pipeOp -eq 1 -and $appFirst -eq 1 -and $configFreedom -eq 1 -and $menusViaApp -eq 1 -and $titleViaConfig -eq 1 -and $noOptionsArg -eq 1 -and $contentCustom -eq 1 -and $dualState -eq 1 -and $dwmButtons -eq 1 -and $customButtons -eq 1 -and $close -eq 0 -and $rootSpec -eq 1 -and $seamless -eq 1 -and $minimalConfig -eq 1 -and $defaultsCover -eq 1 -and $decoratorOverrides -eq 1 -and $lazyBuild -eq 1 -and $singleRow -eq 1 -and $nativeCaptionGone -eq 1 -and $createdAfterDecorator -eq 1 -and $windowAtDecorator -eq 1 -and $runNoCreate -eq 1 -and $decoratorOptional -eq 1 -and $defaultAppUnchanged -eq 1 -and $chrome.IdleMs -le 30 -and $frameless.IdleMs -le 30) { $pass = 1 }

$main = ("chrome_facade chrome={0} frameless={1} pipeOp={2} appFirst={3} configFreedom={4} menusViaApp={5} titleViaConfig={6} noOptionsArg={7} contentCustom={8} dualState={9} dwmButtons={10} customButtons={11} close={12} pass={13} rootSpec={14} seamlessAppRoot={15} minimalConfig={16} defaultsCover={17} decoratorOverrides={18} lazyBuild={19} singleRow={20} nativeCaptionGone={21} createdAfterDecorator={22} windowAtDecorator={23} runNoCreate={24} decoratorOptional={25} defaultAppUnchanged={26}" -f
    $chrome.Found, $frameless.Found, $pipeOp, $appFirst, $configFreedom, $menusViaApp, $titleViaConfig,
    $noOptionsArg, $contentCustom, $dualState, $dwmButtons, $customButtons, $close, $pass, $rootSpec, $seamless,
    $minimalConfig, $defaultsCover, $decoratorOverrides, $lazyBuild, $singleRow, $nativeCaptionGone,
    $createdAfterDecorator, $windowAtDecorator, $runNoCreate, $decoratorOptional, $defaultAppUnchanged)
$detail = @(
    $main,
    ("# shots: chrome={0} frameless={1}" -f $chrome.Composite, $frameless.Composite),
    ("# chrome: dpi={0} dualDiff={1:N2} glyphs={2}/{3}/{4} idleMs={5} closeMs={6} exit={7}" -f
        $chrome.Dpi, $chrome.DualDiff, $chrome.Glyphs[0], $chrome.Glyphs[1], $chrome.Glyphs[2],
        $chrome.IdleMs, $chrome.CloseMs, $chrome.ExitCode),
    ("# frameless: dpi={0} dualDiff={1:N2} glyphs={2}/{3}/{4} closeRedPx={5} idleMs={6} closeMs={7} exit={8}" -f
        $frameless.Dpi, $frameless.DualDiff, $frameless.Glyphs[0], $frameless.Glyphs[1], $frameless.Glyphs[2],
        $frameless.CloseRed, $frameless.IdleMs, $frameless.CloseMs, $frameless.ExitCode),
    ("# source: pipeOp={0} appFirst={1} configFreedom={2} menusViaApp={3} titleViaConfig={4} noOptionsArg={5} contentCustom={6} rootSpec={7} seamlessAppRoot={8} minimalConfig={9} defaultsCover={10} decoratorOverrides={11} configLines={12}" -f
        $pipeOp, $appFirst, $configFreedom, $menusViaApp, $titleViaConfig, $noOptionsArg, $contentCustom, $rootSpec, $seamless,
        $minimalConfig, $defaultsCover, $decoratorOverrides, $configLineCount),
    ("# full shots: chromeTitle={0} chromeMenu={1} framelessTitle={2} framelessMenu={3} plain={4}" -f
        $chrome.TitleFull, $chrome.MenuFull, $frameless.TitleFull, $frameless.MenuFull, $plain.Shot),
    ("# lazy: chromeOffsetY={0} framelessOffsetY={1} plainOffsetY={2} windowAtDecorator={3}/{4} runNoCreate={5}/{6} plainIdleMs={7} plainCloseMs={8} plainExit={9}" -f
        $chrome.ClientOffsetY, $frameless.ClientOffsetY, $plain.ClientOffsetY,
        $chrome.WindowAtDecorator, $frameless.WindowAtDecorator, $chrome.RunNoCreate, $frameless.RunNoCreate,
        $plain.IdleMs, $plain.CloseMs, $plain.ExitCode)
)
$detail | Set-Content -LiteralPath $OutTxt -Encoding UTF8
Write-Output $main
Write-Output ("shots={0} | {1}" -f $chrome.Composite, $frameless.Composite)
Write-Output ("chrome dual={0:N2} glyphs={1}/{2}/{3} idle={4}ms close={5}ms exit={6}" -f
    $chrome.DualDiff, $chrome.Glyphs[0], $chrome.Glyphs[1], $chrome.Glyphs[2], $chrome.IdleMs, $chrome.CloseMs, $chrome.ExitCode)
Write-Output ("frameless dual={0:N2} glyphs={1}/{2}/{3} closeRed={4}px idle={5}ms close={6}ms exit={7}" -f
    $frameless.DualDiff, $frameless.Glyphs[0], $frameless.Glyphs[1], $frameless.Glyphs[2], $frameless.CloseRed, $frameless.IdleMs, $frameless.CloseMs, $frameless.ExitCode)
if ($pass -ne 1) { exit 1 }