param([string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
      [double]$Fx = 0.785, [double]$Fy = 0.394, [int]$Lines = 6)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class DE {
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
$name = [System.IO.Path]::GetFileNameWithoutExtension($Exe)
try { Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object { param([string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
      [double]$Fx = 0.785, [double]$Fy = 0.394, [int]$Lines = 6)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class DE {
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
$name = [System.IO.Path]::GetFileNameWithoutExtension($Exe)
Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); Start-Sleep -Milliseconds 300 }
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw 'exited early' }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
Start-Sleep -Milliseconds 3000
[DE]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
[DE]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 500
$cr = New-Object DE+RECT; [DE]::GetClientRect($h, [ref]$cr) | Out-Null
$o = New-Object DE+POINT; [DE]::ClientToScreen($h, [ref]$o) | Out-Null
$x = $o.x + [int]($cr.right * $Fx); $y = $o.y + [int]($cr.bottom * $Fy)
[DE]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 120
[DE]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
[DE]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 400

for ($i = 1; $i -le $Lines; $i++) {
  foreach ($ch in "row$i".ToCharArray()) { [DE]::PostMessageW($h, 0x0102, [IntPtr][int][char]$ch, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 30 }
  [DE]::PostMessageW($h, 0x0102, [IntPtr]13, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 70
}
Start-Sleep -Milliseconds 700
Write-Host ("typed; threads={0} responding={1}" -f $p.Threads.Count, $p.Responding)

$sw = [System.Diagnostics.Stopwatch]::StartNew()
[DE]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$closed = $false
for ($i = 0; $i -lt 80; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { $closed = $true; break } }
$sw.Stop()
if ($closed) { Write-Host ("CLOSE OK {0} ms" -f $sw.ElapsedMilliseconds) }
else {
  $sb = New-Object System.Text.StringBuilder 512
  [DE]::GetWindowTextW($h, $sb, 512) | Out-Null
  $res = [IntPtr]::Zero
  $ok = [DE]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 500, [ref]$res)
  Write-Host ("CLOSE HUNG {0} ms title='{1}' isHung={2} wmNull={3}" -f $sw.ElapsedMilliseconds, $sb.ToString(), [DE]::IsHungAppWindow($h), ($ok -ne [IntPtr]::Zero))
  $p.Kill()
}
try { Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object { param([string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
      [double]$Fx = 0.785, [double]$Fy = 0.394, [int]$Lines = 6)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class DE {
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
$name = [System.IO.Path]::GetFileNameWithoutExtension($Exe)
try { Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object { param([string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
      [double]$Fx = 0.785, [double]$Fy = 0.394, [int]$Lines = 6)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class DE {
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
$name = [System.IO.Path]::GetFileNameWithoutExtension($Exe)
Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); Start-Sleep -Milliseconds 300 }
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw 'exited early' }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
Start-Sleep -Milliseconds 3000
[DE]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
[DE]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 500
$cr = New-Object DE+RECT; [DE]::GetClientRect($h, [ref]$cr) | Out-Null
$o = New-Object DE+POINT; [DE]::ClientToScreen($h, [ref]$o) | Out-Null
$x = $o.x + [int]($cr.right * $Fx); $y = $o.y + [int]($cr.bottom * $Fy)
[DE]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 120
[DE]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
[DE]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 400

for ($i = 1; $i -le $Lines; $i++) {
  foreach ($ch in "row$i".ToCharArray()) { [DE]::PostMessageW($h, 0x0102, [IntPtr][int][char]$ch, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 30 }
  [DE]::PostMessageW($h, 0x0102, [IntPtr]13, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 70
}
Start-Sleep -Milliseconds 700
Write-Host ("typed; threads={0} responding={1}" -f $p.Threads.Count, $p.Responding)

$sw = [System.Diagnostics.Stopwatch]::StartNew()
[DE]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$closed = $false
for ($i = 0; $i -lt 80; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { $closed = $true; break } }
$sw.Stop()
if ($closed) { Write-Host ("CLOSE OK {0} ms" -f $sw.ElapsedMilliseconds) }
else {
  $sb = New-Object System.Text.StringBuilder 512
  [DE]::GetWindowTextW($h, $sb, 512) | Out-Null
  $res = [IntPtr]::Zero
  $ok = [DE]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 500, [ref]$res)
  Write-Host ("CLOSE HUNG {0} ms title='{1}' isHung={2} wmNull={3}" -f $sw.ElapsedMilliseconds, $sb.ToString(), [DE]::IsHungAppWindow($h), ($ok -ne [IntPtr]::Zero))
  $p.Kill()
}
Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Write-Host 'done'.Kill() } } catch { }; Start-Sleep -Milliseconds 300
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw 'exited early' }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
Start-Sleep -Milliseconds 3000
[DE]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
[DE]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 500
$cr = New-Object DE+RECT; [DE]::GetClientRect($h, [ref]$cr) | Out-Null
$o = New-Object DE+POINT; [DE]::ClientToScreen($h, [ref]$o) | Out-Null
$x = $o.x + [int]($cr.right * $Fx); $y = $o.y + [int]($cr.bottom * $Fy)
[DE]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 120
[DE]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
[DE]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 400

for ($i = 1; $i -le $Lines; $i++) {
  foreach ($ch in "row$i".ToCharArray()) { [DE]::PostMessageW($h, 0x0102, [IntPtr][int][char]$ch, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 30 }
  [DE]::PostMessageW($h, 0x0102, [IntPtr]13, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 70
}
Start-Sleep -Milliseconds 700
Write-Host ("typed; threads={0} responding={1}" -f $p.Threads.Count, $p.Responding)

$sw = [System.Diagnostics.Stopwatch]::StartNew()
[DE]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$closed = $false
for ($i = 0; $i -lt 80; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { $closed = $true; break } }
$sw.Stop()
if ($closed) { Write-Host ("CLOSE OK {0} ms" -f $sw.ElapsedMilliseconds) }
else {
  $sb = New-Object System.Text.StringBuilder 512
  [DE]::GetWindowTextW($h, $sb, 512) | Out-Null
  $res = [IntPtr]::Zero
  $ok = [DE]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 500, [ref]$res)
  Write-Host ("CLOSE HUNG {0} ms title='{1}' isHung={2} wmNull={3}" -f $sw.ElapsedMilliseconds, $sb.ToString(), [DE]::IsHungAppWindow($h), ($ok -ne [IntPtr]::Zero))
  $p.Kill()
}
Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Write-Host 'done'.Kill() } } catch { }
Write-Host 'done'.Kill() } } catch { }; Start-Sleep -Milliseconds 300
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw 'exited early' }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
Start-Sleep -Milliseconds 3000
[DE]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
[DE]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 500
$cr = New-Object DE+RECT; [DE]::GetClientRect($h, [ref]$cr) | Out-Null
$o = New-Object DE+POINT; [DE]::ClientToScreen($h, [ref]$o) | Out-Null
$x = $o.x + [int]($cr.right * $Fx); $y = $o.y + [int]($cr.bottom * $Fy)
[DE]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 120
[DE]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
[DE]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 400

for ($i = 1; $i -le $Lines; $i++) {
  foreach ($ch in "row$i".ToCharArray()) { [DE]::PostMessageW($h, 0x0102, [IntPtr][int][char]$ch, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 30 }
  [DE]::PostMessageW($h, 0x0102, [IntPtr]13, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 70
}
Start-Sleep -Milliseconds 700
Write-Host ("typed; threads={0} responding={1}" -f $p.Threads.Count, $p.Responding)

$sw = [System.Diagnostics.Stopwatch]::StartNew()
[DE]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$closed = $false
for ($i = 0; $i -lt 80; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { $closed = $true; break } }
$sw.Stop()
if ($closed) { Write-Host ("CLOSE OK {0} ms" -f $sw.ElapsedMilliseconds) }
else {
  $sb = New-Object System.Text.StringBuilder 512
  [DE]::GetWindowTextW($h, $sb, 512) | Out-Null
  $res = [IntPtr]::Zero
  $ok = [DE]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 500, [ref]$res)
  Write-Host ("CLOSE HUNG {0} ms title='{1}' isHung={2} wmNull={3}" -f $sw.ElapsedMilliseconds, $sb.ToString(), [DE]::IsHungAppWindow($h), ($ok -ne [IntPtr]::Zero))
  $p.Kill()
}
try { Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object { param([string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
      [double]$Fx = 0.785, [double]$Fy = 0.394, [int]$Lines = 6)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class DE {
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
$name = [System.IO.Path]::GetFileNameWithoutExtension($Exe)
try { Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object { param([string]$Exe = 'D:\contribute\fusion_window\build\Release\fusion_window.exe',
      [double]$Fx = 0.785, [double]$Fy = 0.394, [int]$Lines = 6)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public class DE {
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
$name = [System.IO.Path]::GetFileNameWithoutExtension($Exe)
Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); Start-Sleep -Milliseconds 300 }
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw 'exited early' }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
Start-Sleep -Milliseconds 3000
[DE]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
[DE]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 500
$cr = New-Object DE+RECT; [DE]::GetClientRect($h, [ref]$cr) | Out-Null
$o = New-Object DE+POINT; [DE]::ClientToScreen($h, [ref]$o) | Out-Null
$x = $o.x + [int]($cr.right * $Fx); $y = $o.y + [int]($cr.bottom * $Fy)
[DE]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 120
[DE]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
[DE]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 400

for ($i = 1; $i -le $Lines; $i++) {
  foreach ($ch in "row$i".ToCharArray()) { [DE]::PostMessageW($h, 0x0102, [IntPtr][int][char]$ch, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 30 }
  [DE]::PostMessageW($h, 0x0102, [IntPtr]13, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 70
}
Start-Sleep -Milliseconds 700
Write-Host ("typed; threads={0} responding={1}" -f $p.Threads.Count, $p.Responding)

$sw = [System.Diagnostics.Stopwatch]::StartNew()
[DE]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$closed = $false
for ($i = 0; $i -lt 80; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { $closed = $true; break } }
$sw.Stop()
if ($closed) { Write-Host ("CLOSE OK {0} ms" -f $sw.ElapsedMilliseconds) }
else {
  $sb = New-Object System.Text.StringBuilder 512
  [DE]::GetWindowTextW($h, $sb, 512) | Out-Null
  $res = [IntPtr]::Zero
  $ok = [DE]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 500, [ref]$res)
  Write-Host ("CLOSE HUNG {0} ms title='{1}' isHung={2} wmNull={3}" -f $sw.ElapsedMilliseconds, $sb.ToString(), [DE]::IsHungAppWindow($h), ($ok -ne [IntPtr]::Zero))
  $p.Kill()
}
Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Write-Host 'done'.Kill() } } catch { }; Start-Sleep -Milliseconds 300
$p = Start-Process -FilePath $Exe -PassThru
$h = [IntPtr]::Zero
for ($i = 0; $i -lt 200; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw 'exited early' }; if ($p.MainWindowHandle -ne [IntPtr]::Zero) { $h = $p.MainWindowHandle; break } }
Start-Sleep -Milliseconds 3000
[DE]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
[DE]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 500
$cr = New-Object DE+RECT; [DE]::GetClientRect($h, [ref]$cr) | Out-Null
$o = New-Object DE+POINT; [DE]::ClientToScreen($h, [ref]$o) | Out-Null
$x = $o.x + [int]($cr.right * $Fx); $y = $o.y + [int]($cr.bottom * $Fy)
[DE]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 120
[DE]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 60
[DE]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 400

for ($i = 1; $i -le $Lines; $i++) {
  foreach ($ch in "row$i".ToCharArray()) { [DE]::PostMessageW($h, 0x0102, [IntPtr][int][char]$ch, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 30 }
  [DE]::PostMessageW($h, 0x0102, [IntPtr]13, [IntPtr]1) | Out-Null; Start-Sleep -Milliseconds 70
}
Start-Sleep -Milliseconds 700
Write-Host ("typed; threads={0} responding={1}" -f $p.Threads.Count, $p.Responding)

$sw = [System.Diagnostics.Stopwatch]::StartNew()
[DE]::PostMessageW($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
$closed = $false
for ($i = 0; $i -lt 80; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh(); if ($p.HasExited) { $closed = $true; break } }
$sw.Stop()
if ($closed) { Write-Host ("CLOSE OK {0} ms" -f $sw.ElapsedMilliseconds) }
else {
  $sb = New-Object System.Text.StringBuilder 512
  [DE]::GetWindowTextW($h, $sb, 512) | Out-Null
  $res = [IntPtr]::Zero
  $ok = [DE]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 500, [ref]$res)
  Write-Host ("CLOSE HUNG {0} ms title='{1}' isHung={2} wmNull={3}" -f $sw.ElapsedMilliseconds, $sb.ToString(), [DE]::IsHungAppWindow($h), ($ok -ne [IntPtr]::Zero))
  $p.Kill()
}
Get-Process $name -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill() }
Write-Host 'done'.Kill() } } catch { }
Write-Host 'done'