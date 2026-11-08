param(
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\m1_visual\5f2i',
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window_r46.exe'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Runtime.InteropServices;
using System.Drawing;
public class R46F {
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
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool t);
  [DllImport("user32.dll")] public static extern IntPtr SetFocus(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  public static int[] Diff(string aPath, string bPath, int x0, int y0, int x1, int y1) {
    using (Bitmap a = new Bitmap(aPath)) using (Bitmap b = new Bitmap(bPath)) {
      int n = 0;
      for (int y = Math.Max(0, y0); y <= y1 && y < a.Height && y < b.Height; ++y)
        for (int x = Math.Max(0, x0); x <= x1 && x < a.Width && x < b.Width; ++x)
          if (a.GetPixel(x, y).ToArgb() != b.GetPixel(x, y).ToArgb()) ++n;
      return new int[] { n };
    }
  }
}
"@
[void][R46F]::SetProcessDpiAwarenessContext([IntPtr](-4))
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$lines = New-Object System.Collections.Generic.List[string]
function Say([string]$s) { Write-Output $s; $script:lines.Add($s) }
$procName = [System.IO.Path]::GetFileNameWithoutExtension($Exe)
Get-Process $procName -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { throw "early exit" }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
if ($h -eq [IntPtr]::Zero) { throw 'no window' }
$fg = $false
for ($i = 0; $i -lt 40; $i++) {
  [void][R46F]::SetForegroundWindow($h); Start-Sleep -Milliseconds 120
  if ([R46F]::GetForegroundWindow() -eq $h) { $fg = $true; break }
  $f = [R46F]::GetForegroundWindow()
  if ($f -ne [IntPtr]::Zero) {
    [uint32]$opp = 0; $t = [R46F]::GetWindowThreadProcessId($f, [ref]$opp); $self = [R46F]::GetCurrentThreadId()
    if ($t -ne 0 -and $t -ne $self) { [void][R46F]::AttachThreadInput($self, $t, $true); [void][R46F]::SetForegroundWindow($h); [void][R46F]::AttachThreadInput($self, $t, $false); Start-Sleep -Milliseconds 150; if ([R46F]::GetForegroundWindow() -eq $h) { $fg = $true; break } }
  }
}
if (-not $fg) { $p.Kill(); throw 'foreground gate failed' }
[uint32]$op = 0; $tid = [R46F]::GetWindowThreadProcessId($h, [ref]$op); $cur = [R46F]::GetCurrentThreadId()
[void][R46F]::AttachThreadInput($cur, $tid, $true); [void][R46F]::SetFocus($h); [void][R46F]::AttachThreadInput($cur, $tid, $false)
$cl = New-Object R46F+RECT; [void][R46F]::GetClientRect($h, [ref]$cl)
$cw = $cl.Right - $cl.Left; $ch = $cl.Bottom - $cl.Top; $scale = $cw / 960.0; $captionPx = [int](28 * $scale)
Say ("client=${cw}x${ch} scale=$scale captionPx=$captionPx")
function Park() { $r = New-Object R46F+RECT; [void][R46F]::GetWindowRect($h, [ref]$r); [void][R46F]::SetCursorPos(($r.Right + 20), ($r.Top + 20)) }
function Pt([int]$lx, [int]$ly) { $pt = New-Object R46F+POINT; $o = New-Object R46F+POINT; [void][R46F]::ClientToScreen($h, [ref]$o); $pt.X = $o.X + [int]($lx * $scale); $pt.Y = $o.Y + [int]($ly * $scale); return $pt }
function Shot([string]$name) {
  $r = New-Object R46F+RECT; [void][R46F]::GetWindowRect($h, [ref]$r); $ci = New-Object R46F+RECT; [void][R46F]::GetClientRect($h, [ref]$ci); $o = New-Object R46F+POINT; [void][R46F]::ClientToScreen($h, [ref]$o)
  $bmp = New-Object System.Drawing.Bitmap ($r.Right - $r.Left), ($r.Bottom - $r.Top); $g = [System.Drawing.Graphics]::FromImage($bmp); $hdc = $g.GetHdc(); [void][R46F]::PrintWindow($h, $hdc, 2); $g.ReleaseHdc($hdc); $g.Dispose()
  $rect = New-Object System.Drawing.Rectangle ($o.X - $r.Left), ($o.Y - $r.Top), ($ci.Right - $ci.Left), ($ci.Bottom - $ci.Top)
  $crop = $bmp.Clone($rect, $bmp.PixelFormat); $path = Join-Path $OutDir $name; $crop.Save($path, [System.Drawing.Imaging.ImageFormat]::Png); $crop.Dispose(); $bmp.Dispose(); return $path
}
$fails = 0
function Check([bool]$ok, [string]$what, [string]$detail) { if ($ok) { Say ("PASS " + $what + " " + $detail) } else { Say ("FAIL " + $what + " " + $detail); $script:fails++ } }

Park; Start-Sleep -Milliseconds 1600
$base = Shot 'final_title_baseline.png'
$band = Pt 240 14
[void][R46F]::SetCursorPos($band.X, $band.Y); Start-Sleep -Milliseconds 500
$menuA = Shot 'final_menu_a.png'
[void][R46F]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 80
[void][R46F]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 800
$open = Shot 'final_click_open.png'
[void][R46F]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 80
[void][R46F]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 800
$closed = Shot 'final_closed_menu.png'
$capSame = [R46F]::Diff($menuA, $closed, 0, 0, $cw - 1, $captionPx - 1)
$popSame = [R46F]::Diff($menuA, $closed, [int](200 * $scale), $captionPx, [int](600 * $scale), [int](400 * $scale))
Say ("R47 b: captionVsMenuA=" + $capSame[0] + " popupVsMenuA=" + $popSame[0])
Check (($capSame[0] -eq 0) -and ($popSame[0] -eq 0)) 'r47-b-band-stays-menu' ("cap=" + $capSame[0] + " popup=" + $popSame[0])
Park; Start-Sleep -Milliseconds 900
$title = Shot 'final_title_after_close.png'
$rest = [R46F]::Diff($base, $title, 0, 0, $cw - 1, $captionPx - 1)
Say ("R46 d / R47 c: captionVsBaseline=" + $rest[0])
Check ($rest[0] -eq 0) 'd-title-icon-restored' ("diff=" + $rest[0])
$before = New-Object R46F+RECT; [void][R46F]::GetWindowRect($h, [ref]$before)
$start = Pt 60 14
[void][R46F]::SetCursorPos($start.X, $start.Y); Start-Sleep -Milliseconds 300
[void][R46F]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 120
for ($i = 1; $i -le 10; $i++) { [void][R46F]::SetCursorPos($start.X, ($start.Y + [int]($i * 6 * $scale))); Start-Sleep -Milliseconds 40 }
[void][R46F]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 500
$after = New-Object R46F+RECT; [void][R46F]::GetWindowRect($h, [ref]$after)
$dy = $after.Top - $before.Top
Say ("R46 a: drag x=60 before=(" + $before.Left + "," + $before.Top + ") after=(" + $after.Left + "," + $after.Top + ") dy=" + $dy)
Check ([Math]::Abs($dy) -gt [int](40 * $scale)) 'a-band-drag' ("dy=" + $dy)
[void][R46F]::SetWindowPos($h, [IntPtr]::Zero, $before.Left, $before.Top, 0, 0, 0x0001 -bor 0x0004)
Start-Sleep -Milliseconds 400
$dragShot = Shot 'final_after_drag.png'
Say ('drag screenshot=' + $dragShot)
$t0 = Get-Date; [void][R46F]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
$closedOk = $false
for ($i = 0; $i -lt 40; $i++) { Start-Sleep -Milliseconds 50; $p.Refresh(); if ($p.HasExited) { $closedOk = $true; break } }
$ms = [int]((Get-Date) - $t0).TotalMilliseconds
Say ("close exited=" + $closedOk + " ms=" + $ms)
Check ($closedOk -and $ms -lt 2000) 'close-under-2s' ("ms=" + $ms)
if (-not $p.HasExited) { $p.Kill() }
$lines | Set-Content -LiteralPath (Join-Path $OutDir 'final_result.txt') -Encoding UTF8
Write-Output ("RESULT fails=" + $fails)
exit $fails