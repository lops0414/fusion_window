$ErrorActionPreference = 'Stop'
$root = 'D:\contribute\fusion_window'
. "$root\artifacts\selftest\shared\TestDesktop.ps1"

$p = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) {
    Start-Sleep -Milliseconds 200; $p.Refresh()
    if ($p.HasExited) { throw 'exited' }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
}
Start-Sleep -Milliseconds 900
Write-Host ("app hwnd=0x{0:X}" -f $h.ToInt64())
try {
    $g = [FusionVD]::WindowDesktopId($h)
    Write-Host ("GetWindowDesktopId(app) = {0}" -f $g)
} catch { Write-Host ("GetWindowDesktopId(app) FAILED: " + $_.Exception.Message) }
try {
    Write-Host ("IsOnCurrent(app) = {0}" -f [FusionVD]::IsOnCurrent($h))
} catch { Write-Host ("IsOnCurrent(app) FAILED: " + $_.Exception.Message) }
try {
    $probe = [FusionVD]::MakeProbeWindow()
    Write-Host ("probe hwnd=0x{0:X}" -f $probe.ToInt64())
    $g2 = [FusionVD]::WindowDesktopId($probe)
    Write-Host ("GetWindowDesktopId(probe) = {0}" -f $g2)
} catch { Write-Host ("probe FAILED: " + $_.Exception.Message) }
try { [FusionVD]::DestroyWindow($probe) } catch { }
Add-Type -Namespace SD2 -Name M -MemberDefinition '[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);'
[SD2.M]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
for ($i = 0; $i -lt 30; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { break } }
if (-not $p.HasExited) { $p.Kill() }
Write-Host 'done'