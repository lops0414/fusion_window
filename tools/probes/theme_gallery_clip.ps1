param(
    [string]$Exe = "build\Release\ui_gallery.exe",
    [string]$OutDir = "artifacts\theme"
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -Namespace TG2 -Name E -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
[StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
[DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
[DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
[DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
'@
[TG2.E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$summary = "artifacts\selftest\theme_clip_gallery.txt"
Remove-Item -LiteralPath $summary -Force -ErrorAction SilentlyContinue
Get-ChildItem -Path $OutDir -Filter 'clip_fail_gallery_*.png' -ErrorAction SilentlyContinue | Remove-Item -Force

# Gallery default layout at 200% DPI (from gallery scene trace): right content card in DIP.
$card = @(348.0, 24.0, 1124.0, 671.0)
$scale = 2.0

function Invoke-ClickDip($shotInfo, [IntPtr]$hwnd, [double]$dipX, [double]$dipY) {
    $pt = New-Object TG2.E+POINT
    $pt.x = [int][Math]::Round($dipX * $scale)
    $pt.y = [int][Math]::Round($dipY * $scale)
    [TG2.E]::ClientToScreen($hwnd, [ref]$pt) | Out-Null
    [TG2.E]::SetCursorPos($pt.x, $pt.y) | Out-Null
    Start-Sleep -Milliseconds 60
    [TG2.E]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 40
    [TG2.E]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
}

function Capture-Shot([IntPtr]$hwnd, [string]$name) {
    $wr = New-Object TG2.E+RECT
    [TG2.E]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
    $pt = New-Object TG2.E+POINT
    [TG2.E]::ClientToScreen($hwnd, [ref]$pt) | Out-Null
    $w = $wr.right - $wr.left
    $h = $wr.bottom - $wr.top
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    [TG2.E]::PrintWindow($hwnd, $hdc, 2) | Out-Null
    $g.ReleaseHdc($hdc)
    $g.Dispose()
    $path = Join-Path $OutDir "$name.png"
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $rect = New-Object System.Drawing.Rectangle 0, 0, $bmp.Width, $bmp.Height
    $data = $bmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $bytes = New-Object byte[] ($data.Stride * $data.Height)
    [System.Runtime.InteropServices.Marshal]::Copy($data.Scan0, $bytes, 0, $bytes.Length)
    $bmp.UnlockBits($data)
    $shot = @{}
    $shot.Bitmap = $bmp
    $shot.Path = $path
    $shot.Width = $bmp.Width
    $shot.Height = $bmp.Height
    $shot.Stride = $data.Stride
    $shot.Pixels = $bytes
    $shot.ClientLeft = $pt.x - $wr.left
    $shot.ClientTop = $pt.y - $wr.top
    return $shot
}
function Get-Px($shot, [int]$x, [int]$y) {
    if ($x -lt 0 -or $y -lt 0 -or $x -ge $shot.Width -or $y -ge $shot.Height) { return $null }
    $i = $y * $shot.Stride + $x * 4
    return @($shot.Pixels[$i + 2], $shot.Pixels[$i + 1], $shot.Pixels[$i])
}
function Test-Margins($shot, $cardDip) {
    $x0 = [int][Math]::Round($shot.ClientLeft + ($cardDip[0] - 24.0) * $scale)
    $x1 = [int][Math]::Round($shot.ClientLeft + ($cardDip[0] - 4.0) * $scale)
    $x2 = [int][Math]::Round($shot.ClientLeft + ($cardDip[2] + 4.0) * $scale)
    $x3 = [int][Math]::Round($shot.ClientLeft + ($cardDip[2] + 24.0) * $scale)
    $y0 = [int][Math]::Round($shot.ClientTop + $cardDip[1] * $scale)
    $y1 = [int][Math]::Round($shot.ClientTop + $cardDip[3] * $scale)
    $yb0 = [int][Math]::Round($shot.ClientTop + ($cardDip[3] + 4.0) * $scale)
    $yb1 = [int][Math]::Round($shot.ClientTop + ($cardDip[3] + 24.0) * $scale)
    # Window background: middle of the gap left of the content card (always page background).
    $bgX = [int][Math]::Round($shot.ClientLeft + ($cardDip[0] - 16.0) * $scale)
    $bgY = [int][Math]::Round($shot.ClientTop + (($cardDip[1] + $cardDip[3]) / 2.0) * $scale)
    $bgpx = Get-Px $shot $bgX $bgY
    if ($null -eq $bgpx) { return @{ Bad = 0; Checked = 0 } }
    $bg = $bgpx
    $bad = 0
    $checked = 0
    foreach ($range in @(@($x0, $x1), @($x2, $x3))) {
        for ($y = $y0; $y -lt $y1; $y += 2) {
            for ($x = $range[0]; $x -lt $range[1]; $x += 2) {
                $px = Get-Px $shot $x $y
                if ($null -eq $px) { continue }
                $checked++
                $d = [Math]::Max([Math]::Abs($px[0] - $bg[0]), [Math]::Max([Math]::Abs($px[1] - $bg[1]), [Math]::Abs($px[2] - $bg[2])))
                if ($d -gt 32) { $bad++ }
            }
        }
    }
    for ($y = $yb0; $y -lt $yb1 -and $y -lt $shot.Height; $y += 2) {
        for ($x = $x0; $x -lt $x3; $x += 2) {
            $px = Get-Px $shot $x $y
            if ($null -eq $px) { continue }
            $checked++
            $d = [Math]::Max([Math]::Abs($px[0] - $bg[0]), [Math]::Max([Math]::Abs($px[1] - $bg[1]), [Math]::Abs($px[2] - $bg[2])))
            if ($d -gt 32) { $bad++ }
        }
    }
    return @{ Bad = $bad; Checked = $checked }
}

$p = Start-Process -FilePath (Resolve-Path $Exe).Path -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "gallery exited early" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
}
if ($h -eq [IntPtr]::Zero) { throw "window not found" }
[TG2.E]::SetForegroundWindow($h) | Out-Null
[TG2.E]::SetCursorPos(8, 8) | Out-Null
Start-Sleep -Milliseconds 2500
if ([TG2.E]::GetForegroundWindow() -ne $h) { $p.Kill(); throw "gallery not foreground" }

$themeKeys = @(0x75, 0x74, 0x77, 0x76)   # F6 Dark, F5 Light, F8 Brand, F7 System
$scrollKeys = @(0x78, 0x79, 0x7A)        # F9 25%, F10 50%, F11 100%
$totalBad = 0
$checked = 0
$toggles = 0
$failures = New-Object System.Collections.Generic.List[string]
for ($toggle = 1; $toggle -le 20; $toggle++) {
    [TG2.E]::PostMessageW($h, 0x0100, [IntPtr]$themeKeys[($toggle - 1) % 4], [IntPtr]0) | Out-Null
    Start-Sleep -Milliseconds 260
    # 切一页（Home / All samples / Collections / Media）：让归档静态段参与，
    # 主题失效后若旧段带旧 clip 被复用，就会越界。
    $pageY = @(240.0, 312.0, 360.0, 456.0)[($toggle - 1) % 4]
    Invoke-ClickDip $null $h 150.0 $pageY
    [TG2.E]::SetCursorPos(8, 8) | Out-Null
    Start-Sleep -Milliseconds 320
    $toggles = $toggle
    foreach ($index in 1, 2, 3) {
        [TG2.E]::PostMessageW($h, 0x0100, [IntPtr]$scrollKeys[$index - 1], [IntPtr]0) | Out-Null
        Start-Sleep -Milliseconds 240
        $shot = Capture-Shot $h ("gallery_clip_{0:D2}_{1}" -f $toggle, $index)
        $m = Test-Margins $shot $card
        $totalBad += $m.Bad
        $checked += $m.Checked
        if ($m.Bad -gt 0) {
            $failPath = Join-Path $OutDir ("clip_fail_gallery_{0:D2}_{1}.png" -f $toggle, $index)
            Copy-Item -LiteralPath $shot.Path -Destination $failPath -Force
            $failures.Add("toggle ${toggle} scroll ${index}: outOfViewportPixels=$($m.Bad)/$($m.Checked)")
        }
        $shot.Bitmap.Dispose()
    }
}
if ($h -ne [IntPtr]::Zero) { [TG2.E]::PostMessageW($h, 0x0010, [IntPtr]0, [IntPtr]0) | Out-Null }
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$closed = $false
for ($i = 0; $i -lt 30; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { $closed = $true; break }
}
$sw.Stop()
$closeLine = "close=KILLED"
if ($closed) { $closeLine = "close=OK $($sw.ElapsedMilliseconds)ms exit=$($p.ExitCode)" } else { $p.Kill() }
$pass = ($failures.Count -eq 0 -and $toggles -eq 20 -and $totalBad -eq 0)
$line = "theme_clipping gallery toggles=$toggles scroll=3 outOfViewportPixels=$totalBad checked=$checked pass=0"
if ($pass) { $line = "theme_clipping gallery toggles=$toggles scroll=3 outOfViewportPixels=$totalBad checked=$checked pass=1" }
Add-Content -LiteralPath $summary -Value $line -Encoding UTF8
Add-Content -LiteralPath $summary -Value "theme_clipping detail: $closeLine" -Encoding UTF8
foreach ($failure in $failures) { Add-Content -LiteralPath $summary -Value "theme_clipping FAIL $failure" -Encoding UTF8 }
Write-Host $line
foreach ($failure in $failures) { Write-Host "FAIL $failure" }
if (-not $pass) { exit 1 }