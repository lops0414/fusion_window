param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$Screenshot
)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class FocusProbe {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
Add-Type -AssemblyName System.Drawing
[FocusProbe]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
Get-Process -Name ([System.IO.Path]::GetFileNameWithoutExtension($Exe)) -ErrorAction SilentlyContinue | ForEach-Object { try { if ($_.Path -ieq $Exe) { $_.Kill(); $_.WaitForExit(2000) | Out-Null } } catch {} }
$p = Start-Process -FilePath $Exe -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "提前退出 exit=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $p.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { throw '没有主窗口' }
for ($i = 0; $i -lt 100; $i++) {
    [FocusProbe]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 100
    if ([FocusProbe]::GetForegroundWindow() -eq $hwnd) { break }
}
Start-Sleep -Milliseconds 800
$tabDown = [IntPtr](1 -bor (0x0F -shl 16))
$tabUp = [IntPtr]((1 -bor (0x0F -shl 16)) -bor 0xC0000000L)
for ($i = 0; $i -lt 2; $i++) {
    [FocusProbe]::SendMessage($hwnd, 0x0100, [IntPtr]0x09, $tabDown) | Out-Null
    [FocusProbe]::SendMessage($hwnd, 0x0101, [IntPtr]0x09, $tabUp) | Out-Null
    Start-Sleep -Milliseconds 250
}
Start-Sleep -Milliseconds 600
[FocusProbe+RECT]$rect = New-Object FocusProbe+RECT
[FocusProbe]::GetWindowRect($hwnd, [ref]$rect) | Out-Null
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
[FocusProbe]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$exited = $p.WaitForExit(5000)
$sw.Stop()
Write-Output "wm_close exitMs=$($sw.ElapsedMilliseconds) exited=$exited code=$(if($exited){$p.ExitCode}else{'n/a'})"