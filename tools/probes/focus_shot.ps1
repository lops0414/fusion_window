param(
    [int]$Page = 13,
    [string]$Out = 'D:\contribute\fusion_window\artifacts\frames_ime\memo_focus_now.png'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -Namespace FS -Name E -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
[StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
[DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
[DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, UIntPtr e);
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageTimeoutW(IntPtr h, uint m, IntPtr w, IntPtr l, uint f, uint t, out IntPtr r);
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
'@

$root = 'D:\contribute\fusion_window'
$exe = "$root\build\Release\ui_gallery.exe"
$dump = "$root\artifacts\tmp\focus_dump.txt"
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
[FS.E]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
[FS.E]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 500
$res = [IntPtr]::Zero
[FS.E]::SendMessageTimeoutW($h, 0x8070, [IntPtr]$Page, [IntPtr]::Zero, 0x0002, 1500, [ref]$res) | Out-Null
Start-Sleep -Milliseconds 1300

$box = $null
if (Test-Path $dump) {
    $line = Get-Content $dump -Tail 1
    if ($line -match 'box=([-\d.]+),([-\d.]+),([-\d.]+),([-\d.]+)') {
        $box = @([double]$Matches[1], [double]$Matches[2], [double]$Matches[3], [double]$Matches[4])
    }
}
if ($null -eq $box) { Write-Host 'no box in dump'; $p.Kill(); exit 1 }
Write-Host ('box=' + ($box -join ','))

$fg = [FS.E]::GetForegroundWindow()
if ($fg -ne $h) {
    [FS.E]::SetForegroundWindow($h) | Out-Null
    Start-Sleep -Milliseconds 500
    $fg = [FS.E]::GetForegroundWindow()
}
if ($fg -ne $h) {
    Write-Host 'SKIP: gallery not foreground (refuse to click/capture)'
    [FS.E]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 800
    if (-not $p.HasExited) { $p.Kill() }
    exit 2
}

$o = New-Object FS.E+POINT
[FS.E]::ClientToScreen($h, [ref]$o) | Out-Null
$scale = 2.0
$cx = $o.x + [int](($box[0] + 80) * $scale)
$cy = $o.y + [int](($box[1] + 30) * $scale)
$focused = $false
for ($k = 0; $k -lt 10; $k++) {
    [FS.E]::PostMessageW($h, 0x0100, [IntPtr]0x09, [IntPtr]1) | Out-Null
    Start-Sleep -Milliseconds 200
    if (Test-Path $dump) {
        $d = Get-Content $dump -Tail 1
        if ($d -match 'focused=1') { $focused = $true; break }
    }
}
Write-Host ('focused=' + $focused)
Start-Sleep -Milliseconds 400

$wr = New-Object FS.E+RECT
[FS.E]::GetWindowRect($h, [ref]$wr) | Out-Null
$w = $wr.right - $wr.left
$ht = $wr.bottom - $wr.top
$bmp = New-Object System.Drawing.Bitmap $w, $ht
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($wr.left, $wr.top, 0, 0, $bmp.Size)
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose()
$bmp.Dispose()
Write-Host ('shot: ' + $Out)

[FS.E]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
for ($i = 0; $i -lt 40; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { break } }
if (-not $p.HasExited) { $p.Kill(); Write-Host 'close: killed' } else { Write-Host 'close: OK' }
Write-Host 'done'