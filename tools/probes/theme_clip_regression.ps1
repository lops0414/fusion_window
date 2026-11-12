param(
    [string]$Exe = "build\Release\ui_theme_window_test.exe",
    [string]$Trace = "artifacts\selftest\theme_clip_trace.txt",
    [string]$OutDir = "artifacts\theme"
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -Namespace TC -Name E -MemberDefinition @'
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
'@
[TC.E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$summary = "artifacts\selftest\theme_clip_regression.txt"
$traceFull = Join-Path (Get-Location) $Trace
Remove-Item -LiteralPath $traceFull -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $summary -Force -ErrorAction SilentlyContinue
Get-ChildItem -Path $OutDir -Filter 'clip_fail_*.png' -ErrorAction SilentlyContinue | Remove-Item -Force
$env:FUSION_THEME_WINDOW_TRACE = $traceFull

function Get-Lines { if (!(Test-Path $traceFull)) { return @() } return @(Get-Content $traceFull -ErrorAction SilentlyContinue) }
function Get-ThemeLines { return @(Get-Lines | Where-Object { $_ -match 'clip: theme name=' }) }
function Get-ScrollLines { return @(Get-Lines | Where-Object { $_ -match 'clip: scroll req=' }) }

function Wait-ThemeLine([int]$previousCount, [int]$timeoutMs) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $timeoutMs) {
        $themes = @(Get-ThemeLines)
        if ($themes.Count -gt $previousCount) { return $themes[-1] }
        Start-Sleep -Milliseconds 50
    }
    return $null
}
function Wait-ScrollLine([int]$previousCount, [int]$timeoutMs) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $timeoutMs) {
        $scrolls = @(Get-ScrollLines)
        if ($scrolls.Count -gt $previousCount) { return $scrolls[-1] }
        Start-Sleep -Milliseconds 50
    }
    return $null
}
function Parse-ThemeLine([string]$line) {
    $m = [regex]::Match($line, 'clip: theme name=(\S+) hit=(\d+) over=(\d+) card=([\d.-]+),([\d.-]+),([\d.-]+),([\d.-]+) viewport=([\d.-]+),([\d.-]+),([\d.-]+),([\d.-]+)')
    if (-not $m.Success) { return $null }
    $info = @{}
    $info.Name = $m.Groups[1].Value
    $info.Hit = [int64]$m.Groups[2].Value
    $info.Over = [int64]$m.Groups[3].Value
    $info.Card = @([double]$m.Groups[4].Value, [double]$m.Groups[5].Value, [double]$m.Groups[6].Value, [double]$m.Groups[7].Value)
    $info.Viewport = @([double]$m.Groups[8].Value, [double]$m.Groups[9].Value, [double]$m.Groups[10].Value, [double]$m.Groups[11].Value)
    return $info
}
function Capture-Shot([IntPtr]$hwnd, [string]$name) {
    $wr = New-Object TC.E+RECT
    [TC.E]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
    $pt = New-Object TC.E+POINT
    [TC.E]::ClientToScreen($hwnd, [ref]$pt) | Out-Null
    $w = $wr.right - $wr.left
    $h = $wr.bottom - $wr.top
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    [TC.E]::PrintWindow($hwnd, $hdc, 2) | Out-Null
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
function Test-Ring($shot, $card, $viewport, [double]$scale, $allowed) {
    $ringDip = 8.0
    $left = [int][Math]::Floor($shot.ClientLeft + ($viewport[0] - $ringDip) * $scale)
    $top = [int][Math]::Floor($shot.ClientTop + ($viewport[1] - $ringDip) * $scale)
    $right = [int][Math]::Ceiling($shot.ClientLeft + ($viewport[2] + $ringDip) * $scale)
    $bottom = [int][Math]::Ceiling($shot.ClientTop + ($viewport[3] + $ringDip) * $scale)
    $vL = [int][Math]::Round($shot.ClientLeft + $viewport[0] * $scale)
    $vT = [int][Math]::Round($shot.ClientTop + $viewport[1] * $scale)
    $vR = [int][Math]::Round($shot.ClientLeft + $viewport[2] * $scale)
    $vB = [int][Math]::Round($shot.ClientTop + $viewport[3] * $scale)
    $cardL = [int][Math]::Round($shot.ClientLeft + ($card[0] + 2.0) * $scale)
    $cardT = [int][Math]::Round($shot.ClientTop + ($card[1] + 2.0) * $scale)
    $cardR = [int][Math]::Round($shot.ClientLeft + ($card[2] - 2.0) * $scale)
    $cardB = [int][Math]::Round($shot.ClientTop + ($card[3] - 2.0) * $scale)
    $bad = 0
    $checked = 0
    for ($y = $top; $y -lt $bottom; $y += 2) {
        for ($x = $left; $x -lt $right; $x += 2) {
            if ($x -lt $cardL -or $y -lt $cardT -or $x -ge $cardR -or $y -ge $cardB) { continue }
            if ($x -ge $vL -and $x -lt $vR -and $y -ge $vT -and $y -lt $vB) { continue }
            if ($x -lt 0 -or $y -lt 0 -or $x -ge $shot.Width -or $y -ge $shot.Height) { continue }
            $i = $y * $shot.Stride + $x * 4
            $r = $shot.Pixels[$i + 2]
            $g = $shot.Pixels[$i + 1]
            $b = $shot.Pixels[$i]
            $checked++
            $ok = $false
            foreach ($c in $allowed) {
                if ([Math]::Abs($r - $c[0]) -le 2 -and [Math]::Abs($g - $c[1]) -le 2 -and [Math]::Abs($b - $c[2]) -le 2) { $ok = $true; break }
            }
            if (-not $ok) { $bad++ }
        }
    }
    $result = @{}
    $result.Bad = $bad
    $result.Checked = $checked
    return $result
}

$p = Start-Process -FilePath (Resolve-Path $Exe).Path -PassThru
$h = [IntPtr]::Zero
$failures = New-Object System.Collections.Generic.List[string]
$totalBad = 0
$toggleCount = 0
$overMax = 0
$hitMismatch = 0

for ($i = 0; $i -lt 200; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "exited early code=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
}
if ($h -eq [IntPtr]::Zero) { throw "window not found" }
$sw = [System.Diagnostics.Stopwatch]::StartNew()
while ($sw.ElapsedMilliseconds -lt 20000) {
    if ((Get-ThemeLines).Count -gt 0) { break }
    Start-Sleep -Milliseconds 100
}
$themeLines = @(Get-ThemeLines)
$first = Parse-ThemeLine $themeLines[-1]
if ($null -eq $first) { throw "no theme line" }
$scale = 2.0
$ready = @(Get-Lines) | Where-Object { $_ -match 'theme-win: ready' } | Select-Object -First 1
if ($ready -match 'dpiScale=([\d.]+)') { $scale = [double]$Matches[1] }
[TC.E]::SetForegroundWindow($h) | Out-Null
[TC.E]::SetCursorPos(8, 8) | Out-Null
Start-Sleep -Milliseconds 400

$keys = @(0x74, 0x75, 0x76, 0x77)
$themeCount = (Get-ThemeLines).Count
$scrollCount = (Get-ScrollLines).Count
$switchSeen = @(Get-Lines | Where-Object { $_ -match 'clip: switch-frame' }).Count
for ($toggle = 1; $toggle -le 20; $toggle++) {
    $appliedLine = $null
    foreach ($key in $keys) {
        [TC.E]::PostMessageW($h, 0x0100, [IntPtr]$key, [IntPtr]0) | Out-Null
        $appliedLine = Wait-ThemeLine $themeCount 1500
        if ($null -ne $appliedLine) { break }
    }
    if ($null -eq $appliedLine) {
        $failures.Add("toggle ${toggle}: no theme change")
        break
    }
    $themeCount = (Get-ThemeLines).Count
    $info = Parse-ThemeLine $appliedLine
    $toggleCount = $toggle
    # R27：只看切换帧本身的 overDelta（滚动/动画帧的超预算不属于主题切换）。
    $switchLine = $null
    $sw2 = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw2.ElapsedMilliseconds -lt 1500) {
        $switchLines = @(Get-Lines | Where-Object { $_ -match 'clip: switch-frame' })
        if ($switchLines.Count -gt $switchSeen) { $switchLine = $switchLines[-1]; $switchSeen = $switchLines.Count; break }
        Start-Sleep -Milliseconds 30
    }
    if ($null -ne $switchLine) {
        $om = [regex]::Match($switchLine, 'overDelta=(\d+)')
        if ($om.Success -and [int64]$om.Groups[1].Value -gt $overMax) { $overMax = [int64]$om.Groups[1].Value }
    }
    else {
        $failures.Add("toggle ${toggle}: no switch-frame trace")
    }
    $allowed = @()
    if ($info.Name -eq 'dark' -or $info.Name -eq 'high-contrast') {
        $allowed += ,@(9, 9, 11)
        $allowed += ,@(39, 39, 42)
    }
    else {
        $allowed += ,@(255, 255, 255)
        $allowed += ,@(228, 228, 231)
    }
    $hitBefore = $info.Hit
    foreach ($index in 1, 2, 3) {
        $scrollKey = @(0x78, 0x79, 0x7A)[$index - 1]
        [TC.E]::PostMessageW($h, 0x0100, [IntPtr]$scrollKey, [IntPtr]0) | Out-Null
        $scrollLine = Wait-ScrollLine $scrollCount 2500
        if ($null -eq $scrollLine) {
            $failures.Add("toggle ${toggle} scroll ${index}: no scroll")
            continue
        }
        $scrollCount = (Get-ScrollLines).Count
        Start-Sleep -Milliseconds 180
        $shot = Capture-Shot $h ("clip_{0:D2}_{1}" -f $toggle, $index)
        $ring = Test-Ring $shot $info.Card $info.Viewport $scale $allowed
        $totalBad += $ring.Bad
        if ($ring.Bad -gt 0) {
            $failPath = Join-Path $OutDir ("clip_fail_{0:D2}_{1}.png" -f $toggle, $index)
            Copy-Item -LiteralPath $shot.Path -Destination $failPath -Force
            $failures.Add("toggle ${toggle} scroll ${index}: outOfViewportPixels=$($ring.Bad)/$($ring.Checked) theme=$($info.Name) shot=$failPath")
        }
        $shot.Bitmap.Dispose()
    }
    $latestLines = @(Get-ThemeLines)
    $latest = Parse-ThemeLine $latestLines[-1]
    if ($latest.Hit -ne $hitBefore) { $hitMismatch++ }
    Add-Content -LiteralPath $summary -Value ("clip: toggle={0} theme={1} totalBad={2}" -f $toggle, $info.Name, $totalBad) -Encoding UTF8
}

if ($h -ne [IntPtr]::Zero) { [TC.E]::PostMessageW($h, 0x0010, [IntPtr]0, [IntPtr]0) | Out-Null }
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

$pass = $false
if ($failures.Count -eq 0 -and $toggleCount -eq 20 -and $totalBad -eq 0 -and $overMax -eq 0 -and $hitMismatch -eq 0) { $pass = $true }
$line = "theme_clipping toggles=$toggleCount scroll=3 outOfViewportPixels=$totalBad over=$overMax hitMismatch=$hitMismatch pass=0"
if ($pass) { $line = "theme_clipping toggles=$toggleCount scroll=3 outOfViewportPixels=$totalBad over=$overMax hitMismatch=$hitMismatch pass=1" }
Add-Content -LiteralPath $summary -Value $line -Encoding UTF8
Add-Content -LiteralPath $summary -Value "theme_clipping detail: $closeLine" -Encoding UTF8
foreach ($failure in $failures) { Add-Content -LiteralPath $summary -Value "theme_clipping FAIL $failure" -Encoding UTF8 }
Write-Host $line
foreach ($failure in $failures) { Write-Host "FAIL $failure" }
if (-not $pass) { exit 1 }