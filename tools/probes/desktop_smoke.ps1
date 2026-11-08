$ErrorActionPreference = 'Stop'
$root = 'D:\contribute\fusion_window'
. "$root\artifacts\selftest\shared\TestDesktop.ps1"

$desk = Enter-TestDesktop
Write-Host ("enter : user={0} test={1} created={2} canary=0x{3:X}" -f `
    $desk.UserDesktopId, $desk.TestDesktopId, $desk.Created, $desk.Canary.ToInt64())
$here = [FusionVD]::CurrentDesktopId()
Write-Host ("now   : {0}  onTestDesktop={1}" -f $here, ($here -eq $desk.TestDesktopId))

$closed = $false
try {
    $p = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
    $h = [IntPtr]::Zero
    for ($i = 0; $i -lt 150; $i++) {
        Start-Sleep -Milliseconds 200; $p.Refresh()
        if ($p.HasExited) { throw 'exited' }
        if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
    }
    Start-Sleep -Milliseconds 1500
    Write-Host ("window: hwnd=0x{0:X} onCurrentDesktop={1}" -f $h.ToInt64(), [FusionVD]::IsOnCurrent($h))
    Add-Type -Namespace SD -Name M -MemberDefinition '[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);'
    [SD.M]::PostMessageW($h, 0x8070, [IntPtr]13, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 900
    [SD.M]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    for ($i = 0; $i -lt 40; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { $closed = $true; break } }
    Write-Host ("close : {0}" -f $(if ($closed) { 'OK (graceful)' } else { 'HUNG' }))
    if (-not $closed) { $p.Kill() }
} finally {
    Exit-TestDesktop $desk
    Write-Host ("back  : {0}  onUserDesktop={1}" -f [FusionVD]::CurrentDesktopId(), ([FusionVD]::CurrentDesktopId() -eq $desk.UserDesktopId))
}

$desk2 = Enter-TestDesktop
Write-Host ("again : created={0} sameId={1}" -f $desk2.Created, ($desk2.TestDesktopId -eq $desk.TestDesktopId))
Exit-TestDesktop $desk2
Write-Host 'done'