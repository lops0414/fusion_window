param([string]$Exe = 'D:\contribute\fusion_window\build\Release\ui_gallery.exe', [int]$Iterations = 1)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class XE {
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
}
"@
function Tap([byte]$vk) {
  [XE]::keybd_event($vk, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 40
  [XE]::keybd_event($vk, 0, 2, [UIntPtr]::Zero); Start-Sleep -Milliseconds 60
}
function Paste-Big([string]$text) {
  Set-Clipboard -Value $text
  Start-Sleep -Milliseconds 250
  [XE]::keybd_event(0x11, 0, 0, [UIntPtr]::Zero)
  [XE]::keybd_event(0x56, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 80
  [XE]::keybd_event(0x56, 0, 2, [UIntPtr]::Zero)
  [XE]::keybd_event(0x11, 0, 2, [UIntPtr]::Zero)
  Start-Sleep -Milliseconds 900
}

for ($it = 1; $it -le $Iterations; $it++) {
  Get-Process ui_gallery,fusion_window -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); Start-Sleep -Milliseconds 250 }
  $p = Start-Process -FilePath $Exe -PassThru
  $h = [IntPtr]::Zero
  for ($i = 0; $i -lt 150; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw 'exited early' }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
  Start-Sleep -Milliseconds 2500
  [XE]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
  [XE]::SetForegroundWindow($h) | Out-Null
  Start-Sleep -Milliseconds 400
  $r = [IntPtr]::Zero
  [XE]::SendMessageTimeoutW($h, 0x8070, [IntPtr]13, [IntPtr]::Zero, 0x0002, 1500, [ref]$r) | Out-Null
  Start-Sleep -Milliseconds 1200

  $cr = New-Object XE+RECT; [XE]::GetClientRect($h, [ref]$cr) | Out-Null
  $o = New-Object XE+POINT; [XE]::ClientToScreen($h, [ref]$o) | Out-Null
  $x = $o.x + [int]($cr.right * 0.60); $y = $o.y + [int]($cr.bottom * 0.36)
  [XE]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 90
  [XE]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
  [XE]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 300

  # A 连打 + 回车
  for ($i = 1; $i -le 8; $i++) {
    foreach ($ch in "line$i".ToCharArray()) { [XE]::PostMessageW($h, 0x0102, [IntPtr][int][char]$ch, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 22 }
    [XE]::PostMessageW($h, 0x0102, [IntPtr]13, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 50
  }
  # B 退格风暴
  for ($i = 0; $i -lt 25; $i++) { [XE]::PostMessageW($h, 0x0102, [IntPtr]8, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 18 }
  # C 巨量粘贴
  $big = ("巨量文本 caret 回归测试 " * 400)
  Paste-Big $big
  # D 切页往返 + 失焦复焦
  foreach ($pg in @(0, 4, 9, 13)) {
    [XE]::SendMessageTimeoutW($h, 0x8070, [IntPtr]$pg, [IntPtr]::Zero, 0x0002, 1500, [ref]$r) | Out-Null
    Start-Sleep -Milliseconds 450
  }
  [XE]::SetForegroundWindow($h) | Out-Null
  Start-Sleep -Milliseconds 300

  $before = $p.Threads.Count
  $sw = [System.Diagnostics.Stopwatch]::StartNew()
  [XE]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
  $closed = $false
  for ($i = 0; $i -lt 60; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { $closed = $true; break } }
  $sw.Stop()
  if ($closed) { Write-Host ("it{0}: CLOSE OK {1} ms (threads {2})" -f $it, $sw.ElapsedMilliseconds, $before) }
  else {
    $sb = New-Object System.Text.StringBuilder 512
    [XE]::GetWindowTextW($h, $sb, 512) | Out-Null
    Write-Host ("it{0}: CLOSE HUNG {1} ms title='{2}' isHung={3} threads={4}" -f $it, $sw.ElapsedMilliseconds, $sb.ToString(), [XE]::IsHungAppWindow($h), $p.Threads.Count)
    $p.Kill()
  }
}
Get-Process ui_gallery,fusion_window -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Write-Host 'done'