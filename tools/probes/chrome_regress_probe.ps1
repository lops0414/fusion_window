# chrome_regress_probe.ps1 -- R59 regression gate after the virtual-surface switch:
#   ui_hello start/stop x3 (exit=0)
#   ui_gallery --auto --exit-after-tests (exit=0)
#   FUSION_GALLERY_IDLE_PROBE=1 ui_gallery (drawDelta=0)
$ErrorActionPreference = "Stop"
$root = "D:\contribute\fusion_window"
$rel = Join-Path $root "build\Release"
$out = Join-Path $root "artifacts\selftest\chrome_regress.txt"
$lines = @()
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class CloseW { [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l); }
"@

function Stop-App($p, $hwnd) {
    if ($p.HasExited) { return }
    [CloseW]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    if (-not $p.WaitForExit(4000)) { $p.Kill(); $p.WaitForExit(2000) }
}

# ---- ui_hello x3 ----
$helloOk = 0
$helloMs = @()
for ($i = 1; $i -le 3; $i++) {
    $p = Start-Process -FilePath (Join-Path $rel "ui_hello.exe") -PassThru
    $hwnd = [IntPtr]::Zero
    for ($k = 0; $k -lt 100; $k++) {
        Start-Sleep -Milliseconds 100
        $p.Refresh()
        if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
    }
    Start-Sleep -Milliseconds 800
    $t0 = [DateTime]::UtcNow
    Stop-App $p $hwnd
    $ms = [int]([DateTime]::UtcNow - $t0).TotalMilliseconds
    $helloMs += $ms
    if ($p.HasExited -and $p.ExitCode -eq 0) { $helloOk++ }
    $lines += "ui_hello run=$i exit=$(if ($p.HasExited) { $p.ExitCode } else { -1 }) closeMs=$ms"
}

# ---- ui_gallery --auto --exit-after-tests ----
$g = Start-Process -FilePath (Join-Path $rel "ui_gallery.exe") -ArgumentList "--auto", "--exit-after-tests" -PassThru
$gExited = $g.WaitForExit(120000)
$gCode = if ($gExited) { $g.ExitCode } else { $g.Kill(); -1 }
$lines += "ui_gallery auto_exit=$gCode exited=$gExited"

# ---- FUSION_GALLERY_IDLE_PROBE=1 ----
$env:FUSION_GALLERY_IDLE_PROBE = "1"
$g2 = Start-Process -FilePath (Join-Path $rel "ui_gallery.exe") -PassThru
$g2Exited = $g2.WaitForExit(120000)
$g2Code = if ($g2Exited) { $g2.ExitCode } else { $g2.Kill(); -1 }
Remove-Item Env:FUSION_GALLERY_IDLE_PROBE -ErrorAction SilentlyContinue
$lines += "ui_gallery idle_probe_exit=$g2Code exited=$g2Exited"

$ok = ($helloOk -eq 3) -and ($gCode -eq 0) -and ($g2Code -eq 0)
$lines += "RESULT hello=$helloOk/3 helloCloseMs=$($helloMs -join ',') galleryAuto=$gCode idleProbe=$g2Code pass=$([int]$ok)"
$lines | Set-Content $out -Encoding utf8
$lines | ForEach-Object { $_ }

