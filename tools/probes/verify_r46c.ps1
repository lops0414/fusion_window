param(
    [string]$OutDir = 'D:\contribute\fusion_window\artifacts\m1_visual\5f2h',
    [string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @"
using System;
using System.Runtime.InteropServices;
using System.Drawing;
public class R46B {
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
  public static int[] DiffRect(string aPath, string bPath, int x0, int y0, int x1, int y1, string outPath) {
    using (Bitmap a = new Bitmap(aPath)) using (Bitmap b = new Bitmap(bPath)) {
      int count = 0, minX = int.MaxValue, minY = int.MaxValue, maxX = -1, maxY = -1;
      using (Bitmap d = new Bitmap(a.Width, a.Height))
      using (Graphics g = Graphics.FromImage(d)) {
        g.Clear(Color.FromArgb(255, 245, 245, 245));
        for (int y = Math.Max(0, y0); y <= y1 && y < a.Height && y < b.Height; ++y) {
          for (int x = Math.Max(0, x0); x <= x1 && x < a.Width && x < b.Width; ++x) {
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
}
"@
[void][R46B]::SetProcessDpiAwarenessContext([IntPtr](-4))
$root = 'D:\contribute\fusion_window'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$log = Join-Path $OutDir 'r46b_nc_trace.txt'
$menuTrace = Join-Path $OutDir 'r46b_menu_trace.txt'
$titleTrace = Join-Path $OutDir 'r46b_title_trace.txt'
$progTrace = Join-Path $OutDir 'r46b_progress_trace.txt'
$result = Join-Path $OutDir 'r46b_result.txt'
foreach ($f in @($log, $menuTrace, $titleTrace, $progTrace, $result)) { Remove-Item -LiteralPath $f -Force -ErrorAction SilentlyContinue }
$env:FUSION_NC_TRACE = $log
$env:FUSION_R46_MENU_TRACE = $menuTrace
$env:FUSION_R46_TITLE_TRACE = $titleTrace
$env:FUSION_R46_PROGRESS_TRACE = $progTrace
$procName = [System.IO.Path]::GetFileNameWithoutExtension($Exe); Get-Process $procName -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$p = Start-Process -FilePath $Exe -PassThru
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
  [void][R46B]::SetForegroundWindow($h)
  Start-Sleep -Milliseconds 120
  if ([R46B]::GetForegroundWindow() -eq $h) { $fg = $true; break }
  $f = [R46B]::GetForegroundWindow()
  if ($f -ne [IntPtr]::Zero) {
    [uint32]$pid2 = 0
    $t = [R46B]::GetWindowThreadProcessId($f, [ref]$pid2)
    $self = [R46B]::GetCurrentThreadId()
    if ($t -ne 0 -and $t -ne $self) {
      [void][R46B]::AttachThreadInput($self, $t, $true)
      [void][R46B]::SetForegroundWindow($h)
      [void][R46B]::AttachThreadInput($self, $t, $false)
      Start-Sleep -Milliseconds 150
      if ([R46B]::GetForegroundWindow() -eq $h) { $fg = $true; break }
    }
  }
}
if (-not $fg) { $p.Kill(); throw 'demo foreground gate failed' }
[uint32]$pid3 = 0
$tid = [R46B]::GetWindowThreadProcessId($h, [ref]$pid3)
$cur = [R46B]::GetCurrentThreadId()
[void][R46B]::AttachThreadInput($cur, $tid, $true); [void][R46B]::SetFocus($h); [void][R46B]::AttachThreadInput($cur, $tid, $false)

$r = New-Object R46B+RECT; [void][R46B]::GetWindowRect($h, [ref]$r)
$cl = New-Object R46B+RECT; [void][R46B]::GetClientRect($h, [ref]$cl)
$o = New-Object R46B+POINT; [void][R46B]::ClientToScreen($h, [ref]$o)
$cw = $cl.Right - $cl.Left; $ch = $cl.Bottom - $cl.Top
$scale = $cw / 960.0
$captionPx = [int](28 * $scale)
$lines = New-Object System.Collections.Generic.List[string]
function Say([string]$s) { Write-Output $s; $script:lines.Add($s) }
Say ("window=" + ($r.Right - $r.Left) + "x" + ($r.Bottom - $r.Top) + " client=" + $cw + "x" + $ch + " scale=" + $scale + " captionPx=" + $captionPx)

function Park() {
  $rr = New-Object R46B+RECT; [void][R46B]::GetWindowRect($h, [ref]$rr)
  $x = $rr.Right + 20; $y = $rr.Top + 20
  [void][R46B]::SetCursorPos($x, $y)
}
function ClientPt([int]$lx, [int]$ly) {
  $pt = New-Object R46B+POINT
  $pt.X = [int]($lx * $scale); $pt.Y = [int]($ly * $scale)
  $oo = New-Object R46B+POINT; [void][R46B]::ClientToScreen($h, [ref]$oo)
  $pt.X += $oo.X; $pt.Y += $oo.Y
  return $pt
}
function Shot([string]$name) {
  $rr = New-Object R46B+RECT; [void][R46B]::GetWindowRect($h, [ref]$rr)
  $ci = New-Object R46B+RECT; [void][R46B]::GetClientRect($h, [ref]$ci)
  $oo = New-Object R46B+POINT; [void][R46B]::ClientToScreen($h, [ref]$oo)
  $bmp = New-Object System.Drawing.Bitmap ($rr.Right - $rr.Left), ($rr.Bottom - $rr.Top)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $hdc = $g.GetHdc(); [void][R46B]::PrintWindow($h, $hdc, 2); $g.ReleaseHdc($hdc); $g.Dispose()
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
  if ($ok) { Say ("PASS " + $what + " " + $detail) }
  else { Say ("FAIL " + $what + " " + $detail); $script:fails++ }
}

Park
Start-Sleep -Milliseconds 1200
$base = Shot 'r46c_baseline.png'
$baseNoise = [R46B]::DiffRect($base, (Shot 'r46c_baseline2.png'), 0, 0, $cw - 1, $captionPx - 1, (Join-Path $OutDir 'r46c_baseline_noise.png'))
Say ('baseline caption noise=' + ($baseNoise -join ','))

# e2) visible proof: scroll the left card to the "UIAnimation bridge" bar,
#     take two shots 500ms apart; the fill/label must differ.
$cardPt = ClientPt 350 500
[void][R46B]::SetCursorPos($cardPt.X, $cardPt.Y)
Start-Sleep -Milliseconds 150
for ($i = 0; $i -lt 6; $i++) { [R46B]::mouse_event(0x0800, 0, 0, [uint32]4294967176, [IntPtr]::Zero); Start-Sleep -Milliseconds 60 }
Start-Sleep -Milliseconds 800
$progT0 = Shot 'r46c_progress_t0.png'
Start-Sleep -Milliseconds 500
$progT1 = Shot 'r46c_progress_t1.png'
for ($i = 0; $i -lt 6; $i++) { [R46B]::mouse_event(0x0800, 0, 0, [uint32](120), [IntPtr]::Zero); Start-Sleep -Milliseconds 60 }
Start-Sleep -Milliseconds 800
$progPix = [R46B]::DiffRect($progT0, $progT1, [int](220 * $scale), [int](380 * $scale), [int](580 * $scale), [int](590 * $scale), (Join-Path $OutDir 'r46c_progress_pixdiff.png'))
Say ('e2) progress pixel diff over 500ms = ' + ($progPix -join ','))
Check ($progPix[0] -gt 60) 'e-progress-pixels' ("changed=" + $progPix[0])
Park
Start-Sleep -Milliseconds 1800
$base = Shot 'r46c_baseline.png'
$baseNoise = [R46B]::DiffRect($base, (Shot 'r46c_baseline2.png'), 0, 0, $cw - 1, $captionPx - 1, (Join-Path $OutDir 'r46c_baseline_noise.png'))
Say ('baseline(after scroll back) caption noise=' + ($baseNoise -join ','))

# R47 a) pointer moves into band -> menu state (labels), no popup
$bandPt = ClientPt 240 14
[void][R46B]::SetCursorPos($bandPt.X, $bandPt.Y)
Start-Sleep -Milliseconds 500
$picMenuA = Shot 'r47_a_menu.png'
$menuApopup = [R46B]::DiffRect($base, $picMenuA, [int](200 * $scale), $captionPx, [int](600 * $scale), [int](400 * $scale), (Join-Path $OutDir 'r47_a_popup_diff.png'))
$menuAcap = [R46B]::DiffRect($base, $picMenuA, 0, 0, $cw - 1, $captionPx - 1, (Join-Path $OutDir 'r47_a_caption_diff.png'))
Say ("R47a menu state: captionChanged=" + $menuAcap[0] + " popupChanged=" + $menuApopup[0])
Check (($menuAcap[0] -gt 300) -and ($menuApopup[0] -lt 500)) 'r47-a-menu-state' ("cap=" + $menuAcap[0] + " popup=" + $menuApopup[0])

# b) single toggle: one open command per click, popup appears then closes
$openBefore = NcOpenCount
[void][R46B]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 80
[void][R46B]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 900
$open1 = NcOpenCount
$picOpen = Shot 'r46c_click_open.png'
$popupRegion = [R46B]::DiffRect($base, $picOpen, [int](200 * $scale), $captionPx, [int](600 * $scale), [int](400 * $scale), (Join-Path $OutDir 'r46c_popup_diff.png'))
Say ("after 1st click: openCmds=" + ($open1 - $openBefore) + " popupChanged=" + $popupRegion[0])
Check (($open1 - $openBefore) -eq 1) 'b-single-open-command' ("delta=" + ($open1 - $openBefore))
Check ($popupRegion[0] -gt 500) 'b-popup-visible' ("changed=" + $popupRegion[0])

[void][R46B]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 80
[void][R46B]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 900
$open2 = NcOpenCount
$picClosed = Shot 'r47_b_closed_menu.png'
$popupGone = [R46B]::DiffRect($base, $picClosed, [int](200 * $scale), $captionPx, [int](600 * $scale), [int](400 * $scale), (Join-Path $OutDir 'r47_b_popup_gone_diff.png'))
$popupGoneVsMenu = [R46B]::DiffRect($picMenuA, $picClosed, [int](200 * $scale), $captionPx, [int](600 * $scale), [int](400 * $scale), (Join-Path $OutDir 'r47_b_popup_gone_vs_menu.png'))
$sameA = [R46B]::DiffRect($picMenuA, $picClosed, 0, 0, $cw - 1, $captionPx - 1, (Join-Path $OutDir 'r47_b_caption_vs_a.png'))
Say ("after 2nd click: totalOpenCmds=" + ($open2 - $openBefore) + " popupChangedVsBase=" + $popupGone[0] + " popupVsMenuState=" + $popupGoneVsMenu[0] + " captionVsA=" + ($sameA -join ','))
Check (($open2 - $openBefore) -eq 2) 'b-single-close-command' ("delta=" + ($open2 - $openBefore))
Check ($popupGoneVsMenu[0] -eq 0) 'b-popup-closed' ("vsMenu=" + $popupGoneVsMenu[0] + " vsBase=" + $popupGone[0])
Check ($sameA[0] -eq 0) 'r47-b-band-stays-menu' ("captionVsA=" + $sameA[0])

# R47 c) pointer leaves -> title state; R46 d) icon+title diff 0 vs initial
Park
Start-Sleep -Milliseconds 900
$picTitle = Shot 'r47_c_title.png'
$titleDiff = [R46B]::DiffRect($base, $picTitle, 0, 0, $cw - 1, $captionPx - 1, (Join-Path $OutDir 'r46c_caption_diff.png'))
$restNoise = [R46B]::DiffRect($picTitle, (Shot 'r46c_restored2.png'), 0, 0, $cw - 1, $captionPx - 1, (Join-Path $OutDir 'r46c_restored_noise.png'))
Say ('R47c title state: captionVsBaseline=' + ($titleDiff -join ',') + ' noise=' + ($restNoise -join ','))
Check ($titleDiff[0] -eq 0) 'd-title-icon-restored' ("diff=" + $titleDiff[0])
Check ($titleDiff[0] -eq 0) 'r47-c-title-state' ("diff=" + $titleDiff[0])

# R47 d) pointer enters again -> menu state (same as a)
[void][R46B]::SetCursorPos($bandPt.X, $bandPt.Y)
Start-Sleep -Milliseconds 500
$picMenuD = Shot 'r47_d_menu.png'
$sameD = [R46B]::DiffRect($picMenuA, $picMenuD, 0, 0, $cw - 1, $captionPx - 1, (Join-Path $OutDir 'r47_d_caption_vs_a.png'))
Say ('R47d menu state again: captionVsA=' + ($sameD -join ','))
Check ($sameD[0] -eq 0) 'r47-d-menu-state-again' ("diff=" + $sameD[0])

# a) drag from the band above the native left panel (client x=60, y=14 logical)
$before = New-Object R46B+RECT; [void][R46B]::GetWindowRect($h, [ref]$before)
$start = ClientPt 60 14
[void][R46B]::SetCursorPos($start.X, $start.Y)
Start-Sleep -Milliseconds 300
[void][R46B]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 120
for ($i = 1; $i -le 10; $i++) {
  [void][R46B]::SetCursorPos($start.X, $start.Y + [int]($i * 6 * $scale))
  Start-Sleep -Milliseconds 40
}
[void][R46B]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 500
$after = New-Object R46B+RECT; [void][R46B]::GetWindowRect($h, [ref]$after)
$movedY = $after.Top - $before.Top
Say ("drag x=60 before=(" + $before.Left + "," + $before.Top + ") after=(" + $after.Left + "," + $after.Top + ") dy=" + $movedY)
Check ([Math]::Abs($movedY) -gt [int](40 * $scale)) 'a-band-drag' ("dy=" + $movedY)
$dragShot = Shot 'r46c_after_drag.png'
Say ('drag screenshot=' + $dragShot)
# R26 exception: restore the drag test window position (size/level untouched).
[void][R46B]::SetWindowPos($h, [IntPtr]::Zero, $before.Left, $before.Top, 0, 0, 0x0001 -bor 0x0004)
Start-Sleep -Milliseconds 400
Park

# close timing
$closeStart = Get-Date
[void][R46B]::PostMessage($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
$closed = $false
for ($i = 0; $i -lt 40; $i++) {
  Start-Sleep -Milliseconds 50
  $p.Refresh()
  if ($p.HasExited) { $closed = $true; break }
}
$closeMs = [int]((Get-Date) - $closeStart).TotalMilliseconds
Say ("close exited=" + $closed + " ms=" + $closeMs)
Check ($closed -and $closeMs -lt 2000) 'close-under-2s' ("ms=" + $closeMs)
if (-not $p.HasExited) { $p.Kill() }
Start-Sleep -Milliseconds 600

# trace analysis
if (Test-Path $progTrace) {
  $pts = Get-Content $progTrace | ForEach-Object { if ($_ -match 'progress=([0-9.]+) t=(\d+)') { [pscustomobject]@{ v = [double]$Matches[1]; t = [long]$Matches[2] } } }
  $seg = @($pts | Where-Object { $_.t -le ($pts[0].t + 2200) })
  $vals = @($seg | ForEach-Object { $_.v })
  $min = ($vals | Measure-Object -Minimum).Minimum
  $max = ($vals | Measure-Object -Maximum).Maximum
  $span = $max - $min
  $increases = 0
  for ($i = 1; $i -lt $vals.Count; ++$i) { if ($vals[$i] -gt $vals[$i - 1] + 0.0001) { $increases++ } }
  $tspan = if ($seg.Count -ge 2) { $seg[-1].t - $seg[0].t } else { 0 }
  Say ('e) progress n=' + $vals.Count + ' min=' + [Math]::Round($min, 4) + ' max=' + [Math]::Round($max, 4) + ' span=' + [Math]::Round($span, 4) + ' increasing=' + $increases + ' tSpanMs=' + $tspan)
  Say ('e) progress sample: ' + (($vals | Select-Object -First 6) -join ' -> ') + ' ... ' + ($vals[-1]))
  Check (($vals.Count -ge 2) -and ($span -gt 0.05) -and ($increases -ge 2) -and ($tspan -ge 1800)) 'e-progress-animating' ("span=" + [Math]::Round($span, 4) + " inc=" + $increases + " t=" + $tspan)
} else { Check $false 'e-progress-animating' 'trace missing' }

if (Test-Path $titleTrace) {
  $rows = Get-Content $titleTrace | Where-Object { $_ -match 'iconA=([0-9.]+) titleTextA=([0-9.]+)' } | ForEach-Object {
    [pscustomobject]@{ icon = [double]$Matches[1]; text = [double]$Matches[2]; line = $_ }
  }
  $mismatch = @($rows | Where-Object { [Math]::Abs($_.icon - $_.text) -gt 0.001 })
  $distinct = @($rows | Select-Object -ExpandProperty icon -Unique)
  $mid = @($rows | Where-Object { $_.icon -gt 0.02 -and $_.icon -lt 0.98 })
  $last = $rows | Select-Object -Last 1
  Say ('d) title alpha trace rows=' + $rows.Count + ' distinct=' + $distinct.Count + ' fades=' + $mid.Count + ' mismatches=' + $mismatch.Count + ' last=' + $last.icon + '/' + $last.text)
  Say ('d) title alpha sample: ' + (($mid | Select-Object -First 6 | ForEach-Object { 'icon=' + [Math]::Round($_.icon, 3) + '/text=' + [Math]::Round($_.text, 3) }) -join ' ; '))
  Check (($rows.Count -gt 0) -and ($mismatch.Count -eq 0) -and ($mid.Count -ge 2) -and ([Math]::Abs($last.icon - 1.0) -lt 0.001) -and ([Math]::Abs($last.text - 1.0) -lt 0.001)) 'd-icon-title-same-alpha' ("mismatches=" + $mismatch.Count + " fades=" + $mid.Count + " last=" + $last.icon)
} else { Check $false 'd-icon-title-same-alpha' 'trace missing' }

if (Test-Path $menuTrace) {
  $rows = Get-Content $menuTrace | Where-Object { $_ -match 'popupA=([0-9.]+).*popupContentA=([0-9.]+) popupBgA=([0-9.]+) popupTextA=([0-9.]+)' } | ForEach-Object {
    [pscustomobject]@{ popup = [double]$Matches[1]; content = [double]$Matches[2]; bg = [double]$Matches[3]; text = [double]$Matches[4] }
  }
  $distinct = @($rows | Select-Object -ExpandProperty popup -Unique | Sort-Object)
  $mid = @($rows | Where-Object { $_.popup -gt 0.02 -and $_.popup -lt 0.98 })
  $alphaMismatch = @($rows | Where-Object { [Math]::Abs($_.bg - $_.text) -gt 0.0005 -or [Math]::Abs($_.content - $_.bg) -gt 0.0005 })
  Say ('c) popupAlpha distinct=' + $distinct.Count + ' min=' + ($distinct | Select-Object -First 1) + ' max=' + ($distinct | Select-Object -Last 1) + ' mid=' + $mid.Count + ' bgTextMismatch=' + $alphaMismatch.Count)
  Say ('c) popupAlpha sample: ' + (($mid | Select-Object -First 8 | ForEach-Object { 'popupA=' + [Math]::Round($_.popup, 3) + ' content=' + [Math]::Round($_.content, 3) + ' bg=' + [Math]::Round($_.bg, 3) + ' text=' + [Math]::Round($_.text, 3) }) -join ' ; '))
  Check (($distinct.Count -ge 3) -and ($mid.Count -ge 1) -and ($alphaMismatch.Count -eq 0)) 'c-popup-alpha-interpolates' ("distinct=" + $distinct.Count + " mid=" + $mid.Count + " mismatch=" + $alphaMismatch.Count)
} else { Check $false 'c-popup-alpha-interpolates' 'trace missing' }

$lines | Set-Content -LiteralPath $result -Encoding UTF8
Remove-Item Env:FUSION_NC_TRACE, Env:FUSION_R46_MENU_TRACE, Env:FUSION_R46_TITLE_TRACE, Env:FUSION_R46_PROGRESS_TRACE -ErrorAction SilentlyContinue
Write-Output ("RESULT fails=" + $fails)
exit $fails

