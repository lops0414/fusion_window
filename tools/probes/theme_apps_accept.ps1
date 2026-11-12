param(
    [string]$OutDir = "artifacts\theme"
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -Namespace TA -Name E -MemberDefinition @'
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
[TA.E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$summary = "artifacts\selftest\ui_theme_apps.txt"
Remove-Item -LiteralPath $summary -Force -ErrorAction SilentlyContinue

function Capture([IntPtr]$hwnd, [string]$name) {
    $wr = New-Object TA.E+RECT
    [TA.E]::GetWindowRect($hwnd, [ref]$wr) | Out-Null
    $w = $wr.right - $wr.left; $ht = $wr.bottom - $wr.top
    $pt = New-Object TA.E+POINT
    [TA.E]::ClientToScreen($hwnd, [ref]$pt) | Out-Null
    $ox = $pt.x - $wr.left; $oy = $pt.y - $wr.top
    $bmp = New-Object System.Drawing.Bitmap $w, $ht
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc(); [TA.E]::PrintWindow($hwnd, $hdc, 2) | Out-Null; $g.ReleaseHdc($hdc); $g.Dispose()
    $path = Join-Path $OutDir "$name.png"
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $samples = @()
    foreach ($p in @(@(0.5, 0.02), @(0.5, 0.5), @(0.5, 0.98))) {
        $px = [int]($ox + $p[0] * ($w - $ox)); $py = [int]($oy + $p[1] * ($ht - $oy))
        $px = [Math]::Min([Math]::Max($px, 0), $w - 1); $py = [Math]::Min([Math]::Max($py, 0), $ht - 1)
        $c = $bmp.GetPixel($px, $py)
        $samples += ("#{0:X2}{1:X2}{2:X2}" -f $c.R, $c.G, $c.B)
    }
    return @{ Path = $path; Samples = $samples; Bitmap = $bmp }
}

function Run-App([string]$name, [string]$exe, [int[]]$keys, [int[]]$commands) {
    $p = Start-Process -FilePath (Resolve-Path $exe).Path -PassThru
    $h = [IntPtr]::Zero
    try {
        for ($i = 0; $i -lt 200; $i++) {
            Start-Sleep -Milliseconds 100
            $p.Refresh()
            if ($p.HasExited) { throw "$name exited early code=$($p.ExitCode)" }
            if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
        }
        Start-Sleep -Milliseconds 2000
        [TA.E]::SetForegroundWindow($h) | Out-Null
        [TA.E]::SetCursorPos(4, 4) | Out-Null
        Start-Sleep -Milliseconds 300
        if ([TA.E]::GetForegroundWindow() -ne $h) { throw "$name not foreground" }

        $light = Capture $h "$name-light"
        if ($commands.Count -gt 0) {
            [TA.E]::PostMessageW($h, 0x0111, [IntPtr]$commands[0], [IntPtr]0) | Out-Null   # WM_COMMAND dark
        }
        else {
            [TA.E]::PostMessageW($h, 0x0100, [IntPtr]$keys[0], [IntPtr]0) | Out-Null   # WM_KEYDOWN dark
        }
        Start-Sleep -Milliseconds 400
        $dark = Capture $h "$name-dark"
        if ($commands.Count -gt 1) {
            [TA.E]::PostMessageW($h, 0x0111, [IntPtr]$commands[1], [IntPtr]0) | Out-Null   # WM_COMMAND brand
        }
        else {
            [TA.E]::PostMessageW($h, 0x0100, [IntPtr]$keys[1], [IntPtr]0) | Out-Null
        }
        Start-Sleep -Milliseconds 400
        $brand = Capture $h "$name-brand"

        Add-Content -LiteralPath $summary -Value "${name}: shots=$($light.Path),$($dark.Path),$($brand.Path)" -Encoding UTF8
        Add-Content -LiteralPath $summary -Value "${name}: samples light=$($light.Samples -join '/') dark=$($dark.Samples -join '/') brand=$($brand.Samples -join '/')" -Encoding UTF8
        $light.Bitmap.Dispose(); $dark.Bitmap.Dispose(); $brand.Bitmap.Dispose()
    }
    finally {
        if ($h -ne [IntPtr]::Zero) { [TA.E]::PostMessageW($h, 0x0010, [IntPtr]0, [IntPtr]0) | Out-Null }
        $sw = [System.Diagnostics.Stopwatch]::StartNew(); $closed = $false
        for ($i = 0; $i -lt 30; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { $closed = $true; break } }
        $sw.Stop()
        if (-not $closed) { $p.Kill(); Add-Content -LiteralPath $summary -Value "${name}: close=KILLED" -Encoding UTF8 }
        else { Add-Content -LiteralPath $summary -Value "${name}: close=OK $($sw.ElapsedMilliseconds)ms exit=$($p.ExitCode)" -Encoding UTF8 }
    }
}

Run-App "gallery" "build\Release\ui_gallery.exe" @(0x75, 0x77) @()      # F6 Dark, F8 brand
Run-App "demo" "build\Release\fusion_window.exe" @(0x75, 0x77) @(3011, 3013)   # 菜单命令（与点击同路径）
Get-Content -LiteralPath $summary