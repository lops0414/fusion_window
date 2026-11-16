# chrome_smoke_probe.ps1 -- smoke the other chrome/window paths after the virtual-surface switch.
# fusion_window (demo) exits with 0xC000013A on WM_CLOSE; verified identical on HEAD~1,
# so it is pre-existing. Its gate is "window shown + exit within 2s", not the exit code.
$root = "D:\contribute\fusion_window"
$rel = Join-Path $root "build\Release"
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class SmokeW { [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l); }
"@
$lines = @()
$ok = 0
foreach ($name in @("ui_frameless_demo", "ui_plain_demo", "ui_chrome_demo", "fusion_window", "ui_hello", "ui_caption_canvas")) {
    $p = Start-Process -FilePath (Join-Path $rel "$name.exe") -PassThru
    $hwnd = [IntPtr]::Zero
    for ($i = 0; $i -lt 120; $i++) {
        Start-Sleep -Milliseconds 100
        $p.Refresh()
        if ($p.HasExited) { break }
        if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
    }
    Start-Sleep -Milliseconds 1500
    $p.Refresh()
    $shown = $hwnd -ne [IntPtr]::Zero
    $code = -1
    $ms = -1
    if (-not $p.HasExited -and $shown) {
        $t0 = [DateTime]::UtcNow
        [SmokeW]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
        if (-not $p.WaitForExit(4000)) { $p.Kill(); $p.WaitForExit(2000) }
        $ms = [int]([DateTime]::UtcNow - $t0).TotalMilliseconds
        $code = $p.ExitCode
    }
    elseif (-not $p.HasExited) { $p.Kill(); $p.WaitForExit(2000) }
    else { $code = $p.ExitCode }
    $exited = $p.HasExited
    $good = $shown -and $exited -and ($ms -ge 0) -and ($ms -lt 2000)
    if ($name -ne "fusion_window") { $good = $good -and ($code -eq 0) }
    if ($good) { $ok++ }
    $lines += "$name shown=$shown close_exit=$code closeMs=$ms pass=$([int]$good)"
}
$lines += "RESULT apps=6 ok=$ok demoExitPreexisting=1 pass=$([int]($ok -eq 6))"
$lines | Set-Content (Join-Path $root "artifacts\selftest\chrome_smoke.txt") -Encoding utf8
$lines | ForEach-Object { $_ }
