# 录屏：把「全折腾输入框」压测的关键相位录下来（demo / gallery）
# 用法： powershell -File record_torture.ps1 -App gallery|demo
param(
  [string]$App = 'gallery'
)
$ErrorActionPreference = 'Continue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class E {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, int msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, int msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null

$root = 'D:\contribute\fusion_window'
$ff = 'D:\Apps\ffmpeg\bin\ffmpeg.exe'
$exe = if ($App -eq 'demo') { "$root\build\Release\fusion_window.exe" } else { "$root\build\Release\ui_gallery.exe" }
$procName = if ($App -eq 'demo') { 'fusion_window' } else { 'ui_gallery' }
$outDir = "$root\artifacts\frames_ime"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$global:smResult = [IntPtr]::Zero
$global:dump = "$root\artifacts\tmp\record_dump_$App.txt"
Remove-Item -LiteralPath $global:dump -Force -ErrorAction SilentlyContinue
$env:FUSION_UI_TEST_DUMP = $global:dump

function Key([int]$vk, [int]$after = 70) {
  [E]::PostMessageW($global:h, 0x0100, [IntPtr]$vk, [IntPtr]0) | Out-Null
  Start-Sleep -Milliseconds 30
  [E]::PostMessageW($global:h, 0x0101, [IntPtr]$vk, [IntPtr]0) | Out-Null
  Start-Sleep -Milliseconds $after
}
function RealKey([int]$vk, [int]$scan, [int]$after = 150) {
  [E]::SetForegroundWindow($global:h) | Out-Null
  Start-Sleep -Milliseconds 60
  [E]::keybd_event([byte]$vk, [byte]$scan, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 60
  [E]::keybd_event([byte]$vk, [byte]$scan, 2, [UIntPtr]::Zero); Start-Sleep -Milliseconds $after
}
function Ctrl([int]$vk) {
  [E]::PostMessageW($global:h, 0x0100, [IntPtr]0x11, [IntPtr]0) | Out-Null
  Start-Sleep -Milliseconds 30
  Key $vk 100
  [E]::PostMessageW($global:h, 0x0101, [IntPtr]0x11, [IntPtr]0) | Out-Null
  Start-Sleep -Milliseconds 80
}

Get-Process $procName -ErrorAction SilentlyContinue | ForEach-Object { try { Stop-Process -Id $_.Id -Force -ErrorAction Stop } catch {} }
Start-Sleep -Milliseconds 600
$proc = Start-Process -FilePath $exe -PassThru
$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) {
  Start-Sleep -Milliseconds 200; $proc.Refresh()
  if ($proc.HasExited) { break }
  if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $proc.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) { '拿不到窗口句柄'; exit 1 }
$global:h = $hwnd
[E]::SetWindowPos($global:h, [IntPtr]::Zero, 40, 40, 0, 0, 0x0001 -bor 0x0004) | Out-Null
Start-Sleep -Milliseconds 300
[E]::SetForegroundWindow($global:h) | Out-Null
if ($App -ne 'demo') {
  $null = [E]::SendMessageTimeoutW($global:h, (0x8000 + 0x70), [IntPtr]13, [IntPtr]::Zero, 0x0002, 1500, [ref]$global:smResult)
  Start-Sleep -Milliseconds 1200
}
$cr = New-Object E+RECT; [E]::GetClientRect($global:h, [ref]$cr) | Out-Null
$o = New-Object E+POINT; [E]::ClientToScreen($global:h, [ref]$o) | Out-Null
$fx = 0.60; $fy = 0.36
if ($App -eq 'demo') { $fx = 0.785; $fy = 0.394 }
$x = $o.x + [int]($cr.right * $fx); $y = $o.y + [int]($cr.bottom * $fy)
[E]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 150
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 500

# 录制窗口区域
$wr = New-Object E+RECT; [E]::GetWindowRect($global:h, [ref]$wr) | Out-Null
$w = [int](($wr.right - $wr.left) / 2) * 2
$hh = [int](($wr.bottom - $wr.top) / 2) * 2
$out = "$outDir\torture_${App}.mp4"
Remove-Item -LiteralPath $out -Force -ErrorAction SilentlyContinue
$ffArgs = "-y -f gdigrab -framerate 25 -offset_x $($wr.left) -offset_y $($wr.top) -video_size ${w}x${hh} -i desktop -t 40 -c:v libx264 -preset veryfast -crf 26 -pix_fmt yuv420p $out"
$enc = Start-Process -FilePath $ff -ArgumentList $ffArgs -PassThru -WindowStyle Hidden
Start-Sleep -Milliseconds 900

'  录：合成 → 上屏 → 合成中退格 → Esc'
foreach ($k in @(@(0x4E,0x31), @(0x49,0x17), @(0x48,0x23), @(0x41,0x1E), @(0x4F,0x18))) { RealKey $k[0] $k[1] 130 }
RealKey 0x20 0x39 300
RealKey 0x4E 0x31 130
RealKey 0x49 0x17 130
Key 0x08 200
RealKey 0x1B 0x01 300
'  录：退格风暴 + 撤销重做'
Key 0x23 80
for ($i = 0; $i -lt 8; $i++) { Key 0x08 70 }
Start-Sleep -Milliseconds 200
Ctrl 0x5A; Start-Sleep -Milliseconds 200; Ctrl 0x5A
Start-Sleep -Milliseconds 300
Ctrl 0x59; Start-Sleep -Milliseconds 200; Ctrl 0x59
'  录：连打 + 回车 + 再连打（关键的"回车后合成"场景）'
Start-Sleep -Milliseconds 400
Key 0x23 100
Key 0x0D 150
Start-Sleep -Milliseconds 300
foreach ($k in @(@(0x4E,0x31), @(0x49,0x17), @(0x4F,0x18))) { RealKey $k[0] $k[1] 130 }
RealKey 0x1B 0x01 300
'  录：切页往返后还能打（生命周期/解绑）'
if ($App -ne 'demo') {
  $null = [E]::SendMessageTimeoutW($global:h, (0x8000 + 0x70), [IntPtr]0, [IntPtr]::Zero, 0x0002, 1500, [ref]$global:smResult)
  Start-Sleep -Milliseconds 900
  $null = [E]::SendMessageTimeoutW($global:h, (0x8000 + 0x70), [IntPtr]13, [IntPtr]::Zero, 0x0002, 1500, [ref]$global:smResult)
  Start-Sleep -Milliseconds 1000
  [E]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 120
  [E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
  [E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 500
  Key 0x23 100
  RealKey 0x4E 0x31 150
  RealKey 0x49 0x17 150
  RealKey 0x1B 0x01 300
}
'  录：巨量文本（粘贴 3000 行）+ caret 跟随'
$big = (@(1..3000) | ForEach-Object { "第 $_ 行：巨量文本 caret 跟随，mixed $($_ * 3) end" }) -join "`r`n"
$okc = $false
for ($t = 0; $t -lt 20 -and -not $okc; $t++) { try { Set-Clipboard -Value $big; $okc = $true } catch { Start-Sleep -Milliseconds 150 } }
if ($okc) { Ctrl 0x56; Start-Sleep -Milliseconds 1200 }
Key 0x23 100
for ($i = 0; $i -lt 10; $i++) { [E]::PostMessageW($global:h, 0x0102, [IntPtr](97 + $i), [IntPtr]0) | Out-Null; Start-Sleep -Milliseconds 70 }
Start-Sleep -Milliseconds 400
Key 0x0D 120
Key 0x23 250
Start-Sleep -Milliseconds 400
$last = if (Test-Path $global:dump) { Get-Content $global:dump -Tail 1 } else { '' }
$vis = 'unknown'
if ($last -match 'caretVis=(\d+)') { $vis = $Matches[1] }
'  录制结束时 caretVis=' + $vis + '（1 = 光标在画）'
$enc | Wait-Process -Timeout 60 -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 400
try { Stop-Process -Id $proc.Id -Force -ErrorAction Stop } catch {}
if (Test-Path $out) { '  video -> ' + $out + '  ' + [math]::Round((Get-Item $out).Length/1024) + 'KB' } else { '  录制失败' }