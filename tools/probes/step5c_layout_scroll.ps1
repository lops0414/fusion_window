param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$Screenshot,
    [int]$WheelTicks = 3,
    [double]$XFrac = 0.25,
    [double]$YFrac = 0.6
)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class LayoutProbe {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
}
"@
Add-Type -AssemblyName System.Drawing
[LayoutProbe]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
Get-Process -Name ([System.IO.Path]::GetFileNameWithoutExtension($Exe)) -ErrorAction SilentlyContinue | ForEach-Object { try { if ($_.Path -ieq $Exe) { $_.Kill(); $_.WaitForExit(2000) | Out-Null } } catch {} }
$p = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "exited early exit=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { throw 'no main window' }
for ($i = 0; $i -lt 100; $i++) {
    [LayoutProbe]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 100
    if ([LayoutProbe]::GetForegroundWindow() -eq $hwnd) { break }
}
Start-Sleep -Milliseconds 600
[LayoutProbe+RECT]$client = New-Object LayoutProbe+RECT
[LayoutProbe]::GetClientRect($hwnd, [ref]$client) | Out-Null
# ????????? 960x640?????????? x=25%, y=60%??
$pt = New-Object LayoutProbe+POINT
$pt.X = [int](($client.Right - $client.Left) * $XFrac)
$pt.Y = [int](($client.Bottom - $client.Top) * $YFrac)
[LayoutProbe]::ClientToScreen($hwnd, [ref]$pt) | Out-Null
[LayoutProbe]::SetCursorPos($pt.X, $pt.Y) | Out-Null
$wheelDown = [IntPtr]((([int](-120) -band 0xFFFF) -shl 16) -bor 0x0001)
$wheelUp = [IntPtr]((([int](120) -band 0xFFFF) -shl 16) -bor 0x0001)
for ($i = 0; $i -lt $WheelTicks; $i++) {
    [LayoutProbe]::SendMessage($hwnd, 0x020A, $wheelDown, [IntPtr]((($pt.Y -shl 16) -bor ($pt.X -band 0xFFFF)))) | Out-Null
    Start-Sleep -Milliseconds 160
}
Start-Sleep -Milliseconds 500
[LayoutProbe+RECT]$rect = New-Object LayoutProbe+RECT
[LayoutProbe]::GetWindowRect($hwnd, [ref]$rect) | Out-Null
$w = $rect.Right - $rect.Left
$h = $rect.Bottom - $rect.Top
$bmp = New-Object System.Drawing.Bitmap($w, $h)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($rect.Left, $rect.Top, 0, 0, (New-Object System.Drawing.Size($w, $h)))
$g.Dispose()
$bmp.Save($Screenshot, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
Write-Output "screenshot=$Screenshot rect=($($rect.Left),$($rect.Top),${w},${h})"
$sw = [System.Diagnostics.Stopwatch]::StartNew()
[LayoutProbe]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$exited = $p.WaitForExit(5000)
$sw.Stop()
Write-Output "wm_close exitMs=$($sw.ElapsedMilliseconds) exited=$exited code=$(if($exited){$p.ExitCode}else{'n/a'})"