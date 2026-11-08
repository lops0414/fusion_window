$ErrorActionPreference = 'Stop'
$root = 'D:\contribute\fusion_window'
. "$root\artifacts\selftest\shared\TestDesktop.ps1"

$log = "$root\artifacts\tmp\desk_selftest.txt"
Remove-Item -LiteralPath $log -Force -ErrorAction SilentlyContinue

$s = New-TestDesktopSession -Exe "$root\build\Release\ui_gallery.exe" `
    -Env @{ FUSION_GALLERY_SELFTEST = '1'; FUSION_GALLERY_LOG = $log }
try {
    Write-Host ("session: desktop='{0}' created={1} pid={2} hwnd=0x{3:X}" -f `
        $s.DesktopName, $s.DesktopCreated, $s.Process.Id, $s.Hwnd.ToInt64())
    if ($s.Hwnd -eq [IntPtr]::Zero) { throw 'no window on test desktop' }
    $png = "$root\artifacts\frames_ime\desk_shot.png"
    $ok = Save-DesktopScreenshot -Session $s -Path $png
    Write-Host ("screenshot(PrintWindow) ok={0} -> {1}" -f $ok, $png)
    # 等自检自己跑完（它跑完会退出）
    for ($i = 0; $i -lt 120; $i++) {
        Start-Sleep -Milliseconds 500; $s.Process.Refresh()
        if ($s.Process.HasExited) { break }
    }
    $s.Process.Refresh()
    Write-Host ("exited={0} exitCode={1}" -f $s.Process.HasExited, $(if ($s.Process.HasExited) { $s.Process.ExitCode } else { 'n/a' }))
} finally {
    Close-TestDesktopSession $s
}
'--- 自检关键行 ---'
if (Test-Path $log) {
    Get-Content $log | Select-String -Pattern 'draw firstMs|summary|FAIL' | ForEach-Object { '  ' + $_.Line.Trim() }
} else { '  (no log)' }
'--- 用户桌面上是否出现过窗口（应为 none）---'
Add-Type -Namespace UD -Name W -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
public delegate bool EnumProc(IntPtr h, IntPtr l);
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, System.Text.StringBuilder sb, int n);
[DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
'@
$found = New-Object System.Collections.ArrayList
$cb = [UD.W+EnumProc]{ param($h, $l)
    $sb = New-Object System.Text.StringBuilder 512
    [UD.W]::GetWindowTextW($h, $sb, 512) | Out-Null
    if ($sb.ToString() -like '*Gallery Dev*' -and [UD.W]::IsWindowVisible($h)) { [void]$found.Add($sb.ToString()) }
    return $true
}
[UD.W]::EnumWindows($cb, [IntPtr]::Zero) | Out-Null
if ($found.Count -eq 0) { '  none' } else { $found | ForEach-Object { '  ' + $_ } }
Write-Host 'done'