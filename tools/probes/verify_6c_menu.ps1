$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Runtime.InteropServices;
using System.Drawing;
public class MC {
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
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, System.Text.StringBuilder s, int n);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
}
public class MenuProbe {
  static bool Same(Color a, Color b) { return a.ToArgb() == b.ToArgb(); }
  // [count,minX,minY,maxX,maxY] of differing pixels inside the given rect.
  public static int[] DiffBBox(Bitmap a, Bitmap b, int x0, int y0, int x1, int y1) {
    int count = 0, minX = int.MaxValue, minY = int.MaxValue, maxX = -1, maxY = -1;
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        if (!Same(a.GetPixel(x, y), b.GetPixel(x, y))) {
          ++count;
          if (x < minX) minX = x;
          if (y < minY) minY = y;
          if (x > maxX) maxX = x;
          if (y > maxY) maxY = y;
        }
      }
    }
    return new int[] { count, minX, minY, maxX, maxY };
  }
  // Non-white bbox (any channel < threshold) inside the given rect.
  public static int[] InkBBox(Bitmap a, int x0, int y0, int x1, int y1, int threshold) {
    int count = 0, minX = int.MaxValue, minY = int.MaxValue, maxX = -1, maxY = -1;
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        Color c = a.GetPixel(x, y);
        if (c.R < threshold || c.G < threshold || c.B < threshold) {
          ++count;
          if (x < minX) minX = x;
          if (y < minY) minY = y;
          if (x > maxX) maxX = x;
          if (y > maxY) maxY = y;
        }
      }
    }
    return new int[] { count, minX, minY, maxX, maxY };
  }
  public static int[] PixelDiff(Bitmap a, int ax, int ay, int bx, int by) {
    Color p = a.GetPixel(ax, ay), q = a.GetPixel(bx, by);
    int d = Math.Abs(p.R - q.R); d = Math.Max(d, Math.Abs(p.G - q.G)); d = Math.Max(d, Math.Abs(p.B - q.B));
    return new int[] { d, p.R, p.G, p.B, q.R, q.G, q.B };
  }
}
"@

[void][MC]::SetProcessDpiAwarenessContext([IntPtr](-4))
$root = 'D:\contribute\fusion_window'
$exe = "$root\build\Release\ui_menu_test.exe"
$dir = "$root\artifacts\m1_visual\5f2"
New-Item -ItemType Directory -Force -Path $dir | Out-Null
$fails = 0
function Check([bool]$ok, [string]$what, [string]$detail) {
  if ($ok) { Write-Output ("PASS " + $what + " " + $detail) }
  else { Write-Output ("FAIL " + $what + " " + $detail); $script:fails++ }
}

Get-Process ui_menu_test -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
$p = Start-Process -FilePath $exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) {
  Start-Sleep -Milliseconds 100
  $p.Refresh()
  if ($p.HasExited) { throw "ui_menu_test exited early, code=$($p.ExitCode)" }
  if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
}
if ($h -eq [IntPtr]::Zero) { throw 'ui_menu_test: no window in 20s' }

$fg = $false
[uint32]$fgPid = 0
for ($i = 0; $i -lt 30; $i++) {
  [void][MC]::SetForegroundWindow($h)
  Start-Sleep -Milliseconds 120
  if ([MC]::GetForegroundWindow() -eq $h) { $fg = $true; break }
  $fgHwnd = [MC]::GetForegroundWindow()
  if ($fgHwnd -ne [IntPtr]::Zero) {
    [uint32]$fgPid = 0
    $fgThread = [MC]::GetWindowThreadProcessId($fgHwnd, [ref]$fgPid)
    $self = [MC]::GetCurrentThreadId()
    if ($fgThread -ne 0 -and $fgThread -ne $self) {
      [void][MC]::AttachThreadInput($self, $fgThread, $true)
      [void][MC]::SetForegroundWindow($h)
      [void][MC]::AttachThreadInput($self, $fgThread, $false)
      Start-Sleep -Milliseconds 150
      if ([MC]::GetForegroundWindow() -eq $h) { $fg = $true; break }
    }
  }
}
if (-not $fg) { $p.Kill(); throw 'foreground gate failed: refusing to capture another window (R26)' }
$tid = [MC]::GetWindowThreadProcessId($h, [ref]$fgPid)
$cur = [MC]::GetCurrentThreadId()
[void][MC]::AttachThreadInput($cur, $tid, $true); [void][MC]::SetFocus($h); [void][MC]::AttachThreadInput($cur, $tid, $false)

$r = New-Object MC+RECT
[void][MC]::GetWindowRect($h, [ref]$r)
$cr = New-Object MC+RECT
[void][MC]::GetClientRect($h, [ref]$cr)
$origin = New-Object MC+POINT
[void][MC]::ClientToScreen($h, [ref]$origin)
$rw = $r.Right - $r.Left
$rh = $r.Bottom - $r.Top
$cw = $cr.Right - $cr.Left
$ch = $cr.Bottom - $cr.Top
$cx0 = $origin.X - $r.Left
$cy0 = $origin.Y - $r.Top
$scale = $cw / 640.0
Write-Output ("window=" + $rw + "x" + $rh + " client=" + $cw + "x" + $ch + " origin=" + $cx0 + "," + $cy0 + " scale=" + $scale)
Check ([Math]::Abs($scale - 2.0) -lt 0.05) 'scale' ("scale=" + $scale)

function Gun([int]$lx, [int]$ly) {
  [void][MC]::SetCursorPos($r.Left + $cx0 + [int]($lx * $scale), $r.Top + $cy0 + [int]($ly * $scale))
}
function Click([int]$lx, [int]$ly) {
  Gun $lx $ly
  Start-Sleep -Milliseconds 120
  [MC]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
  Start-Sleep -Milliseconds 70
  [MC]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
}
function Shot([string]$name) {
  $bmp = New-Object System.Drawing.Bitmap $rw, $rh
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc()
  [void][MC]::PrintWindow($h, $hdc, 2)
  $g.ReleaseHdc($hdc)
  $g.Dispose()
  $bmp.Save((Join-Path $dir $name), [System.Drawing.Imaging.ImageFormat]::Png)
  return $bmp
}
function Title {
  $sb = New-Object System.Text.StringBuilder 256
  [void][MC]::GetWindowTextW($h, $sb, 256)
  return $sb.ToString()
}
function CloseApp() {
  [void][MC]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
  Start-Sleep -Milliseconds 700
  $p.Refresh()
  if (-not $p.HasExited) { $p.Kill() }
}

$closed = Shot 'r6c_closed.png'
Start-Sleep -Milliseconds 200

# 1) click the leftmost top-level item ("File"): menu sits at client (340..640, 392..420)
Click 360 406
Start-Sleep -Milliseconds 900
$open = Shot 'r6c_open.png'
# Popup is the only ink above the menu band: locate it from the screenshot.
$ink = [MenuProbe]::InkBBox($open, $cx0, $cy0, $cx0 + $cw - 1, $cy0 + [int](390 * $scale) - 1, 245)
$popupL = $cx0 + 340 * $scale
$popupT = $ink[2]
$popupR = $ink[3]
Write-Output ("popup ink bbox=" + ($ink -join ','))
Check ($ink[0] -gt 500) 'popup-open' ("ink=" + $ink[0])

# 2) hover the "Open Recent" parent row (popup row index 1): flyout must flip left + shift up
$row1Y = $popupT + [int]((6 + 30 + 15) * $scale)
Gun ([int](340 + 30)) ([int](($row1Y - $cy0) / $scale))
Start-Sleep -Milliseconds 700
$fly = Shot 'r6c_flip_left.png'
$diff = [MenuProbe]::DiffBBox($open, $fly, $cx0, $cy0, [int]$popupL - 1, $cy0 + $ch - 1)
Write-Output ("flyout diff bbox (left of popup)=" + ($diff -join ','))
Check ($diff[0] -gt 2000) 'flyout-visible' ("changed=" + $diff[0])
Check ($diff[3] -le ($popupL + 3 * $scale)) 'flyout-flip-left' ("flyoutRight=" + $diff[3] + " popupLeft=" + [int]$popupL)
Check ($diff[4] -le ($cy0 + $ch - 1)) 'flyout-bottom-inside-client' ("flyoutBottom=" + $diff[4] + " clientBottom=" + ($cy0 + $ch - 1))
Check ($diff[2] -lt $row1Y) 'flyout-shift-up' ("flyoutTop=" + $diff[2] + " parentRowTop=" + ($row1Y - [int](15 * $scale)))

# 3) hover the disabled first child: same pixel color as an untouched row (no highlight)
$flyL = $diff[1]; $flyR = $diff[3]; $flyT = $diff[2]
$sx = $flyR - [int](15 * $scale)
$disY = $flyT + [int]((6 + 15) * $scale)
$okY = $flyT + [int]((6 + 5 * 30 + 15) * $scale)
Gun ([int](($flyL + $flyR) / 2 / $scale)) ([int](($disY - $cy0) / $scale))
Start-Sleep -Milliseconds 500
$dis = Shot 'r43_disabled.png'
$pd = [MenuProbe]::PixelDiff($dis, $sx, $disY, $sx, $okY)
Write-Output ("disabled-row pixel diff=" + ($pd -join ',') + " at x=" + $sx + " y1=" + $disY + " y2=" + $okY)
Check ($pd[0] -eq 0) 'disabled-no-highlight' ("maxChannelDiff=" + $pd[0])

# 4) click the disabled row -> command count must stay 0
$titleBefore = (Title)
Click ([int](($flyL + $flyR) / 2 / $scale)) ([int](($disY - $cy0) / $scale))
Start-Sleep -Milliseconds 600
$titleAfter = (Title)
Write-Output ("title before-disabled-click=[" + $titleBefore + "] after=[" + $titleAfter + "]")
Check ($titleAfter -eq 'menu-test triggers=0') 'disabled-click-no-command' ("title=" + $titleAfter)

# 5) click the first enabled child -> count becomes 1 (same flyout, same row geometry)
$enY = $flyT + [int]((6 + 30 + 15) * $scale)
Click ([int](($flyL + $flyR) / 2 / $scale)) ([int](($enY - $cy0) / $scale))
Start-Sleep -Milliseconds 600
$titleEnabled = (Title)
Write-Output ("title after-enabled-click=[" + $titleEnabled + "]")
Check ($titleEnabled -eq 'menu-test triggers=1') 'enabled-click-command' ("title=" + $titleEnabled)

# 6) crop evidence: flyout bottom vs window bottom (one interaction proves flip + shift)
$cropL = [Math]::Max(0, $diff[1] - [int](10 * $scale))
$cropT = [Math]::Max(0, $diff[2] - [int](10 * $scale))
$cropW = $rw - $cropL
$cropH = $rh - $cropT
$rect = New-Object System.Drawing.Rectangle $cropL, $cropT, $cropW, $cropH
$crop = $fly.Clone($rect, $fly.PixelFormat)
$crop.Save((Join-Path $dir 'r6c_shift_up.png'), [System.Drawing.Imaging.ImageFormat]::Png)
$crop.Dispose()

$closed.Dispose(); $open.Dispose(); $fly.Dispose(); $dis.Dispose()
CloseApp
Write-Output ("RESULT fails=" + $fails)
exit $fails

