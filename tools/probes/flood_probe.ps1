param([string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_gallery.exe', [int]$Keys = 400)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class FE {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, ref RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, UIntPtr e);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageTimeoutW(IntPtr h, uint msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, StringBuilder sb, int n);
  [DllImport("user32.dll")] public static extern bool IsHungAppWindow(IntPtr h);
}
"@
Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); Start-Sleep -Milliseconds 300 }
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 150; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw 'exited' }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
Start-Sleep -Milliseconds 2500
[FE]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
[FE]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 400
$r = [IntPtr]::Zero
[FE]::SendMessageTimeoutW($h, 0x8070, [IntPtr]13, [IntPtr]::Zero, 0x0002, 1500, [ref]$r) | Out-Null
Start-Sleep -Milliseconds 1200
$cr = New-Object FE+RECT; [FE]::GetClientRect($h, [ref]$cr) | Out-Null
$o = New-Object FE+POINT; [FE]::ClientToScreen($h, [ref]$o) | Out-Null
$cx = $o.x + [int]($cr.right * 0.60); $cy = $o.y + [int]($cr.bottom * 0.36)
[FE]::SetCursorPos($cx, $cy) | Out-Null; Start-Sleep -Milliseconds 90
[FE]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
[FE]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 300

Write-Host ("flood {0} keys (no delay)" -f $Keys)
$sw = [System.Diagnostics.Stopwatch]::StartNew()
for ($i = 0; $i -lt $Keys; $i++) {
  $code = if (($i % 24) -eq 23) { 13 } else { 97 + ($i % 26) }
  [FE]::PostMessageW($h, 0x0102, [IntPtr]$code, [IntPtr]1) | Out-Null
}
$postMs = $sw.ElapsedMilliseconds

# 逐 100ms 探活，记录最长无响应时长
$worst = 0; $probeSw = [System.Diagnostics.Stopwatch]::StartNew()
$deadline = 20000
$sb = New-Object System.Text.StringBuilder 512
while ($sw.ElapsedMilliseconds -lt $deadline) {
  $t0 = [System.Diagnostics.Stopwatch]::StartNew()
  $res = [IntPtr]::Zero
  $ok = [FE]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 3000, [ref]$res)
  $t1 = $t0.ElapsedMilliseconds
  if ($t1 -gt $worst) { $worst = $t1 }
  if ($ok -eq [IntPtr]::Zero) {
    [FE]::GetWindowTextW($h, $sb, 512) | Out-Null
    Write-Host ("  UNRESPONSIVE at {0} ms, title='{1}'" -f $sw.ElapsedMilliseconds, $sb.ToString())
  }
  Start-Sleep -Milliseconds 100
  if ($worst -lt 200 -and $sw.ElapsedMilliseconds -gt 6000) { break }
}
Write-Host ("postMs={0} worstWmNullMs={1} totalProbeMs={2}" -f $postMs, $worst, $sw.ElapsedMilliseconds)
[FE]::GetWindowTextW($h, $sb, 512) | Out-Null
Write-Host ("final title='{0}' isHung={1}" -f $sb.ToString(), [FE]::IsHungAppWindow($h))

# 关闭
[FE]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$csw = [System.Diagnostics.Stopwatch]::StartNew()
$closed = $false
for ($i = 0; $i -lt 60; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { $closed = $true; break } }
Write-Host ($(if ($closed) { "CLOSE OK {0} ms" -f $csw.ElapsedMilliseconds } else { "CLOSE HUNG {0} ms" -f $csw.ElapsedMilliseconds }))
if (-not $closed) { $p.Kill() }
Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Write-Host 'done'