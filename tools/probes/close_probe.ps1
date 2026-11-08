param([string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_gallery.exe')
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class CE {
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
for ($i = 0; $i -lt 150; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw 'exited early' }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
Start-Sleep -Milliseconds 2500
[CE]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
[CE]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 400
$r = [IntPtr]::Zero
[CE]::SendMessageTimeoutW($h, 0x8070, [IntPtr]13, [IntPtr]::Zero, 0x0002, 1500, [ref]$r) | Out-Null
Start-Sleep -Milliseconds 1200

$cr = New-Object CE+RECT; [CE]::GetClientRect($h, [ref]$cr) | Out-Null
$o = New-Object CE+POINT; [CE]::ClientToScreen($h, [ref]$o) | Out-Null
$x = $o.x + [int]($cr.right * 0.60); $y = $o.y + [int]($cr.bottom * 0.36)
[CE]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 90
[CE]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
[CE]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 350

for ($i = 1; $i -le 12; $i++) {
  foreach ($ch in "L$i".ToCharArray()) { [CE]::PostMessageW($h, 0x0102, [IntPtr][int][char]$ch, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 25 }
  [CE]::PostMessageW($h, 0x0102, [IntPtr]13, [IntPtr]1) | Out-Null
  Start-Sleep -Milliseconds 55
}
Start-Sleep -Milliseconds 600

function Probe($tag) {
  $sb = New-Object System.Text.StringBuilder 512
  [CE]::GetWindowTextW($h, $sb, 512) | Out-Null
  $hung = [CE]::IsHungAppWindow($h)
  $res = [IntPtr]::Zero
  $ok = [CE]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 400, [ref]$res)
  Write-Host ("{0,-10} title='{1}' isHung={2} wmNullAnswered={3} exited={4}" -f $tag, $sb.ToString(), $hung, ($ok -ne [IntPtr]::Zero), $p.HasExited)
}

Probe 'before-close'
$sw = [System.Diagnostics.Stopwatch]::StartNew()
[CE]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null   # WM_CLOSE
$closed = $false
for ($i = 0; $i -lt 40; $i++) {
  Start-Sleep -Milliseconds 100; $p.Refresh()
  if ($p.HasExited) { $closed = $true; break }
}
$sw.Stop()
if ($closed) { Write-Host ("CLOSE OK: exited after {0} ms" -f $sw.ElapsedMilliseconds) }
else {
  Write-Host ("CLOSE HUNG: still alive after {0} ms" -f $sw.ElapsedMilliseconds)
  Probe 'after-close'
  # 取挂起现场：线程数量 + 主线程 CPU 是否在空转
  $proc = Get-Process -Id $p.Id
  Write-Host ("threads={0} cpu={1:N2}s responding={2}" -f $proc.Threads.Count, $proc.TotalProcessorTime.TotalSeconds, $proc.Responding)
  $p.Kill()
  Write-Host 'killed'
}
Get-Process ui_gallery -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Write-Host 'done'