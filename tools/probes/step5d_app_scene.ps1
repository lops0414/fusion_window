param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$Screenshot,
    [Parameter(Mandatory = $true)][string]$TsfLog,
    [Parameter(Mandatory = $true)][string]$WindowLog,
    [double]$ClickX = 380.0,
    [double]$ClickY = 100.0
)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class AppSceneProbe {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool ScreenToClient(IntPtr h, ref POINT p);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
}
"@
Add-Type -AssemblyName System.Drawing
[AppSceneProbe]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$exeName = [System.IO.Path]::GetFileNameWithoutExtension($Exe)
Get-Process -Name $exeName -ErrorAction SilentlyContinue | ForEach-Object { try { if ($_.Path -ieq $Exe) { $_.Kill(); $_.WaitForExit(2000) | Out-Null } } catch {} }
Remove-Item -LiteralPath $TsfLog -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $WindowLog -Force -ErrorAction SilentlyContinue
$env:FUSION_TSF_LOG = $TsfLog
$env:FUSION_WINDOW_TRACE_LOG = $WindowLog
$p = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "exited early code=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { throw 'no main window' }
for ($i = 0; $i -lt 100; $i++) {
    [AppSceneProbe]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 100
    if ([AppSceneProbe]::GetForegroundWindow() -eq $hwnd) { break }
}
Start-Sleep -Milliseconds 700
[AppSceneProbe+RECT]$client = New-Object AppSceneProbe+RECT
[AppSceneProbe]::GetClientRect($hwnd, [ref]$client) | Out-Null
$dpi = [AppSceneProbe]::GetDpiForWindow($hwnd)
if ($dpi -eq 0) { $dpi = 96 }
$scale = $dpi / 96.0
# input center in logical coords
$logicalX = $ClickX
$logicalY = $ClickY
$pt = New-Object AppSceneProbe+POINT
$pt.X = [int]($logicalX * $scale)
$pt.Y = [int]($logicalY * $scale)
[AppSceneProbe]::ClientToScreen($hwnd, [ref]$pt) | Out-Null
[AppSceneProbe]::ScreenToClient($hwnd, [ref]$pt) | Out-Null
$click = [IntPtr]((($pt.Y -shl 16) -bor ($pt.X -band 0xFFFF)))
[AppSceneProbe]::PostMessage($hwnd, 0x0200, [IntPtr]0, $click) | Out-Null
Start-Sleep -Milliseconds 60
[AppSceneProbe]::PostMessage($hwnd, 0x0201, [IntPtr]1, $click) | Out-Null
Start-Sleep -Milliseconds 80
[AppSceneProbe]::PostMessage($hwnd, 0x0202, [IntPtr]0, $click) | Out-Null
Start-Sleep -Milliseconds 600
# WM_CHAR: ni hao , shi jie
foreach ($code in 0x4F60, 0x597D, 0xFF0C, 0x4E16, 0x754C) {
    [AppSceneProbe]::PostMessage($hwnd, 0x0102, [IntPtr]$code, [IntPtr]1) | Out-Null
    Start-Sleep -Milliseconds 80
}
Start-Sleep -Milliseconds 700
[AppSceneProbe+RECT]$rect = New-Object AppSceneProbe+RECT
[AppSceneProbe]::GetWindowRect($hwnd, [ref]$rect) | Out-Null
$w = $rect.Right - $rect.Left
$h = $rect.Bottom - $rect.Top
$bmp = New-Object System.Drawing.Bitmap($w, $h)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($rect.Left, $rect.Top, 0, 0, (New-Object System.Drawing.Size($w, $h)))
$g.Dispose()
$bmp.Save($Screenshot, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
Write-Output "screenshot=$Screenshot rect=($($rect.Left),$($rect.Top),${w},${h}) dpi=$dpi"
$sw = [System.Diagnostics.Stopwatch]::StartNew()
[AppSceneProbe]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$exited = $p.WaitForExit(5000)
$sw.Stop()
Write-Output "wm_close exitMs=$($sw.ElapsedMilliseconds) exited=$exited code=$(if($exited){$p.ExitCode}else{'n/a'})"
Write-Output "--- window trace ---"
if (Test-Path $WindowLog) { Get-Content $WindowLog | Select-String -Pattern 'app:|buildHost|host' | Select-Object -First 12 | ForEach-Object { $_.Line.Trim() } }
Write-Output "--- tsf trace ---"
if (Test-Path $TsfLog) { Get-Content $TsfLog | Select-String -Pattern 'BindTextInput|OnTextChange|InitTextService|attach|Focus|IME state' | Select-Object -First 12 | ForEach-Object { $_.Line.Trim() } }