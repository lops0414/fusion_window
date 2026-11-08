$ErrorActionPreference = 'Stop'
$root = 'D:\contribute\fusion_window'
. "$root\artifacts\selftest\shared\TestDesktop.ps1"
Add-Type -Namespace VD2 -Name M -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
'@

function Start-App {
    $p = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
    $h = [IntPtr]::Zero
    for ($i = 0; $i -lt 150; $i++) {
        Start-Sleep -Milliseconds 200; $p.Refresh()
        if ($p.HasExited) { throw 'exited' }
        if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
    }
    Start-Sleep -Milliseconds 900
    return @{ Proc = $p; Hwnd = $h }
}
function Stop-App($a) {
    [VD2.M]::PostMessageW($a.Hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    for ($i = 0; $i -lt 40; $i++) { Start-Sleep -Milliseconds 100; $a.Proc.Refresh(); if ($a.Proc.HasExited) { return $true } }
    $a.Proc.Kill(); return $false
}

$a = Start-App
$userDesktop = [FusionVD]::WindowDesktopId($a.Hwnd)
Write-Host ("app on user desktop: {0}  (IsOnCurrent={1})" -f $userDesktop, [FusionVD]::IsOnCurrent($a.Hwnd))

# 1) 建测试桌面（Win+Ctrl+D）：视图切到新桌面，app 留在旧桌面
[FusionVD]::Combo(0x5B, 0x44)
Write-Host ("after Win+Ctrl+D: app IsOnCurrent = {0}" -f [FusionVD]::IsOnCurrent($a.Hwnd))

# 2) 在新桌面上起一个实例，读它的桌面 id = 测试桌面 id
$b = Start-App
$testId = [FusionVD]::WindowDesktopId($b.Hwnd)
Write-Host ("test desktop id = {0}" -f $testId)
Stop-App $b | Out-Null

# 3) 把第一个 app 挪到测试桌面，然后激活它，验证是否切过去了
[FusionVD]::MoveTo($a.Hwnd, $testId)
Start-Sleep -Milliseconds 400
Write-Host ("after move: IsOnCurrent = {0}, id={1}" -f [FusionVD]::IsOnCurrent($a.Hwnd), [FusionVD]::WindowDesktopId($a.Hwnd))
[VD2.M]::SetForegroundWindow($a.Hwnd) | Out-Null
Start-Sleep -Milliseconds 900
Write-Host ("after SetForegroundWindow: IsOnCurrent = {0}" -f [FusionVD]::IsOnCurrent($a.Hwnd))

# 4) 回用户桌面：按一次 Win+Ctrl+Left
[FusionVD]::Combo(0x5B, 0x25)
Write-Host ("after Left: app IsOnCurrent = {0} (expect False)" -f [FusionVD]::IsOnCurrent($a.Hwnd))

Stop-App $a | Out-Null
@{
    TestDesktopId = $testId.ToString()
    UserDesktopId = $userDesktop.ToString()
} | ConvertTo-Json | Set-Content -LiteralPath "$root\artifacts\tmp\test_desktop.json" -Encoding utf8
Write-Host 'marker written'
Write-Host 'done'