param(
    [string]$Exe = "build\Release\ui_theme_window_test.exe",
    [string]$Trace = "artifacts\selftest\ui_theme_window.txt",
    [string]$OutDir = "artifacts\theme"
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type -Namespace TW -Name E -MemberDefinition @'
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
[TW.E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$summary = Join-Path "artifacts\selftest" "ui_theme_window_accept.txt"
$exeFull = (Resolve-Path $Exe).Path
$traceFull = Join-Path (Get-Location) $Trace
Remove-Item -LiteralPath $traceFull -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $summary -Force -ErrorAction SilentlyContinue
$env:FUSION_THEME_WINDOW_TRACE = $traceFull

function Get-TraceLines {
    if (!(Test-Path -LiteralPath $traceFull)) { return @() }
    return @(Get-Content -LiteralPath $traceFull -ErrorAction SilentlyContinue)
}
function Wait-Trace([string]$pattern, [int]$timeoutMs = 15000) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $timeoutMs) {
        foreach ($line in (Get-TraceLines)) { if ($line -match $pattern) { return $line } }
        Start-Sleep -Milliseconds 100
    }
    throw "trace pattern not found: $pattern"
}
function Get-Latest([string]$pattern) {
    $found = $null
    foreach ($line in (Get-TraceLines)) { if ($line -match $pattern) { $found = $line } }
    return $found
}

$p = Start-Process -FilePath $exeFull -PassThru
$h = [IntPtr]::Zero
$failures = New-Object System.Collections.Generic.List[string]
$shots = @()
try {
    for ($i = 0; $i -lt 150; $i++) {
        Start-Sleep -Milliseconds 100
        $p.Refresh()
        if ($p.HasExited) { throw "exited early code=$($p.ExitCode)" }
        if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
    }
    if ($h -eq [IntPtr]::Zero) { throw "main window not found" }
    $ready = Wait-Trace 'theme-win: ready'
    $m = [regex]::Match($ready, 'dpiScale=([\d.]+).*client=(\d+)x(\d+).*button=([\d.,-]+) sample=([\d.,-]+) sidebar=([\d.,-]+)')
    if (-not $m.Success) { throw "ready line unparsable: $ready" }
    $scale = [double]$m.Groups[1].Value
    $clientW = [int]$m.Groups[2].Value
    $clientH = [int]$m.Groups[3].Value
    $btn = $m.Groups[4].Value.Split(',') | ForEach-Object { [double]$_ }
    $sample = $m.Groups[5].Value.Split(',') | ForEach-Object { [double]$_ }
    $side = $m.Groups[6].Value.Split(',') | ForEach-Object { [double]$_ }
    if ($side[2] -le $side[0]) { $side = @(20, 300, 300, 640) }

    $clientOrigin = New-Object TW.E+POINT
    [TW.E]::ClientToScreen($h, [ref]$clientOrigin) | Out-Null
    $wr0 = New-Object TW.E+RECT
    [TW.E]::GetWindowRect($h, [ref]$wr0) | Out-Null
    $clientLeft = $clientOrigin.x - $wr0.left
    $clientTop = $clientOrigin.y - $wr0.top

    [TW.E]::SetForegroundWindow($h) | Out-Null
    Start-Sleep -Milliseconds 900
    if ([TW.E]::GetForegroundWindow() -ne $h) { throw "not foreground; refuse to capture" }

    $hitBefore = [int64]([regex]::Match($ready, 'hitIndexRebuilds=(\d+)').Groups[1].Value)
    $wrOutside = New-Object TW.E+RECT
    [TW.E]::GetWindowRect($h, [ref]$wrOutside) | Out-Null

    function Capture([string]$name) {
        $wr = New-Object TW.E+RECT
        [TW.E]::GetWindowRect($h, [ref]$wr) | Out-Null
        $w = $wr.right - $wr.left
        $ht = $wr.bottom - $wr.top
        $bmp = New-Object System.Drawing.Bitmap $w, $ht
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $hdc = $g.GetHdc()
        [TW.E]::PrintWindow($h, $hdc, 2) | Out-Null
        $g.ReleaseHdc($hdc)
        $g.Dispose()
        $path = Join-Path $OutDir "$name.png"
        $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
        $script:shots += $path
        return @{ Bitmap = $bmp; Path = $path; Width = $w; Height = $ht }
    }
    function Sample($shot, [double]$dipX, [double]$dipY) {
        $px = [int][Math]::Round($clientLeft + $dipX * $scale)
        $py = [int][Math]::Round($clientTop + $dipY * $scale)
        if ($px -lt 0 -or $py -lt 0 -or $px -ge $shot.Width -or $py -ge $shot.Height) { return "out-of-shot" }
        $c = $shot.Bitmap.GetPixel($px, $py)
        return ("#{0:X2}{1:X2}{2:X2}" -f $c.R, $c.G, $c.B)
    }
    function ClickDip([double]$dipX, [double]$dipY) {
        $pt = New-Object TW.E+POINT
        $pt.x = [int][Math]::Round($dipX * $scale)
        $pt.y = [int][Math]::Round($dipY * $scale)
        [TW.E]::ClientToScreen($h, [ref]$pt) | Out-Null
        [TW.E]::SetCursorPos($pt.x, $pt.y) | Out-Null
        Start-Sleep -Milliseconds 60
        [TW.E]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
        Start-Sleep -Milliseconds 40
        [TW.E]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
    }

    # 采样点：窗口左上角留白（根背景）、侧栏右上角内边距（子作用域）、主按钮左内侧。
    $rootX = 12; $rootY = 12
    $sideX = $side[2] - 10; $sideY = $side[1] + 10
    $btnX = $sample[0] + 6; $btnY = ($sample[1] + $sample[3]) / 2

    [TW.E]::SetCursorPos(4, 4) | Out-Null
    Start-Sleep -Milliseconds 300
    $light = Capture 'theme_light'
    $bgL = Sample $light $rootX $rootY
    $sideL = Sample $light $sideX $sideY
    $btnL = Sample $light $btnX $btnY
    $outL = Sample $light ($clientW / $scale - 24) ($clientH / $scale - 24)

    ClickDip (($btn[0] + $btn[2]) / 2) $btnY
    $darkApply = Wait-Trace 'theme-win: apply phase=0'
    # 鼠标移出整窗（窗口外的桌面）：留在窗内非客户区不会产生 WM_MOUSELEAVE。
    [TW.E]::SetCursorPos(($wrOutside.right + 300), ($wrOutside.bottom + 200)) | Out-Null
    Start-Sleep -Milliseconds 260
    $dark = Capture 'theme_dark'
    $bgD = Sample $dark $rootX $rootY
    $sideD = Sample $dark $sideX $sideY
    $btnD = Sample $dark $btnX $btnY
    $outD = Sample $dark ($clientW / $scale - 24) ($clientH / $scale - 24)

    ClickDip (($btn[0] + $btn[2]) / 2) $btnY
    $brandApply = Wait-Trace 'theme-win: apply phase=1'
    [TW.E]::SetCursorPos(($wrOutside.right + 300), ($wrOutside.bottom + 200)) | Out-Null
    Start-Sleep -Milliseconds 260
    $brand = Capture 'theme_brand'
    $bgB = Sample $brand $rootX $rootY
    $sideB = Sample $brand $sideX $sideY
    $btnB = Sample $brand $btnX $btnY
    $outB = Sample $brand ($clientW / $scale - 24) ($clientH / $scale - 24)

    if ($bgL -ne '#FFFFFF') { $failures.Add("light root bg=$bgL want #FFFFFF") }
    if ($bgD -ne '#09090B') { $failures.Add("dark root bg=$bgD want #09090B") }
    if ($bgB -ne '#FFFFFF') { $failures.Add("brand root bg=$bgB want #FFFFFF (brand=Light+primary)") }
    if ($outL -ne $bgL -or $outD -ne $bgD -or $outB -ne $bgB) { $failures.Add("outside region differs from root bg: L=$outL/$bgL D=$outD/$bgD B=$outB/$bgB") }
    if ($btnL -ne '#18181B') { $failures.Add("light button fill=$btnL want #18181B") }
    if ($btnD -ne '#FAFAFA') { $failures.Add("dark button fill=$btnD want #FAFAFA") }
    if ($btnB -ne '#7C3AED') { $failures.Add("brand button fill=$btnB want #7C3AED") }
    if ($sideL -ne '#09090B') { $failures.Add("sidebar (subtree dark) light-mode fill=$sideL want #09090B") }
    if ($sideD -ne $sideL -or $sideB -ne $sideL) { $failures.Add("sidebar changed with global switch: L=$sideL D=$sideD B=$sideB") }

    $latencies = @()
    foreach ($line in @($darkApply, $brandApply)) {
        $lm = [regex]::Match($line, 'latency_ms=([\d.]+)')
        if ($lm.Success) { $latencies += [double]$lm.Groups[1].Value }
        if ($line -match 'over=(\d+)' -and $Matches[1] -ne '0') { $failures.Add("switch frame over=$($Matches[1])") }
        $hm = [regex]::Match($line, 'hitBeforeSwitch=(\d+).*hitIndexRebuilds=(\d+)')
        if ($hm.Success -and $hm.Groups[1].Value -ne $hm.Groups[2].Value) {
            $failures.Add("HitIndexRebuilds changed on switch frame: $($hm.Groups[1].Value) -> $($hm.Groups[2].Value)")
        }
    }
    foreach ($lat in $latencies) { if ($lat -ge 100.0) { $failures.Add("switch latency ${lat}ms >= 100ms") } }

    $last = Get-Latest 'theme-win: apply phase=1'
    $hitAfter = [int64]([regex]::Match($last, 'hitIndexRebuilds=(\d+)').Groups[1].Value)
    $lines = New-Object System.Collections.Generic.List[string]
    $lines.Add("theme-window: shots=$($shots -join ',')")
    $lines.Add("theme-window: dpiScale=$scale client=${clientW}x${clientH} buttonDip=$($btn -join ',') sampleDip=$($sample -join ',') sidebarDip=$($side -join ',')")
    $lines.Add("theme-window: pixels light bg=$bgL side=$sideL button=$btnL outside=$outL")
    $lines.Add("theme-window: pixels dark  bg=$bgD side=$sideD button=$btnD outside=$outD")
    $lines.Add("theme-window: pixels brand bg=$bgB side=$sideB button=$btnB outside=$outB")
    $lines.Add("theme-window: apply dark=[$darkApply]")
    $lines.Add("theme-window: apply brand=[$brandApply]")
    $lines.Add("theme-window: latency dark=$($latencies[0])ms brand=$($latencies[1])ms hitIndexRebuilds(startup=$hitBefore final=$hitAfter; 切换帧 delta 见 apply 行)")
    # 半帧混色：每张图里根背景/侧栏/按钮必须同属一套主题（没有旧底新字组合）。
    $lines.Add("theme-window: half-frame-check light(bg=$bgL side=$sideL btn=$btnL) dark(bg=$bgD side=$sideD btn=$btnD) brand(bg=$bgB side=$sideB btn=$btnB)")
    $lines.Add("theme-window: failures=$($failures.Count)")
    foreach ($f in $failures) { $lines.Add("theme-window: FAIL $f") }
    $lines.Add("theme-window: result=$(if ($failures.Count -eq 0) { 'PASS' } else { 'FAIL' })")
    foreach ($line in $lines) { Write-Host $line; Add-Content -LiteralPath $summary -Value $line -Encoding UTF8 }

    foreach ($shot in @($light, $dark, $brand)) { $shot.Bitmap.Dispose() }
}
finally {
    if ($h -ne [IntPtr]::Zero) { [TW.E]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null }
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $closed = $false
    for ($i = 0; $i -lt 30; $i++) {
        Start-Sleep -Milliseconds 100
        $p.Refresh()
        if ($p.HasExited) { $closed = $true; break }
    }
    $sw.Stop()
    if (-not $closed) { $p.Kill(); Add-Content -LiteralPath $summary -Value "theme-window: close=KILLED" -Encoding UTF8 }
    else { Add-Content -LiteralPath $summary -Value "theme-window: close=OK $($sw.ElapsedMilliseconds)ms exit=$($p.ExitCode)" -Encoding UTF8 }
}
if ($failures.Count -ne 0) { exit 1 }