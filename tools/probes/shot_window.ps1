param(
    [int]$Page = 13,
    [string]$Out = 'D:\contribute\fusion_window\artifacts\frames_ime\memo_top_now.png'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -Namespace SW -Name E -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageTimeoutW(IntPtr h, uint m, IntPtr w, IntPtr l, uint f, uint t, out IntPtr r);
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
'@

$root = 'D:\contribute\fusion_window'
$exe = "$root\build\Release\ui_gallery.exe"
$dump = "$root\artifacts\tmp\top_dump.txt"
Remove-Item -LiteralPath $dump -Force -ErrorAction SilentlyContinue
$env:FUSION_UI_TEST_DUMP = $dump

Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath $exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) {
    Start-Sleep -Milliseconds 200
    $p.Refresh()
    if ($p.HasExited) { throw 'exited' }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
}
Start-Sleep -Milliseconds 2500
[SW.E]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
[SW.E]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 500
$res = [IntPtr]::Zero
[SW.E]::SendMessageTimeoutW($h, 0x8070, [IntPtr]$Page, [IntPtr]::Zero, 0x0002, 1500, [ref]$res) | Out-Null
Start-Sleep -Milliseconds 1300

if (Test-Path $dump) {
    $line = Get-Content $dump -Tail 1
    $i = $line.IndexOf('box=')
    if ($i -ge 0) { Write-Host ('dump: ' + $line.Substring($i, [Math]::Min(150, $line.Length - $i))) }
    else { Write-Host ('dump: ' + $line) }
} else { Write-Host 'dump: (none)' }

$fg = [SW.E]::GetForegroundWindow()
if ($fg -ne $h) {
    [SW.E]::SetForegroundWindow($h) | Out-Null
    Start-Sleep -Milliseconds 500
    $fg = [SW.E]::GetForegroundWindow()
}
$ok = $fg -eq $h
if ($ok) {
    $wr = New-Object SW.E+RECT
    [SW.E]::GetWindowRect($h, [ref]$wr) | Out-Null
    $w = $wr.right - $wr.left
    $ht = $wr.bottom - $wr.top
    $bmp = New-Object System.Drawing.Bitmap $w, $ht
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($wr.left, $wr.top, 0, 0, $bmp.Size)
    $bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose()
    $bmp.Dispose()
    Write-Host ('shot: ' + $Out + ' ' + $w + 'x' + $ht)
} else {
    Write-Host 'shot: SKIPPED (not foreground, refuse to capture other windows)'
}

[SW.E]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
for ($i = 0; $i -lt 40; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { break }
}
if (-not $p.HasExited) { $p.Kill(); Write-Host 'close: killed' } else { Write-Host 'close: OK' }
Write-Host 'done'