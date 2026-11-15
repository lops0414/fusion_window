$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class E {
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int data, UIntPtr extra);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int left, top, right, bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int x, y; }
}
"@
[E]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
$root = 'D:\contribute\fusion_window'
$log = "$root\artifacts\tmp\tsf_probe.txt"
Remove-Item -LiteralPath $log -Force -ErrorAction SilentlyContinue
$env:FUSION_TSF_LOG = $log
Get-Process fusion_window -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
$proc = Start-Process -FilePath "$root\build\Release\fusion_window.exe" -PassThru
for ($i=0; $i -lt 120; $i++) { Start-Sleep -Milliseconds 200; $proc.Refresh(); if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { break } }
Start-Sleep -Milliseconds 2500
$h = $proc.MainWindowHandle
$cr = New-Object E+RECT; [E]::GetClientRect($h, [ref]$cr) | Out-Null
$o  = New-Object E+POINT; [E]::ClientToScreen($h, [ref]$o) | Out-Null
[E]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 400
$x = $o.x + [int]($cr.right * 0.785); $y = $o.y + [int]($cr.bottom * 0.394)
[E]::SetCursorPos($x,$y) | Out-Null; Start-Sleep -Milliseconds 200
[E]::mouse_event(0x0002,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 80
[E]::mouse_event(0x0004,0,0,0,[UIntPtr]::Zero); Start-Sleep -Milliseconds 1500
Stop-Process -Id $proc.Id -Force
Start-Sleep -Milliseconds 900
'  --- TSF log ---'
if (Test-Path $log) { Get-Content $log -Tail 30 | ForEach-Object { '  ' + $_ } } else { '  (no log)' }
Remove-Item Env:FUSION_TSF_LOG -ErrorAction SilentlyContinue
