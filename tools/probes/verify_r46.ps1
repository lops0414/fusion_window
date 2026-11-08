param(
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\m1_visual\5f2h'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Runtime.InteropServices;
using System.Drawing;
public class R46 {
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
  [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
  [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  public static int[] DiffRect(string aPath, string bPath, int x0, int y0, int x1, int y1, string outPath) {
    using (Bitmap a = new Bitmap(aPath)) using (Bitmap b = new Bitmap(bPath)) {
      int count = 0, minX = int.MaxValue, minY = int.MaxValue, maxX = -1, maxY = -1;
      using (Bitmap d = new Bitmap(a.Width, a.Height))
      using (Graphics g = Graphics.FromImage(d)) {
        g.Clear(Color.FromArgb(255, 245, 245, 245));
        for (int y = y0; y <= y1 && y < a.Height; ++y) {
          for (int x = x0; x <= x1 && x < a.Width; ++x) {
            Color p = a.GetPixel(x, y), q = b.GetPixel(x, y);
            if (p.ToArgb() != q.ToArgb()) {
              d.SetPixel(x, y, Color.Red); ++count;
              if (x < minX) minX = x;
              if (y < minY) minY = y;
              if (x > maxX) maxX = x;
              if (y > maxY) maxY = y;
            }
          }
        }
        if (!string.IsNullOrEmpty(outPath)) d.Save(outPath, System.Drawing.Imaging.ImageFormat.Png);
      }
      if (count == 0) { minX = 0; minY = 0; maxX = 0; maxY = 0; }
      return new int[] { count, minX, minY, maxX, maxY };
    }
  }
  public static int PixelDiffAt(string aPath, string bPath, int x, int y) {
    using (Bitmap a = new Bitmap(aPath)) using (Bitmap b = new Bitmap(bPath)) {
      Color p = a.GetPixel(x, y), q = b.GetPixel(x, y);
      int d = Math.Abs(p.R - q.R); d = Math.Max(d, Math.Abs(p.G - q.G)); d = Math.Max(d, Math.Abs(p.B - q.B));
      return d;
    }
  }
}
"@
[void][R46]::SetProcessDpiAwarenessContext([IntPtr](-4))
$root = 'D:\contribute\fusion_window'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$log = Join-Path $OutDir 'nc_trace.txt'
Remove-Item -LiteralPath $log -Force -ErrorAction SilentlyContinue
$env:FUSION_NC_TRACE = $log
Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$p = Start-Process -FilePath "$root\build\Release\fusion_window.exe" -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) {
  Start-Sleep -Milliseconds 100
  $p.Refresh()
  if ($p.HasExited) { throw "demo exited early code=$($p.ExitCode)" }
  if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break }
}
if ($h -eq [IntPtr]::Zero) { throw 'no demo window' }
$fg = $false
for ($i = 0; $i -lt 40; $i++) {
  [void][R46]::SetForegroundWindow($h)
  Start-Sleep -Milliseconds 120
  if ([R46]::GetForegroundWindow() -eq $h) { $fg = $true; break }
  $f = [R46]::GetForegroundWindow()
  if ($f -ne [IntPtr]::Zero) {
    [uint32]$pid2 = 0
    $t = [R46]::GetWindowThreadProcessId($f, [ref]$pid2)
    $self = [R46]::GetCurrentThreadId()
    if ($t -ne 0 -and $t -ne $self) {
      [void][R46]::AttachThreadInput($self, $t, $true)
      [void][R46]::SetForegroundWindow($h)
      [void][R46]::AttachThreadInput($self, $t, $false)
      Start-Sleep -Milliseconds 150
      if ([R46]::GetForegroundWindow() -eq $h) { $fg = $true; break }
    }
  }
}
if (-not $fg) { $p.Kill(); throw 'demo foreground gate failed' }
[uint32]$pid3 = 0
$tid = [R46]::GetWindowThreadProcessId($h, [ref]$pid3)
$cur = [R46]::GetCurrentThreadId()
[void][R46]::AttachThreadInput($cur, $tid, $true); [void][R46]::SetFocus($h); [void][R46]::AttachThreadInput($cur, $tid, $false)

$r = New-Object R46+RECT; [void][R46]::GetWindowRect($h, [ref]$r)
$cl = New-Object R46+RECT; [void][R46]::GetClientRect($h, [ref]$cl)
$o = New-Object R46+POINT; [void][R46]::ClientToScreen($h, [ref]$o)
$cw = $cl.Right - $cl.Left; $ch = $cl.Bottom - $cl.Top
$scale = $cw / 960.0
$captionPx = [int](28 * $scale)
Write-Output ("window=" + ($r.Right - $r.Left) + "x" + ($r.Bottom - $r.Top) + " client=" + $cw + "x" + $ch + " scale=" + $scale)

function Park() {
  $rr = New-Object R46+RECT; [void][R46]::GetWindowRect($h, [ref]$rr)
  $sw = [R46]::GetSystemMetrics(0); $sh = [R46]::GetSystemMetrics(1)
  $x = $rr.Right + 20; $y = $rr.Top + 20
  if ($x -ge $sw - 2) { $x = [Math]::Max(2, $rr.Left - 20); $y = [Math]::Max(2, $rr.Bottom - 20) }
  if ($y -ge $sh - 2) { $y = [Math]::Max(2, $rr.Top - 20) }
  [void][R46]::SetCursorPos($x, $y)
}
function ClientPt([int]$lx, [int]$ly) {
  $pt = New-Object R46+POINT
  $pt.X = [int]($lx * $scale); $pt.Y = [int]($ly * $scale)
  $oo = New-Object R46+POINT; [void][R46]::ClientToScreen($h, [ref]$oo)
  $pt.X += $oo.X; $pt.Y += $oo.Y
  return $pt
}
function Shot([string]$name) {
  $rr = New-Object R46+RECT; [void][R46]::GetWindowRect($h, [ref]$rr)
  $ci = New-Object R46+RECT; [void][R46]::GetClientRect($h, [ref]$ci)
  $oo = New-Object R46+POINT; [void][R46]::ClientToScreen($h, [ref]$oo)
  $bmp = New-Object System.Drawing.Bitmap ($rr.Right - $rr.Left), ($rr.Bottom - $rr.Top)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc(); [void][R46]::PrintWindow($h, $hdc, 2); $g.ReleaseHdc($hdc); $g.Dispose()
  $rect = New-Object System.Drawing.Rectangle ($oo.X - $rr.Left), ($oo.Y - $rr.Top), ($ci.Right - $ci.Left), ($ci.Bottom - $ci.Top)
  $crop = $bmp.Clone($rect, $bmp.PixelFormat)
  $path = Join-Path $OutDir $name
  $crop.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
  $crop.Dispose(); $bmp.Dispose()
  return $path
}
function NcOpenCount() {
  if (-not (Test-Path $log)) { return 0 }
  return (Get-Content $log | Select-String -Pattern 'nc open-menu').Count
}

$fails = 0
function Check([bool]$ok, [string]$what, [string]$detail) {
  if ($ok) { Write-Output ("PASS " + $what + " " + $detail) }
  else { Write-Output ("FAIL " + $what + " " + $detail); $script:fails++ }
}

Park
Start-Sleep -Milliseconds 1200
$base = Shot 'r46_baseline.png'
$base2 = Shot 'r46_baseline2.png'
$baseNoise = [R46]::DiffRect($base, $base2, 0, 0, $cw - 1, $captionPx - 1, (Join-Path $OutDir 'r46_baseline_noise.png'))
Write-Output ('baseline caption noise=' + ($baseNoise -join ','))

# e) progress bar animation: two frames 1.2s apart, left panel must change
$t1 = Shot 'r46_progress_t1.png'
Start-Sleep -Milliseconds 1200
$t2 = Shot 'r46_progress_t2.png'
$prog = [R46]::DiffRect($t1, $t2, 0, $captionPx, [int](200 * $scale), $ch - 1, (Join-Path $OutDir 'r46_progress_diff.png'))
Write-Output ("progress diff count=" + $prog[0] + " bbox=(" + $prog[1] + "," + $prog[2] + ")-(" + $prog[3] + "," + $prog[4] + ")")
Check ($prog[0] -gt 50) 'e-progress-animating' ("changed=" + $prog[0])

# b) single click toggle: one open command per click, popup appears then closes
$openBefore = NcOpenCount
$click = ClientPt 240 14
[void][R46]::SetCursorPos($click.X, $click.Y)
Start-Sleep -Milliseconds 200
[R46]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 80
[R46]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 900
$open1 = NcOpenCount
$picOpen = Shot 'r46_click_open.png'
$popupDiff = [R46]::DiffRect($base, $picOpen, [int](200 * $scale), $captionPx, $cw - 1, [int](400 * $scale), (Join-Path $OutDir 'r46_popup_diff.png'))
Write-Output ("after 1st click: openCmds=" + ($open1 - $openBefore) + " popupChanged=" + $popupDiff[0])
Check (($open1 - $openBefore) -eq 1) 'b-single-open-command' ("delta=" + ($open1 - $openBefore))
Check ($popupDiff[0] -gt 500) 'b-popup-visible' ("changed=" + $popupDiff[0])

[R46]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 80
[R46]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 900
$open2 = NcOpenCount
$picClosed = Shot 'r46_click_closed.png'
Write-Output ("after 2nd click: totalOpenCmds=" + $open2)
Check (($open2 - $openBefore) -eq 2) 'b-single-close-command' ("delta=" + ($open2 - $openBefore))

# d) title + icon restored after close (cursor parked, animation settled)
Park
Start-Sleep -Milliseconds 900
$restored = Shot 'r46_restored.png'
Start-Sleep -Milliseconds 600
$restored2 = Shot 'r46_restored2.png'
$restNoise = [R46]::DiffRect($restored, $restored2, 0, 0, $cw - 1, $captionPx - 1, (Join-Path $OutDir 'r46_restored_noise.png'))
Write-Output ('restored caption noise=' + ($restNoise -join ','))
$capDiff = [R46]::DiffRect($base, $restored, 0, 0, $cw - 1, $captionPx - 1, (Join-Path $OutDir 'r46_caption_diff.png'))
Write-Output ("caption diff after close=" + ($capDiff -join ','))
Check ($capDiff[0] -eq 0) 'd-title-icon-restored' ("diff=" + $capDiff[0])

# a) drag from the red-circle band above the native panel (x=100 logical)
$before = New-Object R46+RECT; [void][R46]::GetWindowRect($h, [ref]$before)
$start = ClientPt 100 14
[void][R46]::SetCursorPos($start.X, $start.Y)
Start-Sleep -Milliseconds 200
[R46]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 120
for ($i = 1; $i -le 10; $i++) {
  [void][R46]::SetCursorPos($start.X, $start.Y + [int]($i * 6 * $scale))
  Start-Sleep -Milliseconds 40
}
[R46]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 500
$after = New-Object R46+RECT; [void][R46]::GetWindowRect($h, [ref]$after)
$movedY = $after.Top - $before.Top
Write-Output ("drag rect before=(" + $before.Left + "," + $before.Top + ") after=(" + $after.Left + "," + $after.Top + ") dy=" + $movedY)
Check ([Math]::Abs($movedY) -gt [int](40 * $scale)) 'a-band-drag' ("dy=" + $movedY)
# R26 例外：拖动测试后把窗口位置复原（不改尺寸/层级）
[void][R46]::SetWindowPos($h, [IntPtr]::Zero, $before.Left, $before.Top, 0, 0, 0x0001 -bor 0x0004)
Start-Sleep -Milliseconds 400
Park

[void][R46]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
Start-Sleep -Milliseconds 900
$p.Refresh()
Write-Output ("closed=" + $p.HasExited)
if (-not $p.HasExited) { $p.Kill() }
Write-Output ("RESULT fails=" + $fails)
exit $fails
