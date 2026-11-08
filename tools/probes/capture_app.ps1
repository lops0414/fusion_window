param(
    [Parameter(Mandatory=$true)][string]$Exe,
    [Parameter(Mandatory=$true)][string]$Out,
    [Parameter(Mandatory=$true)][string]$ProcessName,
    [int]$SettleMs = 3000
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type -Namespace SW -Name E -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
[DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
[DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
'@
[SW.E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null

$log = Join-Path (Split-Path -Parent $Out) 'capture_app.log'
Remove-Item -LiteralPath $Out -Force -ErrorAction SilentlyContinue
Get-Process $ProcessName -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) {
    Start-Sleep -Milliseconds 200
    $p.Refresh()
    if ($p.HasExited) { throw "$ProcessName exited early code=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
}
if ($h -eq [IntPtr]::Zero) { throw "$ProcessName main window not found" }
Start-Sleep -Milliseconds $SettleMs
[SW.E]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0040) | Out-Null
[SW.E]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 500
$fg = [SW.E]::GetForegroundWindow()
if ($fg -ne $h) {
    [SW.E]::SetForegroundWindow($h) | Out-Null
    Start-Sleep -Milliseconds 500
    $fg = [SW.E]::GetForegroundWindow()
}
if ($fg -ne $h) { throw "not foreground; refuse to capture (fg=$fg hwnd=$h)" }

# Move the mouse off the app: taskbar/Alt-Tab live preview thumbnails otherwise
# float over the window and get captured. Restore afterwards.
$savedCursor = [System.Windows.Forms.Cursor]::Position
[System.Windows.Forms.Cursor]::Position = [System.Drawing.Point]::new(4, 4)
Start-Sleep -Milliseconds 700

$wr = New-Object SW.E+RECT
[SW.E]::GetWindowRect($h, [ref]$wr) | Out-Null
$w = $wr.right - $wr.left
$ht = $wr.bottom - $wr.top
$bmp = New-Object System.Drawing.Bitmap $w, $ht
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($wr.left, $wr.top, 0, 0, $bmp.Size)
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
[System.Windows.Forms.Cursor]::Position = $savedCursor
Write-Host "shot: $Out ${w}x${ht} rect=($($wr.left),$($wr.top))"

$sw = [System.Diagnostics.Stopwatch]::StartNew()
[SW.E]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$closed = $false
for ($i = 0; $i -lt 40; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { $closed = $true; break }
}
$sw.Stop()
if (-not $closed) { $p.Kill(); Write-Host "close: KILLED after $($sw.ElapsedMilliseconds)ms" }
else { Write-Host "close: OK $($sw.ElapsedMilliseconds)ms" }