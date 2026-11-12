param(
    [string]$RefExe = 'D:\contribute\fusion_window\build\Release\ui_menu_test.exe',
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_caption_canvas.exe',
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\template',
    [string]$OutTxt = 'D:\contribute\fusion_window\artifacts\selftest\template_icon.txt'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class TI {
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
 [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
 [DllImport("user32.dll")] public static extern int GetSystemMetricsForDpi(int i, uint d);
 public delegate bool EnumProc(IntPtr h, IntPtr p);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
 [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
}
"@
[void][TI]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
New-Item -ItemType Directory -Force -Path (Split-Path $OutTxt) | Out-Null

$script:FindPid = 0
function ForceForeground([IntPtr]$hwnd) {
    if ([TI]::GetForegroundWindow() -eq $hwnd) { return $true }
    $fg = [TI]::GetForegroundWindow()
    [uint32]$fgPid = 0
    $fgThread = [TI]::GetWindowThreadProcessId($fg, [ref]$fgPid)
    $myThread = [TI]::GetCurrentThreadId()
    [void][TI]::AttachThreadInput($myThread, $fgThread, $true)
    [void][TI]::BringWindowToTop($hwnd)
    [void][TI]::SetForegroundWindow($hwnd)
    [void][TI]::SetFocus($hwnd)
    [void][TI]::AttachThreadInput($myThread, $fgThread, $false)
    Start-Sleep -Milliseconds 180
    return ([TI]::GetForegroundWindow() -eq $hwnd)
}
function Find-Window([int]$processId, [string]$className) {
    $script:FindPid = $processId
    $script:Found = [IntPtr]::Zero
    $cb = [TI+EnumProc]{
        param($w, $x)
        [uint32]$q = 0
        [void][TI]::GetWindowThreadProcessId($w, [ref]$q)
        if ($q -eq $script:FindPid -and [TI]::IsWindowVisible($w)) {
            $sb = New-Object System.Text.StringBuilder 256
            [void][TI]::GetClassName($w, $sb, 256)
            if ($sb.ToString() -eq $className) { $script:Found = $w; return $false }
        }
        return $true
    }
    [void][TI]::EnumWindows($cb, [IntPtr]::Zero)
    return $script:Found
}
function Get-CaptionPixels([IntPtr]$hwnd) {
    # 平台 StandardCaptionHeight 在 96dpi 是 28px；不要用
    # DWMWA_CAPTION_BUTTON_BOUNDS 的 bottom-top：最大化时窗口 top=-13，
    # 该矩形会多出 1px，扫描带会伸进内容区把网格当成图标。
    $dpi = [TI]::GetDpiForWindow($hwnd)
    return [int][Math]::Round(28.0 * $dpi / 96.0)
}
# 从 DWMWA_EXTENDED_FRAME_BOUNDS 对应的屏幕像素抓图。PrintWindow 在扩展帧窗口上
# 会把原点放到 WindowRect（比可见左边多 11px @192dpi），不能用于“窗口可见左边”测量。
function Capture-ExtendedScreen([IntPtr]$hwnd) {
    $wr = [TI+RECT]::new()
    [void][TI]::GetWindowRect($hwnd, [ref]$wr)
    $r = [TI+RECT]::new()
    $hr = [TI]::DwmGetWindowAttribute($hwnd, 9, [ref]$r, 16)
    if ($hr -ne 0 -or $r.Right -le $r.Left) { $r = $wr }
    $w = $r.Right - $r.Left
    $h = $r.Bottom - $r.Top
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.Clear([System.Drawing.Color]::Black)
    $srcX = [Math]::Max(0, $r.Left)
    $srcY = [Math]::Max(0, $r.Top)
    $dstX = $srcX - $r.Left
    $dstY = $srcY - $r.Top
    $copyW = [Math]::Min($w - $dstX, [System.Windows.Forms.Screen]::PrimaryScreen.Bounds.Width - $srcX)
    $copyH = [Math]::Min($h - $dstY, [System.Windows.Forms.Screen]::PrimaryScreen.Bounds.Height - $srcY)
    if ($copyW -gt 0 -and $copyH -gt 0) {
        $g.CopyFromScreen($srcX, $srcY, $dstX, $dstY, (New-Object System.Drawing.Size $copyW, $copyH))
    }
    $g.Dispose()
    return @{ Bitmap = $bmp; Rect = $r; WindowRect = $wr; OffsetX = $dstX; OffsetY = $dstY }
}
# offsetX/offsetY = 可见窗口在抓图 bitmap 里的起点（最大化时 EXTENDED_FRAME_BOUNDS
# 可能跑到屏幕外，例如 top=-13；返回值全部换算回“相对窗口可见左边/上边”）。
function Measure-Caption([System.Drawing.Bitmap]$bmp, [int]$capPx, [int]$offsetX, [int]$offsetY) {
    $sampleX = [Math]::Min($bmp.Width - 4, [Math]::Max($offsetX + 600, 4))
    $sampleY = [Math]::Min($bmp.Height - 1, [Math]::Max($offsetY + 10, 2))
    $bg = $bmp.GetPixel($sampleX, $sampleY)
    $y0 = $offsetY + [Math]::Min(12, $capPx - 2)
    # 最大化时客户端 top 与 EXTENDED_FRAME_BOUNDS top 重合（可能在屏幕外 offsetY px），
    # 可见 band 只到图像 y=capPx；再往下就是内容区，不能算进图标。
    $y1 = [Math]::Min($capPx - 3, $bmp.Height - 1)
    $maxX = [Math]::Min($bmp.Width - 1, $offsetX + 220)
    $counts = @{}
    for ($x = $offsetX + 8; $x -le $maxX; $x++) {
        $n = 0
        for ($y = $y0; $y -le $y1; $y++) {
            $p = $bmp.GetPixel($x, $y)
            $d = [Math]::Abs($p.R - $bg.R) + [Math]::Abs($p.G - $bg.G) + [Math]::Abs($p.B - $bg.B)
            if ($d -gt 24) { $n++ }
        }
        $counts[$x] = $n
    }
    $iconLeft = -1
    for ($x = $offsetX + 8; $x -le $maxX; $x++) {
        if ($counts[$x] -ge 2) { $iconLeft = $x; break }
    }
    if ($iconLeft -lt 0) { return $null }
    $iconRight = $iconLeft
    $empty = 0
    for ($x = $iconLeft; $x -le $maxX; $x++) {
        if ($counts[$x] -gt 0) { $iconRight = $x; $empty = 0 }
        else {
            $empty++
            if ($empty -ge 4 -and $x -gt $iconRight + 2) { break }
        }
    }
    $minY = 9999; $maxY = -1
    for ($x = $iconLeft; $x -le $iconRight; $x++) {
        for ($y = $y0; $y -le $y1; $y++) {
            $p = $bmp.GetPixel($x, $y)
            $d = [Math]::Abs($p.R - $bg.R) + [Math]::Abs($p.G - $bg.G) + [Math]::Abs($p.B - $bg.B)
            if ($d -gt 24) {
                if ($y -lt $minY) { $minY = $y }
                if ($y -gt $maxY) { $maxY = $y }
            }
        }
    }
    $titleLeft = -1
    for ($x = $iconRight + 3; $x -le $maxX; $x++) {
        if ($counts[$x] -gt 0) { $titleLeft = $x; break }
    }
    return @{
        Bg = $bg; CapPx = $capPx
        IconLeft = ($iconLeft - $offsetX); IconRight = ($iconRight - $offsetX)
        IconW = ($iconRight - $iconLeft + 1); IconH = ($maxY - $minY + 1)
        IconTop = ($minY - $offsetY); IconBottom = ($maxY - $offsetY)
        TitleLeft = $(if ($titleLeft -ge 0) { $titleLeft - $offsetX } else { -1 })
    }
}
function Save-Crop([System.Drawing.Bitmap]$src, [string]$path, [int]$w, [int]$h) {
    $crop = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($crop)
    $g.DrawImage($src, (New-Object System.Drawing.Rectangle 0, 0, $w, $h),
        (New-Object System.Drawing.Rectangle 0, 0, $w, $h), [System.Drawing.GraphicsUnit]::Pixel)
    $g.Dispose()
    $crop.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $crop.Dispose()
}

$shotRef = Join-Path $OutDir 'ref_menu_caption.png'
$shotTemplate = Join-Path $OutDir 'template_caption.png'
$shotCompare = Join-Path $OutDir 'caption_vs_reference.png'

# ---- 1) 参照：ui_menu_test 的 System 原生 caption（不改它的源码）----
$ref = $null
$refProc = Start-Process -FilePath $RefExe -PassThru
try {
    $refHwnd = [IntPtr]::Zero
    for ($i = 0; $i -lt 80; $i++) {
        Start-Sleep -Milliseconds 100
        $refHwnd = Find-Window $refProc.Id 'FusionUiWindowClass'
        if ($refHwnd -ne [IntPtr]::Zero) { break }
    }
    if ($refHwnd -eq [IntPtr]::Zero) { throw 'reference window (ui_menu_test) not found' }
    $refFg = $false
    for ($i = 0; $i -lt 20; $i++) {
        if (ForceForeground $refHwnd) { $refFg = $true; break }
        Start-Sleep -Milliseconds 150
    }
    if (-not $refFg) { throw 'reference window cannot reach foreground' }
    $refCapPx = Get-CaptionPixels $refHwnd
    $refPos = [TI+RECT]::new()
    [void][TI]::DwmGetWindowAttribute($refHwnd, 9, [ref]$refPos, 16)
    # 指针放到窗口下方，避免 hover 影响 caption。
    [void][TI]::SetCursorPos($refPos.Left + 220, $refPos.Bottom + 80)
    Start-Sleep -Milliseconds 900
    $refShot = Capture-ExtendedScreen $refHwnd
    $refShot.Bitmap.Save((Join-Path $OutDir 'ref_full.png'), [System.Drawing.Imaging.ImageFormat]::Png)
    $ref = Measure-Caption $refShot.Bitmap $refCapPx $refShot.OffsetX $refShot.OffsetY
    if ($null -eq $ref) { throw 'reference icon not found' }
    Save-Crop $refShot.Bitmap $shotRef ([Math]::Min(760, $refShot.Bitmap.Width)) ($refCapPx + 6)
    $refDpi = [TI]::GetDpiForWindow($refHwnd)
    $refShot.Bitmap.Dispose()
}
finally {
    if ($refHwnd -ne [IntPtr]::Zero) { [void][TI]::PostMessage($refHwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }
    Start-Sleep -Milliseconds 700
    if (-not $refProc.HasExited) { $refProc.Kill(); $refProc.WaitForExit(1000) | Out-Null }
}

# ---- 2) 模板：标题态（指针在内容区，不在 band）----
$tplProc = Start-Process -FilePath $Exe -PassThru
$tplHwnd = [IntPtr]::Zero
try {
    for ($i = 0; $i -lt 80; $i++) {
        Start-Sleep -Milliseconds 100
        $tplHwnd = Find-Window $tplProc.Id 'FusionCaptionCanvasTemplate'
        if ($tplHwnd -ne [IntPtr]::Zero) { break }
    }
    if ($tplHwnd -eq [IntPtr]::Zero) { throw 'template window not found' }
    if (-not (ForceForeground $tplHwnd)) { throw 'template window cannot reach foreground' }
    $tplCapPx = Get-CaptionPixels $tplHwnd
    $co = [TI+POINT]::new()
    [void][TI]::ClientToScreen($tplHwnd, [ref]$co)
    [void][TI]::SetCursorPos($co.X + 400, $co.Y + 400)
    Start-Sleep -Milliseconds 900
    $tplShot = Capture-ExtendedScreen $tplHwnd
    $tpl = Measure-Caption $tplShot.Bitmap $tplCapPx $tplShot.OffsetX $tplShot.OffsetY
    if ($null -eq $tpl) { throw 'template icon not found' }
    $tplClientIcon = ($tplShot.Rect.Left + $tpl.IconLeft) - $co.X
    $tplClientTitle = ($tplShot.Rect.Left + $tpl.TitleLeft) - $co.X
    Save-Crop $tplShot.Bitmap $shotTemplate ([Math]::Min(760, $tplShot.Bitmap.Width)) ($tplCapPx + 6)
    $tplDpi = [TI]::GetDpiForWindow($tplHwnd)

    # 对照图：上 = ui_menu_test 原生 caption，下 = 模板 caption（都从窗口可见左边开始）。
    $cropW = 760
    $cropH = $tplCapPx + 6
    $cmp = New-Object System.Drawing.Bitmap $cropW, ($cropH * 2 + 2)
    $gc = [System.Drawing.Graphics]::FromImage($cmp)
    $refBmp = [System.Drawing.Bitmap]::FromFile($shotRef)
    $tplBmp = [System.Drawing.Bitmap]::FromFile($shotTemplate)
    $gc.DrawImage($refBmp, 0, 0, $cropW, $cropH)
    $gc.FillRectangle([System.Drawing.Brushes]::Black, 0, $cropH, $cropW, 2)
    $gc.DrawImage($tplBmp, 0, ($cropH + 2), $cropW, $cropH)
    $gc.Dispose()
    $refBmp.Dispose(); $tplBmp.Dispose()
    $cmp.Save($shotCompare, [System.Drawing.Imaging.ImageFormat]::Png)
    $cmp.Dispose()

    # HICON：窗口确实挂着图标句柄（band 里是否画它由像素尺寸证明）。
    $hicon = if ([TI]::SendMessage($tplHwnd, 0x007F, [IntPtr]0, [IntPtr]0) -ne [IntPtr]::Zero) { 1 } else { 0 }
    # 图标命中：同一物理像素矩形必须返回 HTSYSMENU（单击开系统菜单/双击交 DefWindowProc）。
    $hitX = $tplShot.Rect.Left + $tpl.IconLeft + [int]($tpl.IconW / 2)
    $hitY = $tplShot.Rect.Top + $tpl.IconTop + [int]($tpl.IconH / 2)
    $hitLParam = [IntPtr]((($hitY -band 0xFFFF) -shl 16) -bor ($hitX -band 0xFFFF))
    $hitResult = [TI]::SendMessage($tplHwnd, 0x0084, [IntPtr]::Zero, $hitLParam)
    $hitSysMenu = if ($hitResult -eq 3) { 1 } else { 0 }

    # 静止 3s CPU（外部 TotalProcessorTime 采样）。
    [void][TI]::SetCursorPos(20, 20)
    Start-Sleep -Milliseconds 2000
    $tplProc.Refresh()
    $cpu0 = $tplProc.TotalProcessorTime
    Start-Sleep -Milliseconds 3000
    $tplProc.Refresh()
    $cpu1 = $tplProc.TotalProcessorTime
    $idleMs = [int][Math]::Round(($cpu1 - $cpu0).TotalMilliseconds)

    # 关闭 <2s、exit=0。
    $sw = [Diagnostics.Stopwatch]::StartNew()
    [void][TI]::PostMessage($tplHwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    $closed = $tplProc.WaitForExit(2000)
    $closeMs = [int]$sw.ElapsedMilliseconds
    if (-not $closed) { $tplProc.Kill(); $tplProc.WaitForExit(1000) | Out-Null }
    $exitCode = if ($tplProc.HasExited) { $tplProc.ExitCode } else { -1 }
    $tplShot.Bitmap.Dispose()
    $tplHwnd = [IntPtr]::Zero
}
finally {
    if ($tplHwnd -ne [IntPtr]::Zero) { [void][TI]::PostMessage($tplHwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }
    Start-Sleep -Milliseconds 500
    if (-not $tplProc.HasExited) { $tplProc.Kill(); $tplProc.WaitForExit(1000) | Out-Null }
}

# ---- 3) 最大化启动（应用侧 env，脚本不碰窗口状态；R6）----
$maxIconLeft = -1; $maxTitleLeft = -1; $maxPass = 0
$maxClientIcon = -1; $maxClientTitle = -1
$oldMax = $env:FUSION_TEMPLATE_MAXIMIZED
$env:FUSION_TEMPLATE_MAXIMIZED = '1'
# 启动前把指针放在内容区（最大化窗口铺满屏幕；y>caption 即内容区），
# 否则启动瞬间指针在 band 里会把状态带到菜单态。
[void][TI]::SetCursorPos(20, 400)
$maxProc = Start-Process -FilePath $Exe -PassThru
$maxHwnd = [IntPtr]::Zero
try {
    for ($i = 0; $i -lt 80; $i++) {
        Start-Sleep -Milliseconds 100
        $maxHwnd = Find-Window $maxProc.Id 'FusionCaptionCanvasTemplate'
        if ($maxHwnd -ne [IntPtr]::Zero) { break }
    }
    if ($maxHwnd -ne [IntPtr]::Zero) {
        $maxFg = $false
        for ($i = 0; $i -lt 20; $i++) {
            if (ForceForeground $maxHwnd) { $maxFg = $true; break }
            Start-Sleep -Milliseconds 150
        }
        if (-not $maxFg) { throw 'maximized template cannot reach foreground' }
        $co = [TI+POINT]::new()
        [void][TI]::ClientToScreen($maxHwnd, [ref]$co)
        [void][TI]::SetCursorPos($co.X + 400, $co.Y + 400)
        Start-Sleep -Milliseconds 900
        $maxCap = Get-CaptionPixels $maxHwnd
        $maxShot = Capture-ExtendedScreen $maxHwnd
        $maxShot.Bitmap.Save((Join-Path $OutDir 'maximized_caption.png'), [System.Drawing.Imaging.ImageFormat]::Png)
        $maxM = Measure-Caption $maxShot.Bitmap $maxCap $maxShot.OffsetX $maxShot.OffsetY
        if ($null -ne $maxM) {
            $maxIconLeft = $maxM.IconLeft
            $maxTitleLeft = $maxM.TitleLeft
            # 最大化时可见边框 2px 消失，可见坐标会从 15/54 变成 13/52；
            # 不变量是“客户端内坐标”：两种状态都必须是 13/52（与原生 caption 同公式）。
            $maxClientIcon = ($maxShot.Rect.Left + $maxM.IconLeft) - $co.X
            $maxClientTitle = ($maxShot.Rect.Left + $maxM.TitleLeft) - $co.X
            if ([Math]::Abs($maxClientIcon - $tplClientIcon) -le 1 -and [Math]::Abs($maxClientTitle - $tplClientTitle) -le 1) { $maxPass = 1 }
        }
        $maxShot.Bitmap.Dispose()
    }
}
finally {
    if ($maxHwnd -ne [IntPtr]::Zero) { [void][TI]::PostMessage($maxHwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) }
    Start-Sleep -Milliseconds 700
    if (-not $maxProc.HasExited) { $maxProc.Kill(); $maxProc.WaitForExit(1000) | Out-Null }
    if ($null -eq $oldMax) { Remove-Item Env:FUSION_TEMPLATE_MAXIMIZED -ErrorAction SilentlyContinue }
    else { $env:FUSION_TEMPLATE_MAXIMIZED = $oldMax }
}

$iconDelta = [Math]::Abs($tpl.IconLeft - $ref.IconLeft)
$sizeDelta = [Math]::Max([Math]::Abs($tpl.IconW - $ref.IconW), [Math]::Abs($tpl.IconH - $ref.IconH))
$titleDelta = if ($tpl.TitleLeft -ge 0 -and $ref.TitleLeft -ge 0) { [Math]::Abs($tpl.TitleLeft - $ref.TitleLeft) } else { 999 }
$pass = 0
if ($iconDelta -le 1 -and $sizeDelta -le 1 -and $titleDelta -le 1 -and $hicon -eq 1 -and $hitSysMenu -eq 1 -and $maxPass -eq 1 -and $idleMs -le 30 -and $closed -and $exitCode -eq 0 -and $closeMs -lt 2000) { $pass = 1 }

$main = ("template_icon ref=ui_menu_test dpi={0} iconLeft={1} refIconLeft={2} deltaPx={3} iconSize={4}x{5} refIconSize={6}x{7} titleLeft={8} refTitleLeft={9} deltaPx={10} hicon={11} pass={12}" -f
    $tplDpi, $tpl.IconLeft, $ref.IconLeft, $iconDelta, $tpl.IconW, $tpl.IconH, $ref.IconW, $ref.IconH,
    $tpl.TitleLeft, $ref.TitleLeft, $titleDelta, $hicon, $pass)
$detail = @(
    $main,
    ("# bbox: template icon=({0},{1})-({2},{3}) titleLeft={4} | reference icon=({5},{6})-({7},{8}) titleLeft={9}" -f
        $tpl.IconLeft, $tpl.IconTop, $tpl.IconRight, $tpl.IconBottom, $tpl.TitleLeft,
        $ref.IconLeft, $ref.IconTop, $ref.IconRight, $ref.IconBottom, $ref.TitleLeft),
    ("# shot: {0}" -f $shotCompare),
    ("# shots: reference={0} template={1}" -f $shotRef, $shotTemplate),
    ("# maximized: visible iconLeft={0} titleLeft={1}; clientRelative iconLeft={2} titleLeft={3}; restored clientRelative={4}/{5}; pass={6} (app-side FUSION_TEMPLATE_MAXIMIZED=1, script never resizes/maximizes)" -f
        $maxIconLeft, $maxTitleLeft, $maxClientIcon, $maxClientTitle, $tplClientIcon, $tplClientTitle, $maxPass),
    ("# close: exit={0} closeMs={1} idleCpu3sMs={2} (external TotalProcessorTime sample)" -f
        $exitCode, $closeMs, $idleMs),
    ("# hicon: WM_GETICON(ICON_SMALL)={0}; icon is drawn as HICON bitmap, not a font glyph (iconSize matches reference)" -f
        $(if ($hicon -eq 1) { 'non-null' } else { 'null' })),
    ("# hit: WM_NCHITTEST at icon center ({0},{1}) = {2} (HTSYSMENU=3), sysmenu={3}" -f
        $hitX, $hitY, $hitResult, $hitSysMenu),
    ("# note: measurement uses DWMWA_EXTENDED_FRAME_BOUNDS screen pixels; PrintWindow on an extended-frame window starts at WindowRect and would read +11px @192dpi")
)
$detail | Set-Content -LiteralPath $OutTxt -Encoding UTF8
Write-Output $main
Write-Output ("shots={0} | {1} | {2}" -f $shotCompare, $shotRef, $shotTemplate)
Write-Output ("maximized iconLeft={0} titleLeft={1} pass={2}; idleCpu3s={3}ms closeMs={4} exit={5}" -f
    $maxIconLeft, $maxTitleLeft, $maxPass, $idleMs, $closeMs, $exitCode)
if ($pass -ne 1) { exit 1 }