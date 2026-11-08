param(
    [Parameter(Mandatory=$true)][string]$Prefix
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Runtime.InteropServices;
using System.Drawing;
public class SB {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, IntPtr e);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool t);
  [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr h);
  [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
}
"@
[void][SB]::SetProcessDpiAwarenessContext([IntPtr](-4))
$root = 'D:\contribute\fusion_window'
$dir = "$root\artifacts\m1_visual\6a0b"
New-Item -ItemType Directory -Force -Path $dir | Out-Null

function Foreground([IntPtr]$h) {
  for ($i = 0; $i -lt 30; $i++) {
    [void][SB]::SetForegroundWindow($h)
    Start-Sleep -Milliseconds 120
    if ([SB]::GetForegroundWindow() -eq $h) { return $true }
    $fgHwnd = [SB]::GetForegroundWindow()
    if ($fgHwnd -ne [IntPtr]::Zero) {
      [uint32]$fgPid = 0
      $fgThread = [SB]::GetWindowThreadProcessId($fgHwnd, [ref]$fgPid)
      $self = [SB]::GetCurrentThreadId()
      if ($fgThread -ne 0 -and $fgThread -ne $self) {
        [void][SB]::AttachThreadInput($self, $fgThread, $true)
        [void][SB]::SetForegroundWindow($h)
        [void][SB]::AttachThreadInput($self, $fgThread, $false)
        Start-Sleep -Milliseconds 150
        if ([SB]::GetForegroundWindow() -eq $h) { return $true }
      }
    }
  }
  return $false
}

function WaitWindow($p) {
  for ($i = 0; $i -lt 200; $i++) {
    Start-Sleep -Milliseconds 100
    $p.Refresh()
    if ($p.HasExited) { throw "process exited early, code=$($p.ExitCode)" }
    if ($p.MainWindowHandle -ne [IntPtr]::Zero) { return $p.MainWindowHandle }
  }
  throw 'no window in 20s'
}

function ParkCursor([IntPtr]$h) {
  $r = New-Object SB+RECT
  [void][SB]::GetWindowRect($h, [ref]$r)
  $sw = [SB]::GetSystemMetrics(0); $sh = [SB]::GetSystemMetrics(1)
  $x = $r.Right + 20; $y = $r.Top + 20
  if ($x -ge $sw - 2) { $x = [Math]::Max(2, $r.Left - 20); $y = [Math]::Max(2, $r.Bottom - 20) }
  if ($y -ge $sh - 2) { $y = [Math]::Max(2, $r.Top - 20) }
  [void][SB]::SetCursorPos($x, $y)
}

function ClientInfo([IntPtr]$h) {
  $r = New-Object SB+RECT
  [void][SB]::GetWindowRect($h, [ref]$r)
  $cl = New-Object SB+RECT
  [void][SB]::GetClientRect($h, [ref]$cl)
  $o = New-Object SB+POINT
  [void][SB]::ClientToScreen($h, [ref]$o)
  return @{ W = $r.Right - $r.Left; H = $r.Bottom - $r.Top;
            X = $o.X - $r.Left; Y = $o.Y - $r.Top;
            CW = $cl.Right - $cl.Left; CH = $cl.Bottom - $cl.Top }
}

function CropClient([System.Drawing.Bitmap]$bmp, $ci, [string]$name) {
  $rect = New-Object System.Drawing.Rectangle $ci.X, $ci.Y, $ci.CW, $ci.CH
  $crop = $bmp.Clone($rect, $bmp.PixelFormat)
  $crop.Save((Join-Path $dir $name), [System.Drawing.Imaging.ImageFormat]::Png)
  $crop.Dispose()
  $bmp.Dispose()
}

function PrintShot([IntPtr]$h, [string]$name) {
  $ci = ClientInfo $h
  $bmp = New-Object System.Drawing.Bitmap $ci.W, $ci.H
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc(); [void][SB]::PrintWindow($h, $hdc, 2); $g.ReleaseHdc($hdc); $g.Dispose()
  CropClient $bmp $ci $name
}

function ScreenShot([IntPtr]$h, [string]$name) {
  # PrintWindow (not CopyFromScreen): gallery content is DComp; screen capture
  # picks up always-on-top docks and can miss frames. Crop to the client area.
  $ci = ClientInfo $h
  $bmp = New-Object System.Drawing.Bitmap $ci.W, $ci.H
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc(); [void][SB]::PrintWindow($h, $hdc, 2); $g.ReleaseHdc($hdc); $g.Dispose()
  CropClient $bmp $ci $name
}

function Shutdown($p, [IntPtr]$h) {
  [void][SB]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
  Start-Sleep -Milliseconds 800
  $p.Refresh()
  if (-not $p.HasExited) { $p.Kill() }
}

# ---- ui_hello (default theme) ----
Get-Process ui_hello -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 300
$p = Start-Process -FilePath "$root\build\Release\ui_hello.exe" -PassThru
$h = WaitWindow $p
if (-not (Foreground $h)) { $p.Kill(); throw 'hello foreground gate failed' }
ParkCursor $h
Start-Sleep -Milliseconds 900
PrintShot $h "$($Prefix)_hello.png"
Shutdown $p $h

# ---- ui_gallery page 0 / 13, two frames each (dynamic mask) ----
Get-Process ui_gallery -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
$h = WaitWindow $p
if (-not (Foreground $h)) { $p.Kill(); throw 'gallery foreground gate failed' }
ParkCursor $h
Start-Sleep -Milliseconds 1800
foreach ($pg in @(0, 13)) {
  # switch page through the same WM_APP+0x70 used by the nav list
  [void][SB]::PostMessage($h, 0x8070, [IntPtr]$pg, [IntPtr]::Zero)
  Start-Sleep -Milliseconds 1200
  ParkCursor $h
  ScreenShot $h "$($Prefix)_p$($pg)_a.png"
  Start-Sleep -Milliseconds 900
  ScreenShot $h "$($Prefix)_p$($pg)_b.png"
}
Shutdown $p $h

# ---- fusion_window demo with File menu open ----
Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath "$root\build\Release\fusion_window.exe" -PassThru
$h = WaitWindow $p
if (-not (Foreground $h)) { $p.Kill(); throw 'demo foreground gate failed' }
$cr = New-Object SB+RECT
[void][SB]::GetWindowRect($h, [ref]$cr)
$cl = New-Object SB+RECT
[void][SB]::GetClientRect($h, [ref]$cl)
$origin = New-Object SB+POINT
[void][SB]::ClientToScreen($h, [ref]$origin)
$scale = ($cl.Right - $cl.Left) / 960.0
[void][SB]::SetCursorPos($origin.X + [int](240 * $scale), $origin.Y + [int](14 * $scale))
Start-Sleep -Milliseconds 200
[SB]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 70
[SB]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 900
PrintShot $h "$($Prefix)_demo_menu.png"
Shutdown $p $h
Write-Output "captured prefix=$Prefix"