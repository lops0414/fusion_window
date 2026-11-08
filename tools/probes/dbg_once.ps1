$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class E {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, int msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, int msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
function Key([int]$vk,[int]$scan,[int]$hold = 40,[int]$after = 200){
  [E]::keybd_event([byte]$vk,[byte]$scan,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds $hold
  [E]::keybd_event([byte]$vk,[byte]$scan,2,[UIntPtr]::Zero); Start-Sleep -Milliseconds $after
}
$dump = "$root\artifacts\tmp\dbg_dump.txt"
$trace = "$root\artifacts\tmp\dbg_trace.txt"
Remove-Item -LiteralPath $dump,$trace -Force -ErrorAction SilentlyContinue
$env:FUSION_TSF_LOG = $trace
$env:FUSION_UI_TEST_DUMP = $dump
$proc = Start-Process -FilePath "$root\build\Release\ui_gallery.exe" -PassThru
for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.HasExited -or $proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 2200
$h = $proc.MainWindowHandle
[E]::SetWindowPos($SetWindowPos($h, [IntPtr]::Zero, 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0004) | Out-Null
Start-Sleep -Milliseconds 300
[E]::SetForegroundWindow($h) | Out-Null
[E]::SendMessageW($h, (0x8000 + 0x70), [IntPtr]13, [IntPtr]::Zero) | Out-Null
Start-Sleep -Milliseconds 1100
$cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
$o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
$x = $o.x + [int]($cr.right * 0.60); $y = $o.y + [int]($cr.bottom * 0.36)
[E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 120
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 50
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 500
'  click dump: ' + (Get-Content $dump -Tail 1)
$proc.Refresh(); '  cpu before=' + [math]::Round($proc.CPU,2) + ' threads=' + $proc.Threads.Count
Key 0x23 0x4F
Start-Sleep -Milliseconds 400
'  after End: ' + (Get-Content $dump -Tail 1)
$proc.Refresh(); '  cpu=' + [math]::Round($proc.CPU,2)
Key 0x08 0x0E
Start-Sleep -Milliseconds 500
'  after BS:  ' + (Get-Content $dump -Tail 1)
Key 0x08 0x0E
Start-Sleep -Milliseconds 500
'  after BS2: ' + (Get-Content $dump -Tail 1)
Key 0x08 0x0E
Start-Sleep -Milliseconds 500
'  after BS3: ' + (Get-Content $dump -Tail 1)
$r = [IntPtr]::Zero
$ok = [E]::SendMessageTimeoutW($h, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero, 0x0002, 800, [ref]$r)
'  ui responsive=' + [bool]$ok
Start-Sleep -Milliseconds 900
$proc.Refresh(); '  cpu later=' + [math]::Round($proc.CPU,2)
'  dump mtime delta test:'
$a = (Get-Item $dump).LastWriteTime; Start-Sleep -Milliseconds 900; $b = (Get-Item $dump).LastWriteTime
'  same=' + ($a -eq $b)
'  --- trace tail 25 ---'
Get-Content $trace -Tail 25 | ForEach-Object { '    ' + (($_ -split '\] ')[-1]) }
try { Stop-Process -Id $proc.Id -Force -ErrorAction Stop } catch {}
Remove-Item Env:FUSION_TSF_LOG,Env:FUSION_UI_TEST_DUMP -ErrorAction SilentlyContinue