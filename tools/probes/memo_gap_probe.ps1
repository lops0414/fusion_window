param(
  [string]$Exe = '',
  [string]$Tag = 'after'
)
$ErrorActionPreference = 'Stop'
$root = 'D:\contribute\fusion_window'
if ($Exe -eq '') { $Exe = "$root\artifacts\tmp\vt\build\Release\ui_gallery.exe" }

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class E {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, ref RECT r);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, ref RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, UIntPtr e);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageTimeoutW(IntPtr h, uint msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
}
"@

$dump = "$root\artifacts\tmp\gap_$Tag`_dump.txt"
Remove-Item -LiteralPath $dump -Force -ErrorAction SilentlyContinue
$env:FUSION_UI_TEST_DUMP = $dump
$env:FUSION_TSF_LOG = "$root\artifacts\tmp\gap_$Tag`_trace.txt"

Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); Start-Sleep -Milliseconds 300 }
$proc = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) {
  Start-Sleep -Milliseconds 200; $proc.Refresh()
  if ($proc.HasExited) { throw "process exited" }
  if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { $h = $proc.MainWindowHandle; break }
}
if ($h -eq [IntPtr]::Zero) { throw "no window" }
Start-Sleep -Milliseconds 2500
[E]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
[E]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 400
$r = New-Object IntPtr
[E]::SendMessageTimeoutW($h, 0x8070, [IntPtr]13, [IntPtr]::Zero, 0x0002, 1500, [ref]$r) | Out-Null
Start-Sleep -Milliseconds 1200

function LastDump {
  if (-not (Test-Path $dump)) { return '' }
  return (Get-Content $dump -Tail 1)
}
function Field($line, $name) {
  if ($line -match [regex]::Escape($name) + '=([^\s]+)') { return $Matches[1] }
  return ''
}

$cr = New-Object E+RECT
[E]::GetClientRect($h, [ref]$cr) | Out-Null
$o = New-Object E+POINT
[E]::ClientToScreen($h, [ref]$o) | Out-Null
Write-Host ("client={0}x{1} origin={2},{3}" -f $cr.right, $cr.bottom, $o.x, $o.y)

$focused = $false
foreach ($fy in @(0.36, 0.30, 0.42, 0.24, 0.48, 0.55)) {
  $x = $o.x + [int]($cr.right * 0.60)
  $y = $o.y + [int]($cr.bottom * $fy)
  [E]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 90
  [E]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 60
  [E]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 350
  $d = LastDump
  if ((Field $d 'focused') -eq '1') { $focused = $true; Write-Host "focused at fy=$fy"; break }
}
if (-not $focused) { Write-Host 'WARN: focus scan missed, continuing anyway' }

Start-Sleep -Milliseconds 300
$before = LastDump
Write-Host "BEFORE: $before"

# type 16 lines
for ($i = 1; $i -le 16; $i++) {
  $txt = "L$i"
  foreach ($ch in $txt.ToCharArray()) {
    [E]::PostMessageW($h, 0x0102, [IntPtr][int][char]$ch, [IntPtr]1) | Out-Null
    Start-Sleep -Milliseconds 25
  }
  [E]::PostMessageW($h, 0x0102, [IntPtr]13, [IntPtr]1) | Out-Null
  Start-Sleep -Milliseconds 55
}
Start-Sleep -Milliseconds 700
$after = LastDump
Write-Host "AFTER : $after"

$caretY = [double](Field $after 'caretY')
$scrollY = [double](Field $after 'scrollY')
$viewH = [double](Field $after 'viewH')
$lineH = [double](Field $after 'lineH')
$layoutH = [double](Field $after 'layoutH')
$maxScrollY = [double](Field $after 'maxScrollY')
$lines = Field $after 'lines'
$caretVis = Field $after 'caretVis'
$gap = $viewH - ($caretY + $lineH - $scrollY)
Write-Host ("METRICS tag={0} lines={1} layoutH={2} viewH={3} scrollY={4} maxScrollY={5} caretY={6} lineH={7} caretVis={8}" -f $Tag, $lines, $layoutH, $viewH, $scrollY, $maxScrollY, $caretY, $lineH, $caretVis)
Write-Host ("GAP_BELOW_LAST_LINE = {0:N2} px  (= viewH - (caretY+lineH-scrollY))" -f $gap)

$box = Field $after 'box'
Start-Sleep -Milliseconds 200
$wr = New-Object E+RECT
[E]::GetWindowRect($h, [ref]$wr) | Out-Null
$w = $wr.right - $wr.left; $ht = $wr.bottom - $wr.top
$bmp = New-Object System.Drawing.Bitmap $w, $ht
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($wr.left, $wr.top, 0, 0, $bmp.Size)
$outPng = "$root\artifacts\frames_ime\memo_gap_$Tag.png"
$bmp.Save($outPng, [System.Drawing.Imaging.ImageFormat]::Png)
if ($box -ne '') {
  try {
    $parts = $box.Split(',') | ForEach-Object { [double]$_ }
    $sc = 2.0                      # 192 DPI：布局�?DIP，截图是物理像素
    $ox = $o.x - $wr.left; $oy = $o.y - $wr.top
    $x0 = [int]($ox + $parts[0] * $sc) - 24
    $y0 = [int]($oy + $parts[1] * $sc) - 40
    $x1 = [int]($ox + $parts[2] * $sc) + 24
    $y1 = [int]($oy + $parts[3] * $sc) + 24
    $x0 = [Math]::Max(0, $x0); $y0 = [Math]::Max(0, $y0)
    $x1 = [Math]::Min($w, $x1); $y1 = [Math]::Min($ht, $y1)
    $rect = New-Object System.Drawing.Rectangle $x0, $y0, ($x1 - $x0), ($y1 - $y0)
    $crop = $bmp.Clone($rect, $bmp.PixelFormat)
    $cropPath = "$root\artifacts\frames_ime\memo_gap_${Tag}_crop.png"
    $crop.Save($cropPath, [System.Drawing.Imaging.ImageFormat]::Png)
    $crop.Dispose()
    Write-Host "crop: $cropPath"
  } catch { Write-Host "crop failed: $_" }
}
$g.Dispose(); $bmp.Dispose()
Write-Host "screenshot: $outPng"

Start-Sleep -Milliseconds 200
Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Write-Host 'done'