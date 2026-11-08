param([string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_gallery.exe', [int]$Iterations = 3)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class IE {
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
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern uint MapVirtualKeyW(uint code, uint mapType);
}
"@
function Key([byte]$vk) {
  $scan = [byte][IE]::MapVirtualKeyW([uint32]$vk, 0)
  [IE]::keybd_event($vk, $scan, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 45
  [IE]::keybd_event($vk, $scan, 2, [UIntPtr]::Zero); Start-Sleep -Milliseconds 55
}
for ($it = 1; $it -le $Iterations; $it++) {
  try { Get-Process ui_gallery,fusion_window -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() } } catch { }
  Start-Sleep -Milliseconds 300
  $p = Start-Process -FilePath $Exe -PassThru
  $h = [IntPtr]::Zero
  for ($i = 0; $i -lt 150; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw 'exited early' }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
  Start-Sleep -Milliseconds 2500
  [IE]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
  [IE]::SetForegroundWindow($h) | Out-Null
  Start-Sleep -Milliseconds 400
  $r = [IntPtr]::Zero
  [IE]::SendMessageTimeoutW($h, 0x8070, [IntPtr]13, [IntPtr]::Zero, 0x0002, 1500, [ref]$r) | Out-Null
  Start-Sleep -Milliseconds 1200
  $cr = New-Object IE+RECT; [IE]::GetClientRect($h, [ref]$cr) | Out-Null
  $o = New-Object IE+POINT; [IE]::ClientToScreen($h, [ref]$o) | Out-Null
  $cx = $o.x + [int]($cr.right * 0.60); $cy = $o.y + [int]($cr.bottom * 0.36)
  [IE]::SetCursorPos($cx, $cy) | Out-Null; Start-Sleep -Milliseconds 90
  [IE]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
  [IE]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 350
  # 用真实键盘事件打进输入法，制造未提交的合成
  foreach ($vk in @(0x4E, 0x49, 0x48, 0x41, 0x4F)) { Key ([byte]$vk) }   # n i h a o
  Start-Sleep -Milliseconds 250   # 合成仍然挂着就关窗

  $sw = [System.Diagnostics.Stopwatch]::StartNew()
  [IE]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
  $closed = $false
  for ($i = 0; $i -lt 80; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { $closed = $true; break } }
  $sw.Stop()
  if ($closed) { Write-Host ("it{0}: CLOSE OK {1} ms (composition active)" -f $it, $sw.ElapsedMilliseconds) }
  else {
    $sb = New-Object System.Text.StringBuilder 512
    [IE]::GetWindowTextW($h, $sb, 512) | Out-Null
    $res = [IntPtr]::Zero
    $ok = [IE]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 500, [ref]$res)
    Write-Host ("it{0}: CLOSE HUNG {1} ms title='{2}' isHung={3} wmNull={4} threads={5}" -f $it, $sw.ElapsedMilliseconds, $sb.ToString(), [IE]::IsHungAppWindow($h), ($ok -ne [IntPtr]::Zero), $p.Threads.Count)
    $p.Kill()
  }
}
try { Get-Process ui_gallery,fusion_window -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() } } catch { }
Write-Host 'done'