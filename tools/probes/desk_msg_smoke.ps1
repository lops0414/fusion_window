$ErrorActionPreference = 'Stop'
$root = 'D:\contribute\fusion_window'
. "$root\artifacts\selftest\shared\TestDesktop.ps1"

$dump = "$root\artifacts\tmp\desk_dump.txt"
Remove-Item -LiteralPath $dump -Force -ErrorAction SilentlyContinue
$s = New-TestDesktopSession -Exe "$root\build\Release\ui_gallery.exe" -Env @{ FUSION_UI_TEST_DUMP = $dump }
try {
    Write-Host ("pid={0} hwnd=0x{1:X} desktop={2}" -f $s.Process.Id, $s.Hwnd.ToInt64(), $s.DesktopName)
    Start-Sleep -Milliseconds 2500
    Write-Host ("dump exists after launch: {0}" -f (Test-Path $dump))
    # 切页 + 点进输入框（用消息，不碰鼠标）
    Send-DesktopMessage -Session $s -Msg 0x8070 -W ([IntPtr]13) | Out-Null
    Start-Sleep -Milliseconds 900
    for ($i = 0; $i -lt 30; $i++) {
        Send-DesktopMessage -Session $s -Msg 0x0102 -W ([IntPtr]0x41) -L ([IntPtr]1) | Out-Null
        Start-Sleep -Milliseconds 40
    }
    Start-Sleep -Milliseconds 500
    if (Test-Path $dump) {
        $last = Get-Content $dump -Tail 1
        Write-Host ("dump tail: " + $last.Substring(0, [Math]::Min(160, $last.Length)))
    } else { Write-Host 'dump still missing' }
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    [FusionDesk]::PostMessageW($s.Hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    $closed = $false
    for ($i = 0; $i -lt 50; $i++) { Start-Sleep -Milliseconds 100; $s.Process.Refresh(); if ($s.Process.HasExited) { $closed = $true; break } }
    Write-Host ("close: {0} {1} ms" -f $(if ($closed) { 'OK' } else { 'HUNG' }), $sw.ElapsedMilliseconds)
} finally {
    Close-TestDesktopSession $s
}
Write-Host 'done'